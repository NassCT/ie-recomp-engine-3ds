// Bit-exact equivalence and cache-coherency tests for PICA200 software renderer optimizations:
//   1. Single-threaded vs multi-threaded rasterization (1T == 4T) across fast-path & general draws.
//   2. Decoded texture cache vs uncached/reference decoding across all 14 PICA200 texture formats.
//   3. Texture cache invalidation via explicit invalidate, MemoryFill, TextureCopy, DisplayTransfer,
//      render-to-texture, and cross-list VRAM mutation.
//   4. Pre-decoded vertex shader cache equivalence and reload invalidation.
//   5. Spans vs the plain pixel-by-pixel rasterizer, on random draws.
//   6. The vertex program on four vertices at once vs one by one, on random programs.
#include "memory.h"
#include "video/gpu/gpu.h"
#include "video/internal.h"
#include "video/pica.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            std::abort();                                                                                              \
        }                                                                                                              \
    } while (0)

namespace kernel {
uint64_t ticks() { return 0; }
}

// Minimal GPU stubs so this test builds cleanly without SDL3 (works under CLOCKWORK_TESTS_ONLY=ON).
namespace pica::gpu {
Costs costs{};
void shutdown() {}
bool active() { return false; }
int take_readback_count(int64_t *) { return 0; }
void take_pass_counts(int *passes, int *flushes) { *passes = 0, *flushes = 0; }
void begin_list() {}
void begin_draw() {}
void triangle(const Vertex &, const Vertex &, const Vertex &) {}
void drifting(uint32_t) {}
void end_draw() {}
void flush() {}
bool memory_fill(uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool display_transfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void before_cpu_read(uint32_t, uint32_t) {}
void invalidate(uint32_t, uint32_t) {}
void vblank(uint64_t) {}
SDL_GPUTexture *screen_frame(int, int *, int *, bool *) { return nullptr; }
SDL_GPUTexture *lcd_frame(uint32_t, int *, int *, bool *) { return nullptr; }
} // namespace pica::gpu

namespace {

uint32_t pack_f24(float f) {
    if (f == 0.0f) return 0;
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    uint32_t sign = (bits >> 31) & 1u;
    int exp = int((bits >> 23) & 0xFFu) - 127 + 63;
    uint32_t mant = (bits >> 7) & 0xFFFFu;
    if (exp <= 0) return 0;
    if (exp > 127) exp = 127;
    return (sign << 23) | (uint32_t(exp) << 16) | mant;
}

uint32_t next_rng(uint32_t &state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

void fill_random_bytes(uint8_t *dst, size_t n, uint32_t seed) {
    uint32_t s = seed ? seed : 0x12345678u;
    for (size_t i = 0; i < n; ++i) dst[i] = uint8_t(next_rng(s) & 0xFFu);
}

uint32_t tex_size_bytes(uint32_t fmt, uint32_t w, uint32_t h) {
    static constexpr uint32_t kBpp[14] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8};
    return (w * h * kBpp[fmt]) / 8u;
}

pica::Vertex make_vtx(float x, float y, float z, float w, float r, float g, float b, float a, float u, float v,
                      float u1 = 0.0f, float v1 = 0.0f, float q = 1.0f) {
    pica::Vertex out{};
    out.a[pica::POS + 0] = x;
    out.a[pica::POS + 1] = y;
    out.a[pica::POS + 2] = z;
    out.a[pica::POS + 3] = w;
    out.a[pica::COLOR + 0] = r;
    out.a[pica::COLOR + 1] = g;
    out.a[pica::COLOR + 2] = b;
    out.a[pica::COLOR + 3] = a;
    out.a[pica::TEX0 + 0] = u;
    out.a[pica::TEX0 + 1] = v;
    out.a[pica::TEX1 + 0] = u1;
    out.a[pica::TEX1 + 1] = v1;
    out.a[pica::TEX0_W] = q;
    return out;
}

void set_tev_stage(int idx, uint32_t src, uint32_t op, uint32_t comb, uint32_t constant, uint32_t scale = 0) {
    static constexpr uint32_t kStage[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
    pica::regs[kStage[idx] + 0] = src;
    pica::regs[kStage[idx] + 1] = op;
    pica::regs[kStage[idx] + 2] = comb;
    pica::regs[kStage[idx] + 3] = constant;
    pica::regs[kStage[idx] + 4] = scale;
}

void reset_tev_passthrough_from(int first) {
    for (int i = first; i < 6; ++i) set_tev_stage(i, 0x000F000Fu, 0u, 0u, 0xFFFFFFFFu, 0u);
}

void configure_tex0(uint32_t paddr, uint32_t w, uint32_t h, uint32_t fmt, bool linear, uint32_t wrap_s,
                    uint32_t wrap_t, uint32_t border = 0xFF804020u) {
    pica::regs[pica::TEX_CONFIG] = 1u; // enable unit 0
    pica::regs[pica::TEX0_ADDR] = paddr >> 3;
    pica::regs[pica::TEX0_DIM] = (h & 0xFFFFu) | ((w & 0xFFFFu) << 16);
    pica::regs[pica::TEX0_FORMAT] = fmt;
    pica::regs[pica::TEX0_BORDER] = border;
    pica::regs[pica::TEX0_PARAM] = (linear ? 0x3u : 0x0u) | ((wrap_t & 7u) << 8) | ((wrap_s & 7u) << 12);
}

// 1. All 14 PICA200 texture formats: cached fast decoder + sample_texture_cached must match
// uncached sample_texture and decode_texture bit-for-bit across sizes, filter modes, wrap modes,
// borders, and out-of-range / NaN / Inf UVs.
void test_all_texture_formats_bit_exact() {
    using namespace pica;
    clear_texture_cache();
    tex_cache_end_list();

    constexpr uint32_t kTexPhys = 0x18100000u;
    uint8_t *vram = phys(kTexPhys, 64 * 64 * 4);
    CHECK(vram != nullptr);

    struct SizeCase {
        uint32_t w, h;
    };
    const SizeCase sizes[] = {{32, 32}, {16, 32}, {24, 16}};
    const uint32_t wraps[] = {0u, 1u, 2u, 3u}; // clamp-edge, clamp-border, repeat, mirror
    const float coords[] = {-1.25f, -0.02f, 0.0f, 0.015625f, 0.23f, 0.5f, 0.77f, 0.99f, 1.0f, 1.35f, 2.6f,
                            std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity()};

    for (uint32_t fmt = 0; fmt < 14; ++fmt) {
        for (const SizeCase sz : sizes) {
            const uint32_t bytes = tex_size_bytes(fmt, sz.w, sz.h);
            fill_random_bytes(vram, bytes, 0x9E3779B9u ^ (fmt * 131u) ^ (sz.w * 17u) ^ sz.h);
            clear_texture_cache();

            for (int lin = 0; lin <= 1; ++lin) {
                for (uint32_t ws : wraps) {
                    const uint32_t wt = wraps[(ws + fmt) & 3u];
                    configure_tex0(kTexPhys, sz.w, sz.h, fmt, lin != 0, ws, wt, 0xCC55AA33u);

                    Texture uncached = load_texture(0);
                    CHECK(uncached.data != nullptr);
                    CHECK(uncached.decoded == nullptr);

                    Texture cached = load_texture(0);
                    ensure_decoded_texture(cached);
                    CHECK(cached.decoded != nullptr);

                    // Verify full decoded plane matches decode_texture() (which writes top-down/memory order;
                    // fetch row y == height - 1 - iy).
                    if (lin == 0 && ws == 0) {
                        std::vector<uint8_t> ref(size_t(sz.w) * sz.h * 4);
                        decode_texture(uncached, ref.data());
                        for (uint32_t y = 0; y < sz.h; ++y) {
                            const uint32_t mem_y = sz.h - 1u - y;
                            for (uint32_t x = 0; x < sz.w; ++x) {
                                const Rgba got = cached.decoded[size_t(y) * sz.w + x];
                                const uint8_t *rp = &ref[(size_t(mem_y) * sz.w + x) * 4u];
                                CHECK(got.r == rp[0] && got.g == rp[1] && got.b == rp[2] && got.a == rp[3]);
                            }
                        }
                    }

                    for (float u : coords) {
                        for (float v : coords) {
                            const Rgba a = sample_texture(uncached, u, v);
                            const Rgba b = sample_texture(cached, u, v);
                            const Rgba c = sample_texture_cached(cached, u, v);
                            CHECK(a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a);
                            CHECK(a.r == c.r && a.g == c.g && a.b == c.b && a.a == c.a);
                        }
                    }
                }
            }
        }
    }
}

// 2. Texture cache invalidation: cross-list CPU mutation, in-list explicit invalidation,
// MemoryFill, TextureCopy, DisplayTransfer, and render-to-texture.
void test_texture_cache_invalidation() {
    using namespace pica;
    clear_texture_cache();
    tex_cache_end_list();

    constexpr uint32_t kTexPhys = 0x18140000u;
    constexpr uint32_t kSrcPhys = 0x18150000u;
    constexpr uint32_t kW = 16, kH = 16;
    constexpr uint32_t kBytes = kW * kH * 4u;
    uint8_t *tex_mem = phys(kTexPhys, kBytes);
    uint8_t *src_mem = phys(kSrcPhys, kBytes);
    CHECK(tex_mem && src_mem);

    auto write_solid_rgba8 = [](uint8_t *dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        // PICA RGBA8 stores ABGR bytes per pixel.
        for (uint32_t i = 0; i < kW * kH; ++i) {
            dst[i * 4 + 0] = a;
            dst[i * 4 + 1] = b;
            dst[i * 4 + 2] = g;
            dst[i * 4 + 3] = r;
        }
    };

    configure_tex0(kTexPhys, kW, kH, 0u /* RGBA8 */, false, 0u, 0u);

    // Case A: cross-list VRAM mutation caught by hash without explicit invalidate.
    write_solid_rgba8(tex_mem, 10, 20, 30, 255);
    tex_cache_begin_list();
    Texture t1 = load_texture(0);
    ensure_decoded_texture(t1);
    Rgba s1 = sample_texture_cached(t1, 0.5f, 0.5f);
    CHECK(s1.r == 10 && s1.g == 20 && s1.b == 30 && s1.a == 255);
    tex_cache_end_list();

    write_solid_rgba8(tex_mem, 200, 100, 50, 255);
    tex_cache_begin_list();
    Texture t2 = load_texture(0);
    ensure_decoded_texture(t2);
    Rgba s2 = sample_texture_cached(t2, 0.5f, 0.5f);
    CHECK(s2.r == 200 && s2.g == 100 && s2.b == 50 && s2.a == 255);

    // Case B: in-list mutation + explicit invalidate_texture_cache (e.g. GSP/Y2R/transfer).
    write_solid_rgba8(tex_mem, 44, 88, 132, 255);
    invalidate_texture_cache(kTexPhys + 16u, 64u);
    Texture t3 = load_texture(0);
    ensure_decoded_texture(t3);
    Rgba s3 = sample_texture_cached(t3, 0.5f, 0.5f);
    CHECK(s3.r == 44 && s3.g == 88 && s3.b == 132 && s3.a == 255);

    // Case C: Non-overlapping invalidation leaves cache intact, overlapping invalidation refreshes it.
    write_solid_rgba8(tex_mem, 17, 34, 51, 68);
    invalidate_texture_cache(kTexPhys + kBytes + 0x1000u, 64u);
    Texture t4a = load_texture(0);
    ensure_decoded_texture(t4a);
    Rgba s4a = sample_texture_cached(t4a, 0.5f, 0.5f);
    CHECK(s4a.r == 44 && s4a.g == 88 && s4a.b == 132 && s4a.a == 255); // still cached in-list
    invalidate_texture_cache(kTexPhys, kBytes);
    Texture t4 = load_texture(0);
    ensure_decoded_texture(t4);
    Rgba s4 = sample_texture_cached(t4, 0.5f, 0.5f);
    CHECK(s4.r == 17 && s4.g == 34 && s4.b == 51 && s4.a == 68);

    // Case D: TextureCopy invalidates destination texture (line widths are in 16-byte units).
    write_solid_rgba8(src_mem, 90, 180, 240, 255);
    texture_copy(kSrcPhys, kTexPhys, kBytes, kBytes / 16u, kBytes / 16u, 0u);
    Texture t5 = load_texture(0);
    ensure_decoded_texture(t5);
    Rgba s5 = sample_texture_cached(t5, 0.5f, 0.5f);
    CHECK(s5.r == 90 && s5.g == 180 && s5.b == 240 && s5.a == 255);

    // Case E: DisplayTransfer invalidates destination texture.
    write_solid_rgba8(src_mem, 12, 34, 56, 255);
    // Tiled -> tiled RGBA8 copy via display_transfer (flags bit 5 = block/tiled transfer).
    display_transfer(kSrcPhys, kTexPhys, kW | (kH << 16), kW | (kH << 16), 0x00000020u);
    Texture t6 = load_texture(0);
    ensure_decoded_texture(t6);
    Rgba s6 = sample_texture_cached(t6, 0.5f, 0.5f);
    CHECK(s6.r == 12 && s6.g == 34 && s6.b == 56 && s6.a == 255);
    tex_cache_end_list();

    // Case F: Render-to-texture invalidates texture cache when flushed.
    std::memset(regs, 0, sizeof regs);
    regs[COLOR_ADDR] = kTexPhys >> 3;
    regs[COLOR_FORMAT] = (FB_RGBA8 << 16);
    regs[COLOR_WRITE_ALLOW] = 0xFu;
    regs[FB_DIM] = kW | ((kH - 1u) << 12);
    regs[DEPTH_COLOR_MASK] = 0xFu << 8;
    regs[LOGIC_OP] = 3u;
    regs[LIGHTING_OFF] = 1u;
    regs[VIEWPORT_WIDTH] = pack_f24(float(kW) * 0.5f);
    regs[VIEWPORT_HEIGHT] = pack_f24(float(kH) * 0.5f);
    set_tev_stage(0, 0u, 0u, 0u, 0xFFFFFFFFu); // Primary color
    reset_tev_passthrough_from(1);

    begin_draw();
    draw_triangle(make_vtx(-1, -1, 0, 1, 0.8f, 0.2f, 0.4f, 1.0f, 0, 0),
                  make_vtx(3, -1, 0, 1, 0.8f, 0.2f, 0.4f, 1.0f, 0, 0),
                  make_vtx(-1, 3, 0, 1, 0.8f, 0.2f, 0.4f, 1.0f, 0, 0));
    end_draw();
    flush_draws();

    configure_tex0(kTexPhys, kW, kH, 0u, false, 0u, 0u);
    Texture t7 = load_texture(0);
    ensure_decoded_texture(t7);
    Rgba s7 = sample_texture_cached(t7, 0.5f, 0.5f);
    CHECK(s7.r == 204 && s7.g == 51 && s7.b == 102 && s7.a == 255);
}

// 3. Render a multi-draw overlapping 3D scene with 1 thread and 4 threads and assert bit-exact
// equality of the entire color and depth/stencil buffers.
void render_complex_scene(uint32_t color_paddr, uint32_t depth_paddr, uint32_t tex0_paddr, uint32_t tex1_paddr,
                          int threads) {
    using namespace pica;
    set_raster_threads(threads);
    CHECK(raster_threads() == threads);
    clear_texture_cache();

    constexpr uint32_t kW = 128, kH = 160;
    uint8_t *color_buf = phys(color_paddr, kW * kH * 4u);
    uint8_t *depth_buf = phys(depth_paddr, kW * kH * 4u);
    CHECK(color_buf && depth_buf);
    std::memset(color_buf, 0x11, kW * kH * 4u);
    // Initialize depth to max (0xFFFFFF) and stencil to 0.
    for (uint32_t i = 0; i < kW * kH; ++i) {
        depth_buf[i * 4 + 0] = 0xFF;
        depth_buf[i * 4 + 1] = 0xFF;
        depth_buf[i * 4 + 2] = 0xFF;
        depth_buf[i * 4 + 3] = 0x00;
    }

    std::memset(regs, 0, sizeof regs);
    regs[COLOR_ADDR] = color_paddr >> 3;
    regs[DEPTH_ADDR] = depth_paddr >> 3;
    regs[COLOR_FORMAT] = (FB_RGBA8 << 16);
    regs[DEPTH_FORMAT] = 3u; // D24S8
    regs[COLOR_WRITE_ALLOW] = 0xFu;
    regs[DEPTH_STENCIL_READ_ALLOW] = 0xFu;
    regs[DEPTH_STENCIL_WRITE_ALLOW] = 0xFu;
    regs[FB_DIM] = kW | ((kH - 1u) << 12);
    regs[DEPTHMAP_ENABLE] = 1u; // Z-buffer
    regs[DEPTH_SCALE] = pack_f24(-1.0f);
    regs[DEPTH_OFFSET] = pack_f24(0.0f);
    regs[VIEWPORT_WIDTH] = pack_f24(float(kW) * 0.5f);
    regs[VIEWPORT_HEIGHT] = pack_f24(float(kH) * 0.5f);
    regs[LIGHTING_OFF] = 1u;
    regs[LOGIC_OP] = 3u;

    tex_cache_begin_list();

    // Draw 1: Fast path ModPrimTex0RgbConstA + ETC1 texture + identity stage 3 compaction + depth write
    configure_tex0(tex0_paddr, 32, 32, 12u /* ETC1 */, true, 2u /* repeat */, 3u /* mirror */);
    regs[DEPTH_COLOR_MASK] = 1u | (5u << 4) | (0xFu << 8) | (1u << 12); // depth test LEQUAL + write
    regs[COLOR_OP] = 0u;                                                // opaque
    // Stage 0: MODULATE(PRIMARY.rgb, TEX0.rgb), REPLACE(CONST.a)
    set_tev_stage(0, 0x000E0030u, 0u, 0x00000001u, 0xCCFFFFFFu);
    reset_tev_passthrough_from(1);
    // Stage 3: MODULATE(PREV, 0xFFFFFFFF) identity no-op (mirrors IE3's overworld TEV setup)
    set_tev_stage(3, 0x00EF00EFu, 0u, 0x00010001u, 0xFFFFFFFFu);

    begin_draw();
    draw_triangle(make_vtx(-0.9f, -0.8f, -0.6f, 1.0f, 1.0f, 0.9f, 0.8f, 1.0f, -0.2f, -0.1f),
                  make_vtx(0.95f, -0.7f, -0.3f, 1.2f, 0.7f, 1.0f, 0.6f, 1.0f, 1.4f, 0.1f),
                  make_vtx(0.05f, 0.92f, -0.8f, 0.9f, 0.5f, 0.7f, 1.0f, 1.0f, 0.6f, 1.3f));
    end_draw();

    // Draw 2: Fast path ModPrimTex0Rgba + ETC1A4 + alpha test + alpha blend (AlphaOverSrcA)
    configure_tex0(tex1_paddr, 32, 32, 13u /* ETC1A4 */, false, 0u, 0u);
    regs[ALPHA_TEST] = 1u | (6u << 4) | (64u << 8); // GREATER 64
    regs[COLOR_OP] = 1u << 8;                       // blend enabled
    regs[BLEND_FUNC] = (6u << 16) | (7u << 20) | (1u << 24) | (0u << 28);
    set_tev_stage(0, 0x00300030u, 0u, 0x00010001u, 0xFFFFFFFFu);
    reset_tev_passthrough_from(1);

    begin_draw();
    draw_triangle(make_vtx(-0.7f, -0.5f, -0.45f, 1.0f, 0.9f, 0.5f, 0.9f, 0.85f, 0.0f, 0.0f),
                  make_vtx(0.8f, -0.6f, -0.55f, 1.1f, 0.4f, 0.9f, 0.9f, 0.75f, 1.0f, 0.0f),
                  make_vtx(-0.1f, 0.85f, -0.25f, 0.95f, 1.0f, 0.8f, 0.4f, 0.95f, 0.5f, 1.0f));
    end_draw();

    // Draw 3: General slow path with fog LUT, exclude scissor, 2-stage TEV, additive blend, depth test
    for (int i = 0; i < 128; ++i) fog_lut[i] = uint32_t((i * 16) << 13);
    regs[TEV_BUFFER_CONFIG] = 5u; // fog mode on
    regs[FOG_COLOR] = 0x004080C0u;
    regs[SCISSOR_MODE] = 1u; // exclude rectangle
    regs[SCISSOR_MIN] = 30u | (40u << 16);
    regs[SCISSOR_MAX] = 80u | (100u << 16);
    regs[ALPHA_TEST] = 0u;
    regs[BLEND_FUNC] = (6u << 16) | (1u << 20) | (0u << 24) | (1u << 28); // AdditiveSrcAKeepDstA
    set_tev_stage(0, 0x00000030u, 0u, 0x00000001u, 0xFFFFFFFFu);
    set_tev_stage(1, 0x000F00EFu, 0u, 0x00000002u, 0x80203040u); // ADD(PREV, CONST)
    reset_tev_passthrough_from(2);

    begin_draw();
    draw_triangle(make_vtx(-0.95f, -0.9f, -0.35f, 1.0f, 0.6f, 0.8f, 1.0f, 0.6f, 0.0f, 0.0f),
                  make_vtx(0.9f, 0.0f, -0.4f, 1.0f, 1.0f, 0.4f, 0.7f, 0.8f, 1.0f, 0.5f),
                  make_vtx(-0.2f, 0.95f, -0.5f, 1.0f, 0.3f, 0.9f, 0.5f, 0.7f, 0.2f, 1.0f));
    end_draw();

    flush_draws();
    tex_cache_end_list();
}

void test_1t_equals_4t_bit_exact() {
    using namespace pica;
    constexpr uint32_t kW = 128, kH = 160;
    constexpr uint32_t kFbBytes = kW * kH * 4u;
    constexpr uint32_t kColor1 = 0x18200000u;
    constexpr uint32_t kDepth1 = 0x18220000u;
    constexpr uint32_t kColor4 = 0x18240000u;
    constexpr uint32_t kDepth4 = 0x18260000u;
    constexpr uint32_t kTex0 = 0x18280000u;
    constexpr uint32_t kTex1 = 0x18290000u;

    uint8_t *t0 = phys(kTex0, tex_size_bytes(12u, 32, 32));
    uint8_t *t1 = phys(kTex1, tex_size_bytes(13u, 32, 32));
    CHECK(t0 && t1);
    fill_random_bytes(t0, tex_size_bytes(12u, 32, 32), 0xA5A55A5Au);
    fill_random_bytes(t1, tex_size_bytes(13u, 32, 32), 0x5A5AA5A5u);

    render_complex_scene(kColor1, kDepth1, kTex0, kTex1, 1);
    render_complex_scene(kColor4, kDepth4, kTex0, kTex1, 4);

    const uint8_t *c1 = phys(kColor1, kFbBytes);
    const uint8_t *c4 = phys(kColor4, kFbBytes);
    const uint8_t *d1 = phys(kDepth1, kFbBytes);
    const uint8_t *d4 = phys(kDepth4, kFbBytes);
    CHECK(c1 && c4 && d1 && d4);
    CHECK(std::memcmp(c1, c4, kFbBytes) == 0);
    CHECK(std::memcmp(d1, d4, kFbBytes) == 0);

    // Confirm something non-trivial was actually rasterized (buffer changed from 0x11 fill).
    bool changed = false;
    for (uint32_t i = 0; i < kFbBytes; ++i)
        if (c1[i] != 0x11) {
            changed = true;
            break;
        }
    CHECK(changed);

    // Restore auto thread count cleanly.
    set_raster_threads(0);
}

// 4. Vertex shader pre-decode cache vs uncached reference + shader reload invalidation.
void test_vertex_shader_cache_equiv() {
    using namespace pica;
    vs = ShaderSetup{};
    vs.code_version = 10;

    auto make_swiz = [](uint32_t mask, bool n1, uint32_t s1, bool n2, uint32_t s2, bool n3, uint32_t s3) {
        return (mask & 0xFu) | (uint32_t(n1) << 4) | ((s1 & 0xFFu) << 5) | (uint32_t(n2) << 13) | ((s2 & 0xFFu) << 14) |
               (uint32_t(n3) << 22) | ((s3 & 0xFFu) << 23);
    };
    auto fmt1 = [](uint32_t op, uint32_t dest, uint32_t idx, uint32_t s1, uint32_t s2, uint32_t desc) {
        return (op << 26) | ((dest & 0x1Fu) << 21) | ((idx & 3u) << 19) | ((s1 & 0x7Fu) << 12) | ((s2 & 0x1Fu) << 7) |
               (desc & 0x7Fu);
    };
    auto mad_ins = [](uint32_t op, uint32_t dest, uint32_t idx, uint32_t s1, uint32_t s2, uint32_t s3, uint32_t desc) {
        return (op << 26) | ((dest & 0x1Fu) << 24) | ((idx & 3u) << 22) | ((s1 & 0x1Fu) << 17) | ((s2 & 0x7Fu) << 10) |
               ((s3 & 0x1Fu) << 5) | (desc & 0x1Fu);
    };

    // Swizzle descriptors:
    // 0: mask=0xF, identity s1/s2/s3 (0x1B = xyzw)
    // 1: mask=0x8 (x), identity s1/s2
    // 2: mask=0x4 (y), neg1 + swizzle wzyx (0xE4), s2=xyzw
    // 3: mask=0xF, s1=xyzw, neg2 + swizzle xxxx (0x00), neg3 + swizzle zyxw (0xB1)
    vs.swizzle[0] = make_swiz(0xF, false, 0x1Bu, false, 0x1Bu, false, 0x1Bu);
    vs.swizzle[1] = make_swiz(0x8, false, 0x1Bu, false, 0x1Bu, false, 0x1Bu);
    vs.swizzle[2] = make_swiz(0x4, true, 0xE4u, false, 0x1Bu, false, 0x1Bu);
    vs.swizzle[3] = make_swiz(0xF, false, 0x1Bu, true, 0x00u, true, 0xB1u);

    // Uniforms c0..c3
    vs.f[0] = {{1.5f, -2.0f, 0.5f, 3.0f}};
    vs.f[1] = {{0.25f, 4.0f, -1.0f, 0.5f}};
    vs.f[2] = {{0.0f, std::numeric_limits<float>::infinity(), 2.0f, -0.5f}};
    vs.f[3] = {{10.0f, 20.0f, 30.0f, 40.0f}};

    // Program:
    // 0: DP4 r0.x, c0, v0  (tests direct uniform s1 + identity + partial mask)
    // 1: DP3 r0.y, -v0.wzyx, v1
    // 2: MUL r1, c2, v2    (tests PICA 0 * inf = 0)
    // 3: ADD o0, r0, r1
    // 4: MADI (op 0x38) o1, v0, c1, r1 with desc 3
    // 5: MOV o2, c3
    // 6: END (0x22)
    vs.code[0] = fmt1(0x02u, 0x10u, 0u, 0x20u, 0x00u, 1u);
    vs.code[1] = fmt1(0x01u, 0x10u, 0u, 0x00u, 0x01u, 2u);
    vs.code[2] = fmt1(0x08u, 0x11u, 0u, 0x22u, 0x02u, 0u);
    vs.code[3] = fmt1(0x00u, 0x00u, 0u, 0x10u, 0x11u, 0u);
    vs.code[4] = mad_ins(0x38u, 0x01u, 0u, 0x00u, 0x21u, 0x11u, 3u);
    vs.code[5] = fmt1(0x13u, 0x02u, 0u, 0x23u, 0x00u, 0u);
    vs.code[6] = 0x22u << 26;

    Vec4 in[16]{};
    in[0] = {{2.0f, -3.0f, 4.0f, 1.0f}};
    in[1] = {{0.5f, 1.5f, -2.5f, 3.5f}};
    in[2] = {{std::numeric_limits<float>::infinity(), 0.0f, -1.5f, 2.0f}};

    ShaderSetup uncached_copy = vs; // &uncached_copy != &vs -> bypasses pre-decoded cache
    Vec4 out_ref[16]{}, out_cached[16]{};
    run_shader(uncached_copy, 0u, in, out_ref);

    prepare_shader(vs);
    run_shader(vs, 0u, in, out_cached);
    CHECK(std::memcmp(out_ref, out_cached, sizeof out_ref) == 0);
    // Verify PICA 0 * inf = 0 held for both x and y lanes of r1 -> o0.
    CHECK(std::isfinite(out_cached[0][0]) && std::isfinite(out_cached[0][1]));
    CHECK(out_cached[2][0] == 10.0f && out_cached[2][3] == 40.0f);

    // Mutate shader code & bump code_version: cache must refresh cleanly.
    vs.code[5] = fmt1(0x13u, 0x02u, 0u, 0x20u, 0x00u, 0u); // MOV o2, c0 instead of c3
    vs.code_version++;
    ShaderSetup uncached_copy2 = vs;
    Vec4 out_ref2[16]{}, out_cached2[16]{};
    run_shader(uncached_copy2, 0u, in, out_ref2);
    prepare_shader(vs);
    run_shader(vs, 0u, in, out_cached2);
    CHECK(std::memcmp(out_ref2, out_cached2, sizeof out_ref2) == 0);
    CHECK(out_cached2[2][0] == 1.5f && out_cached2[2][3] == 3.0f);

    // Only an operand descriptor changes (no code word): every instruction using it must follow.
    vs.swizzle[1] = make_swiz(0x8, true, 0x1Bu, false, 0x1Bu, false, 0x1Bu); // DP4 r0.x, -c0, v0
    vs.code_version++;
    ShaderSetup uncached_copy3 = vs;
    Vec4 out_ref3[16]{}, out_cached3[16]{};
    run_shader(uncached_copy3, 0u, in, out_ref3);
    prepare_shader(vs);
    run_shader(vs, 0u, in, out_cached3);
    CHECK(std::memcmp(out_ref3, out_cached3, sizeof out_ref3) == 0);
    CHECK(std::memcmp(out_ref2, out_cached3, sizeof out_ref2) != 0);

    // A program uploaded over one word, then the old word back: both decoded again.
    const uint32_t old_word = vs.code[1];
    vs.code[1] = fmt1(0x13u, 0x10u, 0u, 0x21u, 0x00u, 0u); // MOV r0, c1
    vs.code_version++;
    prepare_shader(vs);
    vs.code[1] = old_word;
    vs.code_version++;
    prepare_shader(vs);
    Vec4 out_cached4[16]{};
    run_shader(vs, 0u, in, out_cached4);
    CHECK(std::memcmp(out_ref3, out_cached4, sizeof out_ref3) == 0);
}

// A draw whose every setting is random, drawn on random color and depth buffers.
void render_random_draw(uint32_t seed, uint32_t color_paddr, uint32_t depth_paddr, const uint32_t tex_paddr[3], bool reference) {
    using namespace pica;
    constexpr uint32_t kW = 96, kH = 64;
    uint32_t s = seed * 2654435761u + 1u;
    for (int i = 0; i < 8; i++) next_rng(s);
    const auto pick = [&](uint32_t n) { return (next_rng(s) >> 7) % n; };
    const auto real = [&](float lo, float hi) { return lo + (hi - lo) * float(next_rng(s) & 0xFFFF) / 65535.0f; };

    set_reference_raster(reference);
    set_raster_threads(1);
    clear_texture_cache();
    fill_random_bytes(phys(color_paddr, kW * kH * 4u), kW * kH * 4u, seed + 1);
    fill_random_bytes(phys(depth_paddr, kW * kH * 4u), kW * kH * 4u, seed + 2);

    std::memset(regs, 0, sizeof regs);
    regs[COLOR_ADDR] = color_paddr >> 3;
    regs[DEPTH_ADDR] = depth_paddr >> 3;
    regs[COLOR_FORMAT] = (pick(2) ? 0u : pick(5)) << 16;
    regs[DEPTH_FORMAT] = pick(3) ? 3u : pick(2) * 2u;
    regs[COLOR_WRITE_ALLOW] = regs[DEPTH_STENCIL_READ_ALLOW] = regs[DEPTH_STENCIL_WRITE_ALLOW] = 0xFu;
    regs[FB_DIM] = kW | ((kH - 1u) << 12);
    regs[DEPTHMAP_ENABLE] = pick(2);
    regs[DEPTH_SCALE] = pack_f24(-1.0f);
    regs[VIEWPORT_WIDTH] = pack_f24(float(kW) * 0.5f);
    regs[VIEWPORT_HEIGHT] = pack_f24(float(kH) * 0.5f);
    regs[LIGHTING_OFF] = 1u;
    regs[LOGIC_OP] = pick(2) ? 3u : pick(16);
    regs[COLOR_OP] = pick(3) ? 1u << 8 : 0u;
    static const uint32_t blends[7] = {0x01010000u, 0x01760000u, 0x76760000u, 0x10760000u, 0x71760000u, 0x10160000u, 0u};
    regs[BLEND_FUNC] = blends[pick(7)];
    if (pick(2)) { // a sum with any factors, most of them those blend_in_spans takes
        const auto factors = [&] {
            const uint32_t f = pick(16);
            return pick(3) ? f | (f ^ 1u) << 4 : pick(4) ? f | pick(2) << 4 : pick(2) ? pick(2) | f << 4 : f | pick(16) << 4;
        };
        regs[BLEND_FUNC] = factors() << 16 | factors() << 24;
    }
    if (!regs[BLEND_FUNC]) regs[BLEND_FUNC] = (next_rng(s) & 0xFFFF0000u) | pick(5) | pick(5) << 8;
    regs[BLEND_COLOR] = next_rng(s);
    if (!pick(3)) regs[ALPHA_TEST] = 1u | pick(8) << 4 | pick(256) << 8;
    regs[DEPTH_COLOR_MASK] = pick(2) | pick(8) << 4 | (pick(4) ? 0xFu : pick(16)) << 8 | pick(2) << 12;
    if (!pick(4)) {
        regs[STENCIL_TEST] = 1u | pick(8) << 4 | pick(256) << 8 | pick(256) << 16 | pick(256) << 24;
        regs[STENCIL_OP] = pick(8) | pick(8) << 4 | pick(8) << 8;
    }
    if (!pick(4)) {
        regs[SCISSOR_MODE] = pick(2) ? 3u : 1u;
        regs[SCISSOR_MIN] = pick(50) | pick(30) << 16;
        regs[SCISSOR_MAX] = (40 + pick(60)) | (30 + pick(40)) << 16;
    }
    if (!pick(4)) {
        for (uint32_t &v : fog_lut) v = next_rng(s) & 0xFFFFFFu;
        regs[TEV_BUFFER_CONFIG] = 5u | pick(2) << 16;
        regs[FOG_COLOR] = next_rng(s);
    }
    regs[TEV_BUFFER_CONFIG] |= pick(256) << 8;
    regs[TEV_BUFFER_COLOR] = next_rng(s);

    configure_tex0(tex_paddr[0], 32, 32, 0u, pick(2), pick(4), pick(4));
    const uint32_t units = pick(8) | 1u;
    regs[TEX_CONFIG] = units | pick(2) << 13;
    if (!pick(6)) regs[TEX0_PARAM] |= 3u << 28; // projected
    static const uint32_t unit_regs[2] = {0x091u, 0x099u};
    for (uint32_t u = 0; u < 2; u++) {
        const uint32_t b = unit_regs[u];
        regs[b] = next_rng(s);
        regs[b + 1] = 32u << 16 | 32u;
        regs[b + 2] = pick(4) << 8 | pick(4) << 12 | pick(4) << 1;
        regs[b + 4] = tex_paddr[u + 1] >> 3;
        regs[b + 5] = 0u;
    }

    const bool lit = !pick(5);
    if (lit) {
        for (uint32_t r = 0x140u; r < 0x1C5u; r++) regs[r] = next_rng(s);
        for (uint32_t r = 0x1D0u; r < 0x1DAu; r++) regs[r] = next_rng(s);
        for (auto &table : lighting_lut)
            for (uint32_t &v : table) v = next_rng(s) & 0xFFFFFFu;
        lighting_lut_version++;
        regs[LIGHTING_OFF] = 0u;
    }

    reset_tev_passthrough_from(0);
    const uint32_t stages = 1 + pick(4);
    static const uint32_t sources[9] = {0u, 3u, 4u, 5u, 0xDu, 0xEu, 0xFu, 1u, 2u}, combiners[8] = {0u, 1u, 2u, 3u, 4u, 5u, 8u, 9u};
    static const uint32_t color_ops[10] = {0u, 1u, 2u, 3u, 4u, 5u, 8u, 9u, 12u, 13u};
    for (uint32_t i = 0; i < stages; i++) {
        uint32_t src = 0, op = 0;
        for (uint32_t k = 0; k < 3; k++) {
            src |= sources[pick(lit ? 9 : 7)] << (4 * k) | sources[pick(lit ? 9 : 7)] << (16 + 4 * k);
            op |= color_ops[pick(10)] << (4 * k) | pick(8) << (12 + 4 * k);
        }
        const uint32_t color = pick(6) ? combiners[pick(8)] : 6u + pick(2), alpha = pick(2) && color < 6 ? color : combiners[pick(8)];
        const uint32_t scale = pick(3), scale_a = pick(2) ? scale : pick(3);
        set_tev_stage(int(i), src, op, color | alpha << 16, next_rng(s));
        regs[(i < 4 ? 0x0C0u + 8u * i : 0x0F0u) + 4u] = scale | scale_a << 16;
    }

    const bool fade = seed > 3000; // a fade at rest: color times texture, clear, with or without a test that stops it
    if (fade) {
        reset_tev_passthrough_from(0);
        set_tev_stage(0, 0x00300030u, 0u, 1u | 1u << 16, 0u);
        regs[ALPHA_TEST] = pick(8) ? 1u | pick(8) << 4 | (pick(3) ? 0u : pick(3)) << 8 : 0u;
    }

    tex_cache_begin_list();
    begin_draw();
    for (uint32_t k = 1 + pick(3); k; k--) {
        Vertex v[3];
        for (Vertex &p : v) {
            const float w = pick(2) ? 1.0f : real(0.3f, 4.0f);
            p = make_vtx(real(-1.3f, 1.3f) * w, real(-1.3f, 1.3f) * w, real(-1.0f, 0.0f) * w, w, real(0, 1), real(0, 1),
                         real(0, 1), real(0, 1), real(-2, 3), real(-2, 3));
            for (int c = 0; c < 2; c++) p.a[TEX1 + c] = real(-2, 3), p.a[TEX2 + c] = real(-2, 3);
            p.a[TEX0_W] = real(0.5f, 2.0f);
            for (int c = 0; c < 4; c++) p.a[QUAT + c] = real(-1, 1);
            for (int c = 0; c < 3; c++) p.a[VIEW + c] = real(-1, 1);
        }
        if (const float clear = pick(3) ? 0.0f : pick(2) ? 0.0015f : 1.0f; fade)
            for (Vertex &p : v) p.a[COLOR] = p.a[COLOR + 1] = p.a[COLOR + 2] = 0.2f, p.a[COLOR + 3] = clear;
        for (uint32_t twice = 1 + pick(2); twice; twice--) draw_triangle(v[0], v[1], v[2]); // again: equal depths
    }
    end_draw();
    flush_draws();
    tex_cache_end_list();
    set_reference_raster(false);
}

void test_spans_equal_reference() {
    using namespace pica;
    constexpr uint32_t kBytes = 96 * 64 * 4u, kTexBytes = 32 * 32 * 4u;
    constexpr uint32_t kColor[2] = {0x18200000u, 0x18210000u}, kDepth[2] = {0x18220000u, 0x18230000u};
    constexpr uint32_t kTex[3] = {0x18280000u, 0x18290000u, 0x182A0000u};
    for (uint32_t i = 0; i < 3; i++) fill_random_bytes(phys(kTex[i], kTexBytes), kTexBytes, 77u + i);
    std::vector<uint8_t> before(kBytes);
    int drawn = 0;
    for (uint32_t seed = 1; seed <= 3600; seed++) {
        set_smooth_textures(seed % 3 != 0);
        render_random_draw(seed, kColor[0], kDepth[0], kTex, true);
        render_random_draw(seed, kColor[1], kDepth[1], kTex, false);
        const bool same = std::memcmp(phys(kColor[0], kBytes), phys(kColor[1], kBytes), kBytes) == 0 &&
                          std::memcmp(phys(kDepth[0], kBytes), phys(kDepth[1], kBytes), kBytes) == 0;
        if (!same) std::fprintf(stderr, "random draw %u: the spans differ from the reference\n", seed);
        CHECK(same);
        fill_random_bytes(before.data(), kBytes, seed + 1);
        drawn += std::memcmp(before.data(), phys(kColor[1], kBytes), kBytes) != 0;
    }
    CHECK(drawn > 1000); // the draws do draw
    set_smooth_textures(true);
    set_raster_threads(0);
}

void test_block_of_vertices_equal_one() {
    using namespace pica;
    uint32_t s = 0x1357924u;
    const auto pick = [&](uint32_t n) { return (next_rng(s) >> 7) % n; };
    static const float odd[6] = {0.0f, -0.0f, 1.0f, -1.0f, std::numeric_limits<float>::infinity(), 1e-30f};
    const auto value = [&] { return pick(5) ? float(int32_t(next_rng(s))) / 1e8f : odd[pick(6)]; };
    static const uint32_t ops[20] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
                                     0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x12, 0x13, 0x1A, 0x2E};
    int together = 0;
    for (int program = 0; program < 2000; program++) {
        vs = ShaderSetup{};
        vs.code_version = 1000u + uint32_t(program);
        for (uint32_t &d : vs.swizzle) d = next_rng(s);
        for (Vec4 &f : vs.f) f = {{value(), value(), value(), value()}};
        vs.b = uint16_t(next_rng(s));
        for (auto &loop : vs.i) loop[0] = uint8_t(pick(4)), loop[1] = uint8_t(pick(20)), loop[2] = uint8_t(pick(4));
        const uint32_t length = 24;
        for (uint32_t pc = 0; pc < length; pc++) {
            const uint32_t r = next_rng(s);
            if (pick(8) == 0 && pc + 4 < length) { // IFU, IFC, LOOP or JMPU, forward
                static const uint32_t flow[4] = {0x27, 0x28, 0x29, 0x2D};
                const uint32_t op = flow[pick(4)];
                vs.code[pc] = op << 26 | (r & 0x03C00000u) | (pc + 2 + pick(2)) << 10 | pick(2);
            } else if (pick(4) == 0) {
                vs.code[pc] = (0x30u + pick(16)) << 26 | (r & 0x03FFFFFFu); // MAD, MADI
            } else {
                vs.code[pc] = ops[pick(20)] << 26 | (r & 0x03FFFFFFu);
            }
        }
        vs.code[length] = 0x22u << 26;
        prepare_shader(vs);

        constexpr int kVertices = SHADER_BLOCK;
        Vec4 in[kVertices][16];
        ShaderRegisters rows, block = {}, group = {};
        const bool alike = pick(2); // the same values: no reason to part ways
        for (int i = 0; i < 16; i++)
            for (int v = 0; v < kVertices; v++) {
                in[v][i] = v && alike ? in[0][i] : Vec4{{value(), value(), value(), value()}};
                for (int c = 0; c < 4; c++) rows.v[i][c][v] = in[v][i][c];
            }
        // the whole block, then one of its groups of four
        const auto same = [&](const ShaderRegisters &out, int from, int to) {
            for (int v = from; v < to; v++) {
                Vec4 one[16] = {};
                run_shader(vs, 0, in[v], one);
                for (int i = 0; i < 16; i++)
                    for (int c = 0; c < 4; c++) {
                        const float f = out.v[i][c][v], g = one[i][c];
                        CHECK(std::memcmp(&f, &g, 4) == 0 || (f != f && g != g)); // the bits, but for which NaN it is
                    }
            }
        };
        const int groups = 1 + int(pick(kVertices / 4)), alone = int(pick(kVertices / 4));
        const bool done = run_shader_block(vs, 0, rows, block, 0, groups);
        CHECK(done || !alike);
        if (done) same(block, 0, 4 * groups), together++;
        if (run_shader_block(vs, 0, rows, group, alone, 1)) {
            same(group, 4 * alone, 4 * alone + 4);
            for (int i = 0; i < 16; i++) // and nothing beside it
                for (int c = 0; c < 4; c++)
                    for (int v = 0; v < kVertices; v++) CHECK(v / 4 == alone || group.v[i][c][v] == 0.0f);
        } else {
            CHECK(!alike);
        }
    }
    CHECK(together > 1000);
}

// 7. Independent pixel-by-pixel reference ETC1/ETC1A4 decoder vs fast 4x4 block decoder
// (both non-flipped GPU decode_texture and Y-flipped software ensure_decoded_texture).
void test_etc1_block_decoder_bit_exact() {
    using namespace pica;
    clear_texture_cache();
    tex_cache_end_list();

    static constexpr int kEtc1Mod[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
    auto ref_clamp = [](int v) -> uint8_t { return uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v)); };
    auto ref_exp4 = [](uint32_t v) -> uint8_t { return uint8_t((v << 4) | v); };
    auto ref_exp5 = [](uint32_t v) -> uint8_t { return uint8_t((v << 3) | (v >> 2)); };

    auto ref_pixel = [&](const uint8_t *d, uint32_t w, bool alpha, uint32_t x, uint32_t y) -> Rgba {
        const uint8_t *tile = d + ((y / 8u) * (w / 8u) + x / 8u) * (alpha ? 64u : 32u);
        const uint8_t *sub = tile + ((x % 8u) / 4u + 2u * ((y % 8u) / 4u)) * (alpha ? 16u : 8u);
        uint32_t lx = x % 4u, ly = y % 4u;
        uint8_t a = 255;
        uint64_t word = 0;
        if (alpha) {
            std::memcpy(&word, sub, 8);
            a = ref_exp4(uint32_t((word >> (4u * (4u * lx + ly))) & 15u));
            sub += 8;
        }
        std::memcpy(&word, sub, 8);
        const uint32_t tidx = 4u * lx + ly;
        uint32_t sx = lx, sy = ly;
        if ((word >> 32) & 1u) std::swap(sx, sy);
        const bool second = sx >= 2u;
        int r, g, b;
        if ((word >> 33) & 1u) {
            auto delta = [&](int shift) { return int(int64_t(word << (61 - shift)) >> 61); };
            r = int((word >> 59) & 31u);
            g = int((word >> 51) & 31u);
            b = int((word >> 43) & 31u);
            if (second) r += delta(56), g += delta(48), b += delta(40);
            r = ref_exp5(uint32_t(r) & 31u);
            g = ref_exp5(uint32_t(g) & 31u);
            b = ref_exp5(uint32_t(b) & 31u);
        } else {
            const int shift = second ? 0 : 4;
            r = ref_exp4(uint32_t((word >> (56 + shift)) & 15u));
            g = ref_exp4(uint32_t((word >> (48 + shift)) & 15u));
            b = ref_exp4(uint32_t((word >> (40 + shift)) & 15u));
        }
        const uint32_t table = uint32_t(second ? ((word >> 34) & 7u) : ((word >> 37) & 7u));
        int m = kEtc1Mod[table][(word >> tidx) & 1u];
        if ((word >> (16u + tidx)) & 1u) m = -m;
        return {ref_clamp(r + m), ref_clamp(g + m), ref_clamp(b + m), a};
    };

    constexpr uint32_t kTexPhys = 0x18180000u;
    constexpr uint32_t kW = 64, kH = 64; // 64 8x8 tiles = 256 4x4 ETC1 sub-blocks
    uint8_t *vram = phys(kTexPhys, kW * kH);
    CHECK(vram != nullptr);

    for (uint32_t fmt : {12u /* ETC1 */, 13u /* ETC1A4 */}) {
        const bool has_alpha = (fmt == 13u);
        const uint32_t bytes = tex_size_bytes(fmt, kW, kH);
        const size_t sub_stride = has_alpha ? 16u : 8u;
        const size_t total_blocks = bytes / sub_stride;
        uint32_t rng = has_alpha ? 0xCAFEBABEu : 0xDEADBEEFu;

        for (size_t blk = 0; blk < total_blocks; ++blk) {
            uint8_t *p = vram + blk * sub_stride;
            if (has_alpha) {
                // Exercise all 16 alpha nibbles deterministically + pseudo-randomly
                uint64_t aw = (blk < 16) ? (0xFEDCBA9876543210ull ^ (uint64_t(blk) * 0x1111111111111111ull))
                                         : (uint64_t(next_rng(rng)) | (uint64_t(next_rng(rng)) << 32));
                std::memcpy(p, &aw, 8);
                p += 8;
            }
            // Exhaustively cover flip (0/1), diff (0/1), all 8 modifier tables, signed delta edges (-4/+3),
            // extreme 0/31 base colors (clamp 0 and 255), plus randomized bit patterns.
            uint64_t bw = uint64_t(next_rng(rng)) | (uint64_t(next_rng(rng)) << 32);
            if (blk < 64) {
                const uint64_t flip = (blk >> 0) & 1u;
                const uint64_t diff = (blk >> 1) & 1u;
                const uint64_t t0 = (blk >> 2) & 7u;
                const uint64_t t1 = ((blk >> 2) + 3u) & 7u;
                const uint64_t edge_hi = (blk >> 5) & 1u;
                const uint64_t color_bits =
                    diff ? (edge_hi ? 0xFBFCFDFEu : 0x04030201u) // forces 5-bit wrap & clamping edges
                         : (edge_hi ? 0xF0F0F000u : 0x0F0F0F00u);
                const uint64_t hi = (color_bits & 0xFFFFFF00u) | (t0 << 5) | (t1 << 2) | (diff << 1) | flip;
                const uint64_t lo = (blk & 1u) ? 0xAA5533CCull : 0xFFFF0000ull;
                bw = (hi << 32) | lo;
            }
            std::memcpy(p, &bw, 8);
        }

        clear_texture_cache();
        configure_tex0(kTexPhys, kW, kH, fmt, false, 0u, 0u);
        Texture t = load_texture(0);
        CHECK(t.data != nullptr);

        std::vector<uint8_t> gpu_rgba(size_t(kW) * kH * 4u, 0);
        decode_texture(t, gpu_rgba.data());

        Texture sw_t = load_texture(0);
        ensure_decoded_texture(sw_t);
        CHECK(sw_t.decoded != nullptr);

        for (uint32_t y = 0; y < kH; ++y) {
            for (uint32_t x = 0; x < kW; ++x) {
                const Rgba exp = ref_pixel(vram, kW, has_alpha, x, y);
                const uint8_t *gp = &gpu_rgba[(size_t(y) * kW + x) * 4u];
                CHECK(gp[0] == exp.r && gp[1] == exp.g && gp[2] == exp.b && gp[3] == exp.a);
                const Rgba sp = sw_t.decoded[size_t(kH - 1u - y) * kW + x];
                CHECK(sp.r == exp.r && sp.g == exp.g && sp.b == exp.b && sp.a == exp.a);
            }
        }
    }
}

// 6. Verify draw_log_active() and smart_layout_active() toggle cleanly without unnecessary work.
void test_draw_log_and_smart_layout_guards() {
    using namespace pica;
    CHECK(!draw_log_active());
    CHECK(!smart_layout_active());
    set_smart_layout_active(true);
    CHECK(smart_layout_active());
    set_smart_layout_active(false);
    CHECK(!smart_layout_active());
}

} // namespace

int main() {
    mem::init();
    mem::commit(mem::VRAM_BASE, mem::VRAM_SIZE);
    std::memset(mem::ptr(mem::VRAM_BASE), 0, mem::VRAM_SIZE);
    test_all_texture_formats_bit_exact();
    test_texture_cache_invalidation();
    test_1t_equals_4t_bit_exact();
    test_spans_equal_reference();
    test_vertex_shader_cache_equiv();
    test_block_of_vertices_equal_one();
    test_etc1_block_decoder_bit_exact();
    test_draw_log_and_smart_layout_guards();
    std::printf("test_pica_perf_equiv: all checks passed\n");
    return 0;
}
