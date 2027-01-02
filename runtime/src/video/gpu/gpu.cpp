// GPU renderer (SDL_GPU). See gpu.h.
//
// Surfaces: render targets live in GPU textures keyed by guest address, size and format, at
// the requested resolution scale (and 16:9 margin for top-screen targets). They hold rows in
// memory order, like the PICA's tiled buffers, so they can be sampled as textures directly
// (render-to-texture) with the same coordinate rule as uploaded textures. Clears and display
// transfers to the LCDs stay on the GPU; transfers elsewhere read the surface back to guest
// memory, and CPU-side writes to a surface's memory make it reload from guest memory.
//
// Draws: triangles arrive shaded and clip-space from the CPU; culling and the widescreen
// adjustment happen per triangle here. Each draw records its pipeline (blend/depth/stencil/
// mask state), textures and a uniform block for the uber-shader (TEV, lighting, fog, alpha
// test). A command list's draws are recorded into one command buffer when it ends.
//
// Frame interpolation (see the section below): the games draw at 30 fps; each draw is also drawn a
// second time, halfway between its place in the last frame and this one, into twin surfaces, which
// make an in-between frame shown one VBlank before the game's own (through a short queue). On a screen
// faster than 60 Hz there are more of them, one for each refresh (smooth_clock.h).
#include "gpu.h"
#include "headroom.h"
#include "blend_const.h"
#include "card_loss.h"
#include "in_flight.h"
#include "pipelines_ahead.h"
#include "self_test.h"
#include "shader_select.h"
#include "smooth_clock.h"

#include "game/control_words.h"
#include "log.h"
#include "memory.h"
#include "mods.h"
#include "video/clean_pictures.h"
#include "video/upscale.h"
#include "platform.h"
#include "video/pica.h"
#include "video/letters.h"
#include "video/picture_labels.h"
#include "video/picture_lines.h"
#include "video/picture_words.h"
#include "video/redraw.h"
#include "video/soft_shadows.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <unordered_set>
#include <unordered_map>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace pica::gpu {

Costs costs;

namespace {

#include "shaders.inc"

struct GpuVertex {
    float pos[4], color[4], tc01[4], tc2w[4], quat[4], view[4];
};

// std140 layout matching pica.frag's Frag block
struct FragUniforms {
    int32_t tev_src[6][4];
    int32_t tev_op[6][4];
    float tev_const[6][4];
    float buffer_init[4];
    int32_t misc[4];
    int32_t flags[4];
    float fog_color[4];
    int32_t tex_wrap[3][4];
    float tex_border[3][4];
    int32_t light_misc[4];
    int32_t lut_use[7][4];
    float lut_scale[7][4];
    float ambient[4];
    float light[56][4];
};
static_assert(sizeof(FragUniforms) == 1600, "must match the shader's uniform block");

struct BlitUniforms {
    float size[4];
    int32_t mode[4];
};

SDL_GPUDevice *dev = nullptr;
std::atomic<int> readbacks{0}; // GPU -> guest memory copies, for YW2_FPS
std::atomic<int64_t> readback_ns{0}; // ...and the time they took
std::atomic<bool> ok{false};
std::atomic<bool> card_lost{false}; // lost()
struct CardLost {}; // leaves the draw under way (begin_draw)
// fs_pica_opaque: no discard + early_fragment_tests; fs_pica_wdepth: writes w-buffer depth
SDL_GPUShader *vs_pica = nullptr, *fs_pica = nullptr, *fs_pica_opaque = nullptr, *fs_pica_wdepth = nullptr,
              *vs_full = nullptr, *fs_blit = nullptr;
SDL_GPUTextureFormat depth_format;
SDL_GPUTexture *lut_tex = nullptr, *dummy_tex = nullptr;
SDL_GPUSampler *nearest_clamp = nullptr, *linear_clamp = nullptr;
SDL_GPUGraphicsPipeline *blit_pipeline = nullptr;

// Persistent resizable transfer/vertex buffers and pooled native-size staging textures
// (eliminates per-batch / per-readback GPU buffer and texture allocation churn).
SDL_GPUTransferBuffer *upload_tb = nullptr;
uint32_t upload_tb_cap = 0;
SDL_GPUTransferBuffer *download_tb = nullptr;
uint32_t download_tb_cap = 0;
SDL_GPUBuffer *vertex_buf = nullptr;
uint32_t vertex_buf_cap = 0;

struct StagingTex {
    uint32_t w = 0, h = 0;
    SDL_GPUTexture *tex = nullptr;
    uint64_t last_used = 0;
    bool busy = false;
};
constexpr size_t kMaxStagingPool = 16;
std::vector<StagingTex> staging_pool;

// ---- surfaces ----

enum class Cover : uint8_t { No, Opaque, White }; // a texture with transparent pixels, without, with white ones alone
enum class Blank : uint8_t { No, Black, White }; // a screen of one colour: it says nothing

struct Surface {
    uint32_t addr, width, height, format; // guest buffer: address, size, color or depth format
    ScreenKind screen = ScreenKind::Unknown;
    uint32_t vis_height = 0, pad_y = 0; // active rows (400/320) and unused bottom padding (height - vis_height)
    bool depth;
    int scale, margin;
    uint32_t tw, th; // texture size
    SDL_GPUTexture *tex;
    bool reload; // guest memory has content the texture lacks
    bool fresh;  // just created: cleared before first use (GPU memory starts with leftovers)
    bool drawn;  // the GPU drew into it since guest memory last had its contents
    bool sampled = false; // depth: a shader reads it (soft shadows)
    Blank blank = Blank::No; // cleared to RGB(0,0,0) via memory_fill, or under a veil of one colour, and nothing drawn since
    // guest memory when it and the texture last agreed (loaded, downloaded or filled): if it
    // changes, the CPU put something else there (memory is reused, e.g. for streamed map data)
    uint64_t guest_hash;
    uint64_t verified_gen = 0; // list_gen when guest_hash was last verified unchanged
    uint64_t last_used;        // use_clock when last drawn to or sampled
    // frame interpolation: the same image as drawn between the last frame and this one, one for each
    // in-between frame (same size and format), holding this frame's images when twin_frame is the frame
    std::vector<SDL_GPUTexture *> twins;
    int twin_of = 0; // the screen whose frame it is (motion)
    uint64_t twin_frame = UINT64_MAX;

    uint32_t bpp() const { return depth ? (format == 0 ? 2 : format == 3 ? 4 : 3) : fb_bpp(format); }
    uint32_t bytes() const { return width * height * bpp(); }
};
std::vector<std::unique_ptr<Surface>> surfaces;
uint64_t use_clock = 0; // top-screen frames so far, for evicting what the game stopped using
uint64_t list_gen = 1;  // incremented on begin_list and any guest-memory mutation

// Bounded strided hash for render-to-texture overwrite detection (caps work at 4 KiB per surface
// instead of scanning entire 512 KiB color buffers on every RTT bind).
uint64_t hash_surface_sample(const uint8_t *p, size_t n) {
    constexpr size_t kFullCap = 4096;
    constexpr size_t kChunk = 64;
    constexpr size_t kSlices = 64;
    uint64_t h = 0xcbf29ce484222325ull ^ uint64_t(n);
    auto mix_chunk = [&](const uint8_t *q, size_t len) {
        size_t i = 0;
        for (; i + 8 <= len; i += 8) {
            uint64_t w;
            std::memcpy(&w, q + i, 8);
            h = (h ^ w) * 0x100000001b3ull;
            h ^= h >> 29;
        }
        for (; i < len; ++i) h = (h ^ q[i]) * 0x100000001b3ull;
    };
    if (n <= kFullCap) {
        mix_chunk(p, n);
        return h;
    }
    const size_t span = n - kChunk;
    for (size_t s = 0; s < kSlices; ++s) {
        const size_t off = (s * span) / (kSlices - 1);
        mix_chunk(p + off, kChunk);
    }
    return h;
}

uint64_t guest_hash(const Surface &s) {
    const uint8_t *g = phys(s.addr, s.bytes());
    return g ? hash_surface_sample(g, s.bytes()) : 0;
}

// true (and the texture is dropped) if the CPU has replaced the surface's memory since it and
// the texture last agreed; the GPU's image is then obsolete and must never be written back
bool overwritten(Surface *s, bool force_check = false) {
    if (s->depth) return false;
    if (!force_check && s->verified_gen == list_gen) return false;
    if (guest_hash(*s) == s->guest_hash) {
        s->verified_gen = list_gen;
        return false;
    }
    s->reload = true, s->drawn = false, s->blank = Blank::No, s->verified_gen = 0;
    return true;
}

uint32_t to_physical(uint32_t addr) {
    if (addr >= mem::VRAM_BASE && addr < mem::VRAM_BASE + mem::VRAM_SIZE) return addr - mem::VRAM_BASE + 0x18000000;
    if (addr >= mem::LINEAR_BASE && addr < mem::LINEAR_BASE + mem::LINEAR_SIZE) return addr - mem::LINEAR_BASE + 0x20000000;
    return addr;
}

void wait_for_textures();
void made_texture();

SDL_GPUTexture *try_make_texture(uint32_t w, uint32_t h, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) {
    wait_for_textures();
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = w, info.height = h;
    info.layer_count_or_depth = 1, info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(dev, &info);
    if (t) made_texture();
    else note_failure();
    return t;
}

void out_of_gpu_memory();
bool soft_shadows_here();

SDL_GPUTextureUsageFlags surface_usage(const Surface &s) {
    if (!s.depth) return SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    return SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | (s.sampled ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0);
}

SDL_GPUTexture *make_texture(uint32_t w, uint32_t h, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) {
    SDL_GPUTexture *t = try_make_texture(w, h, format, usage);
    if (!t) out_of_gpu_memory(), t = try_make_texture(w, h, format, usage);
    if (!t && card_lost) throw CardLost{};
    if (!t) fatal("GPU texture %ux%u: %s", w, h, SDL_GetError());
    return t;
}

Surface *get_surface(uint32_t addr, uint32_t w, uint32_t h, uint32_t format, bool depth, const TargetGeometry &tg) {
    int req_margin = 0, scale = 1;
    requested_enhancement(&req_margin, &scale);
    const int margin = active_widescreen_margin(tg.screen);
    const uint32_t vis_h = tg.visible_h ? tg.visible_h : h;
    const bool sampled = depth && soft_shadows_here();
    for (auto &s : surfaces)
        if (s->addr == addr && s->width == w && s->height == h && s->format == format && s->depth == depth && s->sampled == sampled &&
            s->scale == scale && s->margin == margin && s->screen == tg.screen && s->vis_height == vis_h) {
            s->last_used = use_clock;
            return s.get();
        }
    auto s = std::make_unique<Surface>();
    s->addr = addr, s->width = w, s->height = h, s->format = format, s->depth = depth, s->sampled = sampled;
    s->screen = tg.screen, s->vis_height = vis_h, s->pad_y = tg.pad_y;
    s->scale = scale, s->margin = margin;
    s->tw = w * uint32_t(scale), s->th = (h + 2 * uint32_t(margin)) * uint32_t(scale);
    const auto kind = depth ? depth_format : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    const SDL_GPUTextureUsageFlags use = surface_usage(*s);
    s->tex = try_make_texture(s->tw, s->th, kind, use);
    if (!s->tex) out_of_gpu_memory(), s->tex = try_make_texture(s->tw, s->th, kind, use);
    if (!s->tex && card_lost) throw CardLost{};
    if (!s->tex) {
        // the card has no room for this size of the 3D: a smaller one, rather than a game that closes
        if (scale == 1) fatal("GPU texture %ux%u: %s", s->tw, s->th, SDL_GetError());
        limit_resolution_scale(scale - 1);
        LOG("gpu: no memory for the 3D at x%d; x%d until another size is chosen", scale, scale - 1);
        return get_surface(addr, w, h, format, depth, tg);
    }
    s->reload = true, s->fresh = true, s->drawn = false, s->blank = Blank::No, s->guest_hash = 0, s->last_used = use_clock;
    surfaces.push_back(std::move(s));
    return surfaces.back().get();
}

Surface *find_color_surface(uint32_t addr) {
    int req_margin = 0, cur_scale = 1;
    requested_enhancement(&req_margin, &cur_scale);
    Surface *best = nullptr;
    for (auto &s : surfaces) {
        if (s->depth || s->addr != addr) continue;
        if (!best) {
            best = s.get();
            continue;
        }
        const uint32_t area = s->width * s->height;
        const uint32_t best_area = best->width * best->height;
        if (area > best_area) {
            best = s.get();
        } else if (area == best_area) {
            const int s_margin = active_widescreen_margin(s->screen);
            const int b_margin = active_widescreen_margin(best->screen);
            const bool s_cur = (s->scale == cur_scale && s->margin == s_margin && !s->reload);
            const bool b_cur = (best->scale == cur_scale && best->margin == b_margin && !best->reload);
            if ((s_cur && !b_cur) || (s_cur == b_cur && s->last_used >= best->last_used)) best = s.get();
        }
    }
    return best;
}

// ---- textures, samplers, pipelines ----

struct CachedTexture {
    SDL_GPUTexture *tex;
    uint64_t hash;
    uint64_t last_used; // use_clock
    uint32_t w, h;      // the GPU texture's size: the game's, or an HD replacement's
    uint32_t changes = 0; // times its contents changed: text the game draws into it, not art
    bool is_hd = false;   // true when backed by an HD texture pack / upscaled replacement
    // a picture that shows the console's controls (game/control_words.h): the words last looked at, and
    // the image of ours that is in `tex` (null: the original)
    bool controls = false;
    uint32_t words = 0;
    std::shared_ptr<const game::control_words::Image> ours;
    int redrawn = 1; // so many times larger than the game's (redraw.h)
    int how = 0; // what was drawn again then: nothing, the pictures of a text, all of them, all but their words
    bool original = false; // without what the runtime upscaled (pica::console_look)
    Cover cover = Cover::No;
};
struct TexKey {
    uint32_t addr, width, height, format;
    bool operator==(const TexKey &o) const {
        return addr == o.addr && width == o.width && height == o.height && format == o.format;
    }
};
struct TexKeyHash {
    size_t operator()(const TexKey &k) const noexcept {
        uint64_t a = (uint64_t(k.addr) << 32) ^ (uint64_t(k.width) << 16) ^ (uint64_t(k.height) << 4) ^ k.format;
        a ^= a >> 33;
        a *= 0xff51afd7ed558ccdull;
        a ^= a >> 33;
        return size_t(a);
    }
};
std::unordered_map<TexKey, CachedTexture, TexKeyHash> textures;
// The clean pictures drawn with (clean_pictures.h). Each keeps its picture, so that its address stays its own.
struct CleanTexture {
    std::shared_ptr<const clean_pictures::Picture> of;
    SDL_GPUTexture *tex;
    uint64_t last_used;
    Cover cover;
    bool lost; // its upload failed
};
std::unordered_map<const clean_pictures::Picture *, CleanTexture> clean_textures;
// texture hashes already taken in this command list, by address and size: a map atlas is sampled by
// a dozen draws a frame, and hashing its half a megabyte for each was most of a draw's setup. The
// game doesn't change a texture in the middle of a list; anything that writes guest memory here
// (downloads, fills, transfers, the guest's DMA) clears it
std::unordered_map<uint64_t, uint64_t> list_hashes;
SDL_GPUSampler *samplers[256] = {};
std::unordered_map<PipelineKey, SDL_GPUGraphicsPipeline *, PipelineKeyHash> pipelines;

void invalidate_list_hashes() {
    list_hashes.clear();
    ++list_gen;
}

SDL_GPUSampler *sampler(bool mag_linear, bool min_linear, uint32_t wrap_s, uint32_t wrap_t) {
    const uint32_t key =
        uint32_t(mag_linear) | (uint32_t(min_linear) << 1) | ((wrap_s & 7u) << 2) | ((wrap_t & 7u) << 5);
    if (samplers[key]) return samplers[key];
    auto mode = [](uint32_t w) {
        switch (w & 7) {
        case 2:
        case 6:
        case 7: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        case 3: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
        default: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        }
    };
    SDL_GPUSamplerCreateInfo info{};
    info.mag_filter = mag_linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    info.min_filter = min_linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = mode(wrap_s), info.address_mode_v = mode(wrap_t);
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    SDL_GPUSampler *s = SDL_CreateGPUSampler(dev, &info);
    samplers[key] = s;
    return s;
}

SDL_GPUBlendFactor blend_factor(uint32_t f) {
    static constexpr SDL_GPUBlendFactor F[16] = {
        SDL_GPU_BLENDFACTOR_ZERO,           SDL_GPU_BLENDFACTOR_ONE,
        SDL_GPU_BLENDFACTOR_SRC_COLOR,      SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
        SDL_GPU_BLENDFACTOR_DST_COLOR,      SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR,
        SDL_GPU_BLENDFACTOR_SRC_ALPHA,      SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        SDL_GPU_BLENDFACTOR_DST_ALPHA,      SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
        SDL_GPU_BLENDFACTOR_CONSTANT_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR,
        SDL_GPU_BLENDFACTOR_CONSTANT_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR, // constant alpha
        SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE, SDL_GPU_BLENDFACTOR_ONE,
    };
    return F[f & 0xF];
}

SDL_GPUBlendOp blend_op(uint32_t e) {
    static constexpr SDL_GPUBlendOp E[8] = {SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT,
                                            SDL_GPU_BLENDOP_REVERSE_SUBTRACT, SDL_GPU_BLENDOP_MIN,
                                            SDL_GPU_BLENDOP_MAX, SDL_GPU_BLENDOP_ADD,
                                            SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_ADD};
    return E[e & 7];
}

SDL_GPUCompareOp compare_op(uint32_t f) {
    static constexpr SDL_GPUCompareOp C[8] = {SDL_GPU_COMPAREOP_NEVER,         SDL_GPU_COMPAREOP_ALWAYS,
                                              SDL_GPU_COMPAREOP_EQUAL,         SDL_GPU_COMPAREOP_NOT_EQUAL,
                                              SDL_GPU_COMPAREOP_LESS,          SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
                                              SDL_GPU_COMPAREOP_GREATER,       SDL_GPU_COMPAREOP_GREATER_OR_EQUAL};
    return C[f & 7];
}

SDL_GPUStencilOp stencil_op(uint32_t o) {
    static constexpr SDL_GPUStencilOp S[8] = {
        SDL_GPU_STENCILOP_KEEP,      SDL_GPU_STENCILOP_ZERO,          SDL_GPU_STENCILOP_REPLACE,
        SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP, SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP, SDL_GPU_STENCILOP_INVERT,
        SDL_GPU_STENCILOP_INCREMENT_AND_WRAP, SDL_GPU_STENCILOP_DECREMENT_AND_WRAP};
    return S[o & 7];
}

int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

SDL_GPUGraphicsPipeline *make_pipeline(const PipelineKey &k) { // on any thread
    SDL_GPUVertexBufferDescription vb{};
    vb.slot = 0, vb.pitch = sizeof(GpuVertex), vb.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    SDL_GPUVertexAttribute attrs[6];
    for (uint32_t i = 0; i < 6; i++)
        attrs[i] = {i, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, i * 16};

    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    auto &b = color.blend_state;
    b.enable_blend = k.blend;
    b.color_blend_op = blend_op(k.blend_cfg), b.alpha_blend_op = blend_op(k.blend_cfg >> 8);
    b.src_color_blendfactor = blend_factor(k.blend_cfg >> 16), b.dst_color_blendfactor = blend_factor(k.blend_cfg >> 20);
    b.src_alpha_blendfactor = blend_factor(k.blend_cfg >> 24), b.dst_alpha_blendfactor = blend_factor(k.blend_cfg >> 28);
    b.enable_color_write_mask = true;
    b.color_write_mask = k.color_mask;

    const auto frag_var = static_cast<PicaFragVariant>(k.frag_variant);
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs_pica;
    info.fragment_shader = frag_var == PicaFragVariant::WDepth       ? fs_pica_wdepth
                         : frag_var == PicaFragVariant::OpaqueEarlyZ ? fs_pica_opaque
                                                                     : fs_pica;
    info.vertex_input_state.vertex_buffer_descriptions = &vb;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attrs;
    info.vertex_input_state.num_vertex_attributes = 6;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE; // culled per triangle on the CPU
    info.rasterizer_state.enable_depth_clip = false; // clamp, as the PICA does (planes are clip distances)
    auto &ds = info.depth_stencil_state;
    ds.enable_depth_test = k.has_depth; // depth writes need the test enabled; ALWAYS when the game's test is off
    ds.compare_op = k.depth_test ? compare_op(k.depth_func) : SDL_GPU_COMPAREOP_ALWAYS;
    ds.enable_depth_write = k.has_depth && k.depth_write;
    ds.enable_stencil_test = k.has_depth && k.stencil;
    SDL_GPUStencilOpState so{stencil_op(k.stencil_fail), stencil_op(k.stencil_zpass), stencil_op(k.stencil_zfail),
                             compare_op(k.stencil_func)};
    ds.front_stencil_state = ds.back_stencil_state = so;
    ds.compare_mask = k.stencil_read, ds.write_mask = k.stencil_write;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = k.has_depth;
    info.target_info.depth_stencil_format = depth_format;
    return SDL_CreateGPUGraphicsPipeline(dev, &info);
}

PipelinesAhead<SDL_GPUGraphicsPipeline *> pipelines_ahead;

SDL_GPUGraphicsPipeline *try_pipeline(const PipelineKey &k) {
    auto it = pipelines.find(k);
    if (it != pipelines.end()) return it->second;
    static const bool stats = std::getenv("YW2_FPS") != nullptr;
    int64_t t0 = now_ns();
    SDL_GPUGraphicsPipeline *p = pipelines_ahead.take(k);
    if (stats)
        LOG("pipeline %s: {0x%08x, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d}", p ? "ready" : "made now",
            k.blend_cfg, k.blend, k.color_mask, k.depth_test, k.depth_func, k.depth_write, k.stencil, k.stencil_func,
            k.stencil_fail, k.stencil_zfail, k.stencil_zpass, k.stencil_read, k.stencil_write, k.has_depth, k.frag_variant);
    if (!p) p = make_pipeline(k);
    if (!p) return nullptr;
    pipelines.emplace(k, p);
    costs.pipelines++, costs.pipeline_ns += now_ns() - t0;
    return p;
}

SDL_GPUGraphicsPipeline *pipeline(const PipelineKey &k) {
    SDL_GPUGraphicsPipeline *p = try_pipeline(k);
    if (!p && note_failure()) throw CardLost{};
    if (!p) fatal("GPU pipeline: %s", SDL_GetError());
    return p;
}

// ---- the batch ----

struct DrawRec {
    SDL_GPUGraphicsPipeline *pipeline;
    Surface *color, *depth;
    SDL_GPUViewport viewport;
    SDL_Rect scissor;
    uint8_t stencil_ref;
    SDL_FColor blend_const;
    SDL_GPUTexture *tex[3];
    SDL_GPUSampler *samp[3];
    FragUniforms fu;
    float depth_map[4];
    uint32_t first, count;
    // frame interpolation: the draw across frames (see match_key), its triangles before culling, and
    // where its in-between vertices are (in `vertices`, after the batch's own), for each of the
    // in-between frames, `mids` of them. The triangles that face away are kept too (`hidden`): others
    // do halfway, on something that turns
    uint64_t match = 0;
    uint64_t alike = 0;   // the same, whatever texture it is drawn with
    uint64_t source = 0;  // which piece of a model it is (source_of_draw), for the in-between frames; 0: not known
    uint64_t picture = 0; // what the memory of its first texture holds; 0: not read (the graphics card's own)
    uint32_t tris = 0, hfirst = 0, hcount = 0, cull = 0;
    size_t mids = 0;
    uint32_t ifirst[SmoothClock::kMostBetween] = {}, icount[SmoothClock::kMostBetween] = {};
    bool interpolated = false;
    bool drifts = false; // many small things, each followed alone (drifting)
    bool shadows = false; // no draw: the soft shadows, on what is drawn before it
    soft_shadows::View view;
    Cover veil = Cover::No; // hides all that is under it where its vertices are opaque (veil_over)
    float fade = 0;    // GO: only the colour of its vertices, whose alpha is multiplied by this (black_fade)
    letters::Sheet sheet; // of a font of the game: its letters are written again in ours (write_letters)
};

struct TextureUpload {
    SDL_GPUTexture *tex;
    std::vector<uint8_t> rgba;
    uint32_t w, h;
    uint32_t x = 0, y = 0;
    bool part = false; // of the texture: the rest stays
    std::shared_ptr<const std::vector<uint8_t>> kept = {}; // in place of `rgba`: a picture of megabytes is not copied
    const std::vector<uint8_t> &pixels() const { return kept ? *kept : rgba; }
};
struct SurfaceLoad {
    Surface *surface;
    std::vector<uint8_t> rgba; // native size, rows in memory order
};

std::vector<DrawRec> batch;
std::vector<GpuVertex> vertices;
std::vector<TextureUpload> texture_uploads;
std::vector<SDL_GPUTexture *> replaced_textures; // draws or uploads still queued may use them: freed by flush
std::vector<SurfaceLoad> surface_loads;
std::vector<Surface *> depth_clears; // new depth surfaces start at the far plane
bool lut_upload = false;
uint32_t lut_version_done = ~0u, fog_done[128];
std::vector<float> lut_pixels(256 * 25 * 2);

// Our letters in place of the game's (video/letters.h): their pictures, and the sheets of the game's fonts seen so far.
letters::Atlas atlas;
SDL_GPUTexture *atlas_tex = nullptr;
struct KnownSheet {
    uint64_t hash;
    letters::Sheet sheet;
};
std::unordered_map<uint32_t, KnownSheet> sheets; // by address
std::unordered_map<uint64_t, std::shared_ptr<const letters::Font>> fonts; // by the hash of all that is not their pixels

DrawRec cur;
bool cur_skip = true;
float cur_ky = 1.0f; // widescreen: clip-space y factor for triangles that keep their size
uint32_t cur_cull = 0;
uint64_t cur_picture = 0; // what is in that texture (DrawRec::picture)
uint32_t cur_tex0 = 0; // texture unit 0's address, to recognize a HUD element between frames
SDL_GPUSampler *cur_sharp[3] = {}; // without the texture smoothing, for a unit that has it (end_draw)
uint32_t cur_tris = 0; // triangles of the current draw so far, culled or not
// a viewport reaching past its target (see fit_viewport): clip-space x and y become
// a * x + b * w, so the triangles land where the game's viewport would have put them
bool cur_refit = false;
float refit_ax = 1, refit_bx = 0, refit_ay = 1, refit_by = 0;
// per triangle in `vertices`: its index among its draw's triangles before culling, which is the
// same from frame to frame while the vertex count after culling isn't (frame interpolation)
std::vector<uint32_t> tri_ids;
bool cur_hidden = false;             // the current draw's culled triangles are kept here
std::vector<GpuVertex> hidden;
std::vector<uint32_t> hidden_ids;    // as tri_ids

// decodes a guest color buffer to RGBA rows in memory order
std::vector<uint8_t> read_guest(const Surface &s) {
    std::vector<uint8_t> out(size_t(s.width) * s.height * 4, 0);
    const uint8_t *g = phys(s.addr, s.bytes());
    if (!g) return out;
    for (uint32_t y = 0; y < s.height; y++)
        for (uint32_t x = 0; x < s.width; x++) {
            Rgba c = fb_decode(s.format, g + tiled_index(x, y, s.width) * s.bpp());
            uint8_t *o = &out[(size_t(y) * s.width + x) * 4];
            o[0] = c.r, o[1] = c.g, o[2] = c.b, o[3] = c.a;
        }
    return out;
}

void out_of_gpu_memory();

uint32_t grow_capacity(uint32_t current, uint32_t needed, uint32_t min_cap) {
    uint64_t cap = std::max<uint64_t>(needed, min_cap);
    const uint64_t geom = uint64_t(current) + (uint64_t(current) >> 1);
    if (geom > cap) cap = geom;
    cap = (cap + 65535u) & ~uint64_t(65535u);
    if (cap > UINT32_MAX) cap = needed;
    return uint32_t(cap);
}

SDL_GPUTransferBuffer *ensure_upload_tb(uint32_t needed) {
    if (upload_tb && upload_tb_cap >= needed) return upload_tb;
    const uint32_t prev = upload_tb_cap;
    if (upload_tb) SDL_ReleaseGPUTransferBuffer(dev, upload_tb), upload_tb = nullptr, upload_tb_cap = 0;
    const uint32_t cap = grow_capacity(prev, needed, 256u * 1024u);
    SDL_GPUTransferBufferCreateInfo tbi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, cap, 0};
    upload_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
    if (!upload_tb) out_of_gpu_memory(), upload_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
    if (!upload_tb && cap > needed) {
        tbi.size = needed;
        upload_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
        if (upload_tb) {
            upload_tb_cap = needed;
            return upload_tb;
        }
    }
    if (upload_tb) upload_tb_cap = cap;
    return upload_tb;
}

SDL_GPUTransferBuffer *ensure_download_tb(uint32_t needed) {
    if (download_tb && download_tb_cap >= needed) return download_tb;
    const uint32_t prev = download_tb_cap;
    if (download_tb) SDL_ReleaseGPUTransferBuffer(dev, download_tb), download_tb = nullptr, download_tb_cap = 0;
    const uint32_t cap = grow_capacity(prev, needed, 256u * 1024u);
    SDL_GPUTransferBufferCreateInfo tbi{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, cap, 0};
    download_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
    if (!download_tb) out_of_gpu_memory(), download_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
    if (!download_tb && cap > needed) {
        tbi.size = needed;
        download_tb = SDL_CreateGPUTransferBuffer(dev, &tbi);
        if (download_tb) {
            download_tb_cap = needed;
            return download_tb;
        }
    }
    if (download_tb) download_tb_cap = cap;
    return download_tb;
}

SDL_GPUBuffer *ensure_vertex_buf(uint32_t needed) {
    if (vertex_buf && vertex_buf_cap >= needed) return vertex_buf;
    const uint32_t prev = vertex_buf_cap;
    if (vertex_buf) SDL_ReleaseGPUBuffer(dev, vertex_buf), vertex_buf = nullptr, vertex_buf_cap = 0;
    const uint32_t cap = grow_capacity(prev, needed, 256u * 1024u);
    SDL_GPUBufferCreateInfo bi{SDL_GPU_BUFFERUSAGE_VERTEX, cap, 0};
    vertex_buf = SDL_CreateGPUBuffer(dev, &bi);
    if (!vertex_buf) out_of_gpu_memory(), vertex_buf = SDL_CreateGPUBuffer(dev, &bi);
    if (!vertex_buf && cap > needed) {
        bi.size = needed;
        vertex_buf = SDL_CreateGPUBuffer(dev, &bi);
        if (vertex_buf) {
            vertex_buf_cap = needed;
            return vertex_buf;
        }
    }
    if (vertex_buf) vertex_buf_cap = cap;
    return vertex_buf;
}

// The GX thread's command buffers go through here: past the limit, it waits for the oldest (in_flight.h).
InFlight<SDL_GPUFence *> in_flight;

void wait_fence(SDL_GPUFence *f) { SDL_WaitForGPUFences(dev, true, &f, 1); }
void release_fence(SDL_GPUFence *f) { SDL_ReleaseGPUFence(dev, f); }

void submit(SDL_GPUCommandBuffer *cmd) {
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) note_failure();
    in_flight.add(fence, [](SDL_GPUFence *f) { return SDL_QueryGPUFence(dev, f); },
                  wait_fence, release_fence);
}

bool textures_are_submitted = false; // by SDL, each in a command buffer of its own: Vulkan only

void made_texture() {
    if (textures_are_submitted) in_flight.made_texture();
}

// Too many textures not ready yet (in_flight.h): an empty command buffer after them tells when they are.
void wait_for_textures() {
    if (card_lost || in_flight.textures() < textures_limit(in_flight.limit)) return;
    if (SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev)) submit(cmd);
    in_flight.drain(0, wait_fence, release_fence);
}

// ---- the screens' pictures, read at a few places (watch_screen) ----

struct Watch {
    uint32_t w = 0, h = 0;
    ScreenPlaces seen = nullptr;
    SDL_GPUTexture *tex = nullptr;
    SDL_GPUTransferBuffer *tb = nullptr;
    SDL_GPUFence *fence = nullptr; // a reading under way
} watches[2];

void close_watch(Watch &watch) {
    if (watch.fence) SDL_WaitForGPUFences(dev, true, &watch.fence, 1), SDL_ReleaseGPUFence(dev, watch.fence);
    if (watch.tb) SDL_ReleaseGPUTransferBuffer(dev, watch.tb);
    if (watch.tex) SDL_ReleaseGPUTexture(dev, watch.tex);
    watch.fence = nullptr, watch.tb = nullptr, watch.tex = nullptr;
}

// Takes the last reading if it is there, then starts one of `shown`: one at a time.
void watch_picture(Watch &watch, SDL_GPUTexture *shown, int width, int height) {
    if (!watch.seen) return;
    const uint32_t bytes = watch.w * watch.h * 4;
    if (watch.fence) {
        if (!SDL_QueryGPUFence(dev, watch.fence)) return;
        SDL_ReleaseGPUFence(dev, watch.fence), watch.fence = nullptr;
        if (const void *px = SDL_MapGPUTransferBuffer(dev, watch.tb, false)) {
            watch.seen(static_cast<const uint8_t *>(px));
            SDL_UnmapGPUTransferBuffer(dev, watch.tb);
        }
    }
    if (!watch.tex)
        watch.tex = try_make_texture(watch.w, watch.h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                     SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    if (!watch.tb) {
        const SDL_GPUTransferBufferCreateInfo ti{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0};
        watch.tb = SDL_CreateGPUTransferBuffer(dev, &ti);
    }
    SDL_GPUCommandBuffer *cmd = watch.tex && watch.tb ? SDL_AcquireGPUCommandBuffer(dev) : nullptr;
    if (!cmd) return;
    SDL_GPUBlitInfo blit{};
    blit.source.texture = shown, blit.source.w = uint32_t(width), blit.source.h = uint32_t(height);
    blit.destination.texture = watch.tex, blit.destination.w = watch.w, blit.destination.h = watch.h;
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(cmd, &blit);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion from{};
    from.texture = watch.tex, from.w = watch.w, from.h = watch.h, from.d = 1;
    const SDL_GPUTextureTransferInfo to{watch.tb, 0, watch.w, watch.h};
    SDL_DownloadFromGPUTexture(copy, &from, &to);
    SDL_EndGPUCopyPass(copy);
    watch.fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
}

SDL_GPUTexture *acquire_staging_tex(uint32_t w, uint32_t h) {
    for (StagingTex &e : staging_pool) {
        if (!e.busy && e.w == w && e.h == h) {
            e.busy = true;
            e.last_used = use_clock;
            return e.tex;
        }
    }
    if (staging_pool.size() >= kMaxStagingPool) {
        auto victim = staging_pool.end();
        for (auto it = staging_pool.begin(); it != staging_pool.end(); ++it) {
            if (!it->busy && (victim == staging_pool.end() || it->last_used < victim->last_used)) victim = it;
        }
        if (victim != staging_pool.end()) {
            SDL_ReleaseGPUTexture(dev, victim->tex);
            staging_pool.erase(victim);
        }
    }
    constexpr SDL_GPUTextureUsageFlags kUsage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    SDL_GPUTexture *t = try_make_texture(w, h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, kUsage);
    if (!t) out_of_gpu_memory(), t = try_make_texture(w, h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, kUsage);
    if (!t) return nullptr;
    staging_pool.push_back({w, h, t, use_clock, true});
    return t;
}

void release_staging_busy(SDL_GPUTexture *tex) {
    if (!tex) return;
    for (StagingTex &e : staging_pool) {
        if (e.tex == tex) {
            e.busy = false;
            return;
        }
    }
}

void prepare_surface(Surface *s) {
    if (!s->reload) return;
    s->reload = false;
    if (s->depth) {
        depth_clears.push_back(s);
        return;
    }
    surface_loads.push_back({s, read_guest(*s)});
    s->guest_hash = guest_hash(*s);
    s->verified_gen = list_gen;
}

// Copies a surface's image back into guest memory (downsampled to the game's size), so CPU-side
// transfers and copies out of it see what the GPU drew: e.g. 3D models the game renders
// off-screen and then copies into a texture.
void download_surface(Surface *s) {
    if (card_lost) return;
    invalidate_list_hashes();
    readbacks++;
    int64_t t0 = now_ns();
    flush();
    uint32_t w = s->width, h = s->height;
    SDL_GPUTexture *tmp = acquire_staging_tex(w, h);
    if (!tmp) return;
    SDL_GPUTransferBuffer *tb = ensure_download_tb(w * h * 4);
    if (!tb) {
        release_staging_busy(tmp);
        return;
    }
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) {
        release_staging_busy(tmp);
        return;
    }
    SDL_GPUBlitInfo blit{};
    blit.source.texture = s->tex;
    blit.source.y = uint32_t(s->margin * s->scale);
    blit.source.w = s->tw, blit.source.h = h * uint32_t(s->scale);
    blit.destination.texture = tmp;
    blit.destination.w = w, blit.destination.h = h;
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    blit.cycle = true;
    SDL_BlitGPUTexture(cmd, &blit);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src{};
    src.texture = tmp, src.w = w, src.h = h, src.d = 1;
    SDL_GPUTextureTransferInfo dst{tb, 0, w, h};
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    bool there = false;
    if (fence) {
        there = SDL_WaitForGPUFences(dev, true, &fence, 1);
        if (!there) note_failure();
        SDL_ReleaseGPUFence(dev, fence);
    } else {
        note_failure();
    }
    const auto *rgba = there ? static_cast<const uint8_t *>(SDL_MapGPUTransferBuffer(dev, tb, false)) : nullptr;
    if (rgba) {
        if (uint8_t *guest = phys(s->addr, s->bytes())) {
            uint32_t bpp = s->bpp();
            for (uint32_t y = 0; y < h; y++)
                for (uint32_t x = 0; x < w; x++) {
                    const uint8_t *p = rgba + (size_t(y) * w + x) * 4;
                    fb_encode(s->format, {p[0], p[1], p[2], p[3]}, guest + tiled_index(x, y, w) * bpp);
                }
        }
        SDL_UnmapGPUTransferBuffer(dev, tb);
    }
    release_staging_busy(tmp);
    s->drawn = false;
    s->guest_hash = guest_hash(*s);
    s->verified_gen = list_gen;
    const int64_t spent = now_ns() - t0;
    readback_ns += spent;
    costs.downloads++, costs.download_ns += spent;
}

// ---- HD textures ----
//
// A texture is known by a hash of its bytes in guest memory (hash_bytes), whatever its address. F10
// dumps each new one the game uses as dump/textures/<game>/<hash>_<w>x<h>_f<format>.png, upright;
// a PNG in an enabled mod's textures/ folder whose name starts with that hash is drawn in its place,
// at its own size (any size: texture coordinates are relative)

constexpr size_t HD_LOADED_MAX_BYTES = 128u << 20; // 128 MiB decoded CPU-side HD texture cache cap
constexpr size_t HD_LOADED_MAX_ENTRIES = 1024;

struct HdImage {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba; // rows bottom-up, as decode_texture writes them; empty: couldn't load
    std::list<uint64_t>::iterator lru_it;
};
std::unordered_map<uint64_t, std::string> hd_files; // hash -> PNG, later mods winning
std::unordered_map<uint64_t, HdImage> hd_loaded;
std::list<uint64_t> hd_lru;
size_t hd_loaded_bytes = 0;
std::unordered_set<uint64_t> hd_upscaled; // of hd_files, those the runtime upscaled itself
bool hd_indexed = false;
std::atomic<bool> dumping{std::getenv("YW2_DUMP_HD") != nullptr}; // or from the start (testing)
std::unordered_set<uint64_t> dumped;

void erase_hd_loaded(uint64_t h) {
    auto it = hd_loaded.find(h);
    if (it == hd_loaded.end()) return;
    hd_loaded_bytes -= it->second.rgba.size();
    hd_lru.erase(it->second.lru_it);
    hd_loaded.erase(it);
}

void trim_hd_loaded(uint64_t keep) {
    while (hd_loaded.size() > 1 && (hd_loaded_bytes > HD_LOADED_MAX_BYTES || hd_loaded.size() > HD_LOADED_MAX_ENTRIES)) {
        uint64_t victim = hd_lru.back();
        if (victim == keep) break;
        erase_hd_loaded(victim);
    }
}

void index_hd_textures() {
    hd_indexed = true;
    namespace fs = std::filesystem;
    std::error_code ec;
    // Upscaled textures first, so that a pack's own wins
    std::vector<fs::path> folders;
    if (upscale::on()) folders.push_back(upscale::cache_folder());
    const size_t own = folders.size();
    for (const fs::path &folder : mods::texture_folders()) folders.push_back(folder);
    for (size_t i = 0; const fs::path &folder : folders) {
        const bool upscaled = i++ < own;
        for (auto it = fs::recursive_directory_iterator(folder, ec); it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            std::string name = it->path().filename().string();
            if (name.size() < 20 || it->path().extension() != ".png") continue;
            char *end = nullptr;
            uint64_t h = std::strtoull(name.substr(0, 16).c_str(), &end, 16);
            if (!end || *end != 0) continue;
            hd_files[h] = it->path().string();
            if (upscaled) hd_upscaled.insert(h);
            else hd_upscaled.erase(h);
        }
    }
    if (!hd_files.empty()) LOG("textures: %zu HD texture%s", hd_files.size(), hd_files.size() == 1 ? "" : "s");
}

// the HD image for a texture's hash, bounded by LRU cache; null: none
const HdImage *hd_texture(uint64_t h) {
    if (!hd_indexed) index_hd_textures();
    auto f = hd_files.find(h);
    if (f == hd_files.end()) return nullptr;
    auto it = hd_loaded.find(h);
    if (it != hd_loaded.end()) {
        hd_lru.splice(hd_lru.begin(), hd_lru, it->second.lru_it);
        return it->second.rgba.empty() ? nullptr : &it->second;
    }
    HdImage loaded;
    SDL_Surface *s = SDL_LoadPNG(f->second.c_str());
    SDL_Surface *c = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (c) {
        loaded.w = uint32_t(c->w), loaded.h = uint32_t(c->h);
        loaded.rgba.resize(size_t(loaded.w) * loaded.h * 4);
        for (uint32_t y = 0; y < loaded.h; y++) // PNG rows run top-down
            std::memcpy(&loaded.rgba[size_t(y) * loaded.w * 4],
                        static_cast<const uint8_t *>(c->pixels) + size_t(loaded.h - 1 - y) * size_t(c->pitch),
                        loaded.w * 4);
    } else if (log_cfg::diagnostic) {
        LOG("textures: couldn't load %s: %s", f->second.c_str(), SDL_GetError());
    } else {
        LOG("textures: skipped unreadable image %s", f->second.c_str());
    }
    if (c) SDL_DestroySurface(c);
    if (s) SDL_DestroySurface(s);
    hd_lru.push_front(h);
    loaded.lru_it = hd_lru.begin();
    hd_loaded_bytes += loaded.rgba.size();
    auto [ins, ok_ins] = hd_loaded.emplace(h, std::move(loaded));
    (void)ok_ins;
    trim_hd_loaded(h);
    return ins->second.rgba.empty() ? nullptr : &ins->second;
}

void dump_hd(const Texture &t, uint64_t h, const std::vector<uint8_t> &rgba) {
    if (!dumping.load(std::memory_order_relaxed) || !dumped.insert(h).second) return;
    namespace fs = std::filesystem;
    fs::path dir = platform::data_dir() / "dump" / "textures" / (mods::game().empty() ? "game" : mods::game());
    std::error_code ec;
    fs::create_directories(dir, ec);
    char name[64];
    std::snprintf(name, sizeof name, "%016llx_%ux%u_f%u.png", (unsigned long long)h, t.width, t.height, t.format);
    if (fs::exists(dir / name, ec)) return;
    std::vector<uint8_t> upright(rgba.size());
    size_t row = size_t(t.width) * 4;
    for (uint32_t y = 0; y < t.height; y++) std::memcpy(&upright[y * row], &rgba[(t.height - 1 - y) * row], row);
    SDL_Surface *s = SDL_CreateSurfaceFrom(int(t.width), int(t.height), SDL_PIXELFORMAT_RGBA32, upright.data(), int(row));
    if (s) SDL_SavePNG(s, (dir / name).string().c_str()), SDL_DestroySurface(s);
}

// The pictures drawn again lately: the steps of a character follow each other at one address.
constexpr size_t REDRAWN_MAX_BYTES = 128u << 20;
struct Redrawn {
    std::shared_ptr<const std::vector<uint8_t>> rgba;
    uint64_t last_used = 0;
};
std::unordered_map<uint64_t, Redrawn> redrawn;
size_t redrawn_bytes = 0;
uint64_t redrawn_clock = 0;
bool redrawn_too_big = false; // no memory for one: the originals from then on

// A picture of a text: written again in clean letters with "Game font", even when the other pictures keep their pixels.
std::unordered_map<uint64_t, bool> text_pictures;
bool is_text(const Texture &t, uint64_t h) {
    if (picture_lines::find(h) || !picture_labels::find(h).empty()) return true;
    if (t.format == 11 || t.width < 32 || t.width > 256 || t.height < 8 || t.height > 32) return false;
    if (text_pictures.size() > 4096) text_pictures.clear();
    const auto [it, fresh] = text_pictures.try_emplace(h ^ (uint64_t(t.width) << 40 | uint64_t(t.height) << 20 | t.format), false);
    if (fresh) {
        std::vector<uint8_t> rgba(size_t(t.width) * t.height * 4);
        decode_texture(t, rgba.data());
        picture_words::Name name;
        it->second = picture_words::read(rgba.data(), int(t.width), int(t.height), name);
    }
    return it->second;
}

// The same picture `scale` times larger, its pixels kept.
std::vector<uint8_t> repeat(const std::vector<uint8_t> &rgba, uint32_t width, uint32_t height, uint32_t scale) {
    std::vector<uint8_t> out, wide(size_t(width) * scale * 4);
    out.reserve(rgba.size() * scale * scale);
    for (size_t y = 0; y < height; y++) {
        const uint8_t *from = &rgba[y * width * 4];
        uint8_t *to = wide.data();
        for (size_t x = 0; x < width; x++, from += 4) {
            uint32_t pixel;
            std::memcpy(&pixel, from, 4);
            for (uint32_t k = 0; k < scale; k++, to += 4) std::memcpy(to, &pixel, 4);
        }
        for (uint32_t k = 0; k < scale; k++) out.insert(out.end(), wide.begin(), wide.end());
    }
    return out;
}

int redraw_scale(const Texture &t, uint64_t h) {
    if (t.format == 11) return 1; // 4 bits of alpha, the sheets of a font: "Game font" has the say on letters
    if (picture_lines::find(h) || !picture_labels::find(h).empty()) return t.width * t.height >= 256 * 256 ? 4 : 8;
    const bool opaque = t.format == 1 || t.format == 3; // RGB8, RGB565: of that size, the pictures of a video
    return opaque && t.width * t.height >= 256 * 256 ? 1 : redraw::scale_for(t.width, t.height);
}

// `words`: those of the picture in our letters too.
std::shared_ptr<const std::vector<uint8_t>> draw_again(const Texture &t, uint64_t h, int scale, bool smooth, bool words, const std::vector<uint8_t> &rgba) {
    Redrawn &r = redrawn[(!smooth ? ~h : words ? h : h * 0x9E3779B97F4A7C15) ^ (uint64_t(t.width) << 40 | uint64_t(t.height) << 20 | t.format)];
    r.last_used = ++redrawn_clock;
    if (!r.rgba) {
        const picture_lines::Sheet *lines = words ? picture_lines::find(h) : nullptr;
        const auto labels = words && !lines ? picture_labels::find(h) : std::span<const picture_labels::Line>{};
        const std::vector<uint8_t> bare = labels.empty() ? std::vector<uint8_t>{} : picture_labels::without(labels, rgba, int(t.width), int(t.height));
        const std::vector<uint8_t> &from = labels.empty() ? rgba : bare;
        std::vector<uint8_t> large = smooth ? redraw::enlarge(from.data(), t.width, t.height, scale) : repeat(from, t.width, t.height, uint32_t(scale));
        if (lines)
            picture_lines::write(*lines, rgba.data(), large.data(), int(t.width), int(t.height), scale);
        else if (!labels.empty())
            picture_labels::write(labels, rgba.data(), large.data(), int(t.width), int(t.height), scale);
        else if (picture_words::Name name; words && picture_words::read(rgba.data(), int(t.width), int(t.height), name))
            picture_words::write(name, large.data(), int(t.width), int(t.height), scale);
        r.rgba = std::make_shared<const std::vector<uint8_t>>(std::move(large));
        redrawn_bytes += r.rgba->size();
        while (redrawn_bytes > REDRAWN_MAX_BYTES && redrawn.size() > 1) {
            const auto old = std::min_element(redrawn.begin(), redrawn.end(), [](const auto &a, const auto &b) { return a.second.last_used < b.second.last_used; });
            redrawn_bytes -= old->second.rgba->size();
            redrawn.erase(old);
        }
    }
    return r.rgba;
}

Cover cover_of(const std::vector<uint8_t> &rgba) {
    size_t i = 3;
    while (i < rgba.size() && rgba[i] == 255) i += 4;
    if (i < rgba.size()) return Cover::No;
    return std::all_of(rgba.begin(), rgba.end(), [](uint8_t v) { return v == 255; }) ? Cover::White : Cover::Opaque;
}

// The clean picture of a texture of a 3D scene (clean_pictures.h), or null: the game's is drawn.
const CleanTexture *clean_texture_for(const Texture &t, uint64_t hash) {
    auto of = clean_pictures::find(t, hash, [&](uint8_t *rgba) { decode_texture(t, rgba); });
    if (!of) return nullptr;
    auto it = clean_textures.find(of.get());
    if (it == clean_textures.end()) {
        const uint32_t w = t.width * clean_pictures::kZoom, h = t.height * clean_pictures::kZoom;
        SDL_GPUTexture *made = try_make_texture(w, h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
        if (!made) return nullptr;
        texture_uploads.push_back({made, of->rgba, w, h});
        it = clean_textures.emplace(of.get(), CleanTexture{of, made, 0, cover_of(of->rgba), false}).first;
    }
    if (std::exchange(it->second.lost, false)) texture_uploads.push_back({it->second.tex, of->rgba, t.width * clean_pictures::kZoom, t.height * clean_pictures::kZoom});
    it->second.last_used = use_clock;
    return &it->second;
}

SDL_GPUTexture *texture_for(const Texture &t, bool *is_hd_out = nullptr, int *rtt_margin_out = nullptr,
                            uint32_t *rtt_height_out = nullptr, bool *controls_out = nullptr, // controls_out: ours, or redrawn
                            Cover *cover_out = nullptr) {
    if (cover_out) *cover_out = Cover::No;
    if (is_hd_out) *is_hd_out = false;
    if (controls_out) *controls_out = false;
    if (rtt_margin_out) *rtt_margin_out = 0;
    if (rtt_height_out) *rtt_height_out = 0;
    // render-to-texture: sample the GPU copy, unless the memory has since been given new
    // contents (then it is an ordinary texture, decoded below)
    Surface *s = find_color_surface(t.addr);
    if (s && s->width == t.width && s->height == t.height && !s->reload && !overwritten(s)) {
        s->last_used = use_clock;
        if (rtt_margin_out) *rtt_margin_out = s->margin;
        if (rtt_height_out) *rtt_height_out = s->height;
        return s->tex;
    }
    before_cpu_read(t.addr, t.bytes); // a texture inside a GPU-drawn buffer (not at its start)
    auto [known, fresh] = list_hashes.try_emplace((uint64_t(t.addr) << 32) ^ t.bytes);
    if (fresh) known->second = hash_bytes(t.data, t.bytes);
    uint64_t h = known->second;
    if (t.addr >> 3 == cur_tex0) cur_picture = h;
    namespace words = game::control_words;
    if (clean_pictures::wanted(t) && !hd_texture(h)) {
        if (const CleanTexture *clean = clean_texture_for(t, h)) {
            if (controls_out) *controls_out = true;
            if (cover_out) *cover_out = clean->cover;
            return clean->tex;
        }
    }
    const TexKey key{t.addr, t.width, t.height, t.format};
    auto it = textures.find(key);
    const uint32_t words_version = words::version();
    const bool again = redrawn_textures() && !redrawn_too_big; // read once: it can change at any time
    const bool letters = text_look() != TextLook::Console;
    const bool texts = !again && letters && !redrawn_too_big; // only the pictures of a text
    const int how = again ? (letters ? 2 : 3) : texts ? 1 : 0; // in the order of words::Style
    if (!how && !redrawn.empty()) redrawn.clear(), redrawn_bytes = 0;
    const auto with_controls = [&] {
        const uint32_t texels = t.width * t.height, scale = texels <= 32768 || (how && is_text(t, h)) ? 4 : texels <= 131072 ? 3 : 2;
        return words::drawn(h, t.width, t.height, scale, words::Style(how), [&](uint8_t *rgba) { decode_texture(t, rgba); });
    };
    const bool original = console_look() && hd_upscaled.contains(h); // F10: without what the runtime upscaled
    if (it != textures.end() && it->second.hash == h) {
        CachedTexture &c = it->second;
        const bool same = c.original == original && (c.is_hd || c.how == how) && (!c.controls || c.words == words_version || with_controls() == c.ours);
        if (same) {
            c.words = words_version;
            c.last_used = use_clock;
            if (is_hd_out) *is_hd_out = c.is_hd;
            if (controls_out) *controls_out = c.ours != nullptr || c.redrawn > 1;
            if (cover_out) *cover_out = c.cover;
            return c.tex;
        }
    }
    int64_t t0 = now_ns();
    const HdImage *hd = original ? nullptr : hd_texture(h);
    // a pack's picture stays as it is: its maker chose it; one the runtime upscaled still shows the old controls
    const bool controls = !words::spots(h).empty() && (!hd || hd_upscaled.contains(h));
    const auto ours = controls ? with_controls() : nullptr;
    if (ours) hd = nullptr;
    int larger = hd || ours || !(again || (texts && is_text(t, h))) ? 1 : redraw_scale(t, h);
    uint32_t w = hd ? hd->w : ours ? ours->w : t.width * uint32_t(larger), th = hd ? hd->h : ours ? ours->h : t.height * uint32_t(larger);
    uint32_t changes = it != textures.end() && it->second.hash != 0 && it->second.hash != h ? it->second.changes + 1 : 0;
    if (it != textures.end() && (it->second.w != w || it->second.h != th)) { // an HD texture came or went
        replaced_textures.push_back(it->second.tex);
        textures.erase(it);
        it = textures.end();
    }
    if (it == textures.end()) {
        SDL_GPUTexture *made = nullptr;
        if (larger > 1 && !(made = try_make_texture(w, th, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER))) {
            LOG("gpu: no memory for a redrawn picture of %ux%u, the originals from now on", w, th);
            redrawn_too_big = true;
            larger = 1, w = t.width, th = t.height;
        }
        if (!made) made = make_texture(w, th, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
        it = textures.emplace(key, CachedTexture{made, h, use_clock, w, th, 0, hd != nullptr, false, 0, nullptr}).first;
    }
    it->second.last_used = use_clock;
    it->second.hash = h;
    it->second.changes = std::max(it->second.changes, changes);
    it->second.is_hd = (hd != nullptr);
    it->second.original = original;
    it->second.controls = controls;
    it->second.words = words_version;
    it->second.ours = ours;
    it->second.redrawn = larger;
    it->second.how = redrawn_too_big ? 0 : how;
    if (is_hd_out) *is_hd_out = it->second.is_hd;
    if (controls_out) *controls_out = ours != nullptr || larger > 1;
    TextureUpload u{it->second.tex, {}, w, th};
    if (hd) {
        u.rgba = hd->rgba;
    } else if (ours) {
        u.kept = {ours, &ours->rgba};
    } else {
        u.rgba.resize(size_t(t.width) * t.height * 4);
        decode_texture(t, u.rgba.data());
        dump_hd(t, h, u.rgba);
        // not one the game keeps rewriting (its text): each version would be upscaled for nothing
        if (it->second.changes < 3) upscale::request(h, t.width, t.height, u.rgba.data());
        if (larger > 1) u.kept = draw_again(t, h, larger, again, letters, u.rgba);
    }
    it->second.cover = cover_of(u.pixels());
    if (cover_out) *cover_out = it->second.cover;
    texture_uploads.push_back(std::move(u));
    costs.textures++, costs.texture_ns += now_ns() - t0;
    return it->second.tex;
}

// The font a texture is a sheet of: its file is around it in memory, the sheets after its header.
letters::Sheet font_sheet(const Texture &t) {
    constexpr uint32_t kFourBits = 11, kColours = 4, kStep = 0x80, kFarthest = 0x100000, kHeader = 0x80;
    if (t.format != kFourBits && (t.format != kColours || t.width != 256)) return {}; // most pictures of 4 bits a colour are not letters
    const auto known = list_hashes.find((uint64_t(t.addr) << 32) ^ t.bytes);
    const uint64_t hash = known != list_hashes.end() ? known->second : hash_bytes(t.data, t.bytes);
    KnownSheet &k = sheets[t.addr];
    if (k.hash == hash) return k.sheet;
    k = {hash, {}};
    for (uint32_t back = kStep; back <= kFarthest && back < t.addr; back += kStep) {
        const uint8_t *file = phys(t.addr - back, kHeader);
        if (!file) break;
        if (std::memcmp(file, "CFN", 3)) continue;
        uint32_t pixels = 0, each = 0, count = 0;
        if (!letters::sheets_of(file, kHeader, pixels, each, count) || back < pixels || (back - pixels) % each || (back - pixels) / each >= count) break;
        const int number = int((back - pixels) / each);
        // up to the end of its tables, or of the memory that is there
        const uint64_t needed = pixels + uint64_t(each) * count;
        const uint8_t *whole = nullptr;
        uint32_t size = 0;
        for (uint32_t tables = 0x20000; needed < 0x800000 && !whole && tables; tables = tables > 0x1000 ? tables / 2 : 0)
            size = uint32_t(needed) + tables, whole = phys(t.addr - back, size);
        if (!whole) break;
        const uint64_t which = hash_bytes(whole, pixels) ^ hash_bytes(whole + needed, size_t(size - needed)) * 31;
        auto font = fonts.find(which);
        if (font == fonts.end()) {
            if (fonts.size() > 64) fonts.clear();
            font = fonts.emplace(which, letters::read_font(whole, size)).first;
            if (font->second)
                LOG("letters: a font of the game, cells of %dx%d, capitals of %.1f, written in ours", font->second->cell_w, font->second->cell_h, double(font->second->capital));
        }
        k.sheet = {font->second, number};
        if (k.sheet.font && (uint32_t(k.sheet.font->sheet_w) != t.width || uint32_t(k.sheet.font->sheet_h) != t.height || number >= k.sheet.font->sheets)) k.sheet = {};
        break;
    }
    return k.sheet;
}

void update_luts(bool lighting, bool fog, const uint32_t *fog_table = fog_lut) {
    bool lights_changed = lighting && lut_version_done != lighting_lut_version;
    bool fog_changed = fog && std::memcmp(fog_done, fog_table, sizeof fog_done) != 0;
    if (!lights_changed && !fog_changed) return;
    if (!batch.empty()) flush(); // earlier draws keep the old tables
    for (int t = 0; t < 24; t++)
        for (int i = 0; i < 256; i++) {
            uint32_t e = lighting_lut[t][i];
            float diff = float((e >> 12) & 0x7FF) / 2047.0f;
            lut_pixels[(t * 256 + i) * 2] = float(e & 0xFFF) / 4095.0f;
            lut_pixels[(t * 256 + i) * 2 + 1] = (e >> 23) & 1 ? -diff : diff;
        }
    // A draw without fog may update the lighting rows, but must not unnecessarily
    // replace the last fog row. Otherwise the next host-fog draw flushes a second time.
    if (fog_changed) {
        for (int i = 0; i < 128; i++) {
            uint32_t e = fog_table[i];
            lut_pixels[(24 * 256 + i) * 2] = float((e >> 13) & 0x7FF) / 2047.0f;
            lut_pixels[(24 * 256 + i) * 2 + 1] = float(int32_t(e << 19) >> 19) / 2047.0f;
        }
        std::memcpy(fog_done, fog_table, sizeof fog_done);
    }
    lut_version_done = lighting_lut_version;
    lut_upload = true;
}

float f16(uint32_t v) {
    if ((v & 0x7FFF) == 0) return 0.0f;
    uint32_t bits = ((v & 0x8000) << 16) | ((((v >> 10) & 0x1F) + 127 - 15) << 23) | ((v & 0x3FF) << 13);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
float f20(uint32_t v) {
    if ((v & 0x7FFFF) == 0) return 0.0f;
    uint32_t bits = ((v & 0x80000) << 12) | ((((v >> 12) & 0x7F) + 127 - 63) << 23) | ((v & 0xFFF) << 11);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

void fill_lighting(FragUniforms &u) {
    uint32_t c0 = regs[LIGHTING_CONFIG0], c1 = regs[LIGHTING_CONFIG1];
    uint32_t config = (c0 >> 4) & 0xF;
    int count = int(regs[LIGHTING_NUM_LIGHTS] & 7) + 1;
    u.light_misc[0] = count, u.light_misc[1] = int32_t(c0), u.light_misc[2] = int32_t(c1), u.light_misc[3] = int32_t(config);
    auto color = [](uint32_t c, float *o) {
        o[0] = float((c >> 20) & 0x3FF) / 255.0f, o[1] = float((c >> 10) & 0x3FF) / 255.0f;
        o[2] = float(c & 0x3FF) / 255.0f, o[3] = 1.0f;
    };
    color(regs[LIGHTING_AMBIENT], u.ambient);
    auto supported = [config](int sampler) {
        switch (sampler) {
        case 0: return config != 1;
        case 1: return config != 0 && config != 1 && config != 5;
        case 8: return config != 2 && config != 3;
        case 3: return config != 0 && config != 2 && config != 4;
        case 6: return config != 3;
        default: return config == 4 || config == 5 || config == 8;
        }
    };
    static constexpr float SCALES[8] = {1, 2, 4, 8, 0, 0, 0.25f, 0.5f};
    // d0, d1, sp, fr, rr, rg, rb: register shift, config1 disable bit, sampler id
    static constexpr int SHIFT[7] = {0, 4, 8, 12, 24, 20, 16}, DISABLE[7] = {16, 17, -1, 19, 20, 21, 22},
                         SAMPLER[7] = {0, 1, 8, 3, 6, 5, 4};
    uint32_t abs = regs[LIGHTING_LUT_ABS], input = regs[LIGHTING_LUT_INPUT], scale = regs[LIGHTING_LUT_SCALE];
    for (int i = 0; i < 7; i++) {
        bool on = (DISABLE[i] < 0 || !((c1 >> DISABLE[i]) & 1)) && supported(SAMPLER[i]);
        u.lut_use[i][0] = on, u.lut_use[i][1] = !((abs >> (SHIFT[i] + 1)) & 1);
        u.lut_use[i][2] = int32_t((input >> SHIFT[i]) & 7);
        u.lut_scale[i][0] = SCALES[(scale >> SHIFT[i]) & 7];
    }
    uint32_t perm = regs[LIGHTING_PERMUTATION];
    for (int i = 0; i < count; i++) {
        int num = int((perm >> (4 * i)) & 7);
        const uint32_t *r = &regs[LIGHT0 + 0x10 * num];
        float(*l)[4] = &u.light[i * 7];
        color(r[0], l[0]), color(r[1], l[1]), color(r[2], l[2]), color(r[3], l[3]);
        l[4][0] = f16(r[4] & 0xFFFF), l[4][1] = f16(r[4] >> 16), l[4][2] = f16(r[5] & 0xFFFF);
        l[4][3] = float(r[9] & 1);
        auto s13 = [](uint32_t v) { return float(int32_t(v << 19) >> 19) / 2047.0f; };
        l[5][0] = s13(r[6] & 0x1FFF), l[5][1] = s13((r[6] >> 16) & 0x1FFF), l[5][2] = s13(r[7] & 0x1FFF);
        l[5][3] = float((r[9] >> 1) & 1);
        l[6][0] = f20(r[10] & 0xFFFFF), l[6][1] = f20(r[11] & 0xFFFFF), l[6][2] = float(num);
        l[6][3] = float((r[9] >> 2) & 3);
    }
}

std::atomic<int> pass_count{0}, flush_count{0}; // for YW2_FPS: render passes and batches sent

// Tracks active state inside a render pass to skip redundant pipeline/state/sampler/uniform binds.
struct PassState {
    SDL_GPUGraphicsPipeline *pipeline = nullptr;
    SDL_GPUBuffer *vbuf = nullptr;
    SDL_GPUViewport viewport{};
    bool has_viewport = false;
    SDL_Rect scissor{};
    bool has_scissor = false;
    uint8_t stencil_ref = 0;
    bool has_stencil_ref = false;
    SDL_FColor blend_const{};
    bool has_blend_const = false;
    SDL_GPUTexture *tex[4] = {};
    SDL_GPUSampler *samp[4] = {};
    bool has_samplers = false;
    const float *last_depth_map = nullptr;
    const FragUniforms *last_fu = nullptr;

    void reset() {
        pipeline = nullptr;
        vbuf = nullptr;
        has_viewport = false;
        has_scissor = false;
        has_stencil_ref = false;
        has_blend_const = false;
        has_samplers = false;
        last_depth_map = nullptr;
        last_fu = nullptr;
    }
};

void bind_draw_state(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *pass, PassState &st, SDL_GPUBuffer *vbuf,
                     const DrawRec &d, const SDL_GPUTextureSamplerBinding tex[4]) {
    if (st.pipeline != d.pipeline) {
        SDL_BindGPUGraphicsPipeline(pass, d.pipeline);
        st.pipeline = d.pipeline;
    }
    if (!st.has_viewport || std::memcmp(&st.viewport, &d.viewport, sizeof d.viewport) != 0) {
        SDL_SetGPUViewport(pass, &d.viewport);
        st.viewport = d.viewport;
        st.has_viewport = true;
    }
    if (!st.has_scissor || std::memcmp(&st.scissor, &d.scissor, sizeof d.scissor) != 0) {
        SDL_SetGPUScissor(pass, &d.scissor);
        st.scissor = d.scissor;
        st.has_scissor = true;
    }
    if (!st.has_stencil_ref || st.stencil_ref != d.stencil_ref) {
        SDL_SetGPUStencilReference(pass, d.stencil_ref);
        st.stencil_ref = d.stencil_ref;
        st.has_stencil_ref = true;
    }
    if (!st.has_blend_const || std::memcmp(&st.blend_const, &d.blend_const, sizeof d.blend_const) != 0) {
        SDL_SetGPUBlendConstants(pass, d.blend_const);
        st.blend_const = d.blend_const;
        st.has_blend_const = true;
    }
    if (st.vbuf != vbuf) {
        SDL_GPUBufferBinding vb{vbuf, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        st.vbuf = vbuf;
    }
    bool same_samplers = st.has_samplers;
    for (int i = 0; same_samplers && i < 4; ++i) {
        if (st.tex[i] != tex[i].texture || st.samp[i] != tex[i].sampler) same_samplers = false;
    }
    if (!same_samplers) {
        SDL_BindGPUFragmentSamplers(pass, 0, tex, 4);
        for (int i = 0; i < 4; ++i) st.tex[i] = tex[i].texture, st.samp[i] = tex[i].sampler;
        st.has_samplers = true;
    }
    if (!st.last_depth_map || std::memcmp(st.last_depth_map, d.depth_map, sizeof d.depth_map) != 0) {
        SDL_PushGPUVertexUniformData(cmd, 0, d.depth_map, sizeof d.depth_map);
        st.last_depth_map = d.depth_map;
    }
    if (!st.last_fu || std::memcmp(st.last_fu, &d.fu, sizeof d.fu) != 0) {
        SDL_PushGPUFragmentUniformData(cmd, 0, &d.fu, sizeof d.fu);
        st.last_fu = &d.fu;
    }
}

void begin_render_pass(SDL_GPUCommandBuffer *cmd, SDL_GPURenderPass *&pass, PassState &st, Surface *&bound_color,
                       Surface *&bound_depth, Surface *color, Surface *depth) {
    if (pass && bound_color == color && bound_depth == depth) return;
    if (pass) SDL_EndGPURenderPass(pass);
    SDL_GPUColorTargetInfo ct{};
    ct.texture = color->tex;
    ct.load_op = SDL_GPU_LOADOP_LOAD, ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo dt{};
    if (depth) {
        dt.texture = depth->tex;
        dt.load_op = dt.stencil_load_op = SDL_GPU_LOADOP_LOAD;
        dt.store_op = dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
    }
    pass = SDL_BeginGPURenderPass(cmd, &ct, 1, depth ? &dt : nullptr);
    bound_color = color, bound_depth = depth;
    st.reset();
    pass_count++;
}

// Frees textures the game hasn't used for `idle` frames, and render targets whose content is in
// guest memory (not drawn since). Streaming new areas keeps putting textures at new addresses,
// so without this GPU memory fills up and allocations start failing. Only called between
// batches, when nothing queued refers to them.
void trim_caches(uint64_t idle) {
    for (auto it = textures.begin(); it != textures.end();) {
        if (use_clock - it->second.last_used > idle) {
            SDL_ReleaseGPUTexture(dev, it->second.tex);
            it = textures.erase(it);
        } else {
            ++it;
        }
    }
    std::erase_if(clean_textures, [&](const auto &c) {
        if (use_clock - c.second.last_used <= (c.second.of.use_count() == 1 ? 0 : idle)) return false; // 1: put out of the store
        SDL_ReleaseGPUTexture(dev, c.second.tex);
        return true;
    });
    std::erase_if(surfaces, [&](const std::unique_ptr<Surface> &s) {
        if (use_clock - s->last_used <= idle || s->drawn) return false;
        SDL_ReleaseGPUTexture(dev, s->tex);
        for (SDL_GPUTexture *t : s->twins) SDL_ReleaseGPUTexture(dev, t);
        return true;
    });
    std::erase_if(staging_pool, [&](const StagingTex &e) {
        if (e.busy || use_clock - e.last_used <= idle) return false;
        SDL_ReleaseGPUTexture(dev, e.tex);
        return true;
    });
}

// GPU memory ran out: frees everything not used this frame, and says so once
void out_of_gpu_memory() {
    if (card_lost) return; // not memory
    static bool warned = false;
    if (!warned) LOG("gpu: out of GPU memory; freeing cached textures");
    warned = true;
    trim_caches(0);
}

// copies pending texture, LUT, surface and vertex data to the GPU (one copy pass)
void upload_pending(SDL_GPUCommandBuffer *cmd, SDL_GPUBuffer **vbuf) {
    auto align16 = [](size_t n) -> size_t { return (n + 15u) & ~size_t(15u); };
    size_t total = 0;
    for (auto &u : texture_uploads) total = align16(total) + u.pixels().size();
    for (auto &l : surface_loads) total = align16(total) + l.rgba.size();
    if (lut_upload) total = align16(total) + lut_pixels.size() * sizeof(float);
    const size_t vbytes = vertices.size() * sizeof(GpuVertex);
    if (vbytes) total = align16(total) + vbytes;
    if (!total) return;

    auto drop_uploads = [&]() {
        for (auto &u : texture_uploads)
            for (auto &[key, c] : textures)
                if (c.tex == u.tex) c.hash = 0;
        for (auto &u : texture_uploads)
            for (auto &[of, c] : clean_textures) c.lost |= c.tex == u.tex;
        atlas.clear();
        for (auto &l : surface_loads) l.surface->reload = true;
        texture_uploads.clear(), surface_loads.clear();
        *vbuf = nullptr;
    };

    if (total > UINT32_MAX) {
        drop_uploads();
        return;
    }

    // Acquire pooled staging textures and persistent buffers before mapping upload_tb.
    std::vector<SDL_GPUTexture *> loaded;
    loaded.reserve(surface_loads.size());
    for (auto &l : surface_loads) {
        SDL_GPUTexture *st = acquire_staging_tex(l.surface->width, l.surface->height);
        if (!st) l.surface->reload = true;
        loaded.push_back(st);
    }

    SDL_GPUTransferBuffer *tb = ensure_upload_tb(uint32_t(total));
    if (!tb) {
        for (SDL_GPUTexture *st : loaded) release_staging_busy(st);
        drop_uploads();
        return;
    }
    if (vbytes) *vbuf = ensure_vertex_buf(uint32_t(vbytes));

    auto *map = static_cast<uint8_t *>(SDL_MapGPUTransferBuffer(dev, tb, true));
    if (!map) {
        for (SDL_GPUTexture *st : loaded) release_staging_busy(st);
        drop_uploads();
        return;
    }
    size_t at = 0;
    struct Item {
        size_t offset;
        SDL_GPUTexture *tex;
        uint32_t w, h, x = 0, y = 0;
        bool part = false;
    };
    std::vector<Item> items;
    items.reserve(texture_uploads.size() + surface_loads.size());
    for (auto &u : texture_uploads) {
        at = align16(at);
        const std::vector<uint8_t> &pixels = u.pixels();
        std::memcpy(map + at, pixels.data(), pixels.size());
        items.push_back({at, u.tex, u.w, u.h, u.x, u.y, u.part});
        at += pixels.size();
    }
    for (size_t i = 0; i < surface_loads.size(); ++i) {
        if (!loaded[i]) continue;
        auto &l = surface_loads[i];
        at = align16(at);
        std::memcpy(map + at, l.rgba.data(), l.rgba.size());
        items.push_back({at, loaded[i], l.surface->width, l.surface->height});
        at += l.rgba.size();
    }
    size_t lut_at = 0;
    if (lut_upload) {
        at = align16(at);
        lut_at = at;
        std::memcpy(map + at, lut_pixels.data(), lut_pixels.size() * sizeof(float));
        at += lut_pixels.size() * sizeof(float);
    }
    size_t vert_at = 0;
    if (vbytes && *vbuf) {
        at = align16(at);
        vert_at = at;
        std::memcpy(map + at, vertices.data(), vbytes);
    }
    SDL_UnmapGPUTransferBuffer(dev, tb);

    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
    for (auto &it : items) {
        SDL_GPUTextureTransferInfo src{tb, uint32_t(it.offset), it.w, it.h};
        SDL_GPUTextureRegion dst{};
        dst.texture = it.tex, dst.x = it.x, dst.y = it.y, dst.w = it.w, dst.h = it.h, dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, !it.part);
    }
    if (lut_upload) {
        SDL_GPUTextureTransferInfo src{tb, uint32_t(lut_at), 256, 25};
        SDL_GPUTextureRegion dst{};
        dst.texture = lut_tex, dst.w = 256, dst.h = 25, dst.d = 1;
        SDL_UploadToGPUTexture(copy, &src, &dst, true);
    }
    if (vbytes && *vbuf) {
        SDL_GPUTransferBufferLocation src{tb, uint32_t(vert_at)};
        SDL_GPUBufferRegion dst{*vbuf, 0, uint32_t(vbytes)};
        SDL_UploadToGPUBuffer(copy, &src, &dst, true);
    }
    SDL_EndGPUCopyPass(copy);

    // surface loads: scale the guest image into the (possibly larger, wider) surface
    for (size_t i = 0; i < surface_loads.size(); i++) {
        if (!loaded[i]) continue;
        Surface *s = surface_loads[i].surface;
        s->blank = Blank::No;
        SDL_GPUBlitInfo blit{};
        blit.source.texture = loaded[i];
        blit.source.w = s->width, blit.source.h = s->height;
        blit.destination.texture = s->tex;
        blit.destination.x = 0, blit.destination.y = uint32_t(s->margin * s->scale);
        blit.destination.w = s->tw, blit.destination.h = s->height * uint32_t(s->scale);
        blit.load_op = SDL_GPU_LOADOP_LOAD;
        blit.filter = smooth_textures() ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(cmd, &blit);
        release_staging_busy(loaded[i]);
    }
    texture_uploads.clear();
    surface_loads.clear();
    lut_upload = false;
}

void clear_fresh(SDL_GPUCommandBuffer *cmd) {
    for (auto &sp : surfaces) {
        Surface *s = sp.get();
        if (!s->fresh) continue;
        s->fresh = false;
        if (s->depth) continue; // cleared below
        SDL_GPUColorTargetInfo ct{};
        ct.texture = s->tex;
        ct.clear_color = {0, 0, 0, 0};
        ct.load_op = SDL_GPU_LOADOP_CLEAR, ct.store_op = SDL_GPU_STOREOP_STORE;
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr));
    }
}

void clear_new_depth(SDL_GPUCommandBuffer *cmd) {
    for (Surface *s : depth_clears) {
        SDL_GPUDepthStencilTargetInfo dt{};
        dt.texture = s->tex;
        dt.clear_depth = 1.0f, dt.clear_stencil = 0;
        dt.load_op = dt.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
        dt.store_op = dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, nullptr, 0, &dt));
    }
    depth_clears.clear();
}

static_assert(kShaderFormatSpirv == SDL_GPU_SHADERFORMAT_SPIRV, "SPIR-V shader format bit mismatch");
static_assert(kShaderFormatMsl == SDL_GPU_SHADERFORMAT_MSL, "MSL shader format bit mismatch");

struct ShaderCode {
    const unsigned char *spirv;
    size_t spirv_size;
    const unsigned char *msl;
    size_t msl_size;
};

SDL_GPUShader *make_shader(const ShaderSelection &sel, const ShaderCode &code, SDL_GPUShaderStage stage,
                           uint32_t samplers_n, uint32_t uniforms) {
    const bool use_msl = (sel.backend == ShaderBackend::Msl);
    SDL_GPUShaderCreateInfo info{};
    info.code = use_msl ? code.msl : code.spirv;
    info.code_size = use_msl ? code.msl_size : code.spirv_size;
    info.entrypoint = sel.entrypoint;
    info.format = static_cast<SDL_GPUShaderFormat>(sel.sdl_format);
    info.stage = stage;
    info.num_samplers = samplers_n;
    info.num_uniform_buffers = uniforms;
    SDL_GPUShader *s = SDL_CreateGPUShader(dev, &info);
    if (!s) {
        if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: shader: %s", SDL_GetError());
        else LOG("gpu: shader compilation skipped; falling back to software renderer");
    }
    return s;
}

// ---- soft shadows (soft_shadows.h) ----

struct ShadowUniforms { // shaders/soft_shadows.frag
    float to_place[4], to_far[4];
    int32_t size[4];
    float sun[4];
};
SDL_GPUGraphicsPipeline *shadow_find = nullptr, *shadow_soften = nullptr;
SDL_GPUTexture *shadow_squares = nullptr; // the light left, the distance, the sun; as large as the largest target needs
uint32_t shadow_w = 0, shadow_h = 0;
bool shadow_failed = false; // this card can't: the game goes on without them

void release_soft_shadows() {
    if (shadow_find) SDL_ReleaseGPUGraphicsPipeline(dev, shadow_find), shadow_find = nullptr;
    if (shadow_soften) SDL_ReleaseGPUGraphicsPipeline(dev, shadow_soften), shadow_soften = nullptr;
    if (shadow_squares) SDL_ReleaseGPUTexture(dev, shadow_squares), shadow_squares = nullptr;
    shadow_w = shadow_h = 0, shadow_failed = false;
}

SDL_GPUGraphicsPipeline *shadow_pipeline(const ShaderCode &code, uint32_t textures_n, SDL_GPUTextureFormat format, bool darkens) {
    SDL_GPUShader *fs = make_shader(select_shader_backend(SDL_GetGPUShaderFormats(dev)), code, SDL_GPU_SHADERSTAGE_FRAGMENT, textures_n, 1);
    if (!fs) return nullptr;
    SDL_GPUColorTargetDescription color{};
    color.format = format;
    if (darkens) { // what is there times twice what the shader gives; its alpha stays
        auto &b = color.blend_state;
        b.enable_blend = true;
        b.color_blend_op = b.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR, b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_COLOR;
        b.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO, b.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    }
    SDL_GPUGraphicsPipelineCreateInfo pi{};
    pi.vertex_shader = vs_full, pi.fragment_shader = fs;
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.target_info.color_target_descriptions = &color;
    pi.target_info.num_color_targets = 1;
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    SDL_ReleaseGPUShader(dev, fs);
    return p;
}

// The option is on, and the card has what it takes (made the first time).
bool soft_shadows_here() {
    if (shadow_failed || !soft_shadows::on.load(std::memory_order_relaxed)) return false;
    if (shadow_find && shadow_soften) return true;
    const ShaderCode find{SPIRV_soft_shadows_frag, sizeof SPIRV_soft_shadows_frag, MSL_soft_shadows_frag, sizeof MSL_soft_shadows_frag};
    const ShaderCode soften{SPIRV_soft_shadows_soften_frag, sizeof SPIRV_soft_shadows_soften_frag, MSL_soft_shadows_soften_frag,
                            sizeof MSL_soft_shadows_soften_frag};
    if (SDL_GPUTextureSupportsFormat(dev, depth_format, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER) &&
        SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        shadow_find = shadow_pipeline(find, 1, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, false);
        shadow_soften = shadow_pipeline(soften, 2, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, true);
    }
    if (shadow_find && shadow_soften) return true;
    LOG("gpu: no soft shadows on this graphics card");
    release_soft_shadows();
    shadow_failed = true;
    return false;
}

// Between two render passes: darkens `color`, whose 3D left its depth in `depth`.
void draw_soft_shadows(SDL_GPUCommandBuffer *cmd, const DrawRec &d, SDL_GPUTexture *color, SDL_GPUTexture *depth) {
    const uint32_t step = uint32_t(std::max(1, d.color->scale / 2));
    const uint32_t w = std::min(d.color->tw, d.depth->tw) / step, h = std::min(d.color->th, d.depth->th) / step;
    if (!shadow_find || !shadow_soften || !w || !h) return;
    if (w > shadow_w || h > shadow_h) {
        if (shadow_squares) SDL_ReleaseGPUTexture(dev, shadow_squares); // (SDL keeps it until the card is done with it)
        shadow_w = std::max(w, shadow_w), shadow_h = std::max(h, shadow_h);
        shadow_squares = try_make_texture(shadow_w, shadow_h, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                                          SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
        if (!shadow_squares) shadow_w = shadow_h = 0;
    }
    if (!shadow_squares) return; // no memory: this picture goes without
    const soft_shadows::View &v = d.view;
    const ShadowUniforms u{{v.ax, v.cx, v.ay, v.cy}, {v.a, v.b, v.w_buffer ? 1.0f : 0.0f, float(step)}, {int32_t(w), int32_t(h), 0, 0},
                           {v.sun.x, v.sun.y, v.sun.z, v.sun.much}};
    const auto pass_over = [&](SDL_GPUTexture *into, SDL_GPULoadOp load, SDL_GPUGraphicsPipeline *with, uint32_t wide, uint32_t high,
                               uint32_t textures_n) {
        SDL_GPUColorTargetInfo ct{};
        ct.texture = into;
        ct.load_op = load, ct.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, with);
        const SDL_Rect part{0, 0, int(wide), int(high)};
        SDL_SetGPUScissor(pass, &part);
        const SDL_GPUTextureSamplerBinding tex[2] = {{depth, nearest_clamp}, {shadow_squares, nearest_clamp}};
        SDL_BindGPUFragmentSamplers(pass, 0, tex, textures_n);
        SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
        pass_count++;
    };
    pass_over(shadow_squares, SDL_GPU_LOADOP_DONT_CARE, shadow_find, w, h, 1);
    pass_over(color, SDL_GPU_LOADOP_LOAD, shadow_soften, std::min(d.color->tw, d.depth->tw), std::min(d.color->th, d.depth->th), 2);
}

// ---- LCD frames ----

// Each LCD framebuffer's GPU images, round robin
struct LcdFrames {
    SDL_GPUTexture *tex[3] = {};
    bool solid_black[3] = {false, false, false};
    int w = 0, h = 0, next = 0, latest = -1;
};
std::map<uint32_t, LcdFrames> lcd; // by guest virtual address of the LCD framebuffer
SDL_Mutex *lcd_lock = nullptr;
// Retired LCD/top-queue textures wait for the main SDL thread to drop its wrapping SDL_Texture
// before SDL_ReleaseGPUTexture, preventing cross-thread UAF and VRAM leaks (all under lcd_lock).
std::vector<SDL_GPUTexture *> retired_lcd_textures;
int lcd_blits_in_flight = 0;
// CPU writes (e.g. Y2R or ControlMemory free) enqueue surface invalidations under lcd_lock and
// the GX thread applies them on its own thread before touching `surfaces` or `list_hashes`.
std::vector<std::pair<uint32_t, uint32_t>> pending_invalidations;

void retire_lcd_texture_locked(SDL_GPUTexture *t) {
    if (t) retired_lcd_textures.push_back(t);
}

void apply_pending_invalidations() {
    if (!ok.load(std::memory_order_acquire)) return;
    std::vector<std::pair<uint32_t, uint32_t>> inv;
    SDL_LockMutex(lcd_lock);
    inv.swap(pending_invalidations);
    SDL_UnlockMutex(lcd_lock);
    if (inv.empty()) return;
    invalidate_list_hashes();
    for (const auto &[p, size] : inv) {
        const uint64_t p_end = uint64_t(p) + size;
        for (auto &s : surfaces) {
            const uint64_t s_end = uint64_t(s->addr) + s->bytes();
            if (uint64_t(p) < s_end && uint64_t(s->addr) < p_end)
                s->reload = true, s->drawn = false, s->blank = Blank::No, s->verified_gen = 0;
        }
    }
}

// ---- frame interpolation ----
//
// The games run at 30 fps: a new frame every second VBlank. Between two of them, an in-between
// frame is drawn and shown at the VBlank in between, so motion runs at 60. The game itself is
// unchanged; its frames are shown one VBlank later than they would be.
//
// Triangles reach the renderer in clip space (shaded on the CPU), so putting a vertex halfway
// between where it was last frame and where it is now is the same as drawing it with matrices
// halfway between (clip = M v is linear in M): the camera and every model move smoothly, skinned
// ones too. A draw is matched to last frame's by what it draws (match_key), and each triangle by
// its index before culling. What has no match (new this frame, text that changed) is drawn where
// it is now; a draw that jumped across the screen (a camera cut) too.
//
// The in-between frame is drawn alongside the game's, batch by batch, into twins of the surfaces
// drawn to, so clears, render-to-texture and the order of passes are the game's own. A twin starts
// each frame as a copy of its surface, before the frame first draws to it.
//
// The game keeps 30 fps on average, but its frames don't land on the VBlanks evenly: one done just
// after a VBlank takes three, the next one then only one. So the screen's frames (in-between
// and the game's, alternately) go through a short queue, one per VBlank (Queue), which rides
// out a late frame, whichever framebuffer the game put them in.
//
// On a screen faster than 60 Hz (or with no limit, see set_picture_rate), the same is done with several
// in-between frames, each drawn for the moment it is shown at, and the queue goes on with the screen's
// refreshes instead of the VBlanks: see smooth_clock.h, which counts the time, and screen_frame_now.
//
// Each screen by itself (Motion): Inazuma Eleven 3 shows its towns and pitches on the bottom one.

std::atomic<bool> interp_wanted{false};
uint64_t last_trimmed_clock = 0;
std::atomic<uint64_t> vblanks{0};
std::atomic<int> room{Headroom::None};   // how many in-between frames the PC has time for (headroom.h)
std::atomic<bool> any_moving{false};     // a screen shows in-between frames at the moment
constexpr double kVblankNs = 16715000; // as in hle/gsp.cpp
std::atomic<double> rate_wanted{0}; // pictures a second (set_picture_rate)
std::atomic<double> rate_shown{0};  // those made now, for the other threads (0: one in-between frame, at a VBlank)
constexpr float JUMP = 0.5f;     // mean movement (in clip-space units) past which a draw jumped
constexpr float FAR_JUMP = 1.5f; // and one known to be the same piece

// a frame's draws as drawn: for each, by match key (draws alike share one), its triangles before
// culling, where each one's three vertices are in `verts` (-1: culled), and where it was on screen
struct FrameRecord {
    struct Draw {
        uint32_t tris, slots; // count, and its first entry in `slots`
        uint32_t order;       // its place among the frame's draws
        float cx, cy;         // its vertices' mean place in normalized device coordinates
        uint64_t alike, picture, source; // as DrawRec's
        bool taken = false;   // matched to a draw of the next frame
        bool stable = false;  // its `source` was in the frame before too: that piece comes back, no other takes its place
    };
    std::unordered_map<uint64_t, std::vector<Draw>> draws;
    std::vector<int32_t> slots;
    std::vector<GpuVertex> verts;
    uint32_t count = 0;  // draws
    uint32_t follow = 0; // the draw of the frame before that comes after the last one matched
    void clear() { draws.clear(), slots.clear(), verts.clear(), count = follow = 0; }
};
// for YW2_FPS: in-between frames made, and draws drawn into them (matched to last frame's, jumped)
struct InterpStats {
    int frames = 0, mids = 0, draws = 0, matched = 0, jumped = 0;
    int intervals[4] = {}; // frames that took 1, 2, 3, 4+ VBlanks
    int not_planned = 0, no_twin = 0, cut = 0; // frames without an in-between one, by why
    // VBlanks (or refreshes, see SmoothClock) that showed nothing new; frames dropped to catch up; new ones shown
    std::atomic<int> repeats{0}, dropped{0}, shown{0};

    void reset() {
        frames = mids = draws = matched = jumped = 0;
        std::memset(intervals, 0, sizeof intervals);
        not_planned = no_twin = cut = 0;
        repeats.store(0, std::memory_order_relaxed);
        dropped.store(0, std::memory_order_relaxed);
        shown.store(0, std::memory_order_relaxed);
    }
} interp_stats;

// A screen's frames while interpolating, shown one per VBlank (see above). It keeps `depth`
// frames ready after the game adds its own: three at 30 fps (the next VBlank's, the in-between one
// and the game's), so a frame that comes a VBlank late still finds one; one at 60 fps
struct Queue {
    struct Ready {
        int slot;
        int64_t tick; // of `smooth`, when it is on: when it is shown
    };
    std::vector<SDL_GPUTexture *> tex;
    std::vector<char> solid_black;
    int w = 0, h = 0, next = 0, latest = -1;
    std::deque<Ready> ready;
    size_t depth = 1;
    bool priming = true;    // ran dry: waits for `depth` frames before going on
    uint64_t last_push = 0; // `vblanks` when a frame last came
    uint32_t addr = 0;      // the LCD framebuffer the game put its last frame in
    bool shown = false;     // the game shows this queue at the moment (screen_frame)

    void reset() { ready.clear(), latest = -1, priming = true; }
    void drop() {
        for (SDL_GPUTexture *t : tex) retire_lcd_texture_locked(t);
        tex.clear(), solid_black.clear(), w = h = next = 0, reset();
    }
    int take_slot() {
        // `latest` and the one before it may still be on the screen
        while (ready.size() + 3 > tex.size() && !ready.empty()) latest = ready.front().slot, ready.pop_front();
        const int slot = next;
        next = (next + 1) % int(tex.size());
        return slot;
    }
    // everything due at `tick`; false: nothing new
    bool go_to(int64_t tick) {
        bool any = false;
        for (; !ready.empty() && ready.front().tick <= tick; ready.pop_front()) latest = ready.front().slot, any = true;
        return any;
    }
    // a picture due at `tick`, in place of what was planned from there on
    void add(int slot, int64_t tick) {
        while (!ready.empty() && ready.back().tick >= tick) ready.pop_back();
        ready.push_back({slot, tick});
    }
};

// What moves on one screen of the console. The top one also has the pictures drawn for neither.
struct Motion {
    bool on = false;         // recording frames (the setting, as of the frame being drawn)
    bool moving = false;     // this frame gets in-between frames: the last ones took two VBlanks
    // the console's 3D: the same frame drawn again for the right eye, which nothing shows
    bool right_eye = false;      // being drawn now, as the last frame had one
    bool had_right_eye = false;  // this frame
    uint64_t serial = 0;     // frames done, for Surface::twin_frame
    uint64_t last_vblank = 0;
    float cadence = 1;       // VBlanks per frame, averaged
    FrameRecord last, now;
    int seen_3d = 0, lost_3d = 0;    // this frame's 3D draws, and those that jumped or were not there before
    SmoothClock clock;               // off (rate 0): one in-between frame, shown at a VBlank. Under lcd_lock
    SmoothClock::Plan between;       // the in-between frames of the frame being drawn
    Queue queue;                     // under lcd_lock
    double target_bytes = 0, screen_px = 0; // one in-between frame's targets, and the screen's (last frame)
    double drawn_bytes = 0;                 // targets that got in-between frames in this one
    bool no_memory = false;                 // the graphics card had none left for this frame's
    bool given_up = false;                  // nor for a single one

    size_t mids() const { return moving && !no_memory ? size_t(between.count) : 0; }
};
Motion motion[2]; // top, bottom

int screen_of(const Surface *s) { return s->screen == ScreenKind::Bottom ? 1 : 0; }

// whether what is drawn to it now takes part, with the triangles that face away
bool keeps_hidden(const Surface *s) { return motion[screen_of(s)].on && !motion[screen_of(s)].right_eye; }

uint64_t mix(uint64_t h, uint64_t v) { return (h ^ v) * 0x9E3779B97F4A7C15ull + (h >> 29); }

// the current draw in any frame: what it draws to and with, and its triangles before culling.
// Draws alike (ground tiles, people sharing a model) share a key, and each is matched to the one
// nearest it last frame (see nearest_last): by their order, one coming into view or leaving it would
// pair every draw after it with its neighbour, drawn stretched halfway between the two
uint64_t match_key(const DrawRec &d, uint32_t texture) {
    uint64_t h = mix(mix(mix(1, d.color->addr), texture), cur_tris);
    return mix(mix(h, uint64_t(uintptr_t(d.pipeline))), regs[VS_ENTRY]);
}

// a draw's mean place on screen: its vertices in front of the eye, in normalized device coordinates
// (those far off screen counted at its edge)
void centroid(const GpuVertex *v, uint32_t count, float &cx, float &cy) {
    double x = 0, y = 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; i++) {
        float w = v[i].pos[3];
        if (w <= 1e-4f) continue;
        x += std::clamp(v[i].pos[0] / w, -1.5f, 1.5f), y += std::clamp(v[i].pos[1] / w, -1.5f, 1.5f), n++;
    }
    cx = n ? float(x / n) : 0.0f, cy = n ? float(y / n) : 0.0f;
}

// how far a vertex went on screen from one frame to the next; negative: behind the eye in one of them.
// A vertex next to the eye (ground under the camera) lands far off the screen, where a small step is a
// huge one, and would make its whole draw look like it jumped (then drawn where it is now, cracks open
// against its neighbours): counted at the edge
float went(const GpuVertex &a, const GpuVertex &b) {
    if (a.pos[3] <= 1e-4f || b.pos[3] <= 1e-4f) return -1;
    const auto on_screen = [](float c, float w) { return std::clamp(c / w, -1.5f, 1.5f); };
    return std::fabs(on_screen(a.pos[0], a.pos[3]) - on_screen(b.pos[0], b.pos[3])) +
           std::fabs(on_screen(a.pos[1], a.pos[3]) - on_screen(b.pos[1], b.pos[3]));
}

using Triangles = std::vector<std::pair<uint32_t, const GpuVertex *>>; // of a draw: index and vertices

const GpuVertex *triangle_of(const FrameRecord &frame, const FrameRecord::Draw &draw, uint32_t id) {
    const int32_t slot = frame.slots[draw.slots + id];
    return slot < 0 ? nullptr : &frame.verts[size_t(slot)];
}

// last frame's draw like `key` that this one comes from, not matched yet; null: none. The game draws its
// models piece by piece, in the same order from one frame to the next: the draw that follows the last one
// matched, unless another is much nearer (`follow`: its place). Nearest alone, by the vertices, would
// swap the pieces of two balls, or two tiles of the ground that both leave the screen. `picture`: in a menu, only
// one that shows the same (0: any): a list redrawn puts other words in the same memory, and they would slide
// from one button to the next
// `source`: which piece of a model it is (0: any). Two like pieces of the sky or of the stands, one where the other was a
// frame before as the camera turns, are told apart by it alone
FrameRecord::Draw *nearest_last(FrameRecord &last_frame, uint64_t key, uint32_t count, uint64_t picture, uint64_t source, float cx, float cy,
                                const Triangles &tris, uint32_t &follow) {
    auto it = last_frame.draws.find(key);
    if (it == last_frame.draws.end()) return nullptr;
    FrameRecord::Draw *best = nullptr, *next = nullptr;
    const auto alike = [&](const FrameRecord::Draw &c) {
        return !c.taken && c.tris == count && (!picture || !c.picture || c.picture == picture);
    };
    // was the same piece drawn last frame?
    const bool known = source && std::any_of(it->second.begin(), it->second.end(), [&](const auto &c) { return c.source == source && alike(c); });
    const auto fits = [&](const FrameRecord::Draw &c) { return alike(c) && (known ? c.source == source : !source || !c.stable); };
    size_t left = 0;
    for (FrameRecord::Draw &c : it->second)
        if (fits(c)) left++, best = &c;
    if (left > 1) {
        best = nullptr;
        float best_d = 0, next_d = 0;
        const size_t step = std::max<size_t>(1, tris.size() / 8); // enough of them to tell
        for (FrameRecord::Draw &c : it->second) {
            if (!fits(c)) continue;
            float sum = 0;
            int n = 0;
            for (size_t i = 0; i < tris.size(); i += step) {
                const GpuVertex *l = triangle_of(last_frame, c, tris[i].first);
                for (int k = 0; l && k < 3; k++)
                    if (const float far = went(l[k], tris[i].second[k]); far >= 0) sum += far, n++;
            }
            const float d = n ? sum / float(n) : std::fabs(c.cx - cx) + std::fabs(c.cy - cy);
            if (!best || d < best_d) best = &c, best_d = d;
            if (c.order == follow) next = &c, next_d = d;
        }
        if (next && next_d <= JUMP && next_d <= 4 * best_d + 0.05f) best = next;
    }
    if (best) best->taken = true, follow = best->order + 1;
    return best;
}

// a person's picture changes as they walk, and with it the texture's address: the draw of last frame like this one but
// for its texture, that was right there (`kNear` on screen). Standing out of the ground's movement, they would jerk
FrameRecord::Draw *same_place(FrameRecord &last_frame, const DrawRec &d, const Triangles &tris) {
    constexpr float kNear = 0.08f;
    FrameRecord::Draw *best = nullptr;
    float best_d = kNear;
    for (auto &[key, draws] : last_frame.draws)
        for (FrameRecord::Draw &c : draws) {
            if (c.taken || c.alike != d.alike || c.tris != d.tris) continue;
            float sum = 0;
            int n = 0;
            for (const auto &[id, v] : tris) {
                const GpuVertex *l = triangle_of(last_frame, c, id);
                for (int k = 0; l && k < 3; k++)
                    if (const float far = went(l[k], v[k]); far >= 0) sum += far, n++;
            }
            if (n && sum / float(n) < best_d) best = &c, best_d = sum / float(n);
        }
    if (best) best->taken = true;
    return best;
}

// a flat draw that takes other parts of its picture than last frame: other letters of a text, another picture of an
// animation. Halfway between the two, its letters would fly from one line to the next
bool other_parts(const FrameRecord &last_frame, const FrameRecord::Draw &was, const Triangles &tris) {
    for (const auto &[id, v] : tris)
        if (const GpuVertex *l = triangle_of(last_frame, was, id))
            for (int k = 0; k < 3; k++)
                if (std::fabs(l[k].tc01[0] - v[k].tc01[0]) > 1e-4f || std::fabs(l[k].tc01[1] - v[k].tc01[1]) > 1e-4f) return true;
    return false;
}

bool twin_live(const Surface *s) {
    const Motion &m = motion[s->twin_of];
    return m.mids() && s->twin_frame == m.serial && s->twins.size() >= m.mids();
}

// `out` (a copy of `now`) moved `t` of the way from `last` to `now`: position, and the normal
// quaternion and view vector that light it
void lerp_vertex(GpuVertex &out, const GpuVertex &last, const GpuVertex &now, float t) {
    float dot = 0;
    for (int c = 0; c < 4; c++) dot += last.quat[c] * now.quat[c];
    float q = dot < 0 ? -1.0f : 1.0f; // q and -q are the same rotation: take the near one
    for (int c = 0; c < 4; c++) {
        out.pos[c] = last.pos[c] + (now.pos[c] - last.pos[c]) * t;
        out.quat[c] = q * last.quat[c] + (now.quat[c] - q * last.quat[c]) * t;
    }
    for (int c = 0; c < 3; c++) out.view[c] = last.view[c] + (now.view[c] - last.view[c]) * t;
}

// whether a triangle faces away, as in triangle()
bool faces_away(uint32_t cull, const GpuVertex *v) {
    if (cull != 1 && cull != 2) return false;
    for (int i = 0; i < 3; i++)
        if (!(std::isfinite(v[i].pos[3]) && v[i].pos[3] > 0)) return false;
    const auto at = [&](int i, int c) { return v[i].pos[c] / v[i].pos[3]; };
    const float area = (at(1, 0) - at(0, 0)) * (at(2, 1) - at(0, 1)) - (at(1, 1) - at(0, 1)) * (at(2, 0) - at(0, 0));
    return cull == 1 ? area >= 0 : area <= 0;
}

// records the batch's draws for the next frame and, in a frame that gets in-between frames,
// appends their in-between vertices to `vertices`
void interpolate_batch() {
    std::vector<GpuVertex> mid;
    Triangles tris; // hidden or not
    for (DrawRec &d : batch) {
        Motion &mo = motion[screen_of(d.color)];
        if (!mo.on || mo.right_eye) continue;
        if (d.shadows) {
            d.interpolated = mo.moving, d.mids = mo.moving ? mo.mids() : 0;
            continue;
        }
        FrameRecord &this_frame = mo.now, &last_frame = mo.last;
        const SmoothClock::Plan &between = mo.between;
        // in the game's order, which is the one to draw in (a letter's own come first, for write_letters)
        tris.clear();
        for (uint32_t v = 0; v < d.count; v += 3) tris.push_back({tri_ids[(d.first + v) / 3], &vertices[d.first + v]});
        for (uint32_t v = 0; v < d.hcount; v += 3) tris.push_back({hidden_ids[(d.hfirst + v) / 3], &hidden[d.hfirst + v]});
        if (d.count && d.hcount && !d.sheet.font)
            std::inplace_merge(tris.begin(), tris.begin() + d.count / 3, tris.end(),
                               [](const auto &a, const auto &b) { return a.first < b.first; });
        uint32_t slots = uint32_t(this_frame.slots.size());
        this_frame.slots.resize(slots + d.tris, -1);
        for (const auto &[id, v] : tris) {
            this_frame.slots[slots + id] = int32_t(this_frame.verts.size());
            this_frame.verts.insert(this_frame.verts.end(), v, v + 3);
        }
        float cx, cy;
        if (d.count) centroid(&vertices[d.first], d.count, cx, cy);
        else centroid(&hidden[d.hfirst], d.hcount, cx, cy);
        this_frame.draws[d.match].push_back({d.tris, slots, this_frame.count++, cx, cy, d.alike, d.picture, d.source});
        d.interpolated = mo.moving;
        if (!d.interpolated) continue;
        d.mids = mo.mids();
        // drawn where it is now
        const auto stay = [&] {
            for (size_t m = 0; m < d.mids; m++) {
                d.ifirst[m] = m ? d.ifirst[0] : uint32_t(vertices.size() + mid.size()), d.icount[m] = d.count;
                // (letters are written one by one: each frame has its own)
                if (m && d.sheet.font) d.ifirst[m] = uint32_t(vertices.size() + mid.size());
                if (!m || d.sheet.font) mid.insert(mid.end(), vertices.begin() + d.first, vertices.begin() + d.first + d.count);
            }
        };
        interp_stats.draws++;
        const bool deep = std::fabs(tris[0].second->pos[3] - 1.0f) > 1e-4f;
        const FrameRecord::Draw *was =
            nearest_last(last_frame, d.match, d.tris, deep ? 0 : d.picture, deep ? d.source : 0, cx, cy, tris, this_frame.follow);
        if (!was && deep && d.tris == 2) was = same_place(last_frame, d, tris); // (a person is one rectangle)
        if (was && !deep && other_parts(last_frame, *was, tris)) was = nullptr;
        if (!was) {
            mo.seen_3d += deep, mo.lost_3d += deep;
            stay();
            continue;
        }
        interp_stats.matched++;
        if (deep && d.source && was->source == d.source) this_frame.draws[d.match].back().stable = true;
        bool perspective = false;
        double moved = 0;
        int n = 0, pairs = 0;
        for (const auto &[id, v] : tris) {
            const GpuVertex *l = triangle_of(last_frame, *was, id);
            if (!l) continue;
            for (int k = 0; k < 3; k++) {
                const GpuVertex &a = l[k], &b = v[k];
                pairs++;
                perspective |= std::fabs(b.pos[3] - 1.0f) > 1e-4f;
                if (const float far = went(a, b); far >= 0) moved += far, n++;
            }
        }
        // (one that was all behind the eye comes from another shot, or right past it: nowhere to come from)
        bool jumped = !d.drifts && (n ? moved / n > JUMP : pairs > 0);
        if (perspective) mo.seen_3d++, mo.lost_3d += jumped; // before what follows: a new shot is told by it
        // (the same piece of a model, in a shot where the camera turns fast: left where it is, it would part from the pieces
        // around it, which move, and show the black behind. A new shot shows no in-between frame at all, see lost_3d)
        if (jumped && perspective && d.source && was->source == d.source) jumped = n && moved / n > FAR_JUMP;
        interp_stats.jumped += jumped;
        if (jumped) {
            stay();
            continue;
        }
        for (size_t m = 0; m < d.mids; m++) {
            d.ifirst[m] = uint32_t(vertices.size() + mid.size());
            for (const auto &[id, v] : tris) {
                GpuVertex t[3] = {v[0], v[1], v[2]};
                const GpuVertex *l = triangle_of(last_frame, *was, id);
                // (one that left by a side of its box came back by the other)
                if (l && d.drifts && !(went(l[0], v[0]) >= 0 && went(l[0], v[0]) < JUMP)) l = nullptr;
                if (l)
                    for (int k = 0; k < 3; k++) lerp_vertex(t[k], l[k], v[k], between.at[m]);
                if (faces_away(d.cull, t)) continue;
                mid.insert(mid.end(), t, t + 3);
            }
            d.icount[m] = uint32_t(vertices.size() + mid.size()) - d.ifirst[m];
        }
    }
    vertices.insert(vertices.end(), mid.begin(), mid.end());
}

// before a batch's in-between draws: twins of the surfaces they draw to start from their surfaces
// (the first time this frame), and twins of surfaces just reloaded from guest memory take the new
// image too
void sync_twins(SDL_GPUCommandBuffer *cmd, const std::vector<Surface *> &reloaded) {
    std::vector<Surface *> copy;
    auto add = [&](Surface *s) {
        if (s && std::find(copy.begin(), copy.end(), s) == copy.end()) copy.push_back(s);
    };
    for (Surface *s : reloaded)
        if (twin_live(s)) add(s);
    for (const DrawRec &d : batch)
        if (d.interpolated) {
            const int of = screen_of(d.color);
            for (Surface *s : {d.color, d.depth}) {
                if (!s) continue;
                if (s->twin_of != of) s->twin_of = of, s->twin_frame = UINT64_MAX;
                if (!twin_live(s)) add(s);
            }
        }
    if (copy.empty()) return;
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    for (Surface *s : copy) {
        Motion &mo = motion[s->twin_of];
        const size_t mids = mo.mids();
        while (s->twins.size() < mids) {
            const auto format = s->depth ? depth_format : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            SDL_GPUTexture *t = try_make_texture(s->tw, s->th, format, surface_usage(*s));
            if (!t) {
                mo.no_memory = true; // (this frame goes without, and plan_between makes fewer)
                break;
            }
            s->twins.push_back(t);
        }
        if (mo.no_memory) continue;
        if (s->twin_frame != mo.serial) mo.drawn_bytes += double(s->tw) * s->th * 4;
        for (size_t m = 0; m < mids; m++) {
            SDL_GPUTextureLocation from{}, to{};
            from.texture = s->tex, to.texture = s->twins[m];
            SDL_CopyGPUTextureToTexture(pass, &from, &to, s->tw, s->th, 1, false);
        }
        s->twin_frame = motion[s->twin_of].serial;
    }
    SDL_EndGPUCopyPass(pass);
    for (DrawRec &d : batch)
        if (motion[screen_of(d.color)].no_memory) d.mids = 0;
}

void release_twins(const Motion &m) {
    for (auto &s : surfaces) {
        if (&motion[s->twin_of] != &m) continue;
        for (SDL_GPUTexture *t : s->twins) SDL_ReleaseGPUTexture(dev, t);
        s->twins.clear();
    }
}

// textures the queue needs: all that can wait, the one being shown and those being drawn
size_t queue_size(const SmoothClock &clock) { return clock.rate() ? size_t(std::ceil(6.5 / clock.step())) + 4 : 8; }

// a VBlank: the next frame in the queue, if it's going
void advance_queue(Motion &m) {
    Queue &q = m.queue;
    if (m.clock.rate()) {
        const uint64_t ns = SDL_GetTicksNS();
        m.clock.vblank(ns);
        // the window takes them at its own pace (screen_frame_now); when it does not, they still go on
        q.go_to(int64_t(std::floor((m.clock.now(ns) - 3) / m.clock.step())));
        return;
    }
    if (q.ready.empty()) {
        if (q.latest >= 0 && !q.priming) interp_stats.repeats++;
        q.priming = true;
        return;
    }
    if (q.priming && q.ready.size() < q.depth) return;
    q.priming = false;
    while (q.ready.size() > q.depth) q.ready.pop_front(), interp_stats.dropped++; // fell behind
    q.latest = q.ready.front().slot;
    q.ready.pop_front();
}

// How many pictures a second: those asked for (set_picture_rate), fewer for a while when the frames
// come late with so many, or when they would take too much of the graphics card's memory.
struct SmoothRate {
    static constexpr uint64_t kFirstRest = 600, kLongestRest = 18000; // VBlanks: 10 s, 5 min
    static constexpr double kMostBytes = double(1u << 30);
    double wanted = 0, now = 0;
    uint64_t rest = 0, again = 0;

    static double lower(double rate) {
        const double next = rate > 240 ? 240 : rate / 2;
        return next >= SmoothClock::kFrom ? next : 0;
    }
    static double bytes(double rate) {
        const double per_vblank = rate * kVblankNs / 1e9;
        double sum = 0;
        for (const Motion &m : motion)
            sum += (per_vblank * SmoothClock::kFrame + 1) * m.target_bytes + (per_vblank * 6.5 + 4) * m.screen_px * 4;
        return sum;
    }
    double choose(double asked, bool too_many, bool no_memory) {
        if (asked != wanted) wanted = now = asked, rest = 0;
        if (no_memory) {
            rest = kLongestRest, again = vblanks.load() + rest;
            now = lower(now);
            LOG("[video] smooth 3D: no graphics memory left; %.0f a second for now", now ? now : 60.0);
        }
        if (too_many && now > 0) {
            rest = rest ? std::min(rest * 2, kLongestRest) : kFirstRest;
            again = vblanks.load() + rest;
            now = lower(now);
            LOG("[video] smooth 3D: the pictures came late; %.0f a second for the next %.0f s", now ? now : 60.0,
                double(rest) / 60);
        } else if (now < wanted && vblanks.load() >= again) {
            now = wanted;
        }
        double fits = now;
        while (fits > 0 && bytes(fits) > kMostBytes) fits = lower(fits);
        return fits;
    }
} smooth_rate;

// after a frame: how the next one is shown
void plan_between(Motion &m) {
    static const bool fixed_clock = std::getenv("YW2_FIXED_CLOCK") != nullptr; // the VBlanks don't follow the time
    const double asked = rate_wanted.load(std::memory_order_acquire);
    SDL_LockMutex(lcd_lock);
    // (from its second frame on: what it takes is not known before)
    const double rate = m.on && !fixed_clock && asked >= SmoothClock::kFrom && m.target_bytes > 0 &&
                                room.load() == Headroom::All
                            ? smooth_rate.choose(std::min(asked, SmoothClock::kMost), m.clock.too_many(), m.no_memory)
                            : 0;
    const bool changed = rate != m.clock.rate();
    if (changed) {
        m.clock.configure(rate, kVblankNs);
        rate_shown.store(std::max(motion[0].clock.rate(), motion[1].clock.rate()), std::memory_order_release);
        m.queue.reset();
    }
    if (rate && !m.moving) m.clock.leave();
    if (rate) m.between = m.clock.plan();
    else m.between = SmoothClock::Plan{}, m.between.count = 1, m.between.at[0] = 0.5f; // halfway: a frame every second VBlank
    SDL_UnlockMutex(lcd_lock);
    if (changed || m.no_memory) release_twins(m);
    m.no_memory = false;
}

// a screen's frame is done: the next one is interpolated from it
void end_interp_frame(Motion &m) {
    uint64_t now = vblanks.load(), interval = now - m.last_vblank;
    m.last_vblank = now;
    interp_stats.intervals[std::min<uint64_t>(std::max<uint64_t>(interval, 1), 4) - 1]++;
    std::swap(m.last, m.now);
    m.now.clear();
    m.seen_3d = m.lost_3d = 0;
    m.serial++;
    m.right_eye = m.had_right_eye, m.had_right_eye = false;
    const bool chosen = interp_wanted.load(), want = chosen && room.load() != Headroom::None;
    if (m.on && !want) release_twins(m), m.last.clear();
    if (m.no_memory && !m.clock.rate()) m.given_up = true; // not even one: none until it is chosen again
    if (!chosen) m.given_up = false;
    m.on = want && !m.given_up;
    // a game drawing every VBlank (movies, some menus) has no gap to fill
    m.cadence = 0.75f * m.cadence + 0.25f * float(std::min<uint64_t>(std::max<uint64_t>(interval, 1), 4));
    m.moving = m.on && m.cadence > 1.5f;
    if (m.drawn_bytes > 0) m.target_bytes = m.drawn_bytes;
    m.drawn_bytes = 0;
    // (those of targets no longer drawn to: another resolution)
    for (auto &s : surfaces)
        if (!s->twins.empty() && &motion[s->twin_of] == &m && m.serial > s->twin_frame + 60) {
            for (SDL_GPUTexture *t : s->twins) SDL_ReleaseGPUTexture(dev, t);
            s->twins.clear();
        }
    plan_between(m);
    static const bool stats = std::getenv("YW2_FPS") != nullptr;
    if (stats && m.on && ++interp_stats.frames == 300) {
        InterpStats &s = interp_stats;
        LOG("interpolation: %d in-between frames for %d frames; draws %d, matched %d, jumped %d; VBlanks per frame "
            "1:%d 2:%d 3:%d 4+:%d; skipped: not planned %d, no twin %d, cut %d; VBlanks repeated %d, frames dropped %d; "
            "%.0f a second, %d shown",
            s.mids, s.frames, s.draws, s.matched, s.jumped, s.intervals[0], s.intervals[1], s.intervals[2],
            s.intervals[3], s.not_planned, s.no_twin, s.cut, s.repeats.load(std::memory_order_relaxed),
            s.dropped.load(std::memory_order_relaxed), rate_shown.load() ? rate_shown.load() : 60.0,
            s.shown.load(std::memory_order_relaxed));
        interp_stats.reset();
    }
}

// the frame of the right eye is done: it takes no part in this
void discard_interp_frame(Motion &m) {
    m.right_eye = false, m.had_right_eye = true;
    m.now.clear();
    for (auto &[key, draws] : m.last.draws)
        for (FrameRecord::Draw &d : draws) d.taken = false; // (the first time, its draws were matched)
    m.seen_3d = m.lost_3d = 0;
}

void cleanup_init_resources() {
    if (!dev) return;
    if (lcd_lock) SDL_DestroyMutex(lcd_lock), lcd_lock = nullptr;
    release_soft_shadows();
    if (blit_pipeline) SDL_ReleaseGPUGraphicsPipeline(dev, blit_pipeline), blit_pipeline = nullptr;
    if (linear_clamp) SDL_ReleaseGPUSampler(dev, linear_clamp), linear_clamp = nullptr;
    if (nearest_clamp) SDL_ReleaseGPUSampler(dev, nearest_clamp), nearest_clamp = nullptr;
    if (dummy_tex) SDL_ReleaseGPUTexture(dev, dummy_tex), dummy_tex = nullptr;
    if (lut_tex) SDL_ReleaseGPUTexture(dev, lut_tex), lut_tex = nullptr;
    if (fs_blit) SDL_ReleaseGPUShader(dev, fs_blit), fs_blit = nullptr;
    if (vs_full) SDL_ReleaseGPUShader(dev, vs_full), vs_full = nullptr;
    if (fs_pica_wdepth) SDL_ReleaseGPUShader(dev, fs_pica_wdepth), fs_pica_wdepth = nullptr;
    if (fs_pica_opaque) SDL_ReleaseGPUShader(dev, fs_pica_opaque), fs_pica_opaque = nullptr;
    if (fs_pica) SDL_ReleaseGPUShader(dev, fs_pica), fs_pica = nullptr;
    if (vs_pica) SDL_ReleaseGPUShader(dev, vs_pica), vs_pica = nullptr;
    dev = nullptr;
}

// Draws the squares of self_test.h with the renderer's own shaders and pipelines, copies them as a screen's picture is,
// and reads them back. False: one of them is black, so the game would be too. What cannot be tried counts as good.
bool self_test() {
    constexpr uint32_t kW = kSelfTestSide * kSelfTestCells, kH = kSelfTestSide, kTexel = 2;
    constexpr uint32_t kMost = 6 * (kSelfTestCells + 1); // vertices: the squares, and what one of them hides
    constexpr uint32_t kTexBytes = kTexel * kTexel * 4;
    constexpr uint32_t kLutBytes = 256u * 25u * 2u * uint32_t(sizeof(float));
    const uint32_t vbytes = kMost * uint32_t(sizeof(GpuVertex));
    PipelineKey keys[kSelfTestCells];
    SDL_GPUGraphicsPipeline *pipes[kSelfTestCells] = {};
    for (int c = 0; c < kSelfTestCells; c++) {
        PipelineKey &k = keys[c];
        k.color_mask = 0xF, k.has_depth = 1, k.depth_test = 1, k.depth_func = 4, k.depth_write = 1; // less
        k.frag_variant = uint8_t(c == kCellOpaque  ? PicaFragVariant::OpaqueEarlyZ
                                 : c == kCellWDepth ? PicaFragVariant::WDepth
                                                    : PicaFragVariant::AlphaTest);
        // the fades of the game's pictures: the constant's alpha times the picture, over what is there
        if (c == kCellFade) k.blend = 1, k.blend_cfg = (12u << 16) | (1u << 20) | (12u << 24) | (1u << 28);
        pipes[c] = try_pipeline(k);
        if (!pipes[c]) {
            if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: drawing test pipeline (%s): %s", kSelfTestNames[c], SDL_GetError());
            else LOG("gpu: drawing test: pipeline unavailable for %s", kSelfTestNames[c]);
            return false;
        }
    }
    SDL_GPUTexture *tex = try_make_texture(kTexel, kTexel, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    SDL_GPUTexture *color = try_make_texture(kW, kH, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                             SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    SDL_GPUTexture *shown = try_make_texture(kH, kW, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                             SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    SDL_GPUTexture *depth = try_make_texture(kW, kH, depth_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);
    const SDL_GPUBufferCreateInfo bi{SDL_GPU_BUFFERUSAGE_VERTEX, vbytes, 0};
    const SDL_GPUTransferBufferCreateInfo ui{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, kTexBytes + vbytes + kLutBytes, 0};
    const SDL_GPUTransferBufferCreateInfo di{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, kW * kH * 4, 0};
    SDL_GPUBuffer *vbuf = SDL_CreateGPUBuffer(dev, &bi);
    SDL_GPUTransferBuffer *up = SDL_CreateGPUTransferBuffer(dev, &ui), *down = SDL_CreateGPUTransferBuffer(dev, &di);
    SelfTestResult result;
    bool tried = false;
    auto *map = up ? static_cast<uint8_t *>(SDL_MapGPUTransferBuffer(dev, up, false)) : nullptr;
    if (map) {
        for (uint32_t i = 0; i < kTexel * kTexel; i++) {
            std::memcpy(map + i * 4, kSelfTestColor, 3);
            map[i * 4 + 3] = 255;
        }
        // each square fills its viewport; the last one is drawn behind the first
        for (uint32_t q = 0; q <= kSelfTestCells; q++)
            for (uint32_t i = 0; i < 6; i++) {
                static constexpr float X[6] = {-1, 1, 1, -1, 1, -1}, Y[6] = {-1, -1, 1, -1, 1, 1};
                GpuVertex v{};
                v.pos[0] = X[i], v.pos[1] = Y[i], v.pos[2] = q == kSelfTestCells ? -0.75f : -0.5f, v.pos[3] = 1;
                v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1;
                v.tc01[0] = (X[i] + 1) / 2, v.tc01[1] = (Y[i] + 1) / 2;
                v.quat[3] = 1;
                std::memcpy(map + kTexBytes + (q * 6 + i) * sizeof v, &v, sizeof v);
            }
        std::memset(map + kTexBytes + vbytes, 0, kLutBytes);
        SDL_UnmapGPUTransferBuffer(dev, up);
    }
    SDL_GPUCommandBuffer *cmd = map && tex && color && shown && depth && vbuf && down ? SDL_AcquireGPUCommandBuffer(dev) : nullptr;
    if (cmd) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        const SDL_GPUTextureTransferInfo from{up, 0, kTexel, kTexel};
        SDL_GPUTextureRegion to{};
        to.texture = tex, to.w = to.h = kTexel, to.d = 1;
        SDL_UploadToGPUTexture(copy, &from, &to, false);
        const SDL_GPUTransferBufferLocation vfrom{up, kTexBytes};
        const SDL_GPUBufferRegion vto{vbuf, 0, vbytes};
        SDL_UploadToGPUBuffer(copy, &vfrom, &vto, false);
        // Zero-initialize lut_tex before binding it as a sampler (avoids uninitialized image warnings).
        const SDL_GPUTextureTransferInfo lfrom{up, kTexBytes + vbytes, 256, 25};
        SDL_GPUTextureRegion lto{};
        lto.texture = lut_tex, lto.w = 256, lto.h = 25, lto.d = 1;
        SDL_UploadToGPUTexture(copy, &lfrom, &lto, false);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUColorTargetInfo ct{};
        ct.texture = color;
        ct.clear_color = {0, 0, 0, 1};
        ct.load_op = SDL_GPU_LOADOP_CLEAR, ct.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo dt{};
        dt.texture = depth;
        dt.clear_depth = 1.0f;
        dt.load_op = dt.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
        dt.store_op = dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, &dt);
        const SDL_GPUBufferBinding vb{vbuf, 0};
        const auto square = [&](int cell, uint32_t quad, bool textured) {
            const BlendConstant bc = blend_constant(keys[cell].blend_cfg, 0xFF000000u);
            const SDL_GPUViewport view{float(cell * kSelfTestSide), 0, float(kSelfTestSide), float(kSelfTestSide), 0, 1};
            const SDL_Rect clip{cell * kSelfTestSide, 0, kSelfTestSide, kSelfTestSide};
            const SDL_GPUTextureSamplerBinding binds[4] = {
                {tex, nearest_clamp}, {tex, nearest_clamp}, {tex, nearest_clamp}, {lut_tex, nearest_clamp}};
            FragUniforms fu{};
            fu.tev_src[0][0] = fu.tev_src[0][1] = textured ? 3 : 14; // the texture, or the stage's constant (blue)
            fu.tev_const[0][2] = fu.tev_const[0][3] = 1;
            fu.misc[0] = 1;
            fu.misc[2] = 8 | 6; // alpha test: greater than 0
            fu.flags[0] = cell == kCellWDepth ? 32 : 0;
            fu.flags[1] = 1;
            // depth is z * scale + offset; out of range in the clamped square, as the portraits of the dialogues are
            const float map_z[4] = {-1, cell == kCellClamped ? -1.0f : 0.0f, 0, 0};
            SDL_BindGPUGraphicsPipeline(pass, pipes[cell]);
            SDL_SetGPUViewport(pass, &view);
            SDL_SetGPUScissor(pass, &clip);
            SDL_SetGPUBlendConstants(pass, {bc.r, bc.g, bc.b, bc.a});
            SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
            SDL_BindGPUFragmentSamplers(pass, 0, binds, 4);
            SDL_PushGPUVertexUniformData(cmd, 0, map_z, sizeof map_z);
            SDL_PushGPUFragmentUniformData(cmd, 0, &fu, sizeof fu);
            SDL_DrawGPUPrimitives(pass, 6, 1, quad * 6, 0);
        };
        for (int c = 0; c < kSelfTestCells; c++) square(c, uint32_t(c), true);
        square(kCellTexture, kSelfTestCells, false); // farther than what is there: hidden
        SDL_EndGPURenderPass(pass);

        SDL_GPUColorTargetInfo st{};
        st.texture = shown;
        st.load_op = SDL_GPU_LOADOP_DONT_CARE, st.store_op = SDL_GPU_STOREOP_STORE;
        pass = SDL_BeginGPURenderPass(cmd, &st, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, blit_pipeline);
        const SDL_GPUTextureSamplerBinding whole{color, nearest_clamp};
        SDL_BindGPUFragmentSamplers(pass, 0, &whole, 1);
        // (turned a quarter, as the console's screens are, and turned back below)
        const BlitUniforms bu{{float(kH), float(kW), float(kW), float(kH)}, {0, 0, 0, 0}};
        SDL_PushGPUFragmentUniformData(cmd, 0, &bu, sizeof bu);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);

        copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureRegion src{};
        src.texture = shown, src.w = kH, src.h = kW, src.d = 1;
        const SDL_GPUTextureTransferInfo dst{down, 0, kH, kW};
        SDL_DownloadFromGPUTexture(copy, &src, &dst);
        SDL_EndGPUCopyPass(copy);
        if (SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd)) {
            const bool waited = SDL_WaitForGPUFences(dev, true, &fence, 1);
            SDL_ReleaseGPUFence(dev, fence);
            if (waited) {
                if (const auto *rgba = static_cast<const uint8_t *>(SDL_MapGPUTransferBuffer(dev, down, false))) {
                    std::vector<uint8_t> upright(size_t(kW) * kH * 4);
                    for (uint32_t y = 0; y < kH; y++)
                        for (uint32_t x = 0; x < kW; x++)
                            std::memcpy(&upright[size_t(y * kW + x) * 4], rgba + size_t((kW - 1 - x) * kH + y) * 4, 4);
                    if (std::getenv("NTR_GPU_TEST_BLACK")) std::memset(upright.data(), 0, upright.size()); // to try the way out
                    result = judge_self_test(upright.data());
                    tried = true;
                    SDL_UnmapGPUTransferBuffer(dev, down);
                }
            }
        }
    }
    for (SDL_GPUTexture *t : {tex, color, shown, depth})
        if (t) SDL_ReleaseGPUTexture(dev, t);
    if (vbuf) SDL_ReleaseGPUBuffer(dev, vbuf);
    if (up) SDL_ReleaseGPUTransferBuffer(dev, up);
    if (down) SDL_ReleaseGPUTransferBuffer(dev, down);
    if (!tried) LOG("gpu: drawing test: not done");
    else if (result.off.empty()) LOG("gpu: drawing test: good");
    else LOG("gpu: drawing test: off for %s", result.off.c_str());
    return !tried || !result.black;
}

} // namespace

bool init(SDL_GPUDevice *device) {
    if (!device) return false;
    dev = device;
    const ShaderSelection sel = select_shader_backend(SDL_GetGPUShaderFormats(dev));
    if (sel.backend == ShaderBackend::None) {
        LOG("gpu: this GPU backend doesn't take SPIR-V or MSL; using the software renderer");
        dev = nullptr;
        return false;
    }
    const ShaderCode pica_vert{SPIRV_pica_vert, sizeof SPIRV_pica_vert, MSL_pica_vert, sizeof MSL_pica_vert};
    const ShaderCode pica_frag{SPIRV_pica_frag, sizeof SPIRV_pica_frag, MSL_pica_frag, sizeof MSL_pica_frag};
    const ShaderCode pica_opaque{SPIRV_pica_opaque_frag, sizeof SPIRV_pica_opaque_frag,
                                 MSL_pica_opaque_frag, sizeof MSL_pica_opaque_frag};
    const ShaderCode pica_wdepth{SPIRV_pica_wdepth_frag, sizeof SPIRV_pica_wdepth_frag,
                                 MSL_pica_wdepth_frag, sizeof MSL_pica_wdepth_frag};
    const ShaderCode full_vert{SPIRV_fullscreen_vert, sizeof SPIRV_fullscreen_vert,
                               MSL_fullscreen_vert, sizeof MSL_fullscreen_vert};
    const ShaderCode blit_frag{SPIRV_blit_lcd_frag, sizeof SPIRV_blit_lcd_frag,
                               MSL_blit_lcd_frag, sizeof MSL_blit_lcd_frag};
    vs_pica = make_shader(sel, pica_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    fs_pica = make_shader(sel, pica_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1);
    fs_pica_opaque = make_shader(sel, pica_opaque, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1);
    fs_pica_wdepth = make_shader(sel, pica_wdepth, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1);
    vs_full = make_shader(sel, full_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    fs_blit = make_shader(sel, blit_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    if (!vs_pica || !fs_pica || !fs_pica_opaque || !fs_pica_wdepth || !vs_full || !fs_blit) {
        cleanup_init_resources();
        return false;
    }

    depth_format = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    if (!SDL_GPUTextureSupportsFormat(dev, depth_format, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
        depth_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;

    lut_tex = try_make_texture(256, 25, SDL_GPU_TEXTUREFORMAT_R32G32_FLOAT, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    dummy_tex = try_make_texture(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (!lut_tex || !dummy_tex) {
        if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: init texture: %s", SDL_GetError());
        else LOG("gpu: texture allocation unavailable; falling back to software renderer");
        cleanup_init_resources();
        return false;
    }
    SDL_GPUSamplerCreateInfo si{};
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    nearest_clamp = SDL_CreateGPUSampler(dev, &si);
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
    linear_clamp = SDL_CreateGPUSampler(dev, &si);
    if (!nearest_clamp || !linear_clamp) {
        if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: init sampler: %s", SDL_GetError());
        else LOG("gpu: sampler unavailable; falling back to software renderer");
        cleanup_init_resources();
        return false;
    }

    SDL_GPUColorTargetDescription color{};
    color.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SDL_GPUGraphicsPipelineCreateInfo pi{};
    pi.vertex_shader = vs_full, pi.fragment_shader = fs_blit;
    pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    pi.target_info.color_target_descriptions = &color;
    pi.target_info.num_color_targets = 1;
    blit_pipeline = SDL_CreateGPUGraphicsPipeline(dev, &pi);
    if (!blit_pipeline) {
        if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: %s", SDL_GetError());
        else LOG("gpu: blit pipeline unavailable; falling back to software renderer");
        cleanup_init_resources();
        return false;
    }
    lcd_lock = SDL_CreateMutex();
    if (!lcd_lock) {
        if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: init mutex: %s", SDL_GetError());
        else LOG("gpu: synchronization unavailable; falling back to software renderer");
        cleanup_init_resources();
        return false;
    }
    if (!self_test()) {
        for (auto &[key, p] : pipelines) SDL_ReleaseGPUGraphicsPipeline(dev, p);
        pipelines.clear();
        cleanup_init_resources();
        return false;
    }
    std::memset(fog_done, 0xFF, sizeof fog_done);
    in_flight.limit = in_flight_limit(
        SDL_GetStringProperty(SDL_GetGPUDeviceProperties(dev), SDL_PROP_GPU_DEVICE_NAME_STRING, nullptr));
    in_flight.finished_limit = textures_limit(in_flight.limit);
    textures_are_submitted = sel.backend != ShaderBackend::Msl;
    std::vector<PipelineKey> foreseen(std::begin(kForeseenPipelines), std::end(kForeseenPipelines));
    std::erase_if(foreseen, [](const PipelineKey &k) { return pipelines.contains(k); }); // the drawing test's
    pipelines_ahead.start(foreseen, make_pipeline);
    ok.store(true, std::memory_order_release);
    LOG("gpu: renderer active (%s, %s)", SDL_GetGPUDeviceDriver(dev),
        sel.backend == ShaderBackend::Msl ? "MSL" : "SPIR-V");
    return true;
}

void reset_hud_state();

void shutdown() {
    ok.store(false, std::memory_order_release);
    if (!dev) return;

    in_flight.drain(0, wait_fence, release_fence);
    for (Watch &w : watches) close_watch(w);
    if (upload_tb) SDL_ReleaseGPUTransferBuffer(dev, upload_tb), upload_tb = nullptr;
    upload_tb_cap = 0;
    if (download_tb) SDL_ReleaseGPUTransferBuffer(dev, download_tb), download_tb = nullptr;
    download_tb_cap = 0;
    if (vertex_buf) SDL_ReleaseGPUBuffer(dev, vertex_buf), vertex_buf = nullptr;
    vertex_buf_cap = 0;

    for (StagingTex &e : staging_pool)
        if (e.tex) SDL_ReleaseGPUTexture(dev, e.tex);
    staging_pool.clear();

    for (auto &[key, c] : textures)
        if (c.tex) SDL_ReleaseGPUTexture(dev, c.tex);
    for (SDL_GPUTexture *t : replaced_textures) SDL_ReleaseGPUTexture(dev, t);
    for (auto &[of, c] : clean_textures) SDL_ReleaseGPUTexture(dev, c.tex);
    replaced_textures.clear();
    textures.clear();
    clean_textures.clear();

    for (auto &s : surfaces) {
        if (s->tex) SDL_ReleaseGPUTexture(dev, s->tex);
        for (SDL_GPUTexture *t : s->twins) SDL_ReleaseGPUTexture(dev, t);
    }
    surfaces.clear();

    pipelines_ahead.stop([](SDL_GPUGraphicsPipeline *p) { SDL_ReleaseGPUGraphicsPipeline(dev, p); });
    for (auto &[key, p] : pipelines)
        if (p) SDL_ReleaseGPUGraphicsPipeline(dev, p);
    pipelines.clear();

    for (auto *&s : samplers)
        if (s) SDL_ReleaseGPUSampler(dev, s), s = nullptr;

    if (lcd_lock) {
        SDL_LockMutex(lcd_lock);
        for (auto &[addr, f] : lcd)
            for (auto *&t : f.tex)
                if (t) SDL_ReleaseGPUTexture(dev, t), t = nullptr;
        lcd.clear();
        for (Motion &m : motion) {
            for (SDL_GPUTexture *t : m.queue.tex)
                if (t) SDL_ReleaseGPUTexture(dev, t);
            m = Motion{};
        }
        smooth_rate = SmoothRate{};
        rate_shown = 0;
        for (SDL_GPUTexture *t : retired_lcd_textures)
            if (t) SDL_ReleaseGPUTexture(dev, t);
        retired_lcd_textures.clear();
        pending_invalidations.clear();
        lcd_blits_in_flight = 0;
        SDL_UnlockMutex(lcd_lock);
    }

    batch.clear();
    vertices.clear();
    texture_uploads.clear();
    surface_loads.clear();
    depth_clears.clear();
    tri_ids.clear(), hidden.clear(), hidden_ids.clear();
    list_hashes.clear();
    hd_files.clear();
    hd_loaded.clear();
    hd_lru.clear();
    redrawn.clear();
    redrawn_bytes = 0;
    redrawn_too_big = false;
    atlas.clear();
    sheets.clear(), fonts.clear();
    if (atlas_tex) SDL_ReleaseGPUTexture(dev, atlas_tex), atlas_tex = nullptr;
    dumped.clear();
    reset_hud_state();
    hd_loaded_bytes = 0;
    hd_indexed = false;
    lut_upload = false;
    lut_version_done = ~0u;
    std::memset(fog_done, 0xFF, sizeof fog_done);
    use_clock = 0;
    last_trimmed_clock = 0;
    list_gen = 1;
    cleanup_init_resources();
}

bool active() { return ok.load(std::memory_order_acquire); }
bool lost() { return card_lost.load(std::memory_order_acquire); }
bool note_failure() {
    const char *why = SDL_GetError();
    if (!card_lost && device_lost_error(why) && !card_lost.exchange(true, std::memory_order_acq_rel))
        LOG("gpu: the graphics card stopped answering (%s)", why);
    return card_lost;
}
int take_readback_count(int64_t *ns) {
    if (ns) *ns = readback_ns.exchange(0);
    return readbacks.exchange(0);
}
void take_pass_counts(int *passes, int *flushes) { *passes = pass_count.exchange(0), *flushes = flush_count.exchange(0); }

bool fit_viewport(DrawRec &d);

void begin_list() {
    if (card_lost) { // between two lists only: a list is drawn by one renderer from its start to its end
        ok.store(false, std::memory_order_release);
        return;
    }
    apply_pending_invalidations();
    invalidate_list_hashes();
    // Upscaled textures that are ready: drawn in place of the originals from their next use
    if (!upscale::on()) return;
    if (!hd_indexed) index_hd_textures();
    for (auto &[h, path] : upscale::take_ready()) {
        if (hd_files.count(h)) continue; // a pack has its own
        hd_files[h] = path;
        hd_upscaled.insert(h);
        erase_hd_loaded(h);
        for (auto &[key, c] : textures)
            if (c.hash == h) c.hash = 0; // uploaded again, as the HD image
    }
}

// The part of a model a draw shows: where its vertices are in the game's memory, and what the first one holds. A piece
// of the scenery keeps both from one frame to the next, however fast the camera turns.
uint64_t source_of_draw() {
    if (draw_from == DrawFrom::Elsewhere) return 0;
    const uint32_t *loader = &regs[ATTR_LOADER], base = (regs[ATTR_BASE] & 0x1FFFFFFE) << 3;
    uint32_t first = regs[VERTEX_OFFSET];
    const uint32_t indices = regs[INDEX_BUFFER], stride = (loader[2] >> 16) & 0xFF;
    const bool indexed = draw_from == DrawFrom::Indices;
    if (indexed) {
        const bool wide = indices >> 31;
        const uint8_t *at = phys(base + (indices & 0x0FFFFFFF), wide ? 2 : 1);
        if (!at) return 0;
        first = wide ? uint32_t(at[0]) | uint32_t(at[1]) << 8 : at[0];
    }
    const uint32_t address = base + (loader[0] & 0x0FFFFFFF) + first * stride;
    const uint8_t *vertex = stride ? phys(address, stride) : nullptr;
    if (!vertex) return 0;
    uint64_t h = mix(mix(mix(1, address), indexed ? indices : 0), regs[VERTEX_COUNT]);
    for (uint32_t i = 0; i < stride; i++) h = (h ^ vertex[i]) * 0x100000001B3ull;
    return h | 1; // 0: not known
}

void begin_draw_on_card();
void begin_draw() {
    cur_skip = true;
    if (card_lost) return;
    try {
        begin_draw_on_card();
    } catch (const CardLost &) {
        cur_skip = true;
    }
}

void begin_draw_on_card() {
    uint32_t dim = regs[FB_DIM];
    uint32_t w = dim & 0x7FF, h = ((dim >> 12) & 0x3FF) + 1;
    if (!w || h < 2) return;
    uint32_t color_addr = (regs[COLOR_ADDR] & 0x0FFFFFFF) << 3, depth_addr = (regs[DEPTH_ADDR] & 0x0FFFFFFF) << 3;
    uint32_t cfmt = (regs[COLOR_FORMAT] >> 16) & 7, dfmt = regs[DEPTH_FORMAT] & 3;
    if (!color_addr || !phys(color_addr, w * h * fb_bpp(cfmt))) return;
    bool depth_used = (regs[DEPTH_STENCIL_READ_ALLOW] || regs[DEPTH_STENCIL_WRITE_ALLOW]) && depth_addr;

    DrawRec &d = cur;
    d = DrawRec{};
    const TargetGeometry tg = current_target_geometry();
    d.color = get_surface(color_addr, w, h, cfmt, false, tg);
    d.depth = depth_used ? get_surface(depth_addr, w, h, dfmt, true, tg) : nullptr;
    if (d.depth && d.depth->scale != d.color->scale) d.color = get_surface(color_addr, w, h, cfmt, false, tg); // memory ran out in between
    prepare_surface(d.color);
    if (d.depth) prepare_surface(d.depth);
    int s = d.color->scale, m = d.color->margin;
    const uint32_t vis_h = d.color->vis_height ? d.color->vis_height : h;
    cur_ky = m ? float(vis_h) / float(vis_h + 2u * uint32_t(m)) : 1.0f;
    cur_cull = d.cull = regs[CULL_MODE] & 3;
    cur_hidden = keeps_hidden(d.color);
    cur_tex0 = regs[TEX0_ADDR];
    cur_picture = 0;
    cur_tris = 0;
    if (cur_hidden) d.source = source_of_draw();

    FragUniforms &u = d.fu;
    std::memset(&u, 0, sizeof u);
    // TEV stages: compact identity no-op stages (passthrough and MODULATE(PREV, 0xFFFFFFFF))
    // so common 1-stage draws (like IE3 overworld) run 1 shader loop iteration instead of 4-6.
    uint32_t fogreg = regs[TEV_BUFFER_CONFIG];
    bool fog = (fogreg & 7) == 5;
    static constexpr uint32_t TEV_STAGE[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
    auto comb_ops = [](uint32_t comb) -> int {
        switch (comb) {
        case 1:
        case 2:
        case 3:
        case 5:
        case 6:
        case 7: return 2;
        case 4:
        case 8:
        case 9: return 3;
        default: return 1;
        }
    };
    struct RawTev {
        int32_t src[4];
        int32_t op[4];
        float constant[4];
        uint32_t const_rgba;
        uint8_t csrc[3], asrc[3], cop[3], aop[3];
        uint8_t ccomb, acomb, cscale, ascale;
        int c_ops, a_ops;
    };
    RawTev raw[6];
    bool any_buffer_read = false;
    for (int i = 0; i < 6; i++) {
        const uint32_t *r = &regs[TEV_STAGE[i]];
        RawTev &st = raw[i];
        uint32_t csrc = r[0] & 0xFFF, asrc = (r[0] >> 16) & 0xFFF;
        uint32_t cop = r[1] & 0xFFF, aop = 0;
        for (int k = 0; k < 3; k++) {
            uint32_t ak = (r[1] >> (12 + 4 * k)) & 7u;
            aop |= ak << (4 * k);
            st.csrc[k] = uint8_t((csrc >> (4 * k)) & 0xFu);
            st.asrc[k] = uint8_t((asrc >> (4 * k)) & 0xFu);
            st.cop[k] = uint8_t((cop >> (4 * k)) & 0xFu);
            st.aop[k] = uint8_t(ak);
        }
        st.ccomb = uint8_t(r[2] & 0xFu);
        st.acomb = uint8_t((r[2] >> 16) & 0xFu);
        uint32_t cs = r[4] & 3u, as = (r[4] >> 16) & 3u;
        st.cscale = uint8_t(cs == 3u ? 2u : cs);
        st.ascale = uint8_t(as == 3u ? 2u : as);
        st.const_rgba = r[3];
        st.c_ops = comb_ops(st.ccomb);
        st.a_ops = st.ccomb == 7 ? 0 : comb_ops(st.acomb);
        st.src[0] = int32_t(csrc), st.src[1] = int32_t(asrc), st.src[2] = int32_t(cop), st.src[3] = int32_t(aop);
        st.op[0] = int32_t(st.ccomb), st.op[1] = int32_t(st.acomb), st.op[2] = int32_t(st.cscale),
        st.op[3] = int32_t(st.ascale);
        for (int c = 0; c < 4; c++) st.constant[c] = float((r[3] >> (8 * c)) & 0xFFu) / 255.0f;
        for (int k = 0; k < st.c_ops; k++)
            if (st.csrc[k] == 0xD) any_buffer_read = true;
        for (int k = 0; k < st.a_ops; k++)
            if (st.asrc[k] == 0xD) any_buffer_read = true;
    }
    auto is_identity = [](const RawTev &st) {
        if (st.ccomb == 7 || st.cscale != 0 || st.ascale != 0) return false;
        const bool c_pass =
            (st.ccomb == 0 && st.csrc[0] == 0xF && st.cop[0] == 0) ||
            (st.ccomb == 1 && st.cop[0] == 0 && st.cop[1] == 0 && (st.const_rgba & 0x00FFFFFFu) == 0x00FFFFFFu &&
             ((st.csrc[0] == 0xF && st.csrc[1] == 0xE) || (st.csrc[0] == 0xE && st.csrc[1] == 0xF)));
        const bool a_pass =
            (st.acomb == 0 && st.asrc[0] == 0xF && st.aop[0] == 0) ||
            (st.acomb == 1 && st.aop[0] == 0 && st.aop[1] == 0 && (st.const_rgba >> 24) == 0xFFu &&
             ((st.asrc[0] == 0xF && st.asrc[1] == 0xE) || (st.asrc[0] == 0xE && st.asrc[1] == 0xF)));
        return c_pass && a_pass;
    };
    int stages = 0;
    int kept_idx[6];
    if (!any_buffer_read) {
        for (int i = 0; i < 6; i++) {
            if (stages > 0 && is_identity(raw[i])) continue;
            kept_idx[stages++] = i;
        }
        if (stages == 1 && is_identity(raw[kept_idx[0]])) stages = 0;
    } else {
        stages = 6;
        while (stages > 0 && is_identity(raw[stages - 1])) stages--;
        for (int i = 0; i < stages; i++) kept_idx[i] = i;
    }
    bool used[16] = {};
    for (int out_i = 0; out_i < stages; out_i++) {
        const RawTev &st = raw[kept_idx[out_i]];
        std::memcpy(u.tev_src[out_i], st.src, sizeof st.src);
        std::memcpy(u.tev_op[out_i], st.op, sizeof st.op);
        std::memcpy(u.tev_const[out_i], st.constant, sizeof st.constant);
        for (int k = 0; k < st.c_ops; k++) used[st.csrc[k]] = true;
        for (int k = 0; k < st.a_ops; k++) used[st.asrc[k]] = true;
    }
    if (any_buffer_read) {
        uint32_t b = regs[TEV_BUFFER_COLOR];
        for (int c = 0; c < 4; c++) u.buffer_init[c] = float((b >> (8 * c)) & 0xFFu) / 255.0f;
    }
    u.misc[0] = stages;
    u.misc[1] = any_buffer_read ? int32_t(((fogreg >> 8) & 0xFu) | (((fogreg >> 12) & 0xFu) << 4)) : 0;
    uint32_t at = regs[ALPHA_TEST];
    bool wbuffer = !(regs[DEPTHMAP_ENABLE] & 1);
    const PicaFragVariant frag_variant = select_pica_frag_variant(d.depth != nullptr && wbuffer, at);
    if (frag_variant != PicaFragVariant::OpaqueEarlyZ) {
        u.misc[2] = int32_t((at & 1) << 3 | ((at >> 4) & 7)), u.misc[3] = int32_t((at >> 8) & 0xFF);
    }
    // Fragment lighting outputs only feed TEV sources 1 (frag_primary) and 2 (frag_secondary).
    bool lighting = !(regs[LIGHTING_OFF] & 1) && (used[1] || used[2]);
    bool tex2_uses_tex1 = (regs[TEX_CONFIG] >> 13) & 1;
    uint32_t c0 = regs[LIGHTING_CONFIG0];
    bool lighting_reads_tex = lighting && ((c0 & 1) || ((c0 >> 28) & 3));
    int sampled = 0;
    Cover tex0_cover = Cover::No;
    for (int unit = 0; unit < 3; unit++) {
        d.tex[unit] = dummy_tex, d.samp[unit] = nearest_clamp, cur_sharp[unit] = nullptr;
        Texture t = load_texture(unit);
        if (!t.data || !(used[3 + unit] || lighting_reads_tex)) continue;
        bool is_hd = false, controls = false;
        Cover cover = Cover::No;
        int rtt_margin = 0;
        uint32_t rtt_height = 0;
        d.tex[unit] = texture_for(t, &is_hd, &rtt_margin, &rtt_height, &controls, &cover);
        if (unit == 0) tex0_cover = cover;
        if (unit == 0 && !is_hd && text_look() != TextLook::Console) d.sheet = font_sheet(t);
        // Smoothing only for the 3D world (depth-tested draws): menus, HUD and 2D sprites stay crisp. At the console's
        // own size, all is as it draws it.
        const bool world = resolution_scale() == 1 || (d.depth != nullptr && (regs[DEPTH_COLOR_MASK] & 1));
        const bool allow_linear = (smooth_textures() && world) || is_hd;
        // Ours is larger than the original, whose pixels stay sharp in it.
        d.samp[unit] = sampler(controls || (allow_linear && t.mag_linear), controls || (allow_linear && t.min_linear), t.wrap_s, t.wrap_t);
        cur_sharp[unit] = !controls && !is_hd && resolution_scale() > 1 && allow_linear ? sampler(false, false, t.wrap_s, t.wrap_t) : nullptr;
        int wrap_t_mode = 0;
        switch (t.wrap_t & 7) {
        case 2:
        case 6:
        case 7: wrap_t_mode = 1; break; // repeat
        case 3: wrap_t_mode = 2; break; // mirror
        default: wrap_t_mode = 0; break;
        }
        u.tex_wrap[unit][0] = (t.wrap_s & 3) == 1;
        u.tex_wrap[unit][1] = ((t.wrap_t & 3) == 1 ? 1 : 0) | (wrap_t_mode << 1);
        u.tex_wrap[unit][2] = rtt_margin;
        u.tex_wrap[unit][3] = rtt_margin > 0 ? int32_t(rtt_height + 2u * uint32_t(rtt_margin)) : 0;
        u.tex_border[unit][0] = t.border.r / 255.0f, u.tex_border[unit][1] = t.border.g / 255.0f;
        u.tex_border[unit][2] = t.border.b / 255.0f, u.tex_border[unit][3] = t.border.a / 255.0f;
        sampled |= 1 << unit;
    }
    u.flags[0] = int32_t(lighting) | int32_t(fog) << 1 | int32_t((fogreg >> 16) & 1) << 2 | int32_t(tex2_uses_tex1) << 3 |
                 int32_t(((regs[TEX0_PARAM] >> 28) & 7) == 3) << 4 | int32_t(wbuffer) << 5;
    u.flags[1] = sampled;
    if (fog) {
        uint32_t fc = regs[FOG_COLOR];
        for (int c = 0; c < 3; c++) u.fog_color[c] = float((fc >> (8 * c)) & 0xFF) / 255.0f;
    }
    if (lighting) fill_lighting(u);
    // The added mist's table is reserved before the vertices arrive: update_luts can flush earlier draws, which must not
    // happen in end_draw, on a draw half recorded.
    const weather::Fog *mist = !fog && d.depth ? added_mist() : nullptr;
    update_luts(lighting, fog || mist, mist ? mist->table->data() : fog_lut);
    d.depth_map[0] = f24(regs[DEPTH_SCALE]), d.depth_map[1] = f24(regs[DEPTH_OFFSET]);

    // fixed-function state (canonicalized to avoid duplicate PSOs for inactive state bits)
    PipelineKey k{};
    k.blend = (regs[COLOR_OP] >> 8) & 1;
    k.blend_cfg = k.blend ? regs[BLEND_FUNC] : 0;
    uint32_t dm = regs[DEPTH_COLOR_MASK];
    k.color_mask = regs[COLOR_WRITE_ALLOW] ? uint8_t((dm >> 8) & 0xF) : 0;
    k.has_depth = d.depth != nullptr;
    // vertex colour x opaque texture, over what is there: nothing shows through where the vertices are opaque
    const uint32_t under = (k.blend_cfg >> 20) & 15; // how much of what is there stays: none, or 1 - alpha
    const bool over = !k.blend || ((k.blend_cfg & 7) == 0 && (under == 0 || under == 7));
    const auto vertex_by_tex0 = [&](int part) {
        const int from = u.tev_src[0][part] & 0xFF, with = u.tev_src[0][part + 2] & 0xFF;
        return u.tev_op[0][part] == 1 && u.tev_op[0][part + 2] == 0 && (from == 0x30 || from == 0x03) && with == 0;
    };
    d.veil = over && (k.color_mask & 7) == 7 && stages == 1 && !fog && vertex_by_tex0(0) && vertex_by_tex0(1) ? tex0_cover : Cover::No;
    const uint32_t source = (k.blend_cfg >> 16) & 15;
    if (d.veil == Cover::White && k.blend && source != 1 && source != 6) d.veil = Cover::Opaque; // white times what is there is not white
    const auto vertex_alone = [&](int part) { return u.tev_op[0][part] == 0 && (u.tev_src[0][part] & 0xF) == 0; };
    d.fade = !flat_pitch_supported() && over && (k.color_mask & 7) == 7 && stages == 1 && !fog && vertex_alone(0) && vertex_alone(1) ? float(1 << (u.tev_op[0][3] & 3)) : 0.0f;
    k.frag_variant = static_cast<uint8_t>(frag_variant);
    const bool can_write = regs[DEPTH_STENCIL_WRITE_ALLOW] != 0;
    if (k.has_depth) {
        k.depth_test = dm & 1;
        k.depth_func = k.depth_test ? uint8_t((dm >> 4) & 7) : 0;
        k.depth_write = ((dm >> 12) & 1) && can_write;
        uint32_t st = regs[STENCIL_TEST], so = regs[STENCIL_OP];
        k.stencil = dfmt == 3 && (st & 1);
        if (k.stencil) {
            k.stencil_func = uint8_t((st >> 4) & 7);
            k.stencil_fail = uint8_t(so & 7);
            k.stencil_zfail = uint8_t((so >> 4) & 7);
            k.stencil_zpass = uint8_t((so >> 8) & 7);
            k.stencil_read = uint8_t(st >> 24);
            k.stencil_write = can_write ? uint8_t(st >> 8) : 0;
            d.stencil_ref = uint8_t(st >> 16);
        }
    }
    d.pipeline = pipeline(k);
    if (k.blend) {
        const BlendConstant bc = blend_constant(k.blend_cfg, regs[BLEND_COLOR]);
        d.blend_const = {bc.r, bc.g, bc.b, bc.a};
    }

    // viewport and scissor, in the surface's pixels (top-left origin; rows in memory order)
    auto sext10 = [](uint32_t v) { return int32_t(v << 22) >> 22; };
    float hw = f24(regs[VIEWPORT_WIDTH]), hh = f24(regs[VIEWPORT_HEIGHT]);
    float vx = float(sext10(regs[VIEWPORT_XY] & 0x3FF)), vy = float(sext10((regs[VIEWPORT_XY] >> 16) & 0x3FF));
    float H = float(h);
    const bool full_w_vp = m > 0 && std::fabs(2.0f * hh - float(vis_h)) <= 2.0f;
    if (full_w_vp) {
        d.viewport = {vx * float(s), (H - (vy + 2.0f * hh)) * float(s), 2.0f * hw * float(s),
                      (2.0f * hh + 2.0f * float(m)) * float(s), 0.0f, 1.0f};
    } else {
        cur_ky = 1.0f; // sub-viewport keeps native width centered inside widened target
        d.viewport = {vx * float(s), (H + float(m) - (vy + 2.0f * hh)) * float(s), 2.0f * hw * float(s),
                      2.0f * hh * float(s), 0.0f, 1.0f};
    }
    if (soft_shadows::due(d.depth && d.depth->sampled)) { // the solid parts of the 3D are drawn
        DrawRec now;
        now.color = d.color, now.depth = d.depth, now.shadows = true;
        const float half = d.viewport.h / 2 * cur_ky; // (the wider view goes past the game's: see triangle)
        if (soft_shadows::view_of(d.viewport.x, d.viewport.w / 2, d.viewport.y + d.viewport.h / 2 + half, -half,
                                  cur_ky != 1.0f ? camera_zoom() : 1.0f, now.view))
            batch.push_back(std::move(now));
    }
    int sx0 = 0, sy0 = 0, sx1 = int(w) - 1, sy1 = int(h) - 1 + 2 * m;
    if (regs[SCISSOR_MODE] & 3) { // include mode (exclude mode is rare and not done here)
        int x0 = int(regs[SCISSOR_MIN] & 0x3FF), y0 = int((regs[SCISSOR_MIN] >> 16) & 0x3FF);
        int x1 = int(regs[SCISSOR_MAX] & 0x3FF), y1 = int((regs[SCISSOR_MAX] >> 16) & 0x3FF);
        if ((regs[SCISSOR_MODE] & 3) == 3) {
            bool full = y0 <= int(d.color->pad_y) && y1 >= int(h) - 1;
            sx0 = x0, sx1 = x1;
            if (!full) sy0 = y0 + m, sy1 = y1 + m;
        }
    }
    int total_rows = int(h) + 2 * m;
    int top = total_rows - 1 - sy1; // raster rows run bottom to top; texture rows top to bottom
    d.scissor = {sx0 * s, top * s, std::max(0, sx1 - sx0 + 1) * s, std::max(0, sy1 - sy0 + 1) * s};
    if (!fit_viewport(d)) return; // nothing of it is on the target
    // (once nothing can flush any more: update_luts and the textures above may have emptied both)
    d.first = uint32_t(vertices.size()), d.hfirst = uint32_t(hidden.size()), d.hcount = 0;
    cur_skip = false;
}

// SDL_GPU wants the viewport and scissor inside the render target; the PICA (like Vulkan itself)
// takes a viewport reaching past it, e.g. a camera's view drawn partly off a small target. The
// viewport is cut down to the target, and the triangles moved to make up for it (cur_refit). In
// window pixels, x = left + (ndc_x + 1) w / 2 and y = top + (1 - ndc_y) h / 2 (y down, ndc y up).
// False if the viewport misses the target entirely
bool fit_viewport(DrawRec &d) {
    cur_refit = false;
    const float tw = float(d.color->tw), th = float(d.color->th);
    SDL_GPUViewport &v = d.viewport;
    float x0 = std::max(v.x, 0.0f), y0 = std::max(v.y, 0.0f);
    float x1 = std::min(v.x + v.w, tw), y1 = std::min(v.y + v.h, th);
    if (x1 <= x0 || y1 <= y0) return false;
    if (x0 != v.x || y0 != v.y || x1 != v.x + v.w || y1 != v.y + v.h) {
        float cw = x1 - x0, ch = y1 - y0;
        refit_ax = v.w / cw, refit_bx = 2 * (v.x - x0) / cw + refit_ax - 1;
        refit_ay = v.h / ch, refit_by = 1 - refit_ay - 2 * (v.y - y0) / ch;
        v.x = x0, v.y = y0, v.w = cw, v.h = ch;
        cur_refit = true;
    }
    SDL_Rect &r = d.scissor;
    int rx1 = std::min(r.x + r.w, int(d.color->tw)), ry1 = std::min(r.y + r.h, int(d.color->th));
    r.x = std::max(r.x, 0), r.y = std::max(r.y, 0);
    r.w = std::max(0, rx1 - r.x), r.h = std::max(0, ry1 - r.y);
    return true;
}

void drifting(uint32_t id) { cur.drifts = true, cur_tris = id; }

void triangle(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
    if (cur_skip) return;
    uint32_t tri = cur_tris++;
    const Vertex *v[3] = {&v0, &v1, &v2};
    float ky[3] = {1, 1, 1}, kx = 1, shift = 0;
    if (cur_ky != 1.0f) { // widescreen: see widescreen.cpp
        bool perspective = false;
        float lo = 1e9f, hi = -1e9f, xlo = 1e9f, xhi = -1e9f;
        for (auto *x : v) {
            float w = x->a[POS + 3];
            perspective |= std::fabs(w - 1.0f) > 1e-4f;
            if (std::isfinite(w) && w != 0.0f) {
                lo = std::min(lo, x->a[POS + 1] / w), hi = std::max(hi, x->a[POS + 1] / w);
                xlo = std::min(xlo, x->a[POS] / w), xhi = std::max(xhi, x->a[POS] / w);
            }
        }
        // Only stretch full-screen 2D layers when a 3D scene is active on the widened screen;
        // pure-2D menus keep crisp native proportions and exact touch alignment.
        const bool allow_2d_stretch =
            (cur.color->screen == ScreenKind::Top) ? (top_has_3d() || screen_widescreen_3d(ScreenKind::Top))
                                                   : (bottom_has_3d() || screen_widescreen_3d(ScreenKind::Bottom));
        bool full_screen = draw_fills_screen || (!perspective && draw_geom.valid && draw_geom.full_width) ||
                           (!perspective && allow_2d_stretch && lo <= -0.99f && hi >= 0.99f && xlo <= -0.99f &&
                            xhi >= 0.99f);
        full_screen &= !draw_flat_world && !panel_of_draw(lo, hi);
        if (!full_screen) ky[0] = ky[1] = ky[2] = cur_ky;
        // the camera pulled back: the 3D scene drawn smaller about the middle
        if (!full_screen && perspective) {
            kx = camera_zoom();
            for (float &k : ky) k *= kx;
        }
        // 2D on the sides keeps its distance from the (new) screen edge
        if (!full_screen && !perspective) shift = float(draw_anchor) * (1.0f - cur_ky);
    }
    // cull (mode 1 keeps clockwise, 2 counter-clockwise), when the triangle is in front
    bool away = false;
    if (cur_cull == 1 || cur_cull == 2) {
        float w0 = v0.a[POS + 3], w1 = v1.a[POS + 3], w2 = v2.a[POS + 3];
        if (std::isfinite(w0) && std::isfinite(w1) && std::isfinite(w2) && w0 > 0 && w1 > 0 && w2 > 0) {
            float x0 = v0.a[POS] / w0, y0 = v0.a[POS + 1] / w0, x1 = v1.a[POS] / w1, y1 = v1.a[POS + 1] / w1;
            float x2 = v2.a[POS] / w2, y2 = v2.a[POS + 1] / w2;
            float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
            if ((cur_cull == 1 && area >= 0) || (cur_cull == 2 && area <= 0)) away = true;
        }
    }
    if (away && !cur_hidden) return;
    std::vector<GpuVertex> &into = away ? hidden : vertices;
    for (int i = 0; i < 3; i++) {
        const float *a = v[i]->a;
        GpuVertex g;
        g.pos[0] = a[POS] * kx, g.pos[1] = a[POS + 1] * ky[i] + shift * a[POS + 3], g.pos[2] = a[POS + 2], g.pos[3] = a[POS + 3];
        if (cur_refit) g.pos[0] = refit_ax * g.pos[0] + refit_bx * g.pos[3], g.pos[1] = refit_ay * g.pos[1] + refit_by * g.pos[3];
        for (int c = 0; c < 4; c++) g.color[c] = a[COLOR + c], g.quat[c] = a[QUAT + c];
        g.tc01[0] = a[TEX0], g.tc01[1] = a[TEX0 + 1], g.tc01[2] = a[TEX1], g.tc01[3] = a[TEX1 + 1];
        g.tc2w[0] = a[TEX2], g.tc2w[1] = a[TEX2 + 1], g.tc2w[2] = a[TEX0_W], g.tc2w[3] = 0;
        g.view[0] = a[VIEW], g.view[1] = a[VIEW + 1], g.view[2] = a[VIEW + 2], g.view[3] = 0;
        into.push_back(g);
    }
    (away ? hidden_ids : tri_ids).push_back(tri);
}

// HUD size: shrinks the top screen's HUD, meaning 2D at the screen's edges (dialogue boxes, the
// "Objective" bar, area names, icons) and anything drawn over it in the same frame (a portrait's
// face over its body, a name tag over its box). 2D floating over the scene keeps its size and
// place: it points at something in the 3D world (the bug net's and the Yo-kai Lens's aim).
// HUD against a side of the width shrinks toward that edge (see side_point). Other HUD in the lower
// part shrinks toward the bottom center of the screen: one point for all of it keeps its pieces
// together. Other HUD entirely in the upper half (an area name, status icons) shrinks toward its
// own corner or the top center, so it stays where the game put it. 3D and large 2D (backdrops)
// keep their size.
struct HudBox {
    float xlo, xhi, ylo, yhi;
    float ax, ay; // the point it shrinks toward
    bool full_width = false; // a bar across the whole width: only its height shrinks
};
std::vector<HudBox> hud_boxes; // this frame's HUD, unscaled; cleared when the frame goes to the LCD
// elements (texture and vertex count) seen away from the edges and HUD: they float over the scene
// and are never HUD, even when moved against an edge (the Yo-kai Lens while scanning). Deciding
// per frame made them jump between full and HUD size. Counted in frames in a row: an element only
// floats after FLOAT_FRAMES of it, and any frame as HUD starts it over, so a dialogue box (and the
// text on it, whose key is just the font and its length) floating while it opens never does.
std::unordered_map<uint64_t, int> floating;
constexpr int FLOAT_FRAMES = 30;
// this frame's draws that look like they float, until the frame (or batch) is done: HUD drawn
// over them later claims them instead (a portrait's face comes before the body that reaches the
// edge, and shares its texture and vertex count)
struct Candidate {
    uint32_t first, count;
    HudBox box;
    uint64_t key;
};
std::vector<Candidate> candidates;

// Widescreen, per group: this frame's top-screen 2D draws still in the batch. Each was shifted to a
// side when drawn (see side_of), one at a time, so pieces of one thing could disagree (a speech
// bubble's background left centered while its portrait and text moved to the edge). Once the frame
// (or batch) is drawn, pieces touching each other are placed together: centered if any reaches past
// the middle (a dialogue box: its portrait stays with it), else at the edge one of them touches.
struct PlacedDraw {
    uint32_t first, count;
    DrawGeom g;
    float ky;     // the target's widescreen factor (cur_ky) when drawn
    float k = 1;  // HUD scale applied to it since (a shift before scaling moves it k times as far)
    float ax = 0, ay = 0; // the point it shrank toward, when it did
    bool on_bar = false;  // shrank as part of a bar across the whole width (in place along the width)
    uint64_t key = 0;     // the element across frames: texture, vertex count and rough place (see held_sides)
};

// The side each element was placed at, across frames. What an element is grouped with changes from
// frame to frame (a damage number or a speech bubble passing over it), and with it the side it goes
// to: it jittered between the edge and its own place. A new side only sticks after HOLD_FRAMES of
// it in a row
struct HeldSide {
    int side, pending, frames;
    uint64_t frame; // use_clock when last counted
};
std::unordered_map<uint64_t, HeldSide> held_sides;
constexpr int HOLD_FRAMES = 6;

int hold_side(uint64_t key, int want) {
    if (held_sides.size() > 4096) held_sides.clear();
    auto it = held_sides.find(key);
    if (it == held_sides.end()) {
        held_sides[key] = {want, want, 0, use_clock};
        return want;
    }
    HeldSide &h = it->second;
    if (want == h.side) {
        h.frames = 0;
        return want;
    }
    if (want != h.pending) h.pending = want, h.frames = 0;
    if (h.frame != use_clock) h.frames++, h.frame = use_clock;
    if (h.frames < HOLD_FRAMES) return h.side;
    h.side = want, h.frames = 0;
    return want;
}
std::vector<PlacedDraw> placed;

void reset_hud_state() {
    placed.clear();
    hud_boxes.clear();
    candidates.clear();
    floating.clear();
    held_sides.clear();
}

void shrink(uint32_t first, uint32_t count, float ax, float ay, float k, bool keep_width = false);

// HUD at a side of the width shrinks toward a point on that edge: the corner when it touches the
// top or bottom too, else the edge's middle. Everything along one side shrinks about the same point
// and keeps its layout: the party panel's rows, the speech bubble and its portrait above them
void side_point(float xlo, float xhi, int side, float *ax, float *ay) {
    *ax = xhi >= 0.95f ? 1.0f : xlo <= -0.95f ? -1.0f : 0.0f, *ay = float(side);
}

void anchor_groups() {
    size_t n = placed.size();
    if (n < 2) return;
    std::vector<size_t> parent(n);
    for (size_t i = 0; i < n; i++) parent[i] = i;
    auto root = [&](size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    // Pieces belong together when they really overlap (a bubble's text on its background, and its
    // portrait, which covers only the bubble's end: a fifth of the portrait or so), or when they
    // touch and keep to the same side (the rows of a panel). Merely touching isn't enough: a chat
    // bubble flying past the area name would be pulled to its side
    constexpr float EPS = 0.01f;
    auto area = [](const DrawGeom &g) { return std::max(g.xhi - g.xlo, 0.0f) * std::max(g.yhi - g.ylo, 0.0f); };
    // particles spread over the scene and bars across the whole width (see side_of) join nothing:
    // their box overlaps all the HUD and would make one group of it, with one side and one point to
    // shrink toward for both the party panel on the left and the buttons on the right
    for (size_t i = 0; i < n; i++)
        for (size_t j = i + 1; j < n; j++) {
            const DrawGeom &a = placed[i].g, &b = placed[j].g;
            if (a.alone || b.alone) continue;
            if (!(a.xlo <= b.xhi + EPS && b.xlo <= a.xhi + EPS && a.ylo <= b.yhi + EPS && b.ylo <= a.yhi + EPS)) continue;
            float common = std::max(std::min(a.xhi, b.xhi) - std::max(a.xlo, b.xlo), 0.0f) *
                           std::max(std::min(a.yhi, b.yhi) - std::max(a.ylo, b.ylo), 0.0f);
            if (common >= 0.1f * std::min(area(a), area(b)) || (a.own && a.own == b.own)) parent[root(i)] = root(j);
        }
    // each group's box (before any shift or scaling), which sides of the width its pieces reach,
    // and whether one of them pins it to the middle
    struct Box {
        float xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
        bool left = false, right = false, pins = false;
        int side() const { return pins || left == right ? 0 : left ? -1 : 1; }
    };
    std::vector<Box> box(n);
    auto measure = [&] {
        std::fill(box.begin(), box.end(), Box{});
        for (size_t i = 0; i < n; i++) {
            const DrawGeom &g = placed[i].g;
            Box &b = box[root(i)];
            b.xlo = std::min(b.xlo, g.xlo), b.xhi = std::max(b.xhi, g.xhi), b.ylo = std::min(b.ylo, g.ylo), b.yhi = std::max(b.yhi, g.yhi);
            b.left |= g.ylo <= -0.95f, b.right |= g.yhi >= 0.95f, b.pins |= g.pins;
        }
    };
    // the rows of a side panel (Blasters' party: one row per Yo-kai) only touch, and only some of
    // their pieces reach the edge: groups that touch and reach the same side are one panel, also
    // when one of them crosses the middle (a speech bubble whose portrait covers the top row)
    for (bool merged = true; merged;) {
        merged = false;
        measure();
        for (size_t i = 0; i < n && !merged; i++)
            for (size_t j = i + 1; j < n && !merged; j++) {
                if (root(i) != i || root(j) != j || placed[i].g.alone || placed[j].g.alone) continue;
                const Box &a = box[i], &b = box[j];
                if (a.pins || b.pins || !((a.left && b.left) || (a.right && b.right))) continue;
                if (!(a.xlo <= b.xhi + EPS && b.xlo <= a.xhi + EPS && a.ylo <= b.yhi + EPS && b.ylo <= a.yhi + EPS)) continue;
                parent[j] = i, merged = true;
            }
    }
    measure();
    // the side of the width a piece goes with: its group's, for the pieces in that half. A group can
    // reach both (a chain of overlaps from the party panel through a speech bubble and the enemy's
    // HP bar to an icon at the top right): each half keeps to its own side, the middle stays put
    auto half_side = [&](size_t i) {
        const Box &b = box[root(i)];
        const DrawGeom &g = placed[i].g;
        return b.pins ? 0 : b.left && g.yhi <= 0.0f ? -1 : b.right && g.ylo >= 0.0f ? 1 : 0;
    };
    // pieces that scaled on a bar across the whole width but belong with HUD on a side go with that
    // side (Squeeky's name and HP over the banner along the bottom, while the rest of the party panel
    // scaled toward its edge); a menu's rows, all on their bars, stay in place
    std::vector<bool> off_bar(n, false);
    for (size_t i = 0; i < n; i++)
        if (placed[i].k != 1.0f && !placed[i].on_bar && !placed[i].g.alone) off_bar[root(i)] = true;
    for (size_t i = 0; i < n; i++) {
        PlacedDraw &d = placed[i];
        int side = half_side(i);
        if (!d.on_bar || d.k == 1.0f || !off_bar[root(i)] || !side) continue;
        float ax, ay;
        side_point(d.g.xlo, d.g.xhi, side, &ax, &ay);
        for (uint32_t v = d.first; v < d.first + d.count; v++) { // undo, then toward the side's point
            float *p = vertices[v].pos;
            p[0] = ax + (d.ax + (p[0] - d.ax) / d.k - ax) * d.k;
            p[1] = ay + (d.ay + (p[1] - d.ay) / d.k - ay) * d.k;
        }
        d.ax = ax, d.ay = ay, d.on_bar = false;
    }
    // a group is HUD as a whole: when its largest piece scaled as HUD, the pieces that didn't scale
    // with it the same way (a portrait reaching past the screen's edge, behind its dialogue box,
    // otherwise stays full size above the scaled box)
    std::vector<size_t> scaled(n, SIZE_MAX); // per root: its largest HUD-scaled piece
    for (size_t i = 0; i < n; i++) {
        size_t r = root(i);
        if (placed[i].k != 1.0f && (scaled[r] == SIZE_MAX || area(placed[i].g) > area(placed[scaled[r]].g))) scaled[r] = i;
    }
    // HUD on a side is HUD every frame: in a frame where none of its pieces scaled on its own (the
    // ones reaching the edge counted as floating), it would pop back to full size
    std::vector<int> pieces(n, 0);
    for (size_t i = 0; i < n; i++) pieces[root(i)]++;
    float hud_k = hud_scale();
    bool hud_on = hud_k != 1.0f && top_has_3d();
    for (size_t i = 0; i < n; i++) {
        if (placed[i].k != 1.0f || scaled[root(i)] != SIZE_MAX || !hud_on || pieces[root(i)] < 2) continue;
        int side = half_side(i);
        if (!side) continue;
        float ax, ay;
        side_point(placed[i].g.xlo, placed[i].g.xhi, side, &ax, &ay);
        shrink(placed[i].first, placed[i].count, ax, ay, hud_k);
    }
    for (size_t i = 0; i < n; i++) {
        size_t s = scaled[root(i)];
        if (s == SIZE_MAX || placed[i].k != 1.0f) continue;
        const PlacedDraw &hud = placed[s];
        // in a group on one side, the pieces in that half of the width go where pieces of their own
        // touching the edge would (the lower rows of the party panel, whose pieces short of the edge
        // didn't scale, while the top row did); the rest goes with the largest piece
        float ax = hud.ax, ay = hud.ay;
        int side = half_side(i);
        const DrawGeom &g = placed[i].g;
        if (side) side_point(g.xlo, g.xhi, side, &ax, &ay);
        shrink(placed[i].first, placed[i].count, ax, ay, hud.k);
    }
    std::vector<int> side(n, 2); // per root: 2 undecided, 3 conflicting, else -1/0/1
    std::vector<bool> pinned(n, false);
    for (size_t i = 0; i < n; i++) {
        size_t r = root(i);
        if (placed[i].g.pins) pinned[r] = true;
        int own = placed[i].g.own;
        if (own) side[r] = side[r] == 2 || side[r] == own ? own : 3;
    }
    const bool log_draws = pica::draw_log_active();
    for (size_t i = 0; i < n; i++) {
        size_t r = root(i);
        // no piece touches an edge on its own (Blasters' buttons while the soul gauge pulses just
        // short of it): the group's box still may
        int undecided = box[r].side() ? box[r].side() : placed[i].g.applied;
        int want = pinned[r] ? 0 : side[r] == 3 ? half_side(i) : side[r] == 2 ? undecided : side[r];
        // reaching neither side and across the middle: it's centered (the enemy's HP bar at the top,
        // whose portrait at its left end touches the top edge in the left half)
        if (!box[r].left && !box[r].right && box[r].ylo < 0.0f && box[r].yhi > 0.0f) want = 0;
        want = hold_side(placed[i].key, want);
        PlacedDraw &d = placed[i];
        if (log_draws) {
            char note[200];
            std::snprintf(note, sizeof note, "  group %zu: x=[%.2f,%.2f] y=[%.2f,%.2f] own=%d pins=%d side %d -> %d k=%.2f\n", r,
                          d.g.xlo, d.g.xhi, d.g.ylo, d.g.yhi, d.g.own, d.g.pins, d.g.applied, want, d.k);
            pica::draw_log_note(note);
        }
        if (want == d.g.applied) continue;
        float delta = float(want - d.g.applied) * (1.0f - d.ky) * d.k;
        for (uint32_t v = d.first; v < d.first + d.count; v++) vertices[v].pos[1] += delta * vertices[v].pos[3];
        d.g.applied = want;
    }
}

void shrink(uint32_t first, uint32_t count, float ax, float ay, float k, bool keep_width) {
    for (PlacedDraw &d : placed)
        if (d.first == first) d.k *= k, d.ax = ax, d.ay = ay;
    for (uint32_t i = first; i < first + count; i++) {
        float *p = vertices[i].pos;
        p[0] = ax + (p[0] - ax) * k;
        if (!keep_width) p[1] = ay + (p[1] - ay) * k;
    }
}

// the candidates nothing claimed float
void settle_candidates() {
    if (floating.size() > 4096) floating.clear();
    for (const Candidate &c : candidates) {
        int &n = floating[c.key];
        n = std::min(n + 1, FLOAT_FRAMES);
    }
    candidates.clear();
}

void scale_hud(uint32_t first, uint32_t count, float k) {
    float xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
    for (uint32_t i = first; i < first + count; i++) {
        const float *p = vertices[i].pos;
        if (std::fabs(p[3] - 1.0f) > 1e-4f) return; // 3D
        xlo = std::min(xlo, p[0]), xhi = std::max(xhi, p[0]), ylo = std::min(ylo, p[1]), yhi = std::max(yhi, p[1]);
    }
    // backdrops, sky and light overlays (half the screen or more) keep their size
    if ((xhi - xlo) / 2 * (yhi - ylo) / (2 * cur_ky) >= 0.5f) return;
    // over HUD: mostly on it (text on a dialogue box), not just passing over a corner of it (a chat
    // bubble sliding under the area name, which would suddenly shrink)
    auto mostly_on = [](float axlo, float axhi, float aylo, float ayhi, const HudBox &b) {
        float common = std::max(std::min(axhi, b.xhi) - std::max(axlo, b.xlo), 0.0f) *
                       std::max(std::min(ayhi, b.yhi) - std::max(aylo, b.ylo), 0.0f);
        return common > 0.0f && common >= 0.5f * (axhi - axlo) * (ayhi - aylo);
    };
    auto overlaps = [&](const HudBox &b) { return mostly_on(xlo, xhi, ylo, yhi, b); };
    // reaching the edge itself: the Objective bar, dialogue boxes and area names do; the bug net's
    // pointer floating just above the bottom (-0.92) and the Yo-kai Lens's ring (0.81) do not
    bool at_edge = xlo < -0.95f || xhi > 0.95f || ylo < -0.95f || yhi > 0.95f;
    auto under = std::find_if(hud_boxes.begin(), hud_boxes.end(), overlaps);
    uint64_t key = uint64_t(cur_tex0) << 32 | count;
    if (!at_edge && under == hud_boxes.end()) {
        candidates.push_back({first, count, {xlo, xhi, ylo, yhi, 0, 0}, key});
        return;
    }
    // pressed against an edge with nothing under it: a floating element (the Lens) stays as it is.
    // Over HUD, it is part of it (text on a dialogue box)
    if (under == hud_boxes.end()) {
        auto f = floating.find(key);
        if (f != floating.end() && f->second >= FLOAT_FRAMES) return;
    }
    floating.erase(key);
    // the top screen is rotated: clip x runs along its height (-1 at the bottom), y along its width.
    // Drawn over HUD: toward the same point, so it stays with it (a name tag over its box). A bar
    // across the whole width stretches to the new edges and only gets thinner, toward the top or
    // bottom; what's on it stays where it is along the width, shrinking about its own middle (an
    // icon and the move name next to it), or about the edge it touches (an icon at the bar's end)
    auto in_place = [](float lo, float hi) { return lo <= -0.99f ? -1.0f : hi >= 0.99f ? 1.0f : (lo + hi) / 2; };
    bool full_width = draw_geom.valid && draw_geom.full_width;
    float ax = -1.0f, ay = 0.0f; // the bottom center
    int side = !draw_geom.valid             ? 0
               : draw_geom.ylo <= -0.95f && draw_geom.yhi < 0.0f ? -1
               : draw_geom.yhi >= 0.95f && draw_geom.ylo > 0.0f  ? 1
                                                                 : 0;
    if (full_width) {
        float center = (xlo + xhi) / 2;
        ax = center < -1.0f / 3 ? -1.0f : center > 1.0f / 3 ? 1.0f : 0.0f;
    } else if (under != hud_boxes.end()) {
        ax = under->ax, ay = under->full_width ? in_place(ylo, yhi) : under->ay;
    } else if (side) {
        side_point(draw_geom.xlo, draw_geom.xhi, side, &ax, &ay);
    } else if (xlo > 0.0f) {
        float center = (ylo + yhi) / 2;
        ax = 1.0f, ay = center < -1.0f / 3 ? -1.0f : center > 1.0f / 3 ? 1.0f : 0.0f;
    }
    if (pica::draw_log_active()) {
        char note[160];
        std::snprintf(note, sizeof note, "  hud x=[%.2f,%.2f] y=[%.2f,%.2f] toward (%.2f,%.2f)%s k=%.2f\n", xlo, xhi, ylo, yhi,
                      ax, ay, under != hud_boxes.end() ? " (over hud)" : "", k);
        pica::draw_log_note(note);
    }
    bool on_bar = under != hud_boxes.end() && under->full_width; // before the push moves the boxes
    hud_boxes.push_back({xlo, xhi, ylo, yhi, ax, ay, full_width});
    shrink(first, count, ax, ay, k, full_width);
    auto mark_on_bar = [](uint32_t f) {
        for (PlacedDraw &d : placed)
            if (d.first == f) d.on_bar = true;
    };
    if (on_bar) mark_on_bar(first);
    // earlier pieces it covers belong to it, and so do the pieces they cover in turn (a portrait's
    // face over its body, the body over the dialogue box's backdrop)
    std::vector<HudBox> claimed{{xlo, xhi, ylo, yhi, ax, ay, full_width}};
    while (!claimed.empty()) {
        HudBox b = claimed.back();
        claimed.pop_back();
        for (size_t i = 0; i < candidates.size();) {
            const HudBox &c = candidates[i].box;
            if (!mostly_on(c.xlo, c.xhi, c.ylo, c.yhi, b)) {
                i++;
                continue;
            }
            Candidate piece = candidates[i];
            candidates.erase(candidates.begin() + long(i));
            floating.erase(piece.key);
            float py = b.full_width ? in_place(piece.box.ylo, piece.box.yhi) : b.ay;
            HudBox box{piece.box.xlo, piece.box.xhi, piece.box.ylo, piece.box.yhi, b.ax, py};
            hud_boxes.push_back(box);
            claimed.push_back(box);
            shrink(piece.first, piece.count, b.ax, py, k);
            if (b.full_width) mark_on_bar(piece.first);
        }
    }
}

// A picture stood up in the 3D world, facing the camera (the characters of the towns, drawn as pixels): all of it is as far.
bool faces_camera(const GpuVertex *v, uint32_t count) {
    if (count < 3 || std::fabs(v[0].pos[3] - 1.0f) < 1e-4f) return false; // 1: no perspective
    return std::all_of(v, v + count, [&](const GpuVertex &p) { return std::fabs(p.pos[3] - v[0].pos[3]) <= 1e-3f * std::fabs(v[0].pos[3]); });
}

void end_draw() {
    if (cur_skip) return;
    cur.count = uint32_t(vertices.size()) - cur.first;
    cur.hcount = uint32_t(hidden.size()) - cur.hfirst;
    if (!(cur.fu.flags[0] & 2) && cur.depth && (cur.count || cur.hcount) && added_mist_allowed()) {
        cur.fu.flags[0] = (cur.fu.flags[0] & ~4) | 2;
        for (int c = 0; c < 3; ++c) cur.fu.fog_color[c] = float(added_mist()->color[c]) / 255.0f;
    }
    // The texture smoothing leaves those pictures alone, whatever the camera zoom.
    if (cur_sharp[0] || cur_sharp[1] || cur_sharp[2]) {
        if (faces_camera(vertices.data() + cur.first, cur.count))
            for (int unit = 0; unit < 3; unit++)
                if (cur_sharp[unit]) cur.samp[unit] = cur_sharp[unit];
    }
    if (cur.count && cur.color->screen == ScreenKind::Top && cur_ky != 1.0f && draw_geom.valid) {
        // rough place: an element that moves a little (a bar filling) is still the same one
        uint64_t qx = uint64_t(int((draw_geom.xlo + 2.0f) * 10.0f)), qy = uint64_t(int((draw_geom.ylo + 2.0f) * 10.0f));
        uint64_t key = (uint64_t(cur_tex0) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(cur.count) * 0xC2B2AE3D27D4EB4Full) ^ (qx << 16 | qy);
        placed.push_back({cur.first, cur.count, draw_geom, cur_ky, 1, 0, 0, false, key});
    }
    float hud = hud_scale();
    if (cur.count && hud != 1.0f && cur.color->screen == ScreenKind::Top && top_has_3d())
        scale_hud(cur.first, cur.count, hud);
    if (cur.count || cur.hcount) { // (all of it hidden: for the in-between frames)
        cur.tris = cur_tris, cur.match = match_key(cur, cur_tex0), cur.alike = match_key(cur, 0), cur.picture = cur_picture;
        if (cur.drifts) cur.match = cur.alike = mix(cur.color->addr, 0xD21F7); // (whatever the game drew last left in the registers)
        batch.push_back(cur);
    }
}

// An opaque rectangle of one colour over a whole screen. IE3 hides the small screen with a black one during the 3D scenes
// of a match, and the map's screen with a black one before a film (the film and its words are on the touch screen), with
// a white one while a memory is told (its picture is on the touch screen).
Blank veil_over(const DrawRec &d) {
    const bool top = d.color->screen == ScreenKind::Top;
    if (d.veil == Cover::No || d.count != 6 || (!top && d.color->screen != ScreenKind::Bottom)) return Blank::No;
    if (top == top_has_3d()) return Blank::No; // a fade between two menus: the large screen must not change place for it
    // the part of the target the console shows: its memory can be larger
    const float shown_w = float(240 * d.color->scale), shown_h = float((top ? 400 : 320) * d.color->scale);
    const auto covers = [&](float x, float y, float w, float h) { return x <= 0 && y <= 0 && x + w >= shown_w && y + h >= shown_h; };
    if (!covers(d.viewport.x, d.viewport.y, d.viewport.w, d.viewport.h)) return Blank::No;
    if (!covers(float(d.scissor.x), float(d.scissor.y), float(d.scissor.w), float(d.scissor.h))) return Blank::No;
    bool black = true, white = d.veil == Cover::White;
    int corners = 0;
    for (uint32_t i = d.first; i < d.first + d.count; i++) {
        const GpuVertex &v = vertices[i];
        const float x = v.pos[0], y = v.pos[1], w = v.pos[3];
        for (int c = 0; c < 3; c++) black &= v.color[c] <= 0, white &= v.color[c] >= 1;
        if ((!black && !white) || v.color[3] < 1) return Blank::No;
        if (w <= 0 || std::fabs(x) < w * 0.999f || std::fabs(y) < w * 0.999f) return Blank::No;
        corners |= 1 << ((x > 0 ? 1 : 0) + (y > 0 ? 2 : 0));
    }
    return corners != 15 ? Blank::No : black ? Blank::Black : Blank::White;
}

// Black over a screen that is black already, however thin: IE3 lays its veil over the empty top screen before a match.
bool black_on_black(const DrawRec &d) {
    if (d.color->blank != Blank::Black || d.veil == Cover::No) return false;
    return std::all_of(&vertices[d.first], &vertices[d.first] + d.count, [](const GpuVertex &v) { return v.color[0] <= 0 && v.color[1] <= 0 && v.color[2] <= 0; });
}

// Inazuma Eleven GO fades each screen with one black triangle larger than it, drawn last. Once opaque, that screen is black.
bool black_fade(const DrawRec &d) {
    if (d.fade <= 0 || d.count != 3 || (d.color->screen != ScreenKind::Top && d.color->screen != ScreenKind::Bottom)) return false;
    const float shown_w = float(240 * d.color->scale), shown_h = float((d.color->screen == ScreenKind::Top ? 400 : 320) * d.color->scale);
    const auto covers = [&](float x, float y, float w, float h) { return x <= 0 && y <= 0 && x + w >= shown_w && y + h >= shown_h; };
    if (!covers(d.viewport.x, d.viewport.y, d.viewport.w, d.viewport.h) ||
        !covers(float(d.scissor.x), float(d.scissor.y), float(d.scissor.w), float(d.scissor.h))) return false;
    const GpuVertex *v = &vertices[d.first];
    for (int i = 0; i < 3; i++)
        if (v[i].color[0] > 0 || v[i].color[1] > 0 || v[i].color[2] > 0 || v[i].color[3] * d.fade < 0.999f || std::fabs(v[i].pos[3] - 1) > 1e-4f) return false;
    return covers_screen({v[0].pos[0], v[0].pos[1], v[1].pos[0], v[1].pos[1], v[2].pos[0], v[2].pos[1]});
}

// Two triangles that show one letter of a sheet, as that letter: where a point of its cell goes on the target.
bool read_letter(const DrawRec &d, const GpuVertex *v, letters::Letter &out) {
    const letters::Font &font = *d.sheet.font;
    float u[6], t[6], x[6], y[6]; // pixels of the sheet, pixels of the target
    for (int i = 0; i < 6; i++) {
        if (!(std::fabs(v[i].pos[3] - 1) <= 1e-4f)) return false;
        u[i] = v[i].tc01[0] * float(font.sheet_w), t[i] = (1 - v[i].tc01[1]) * float(font.sheet_h);
        x[i] = d.viewport.x + (v[i].pos[0] + 1) / 2 * d.viewport.w, y[i] = d.viewport.y + (1 - v[i].pos[1]) / 2 * d.viewport.h;
    }
    const auto [ulo, uhi] = std::minmax_element(u, u + 6);
    const auto [tlo, thi] = std::minmax_element(t, t + 6);
    const float cu = (*ulo + *uhi) / 2 - 1, ct = (*tlo + *thi) / 2 - 1;
    if (!(cu >= 0 && cu < float(font.sheet_w) && ct >= 0 && ct < float(font.sheet_h))) return false;
    const int column = int(cu) / (font.cell_w + 1), row = int(ct) / (font.cell_h + 1);
    if (column >= font.columns || row >= font.rows) return false;
    const float left = float(column * (font.cell_w + 1) + 1), top = float(row * (font.cell_h + 1) + 1);
    out.target = d.color, out.font = &font, out.glyph = (d.sheet.number * font.rows + row) * font.columns + column;
    if (size_t(out.glyph) >= font.glyphs.size()) return false;
    // all of its ink, and nothing of the letters around
    const letters::Glyph &g = font.glyphs[size_t(out.glyph)];
    if (!g.code || *ulo > left + g.left + 0.6f || *uhi < left + g.right - 0.6f || *tlo > top + g.top + 0.6f || *thi < top + g.bottom - 0.6f) return false;
    if (*ulo < left - 1.6f || *tlo < top - 1.6f || *uhi > left + float(font.cell_w) + 1.6f || *thi > top + float(font.cell_h) + 1.6f) return false;
    const float du1 = u[1] - u[0], du2 = u[2] - u[0], dt1 = t[1] - t[0], dt2 = t[2] - t[0], area = du1 * dt2 - du2 * dt1;
    if (std::fabs(area) < 0.5f) return false;
    const auto along = [&](const float *p, float &by_u, float &by_t) {
        by_u = ((p[1] - p[0]) * dt2 - (p[2] - p[0]) * dt1) / area, by_t = ((p[2] - p[0]) * du1 - (p[1] - p[0]) * du2) / area;
    };
    along(x, out.across[0], out.down[0]), along(y, out.across[1], out.down[1]);
    out.at[0] = x[0] + (left - u[0]) * out.across[0] + (top - t[0]) * out.down[0];
    out.at[1] = y[0] + (left - u[0]) * out.across[1] + (top - t[0]) * out.down[1];
    for (int i = 3; i < 6; i++) { // one flat rectangle
        const float a = u[i] - left, b = t[i] - top;
        if (std::fabs(out.at[0] + a * out.across[0] + b * out.down[0] - x[i]) > 0.5f) return false;
        if (std::fabs(out.at[1] + a * out.across[1] + b * out.down[1] - y[i]) > 0.5f) return false;
    }
    return true;
}

void put_letter(const DrawRec &d, GpuVertex *v, const letters::Placed &p) {
    float ulo = 1e9f, uhi = -1e9f, tlo = 1e9f, thi = -1e9f;
    for (int i = 0; i < 6; i++) {
        ulo = std::min(ulo, v[i].tc01[0]), uhi = std::max(uhi, v[i].tc01[0]);
        tlo = std::min(tlo, 1 - v[i].tc01[1]), thi = std::max(thi, 1 - v[i].tc01[1]);
    }
    for (int i = 0; i < 6; i++) {
        const float a = v[i].tc01[0] > (ulo + uhi) / 2 ? 1.0f : 0.0f, b = 1 - v[i].tc01[1] > (tlo + thi) / 2 ? 1.0f : 0.0f;
        const float x = p.at[0] + a * p.across[0] + b * p.down[0], y = p.at[1] + a * p.across[1] + b * p.down[1];
        v[i].pos[0] = (x - d.viewport.x) / d.viewport.w * 2 - 1, v[i].pos[1] = 1 - (y - d.viewport.y) / d.viewport.h * 2;
        v[i].tc01[0] = p.u0 + a * (p.u1 - p.u0), v[i].tc01[1] = 1 - (p.v0 + b * (p.v1 - p.v0));
    }
}

// The letters of the game's fonts in the batch, written again in ours; its rectangles stay in their order.
void write_letters() {
    if (std::none_of(batch.begin(), batch.end(), [](const DrawRec &d) { return d.sheet.font != nullptr; })) return;
    if (!atlas_tex) atlas_tex = try_make_texture(letters::Atlas::kSide, letters::Atlas::kSide, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (!atlas_tex) return;
    atlas.begin();
    struct Place {
        size_t draw;
        uint32_t offset; // in vertices, from the draw's first
    };
    std::vector<Place> places;
    const size_t mids = std::max(motion[0].mids(), motion[1].mids());
    std::vector<letters::Letter> now;                       // the game's frame
    std::vector<std::vector<letters::Letter>> then(mids);   // and those in between
    std::vector<letters::Letter> read(mids);
    for (size_t i = 0; i < batch.size(); i++) {
        const DrawRec &d = batch[i];
        for (uint32_t at = 0; d.sheet.font && at + 6 <= d.count;) {
            letters::Letter a;
            bool ok = read_letter(d, &vertices[d.first + at], a);
            for (size_t m = 0; m < mids; m++) {
                read[m] = {};
                if (m < d.mids) ok = ok && at + 6 <= d.icount[m] && read_letter(d, &vertices[d.ifirst[m] + at], read[m]);
            }
            if (ok) {
                places.push_back({i, at}), now.push_back(a);
                for (size_t m = 0; m < mids; m++) then[m].push_back(read[m]);
            }
            at += ok ? 6 : 3;
        }
    }
    if (places.empty()) return;
    const letters::Look look = text_look() == TextLook::Sharp ? letters::Look::Sharp : letters::Look::Game;
    std::vector<letters::Placed> a;
    std::vector<std::vector<letters::Placed>> b(mids);
    const auto write_all = [&] {
        a = letters::write(now, atlas, look);
        for (size_t m = 0; m < mids; m++) b[m] = letters::write(then[m], atlas, look);
    };
    write_all();
    if (atlas.full()) atlas.clear(), write_all(); // once more in an empty one, not half of a word in each font
    std::vector<DrawRec> out;
    out.reserve(batch.size() + places.size());
    size_t next = 0;
    for (size_t i = 0; i < batch.size(); i++) {
        const DrawRec &d = batch[i];
        uint32_t from = 0;
        const auto add = [&](uint32_t to, bool ours) {
            if (to == from) return;
            DrawRec part = d;
            part.first += from, part.count = to - from;
            if (from || to != d.count) // (else whole, with what else turned to face us)
                for (size_t m = 0; m < d.mids; m++) {
                    const uint32_t end = std::min(to, d.icount[m]), at = std::min(from, end);
                    part.ifirst[m] += at, part.icount[m] = end - at;
                }
            if (ours) part.tex[0] = atlas_tex, part.samp[0] = linear_clamp;
            from = to;
            out.push_back(std::move(part));
        };
        for (; next < places.size() && places[next].draw == i;) {
            const auto good = [&](size_t k) {
                return k < places.size() && places[k].draw == i && a[k].ours &&
                       std::all_of(b.begin(), b.begin() + ptrdiff_t(d.mids), [&](const auto &in) { return in[k].ours; });
            };
            if (!good(next)) {
                next++;
                continue;
            }
            const uint32_t at = places[next].offset;
            add(at, false);
            uint32_t end = at;
            for (; good(next) && places[next].offset == end; next++, end += 6) {
                put_letter(d, &vertices[d.first + end], a[next]);
                for (size_t m = 0; m < d.mids; m++)
                    put_letter(d, &vertices[d.ifirst[m] + end], b[m][next]);
            }
            add(end, true);
        }
        add(d.count, false);
        if (!d.count) out.push_back(d); // hidden now, not in between
    }
    batch = std::move(out);
    for (letters::Atlas::Upload &u : atlas.uploads) {
        TextureUpload t{atlas_tex, std::vector<uint8_t>(u.alpha.size() * 4), uint32_t(u.w), uint32_t(u.h), uint32_t(u.x), uint32_t(u.y), true};
        for (size_t k = 0; k < u.alpha.size(); k++) {
            t.rgba[4 * k + 3] = u.alpha[k];
            if (!u.white.empty()) std::memset(&t.rgba[4 * k], u.white[k], 3); // black around
        }
        texture_uploads.push_back(std::move(t));
    }
    atlas.uploads.clear();
}

void flush() {
    if (batch.empty() && texture_uploads.empty() && surface_loads.empty() && depth_clears.empty() && !lut_upload)
        return;
    flush_count++;
    anchor_groups(); // before the vertices go to the GPU
    if (motion[0].on || motion[1].on) interpolate_batch();
    write_letters();
    std::vector<Surface *> reloaded;
    for (auto &l : surface_loads) reloaded.push_back(l.surface);
    SDL_GPUCommandBuffer *cmd = card_lost ? nullptr : SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) {
        for (auto &u : texture_uploads)
            for (auto &[key, c] : textures)
                if (c.tex == u.tex) c.hash = 0;
        for (auto &u : texture_uploads)
            for (auto &[of, c] : clean_textures) c.lost |= c.tex == u.tex;
        for (auto &l : surface_loads) l.surface->reload = true;
        atlas.clear();
        texture_uploads.clear(), surface_loads.clear(), depth_clears.clear();
        batch.clear(), vertices.clear(), tri_ids.clear(), hidden.clear(), hidden_ids.clear(), placed.clear();
        settle_candidates();
        return;
    }
    SDL_GPUBuffer *vbuf = nullptr;
    clear_fresh(cmd);
    upload_pending(cmd, &vbuf);
    clear_new_depth(cmd);
    if (!vbuf) batch.clear(); // out of GPU memory: this batch is lost
    const size_t mids = std::max(motion[0].mids(), motion[1].mids());
    if (mids) sync_twins(cmd, reloaded);
    SDL_GPURenderPass *pass = nullptr;
    Surface *bc = nullptr, *bd = nullptr;
    PassState pass_state;
    for (const DrawRec &d : batch) {
        if (d.shadows) {
            if (pass) SDL_EndGPURenderPass(pass), pass = nullptr;
            draw_soft_shadows(cmd, d, d.color->tex, d.depth->tex);
            continue;
        }
        if (!d.count) continue; // for the in-between frames alone
        begin_render_pass(cmd, pass, pass_state, bc, bd, d.color, d.depth);
        d.color->drawn = true;
        d.color->blank = black_on_black(d) || black_fade(d) ? Blank::Black : veil_over(d);
        const SDL_GPUTextureSamplerBinding tex[4] = {
            {d.tex[0], d.samp[0]}, {d.tex[1], d.samp[1]}, {d.tex[2], d.samp[2]}, {lut_tex, nearest_clamp}};
        bind_draw_state(cmd, pass, pass_state, vbuf, d, tex);
        SDL_DrawGPUPrimitives(pass, d.count, 1, d.first, 0);
    }
    if (pass) SDL_EndGPURenderPass(pass), pass = nullptr;
    // the in-between frames: the same draws into the twins, sampling what this frame drew in between
    for (size_t m = 0; m < mids; m++) {
        std::unordered_map<SDL_GPUTexture *, SDL_GPUTexture *> twins[2]; // of each screen's frame
        for (auto &s : surfaces)
            if (twin_live(s.get()) && m < motion[s->twin_of].mids()) twins[s->twin_of][s->tex] = s->twins[m];
        SDL_GPUTexture *bound_color = nullptr, *bound_depth = nullptr;
        PassState twin_state;
        for (const DrawRec &d : batch) {
            if (m >= d.mids || !(d.icount[m] || d.shadows)) continue;
            SDL_GPUTexture *color = d.color->twins[m], *depth = d.depth ? d.depth->twins[m] : nullptr;
            if (d.shadows) {
                if (pass) SDL_EndGPURenderPass(pass), pass = nullptr;
                draw_soft_shadows(cmd, d, color, depth);
                continue;
            }
            if (!pass || bound_color != color || bound_depth != depth) {
                if (pass) SDL_EndGPURenderPass(pass);
                SDL_GPUColorTargetInfo ct{};
                ct.texture = color;
                ct.load_op = SDL_GPU_LOADOP_LOAD, ct.store_op = SDL_GPU_STOREOP_STORE;
                SDL_GPUDepthStencilTargetInfo dt{};
                dt.texture = depth;
                dt.load_op = dt.stencil_load_op = SDL_GPU_LOADOP_LOAD;
                dt.store_op = dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
                pass = SDL_BeginGPURenderPass(cmd, &ct, 1, depth ? &dt : nullptr);
                bound_color = color, bound_depth = depth;
                twin_state.reset();
                pass_count++;
            }
            SDL_GPUTextureSamplerBinding tex[4] = {{d.tex[0], d.samp[0]}, {d.tex[1], d.samp[1]}, {d.tex[2], d.samp[2]},
                                                   {lut_tex, nearest_clamp}};
            const auto &twin = twins[screen_of(d.color)];
            for (int i = 0; i < 3; i++)
                if (auto it = twin.find(tex[i].texture); it != twin.end()) tex[i].texture = it->second;
            bind_draw_state(cmd, pass, twin_state, vbuf, d, tex);
            SDL_DrawGPUPrimitives(pass, d.icount[m], 1, d.ifirst[m], 0);
        }
        if (pass) SDL_EndGPURenderPass(pass), pass = nullptr;
    }
    submit(cmd);
    for (SDL_GPUTexture *t : replaced_textures) SDL_ReleaseGPUTexture(dev, t);
    replaced_textures.clear();
    batch.clear();
    vertices.clear();
    tri_ids.clear(), hidden.clear(), hidden_ids.clear();
    placed.clear();
    settle_candidates(); // their vertices are gone
    if (use_clock - last_trimmed_clock >= 120) last_trimmed_clock = use_clock, trim_caches(600); // ~10 s unused
}

bool memory_fill(uint32_t start, uint32_t end, uint32_t value, uint32_t control) {
    if (!ok.load(std::memory_order_acquire) || card_lost || !start || end <= start) return false;
    apply_pending_invalidations();
    invalidate_list_hashes();
    uint32_t p = to_physical(start);
    bool hit = false;
    SDL_GPUCommandBuffer *cmd = nullptr;
    for (auto &s : surfaces) {
        if (s->addr != p) continue;
        if (!hit) {
            flush();
            cmd = SDL_AcquireGPUCommandBuffer(dev);
            if (!cmd) return false;
            hit = true;
        }
        s->reload = false;
        if (s->depth) {
            SDL_GPUDepthStencilTargetInfo dt{};
            dt.texture = s->tex;
            float max = s->format == 0 ? 65535.0f : 16777215.0f;
            dt.clear_depth = float(value & (s->format == 0 ? 0xFFFF : 0xFFFFFF)) / max;
            dt.clear_stencil = s->format == 3 ? uint8_t(value >> 24) : 0;
            dt.load_op = dt.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
            dt.store_op = dt.stencil_store_op = SDL_GPU_STOREOP_STORE;
            SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, nullptr, 0, &dt));
            if (twin_live(s.get()))
                for (SDL_GPUTexture *t : s->twins)
                    dt.texture = t, SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, nullptr, 0, &dt));
        } else {
            uint8_t bytes[4];
            std::memcpy(bytes, &value, 4);
            uint32_t width = (control >> 8) & 3;
            Rgba c = width == 2 && s->format == FB_RGBA8 ? fb_decode(FB_RGBA8, bytes) : fb_decode(s->format, bytes);
            s->drawn = false;
            s->blank = c.r == 0 && c.g == 0 && c.b == 0 ? Blank::Black : Blank::No;
            s->guest_hash = guest_hash(*s), s->verified_gen = list_gen; // the fill already wrote guest memory
            SDL_GPUColorTargetInfo ct{};
            ct.texture = s->tex;
            ct.clear_color = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
            ct.load_op = SDL_GPU_LOADOP_CLEAR, ct.store_op = SDL_GPU_STOREOP_STORE;
            SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr));
            if (twin_live(s.get()))
                for (SDL_GPUTexture *t : s->twins)
                    ct.texture = t, SDL_EndGPURenderPass(SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr));
        }
    }
    if (cmd) submit(cmd);
    (void)end;
    return hit;
}

bool display_transfer(uint32_t in, uint32_t out, uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h,
                      uint32_t flags) {
    if (!ok.load(std::memory_order_acquire) || card_lost) return false;
    const int64_t t0 = now_ns();
    apply_pending_invalidations();
    invalidate_list_hashes();
    const ScreenKind scr = classify_display_transfer(out_w, out_h, flags);
    const bool right_eye = scr == ScreenKind::Top && is_right_eye_lcd(out);
    const bool top = scr == ScreenKind::Top && !right_eye;
    if (scr == ScreenKind::Top) { // a top-screen eye pass is done
        anchor_groups();
        placed.clear();
        hud_boxes.clear(), settle_candidates();
        if (!right_eye) use_clock++;
    }
    Motion *const mo = top ? &motion[0] : scr == ScreenKind::Bottom ? &motion[1] : nullptr;
    const auto frame_done = [&] {
        if (mo) end_interp_frame(*mo);
        else if (right_eye) discard_interp_frame(motion[0]);
    };
    // YW2_TEST_READBACK: every frame goes GPU -> guest memory -> CPU transfer (tests readback)
    static const bool test_readback = std::getenv("YW2_TEST_READBACK") != nullptr;
    if (test_readback) {
        before_cpu_read(in, in_w * in_h * 4);
        frame_done();
        return false;
    }
    uint32_t p = to_physical(in);
    int req_margin = 0, cur_scale = 1;
    requested_enhancement(&req_margin, &cur_scale);
    const int cur_margin = active_widescreen_margin(scr);
    Surface *src = nullptr;
    for (auto &s : surfaces) {
        if (s->depth || s->addr != p || s->width != in_w || s->height != in_h) continue;
        if (!src) {
            src = s.get();
            continue;
        }
        const bool s_cur = (s->scale == cur_scale && s->margin == cur_margin && !s->reload);
        const bool src_cur = (src->scale == cur_scale && src->margin == cur_margin && !src->reload);
        if ((s_cur && !src_cur) || (s_cur == src_cur && s->last_used >= src->last_used)) src = s.get();
    }
    // the LCDs take linear RGB output; other transfers (into textures) go through guest memory
    bool to_lcd = is_lcd_transfer_flags(flags);
    // A transfer starting inside a target (IE3's logos and movies are shown from 112 rows into its
    // 256x512 top target) is cut out of the target's texture on the GPU. Through guest memory it
    // cost a GPU -> CPU readback of the whole (upscaled) target every frame of a movie.
    int row_off = 0;
    if (!src && to_lcd) {
        const uint32_t in_bpp = fb_bpp((flags >> 8) & 7u);
        for (auto &s : surfaces) {
            if (s->depth || s->reload) continue;
            const int off = transfer_row_offset(s->addr, s->width, s->height, s->bpp(), p, in_w, in_bpp, out_w, out_h);
            if (off <= 0) continue;
            const bool s_cur = s->scale == cur_scale && s->margin == cur_margin;
            const bool src_cur = src && src->scale == cur_scale && src->margin == cur_margin;
            if (!src || (s_cur && !src_cur) || (s_cur == src_cur && s->last_used >= src->last_used)) {
                src = s.get();
                row_off = off;
            }
        }
        if (src && src->margin != cur_margin && !src->drawn) src = nullptr, row_off = 0;
    }
    // If only a stale surface at a different widescreen margin exists and nothing was drawn into
    // it (e.g. a MemoryFill-only black bottom screen during a top-screen Hissatsu), fall back to
    // guest memory so the LCD adopts the exact native aspect ratio immediately.
    if (!src || !to_lcd || (src->margin != cur_margin && !src->drawn)) {
        frame_done();
        return false;
    }
    flush();
    const bool is_blank = !src->reload && src->blank != Blank::No;
    // Batch is now empty: mark superseded surfaces at other scales/margins for clean cache trimming.
    for (auto &s : surfaces) {
        if (s.get() != src && !s->depth && s->addr == src->addr && s->width == src->width && s->height == src->height &&
            (s->scale != src->scale || s->margin != src->margin)) {
            s->drawn = false;
            s->blank = Blank::No;
            s->reload = true;
            s->verified_gen = 0;
        }
    }
    uint32_t hs = ((flags >> 24) & 3) ? 1 : 0, vs = ((flags >> 24) & 3) == 2 ? 1 : 0;
    // from inside a target: its own rows only, at the game's aspect (no widescreen margin)
    const LcdBlitDims dims =
        row_off ? calc_lcd_blit_dims(src->width, src->height - uint32_t(row_off), 0, src->scale, 0, out_w, out_h, flags)
                : calc_lcd_blit_dims(src->width, src->height, src->vis_height, src->scale, src->margin, out_w, out_h, flags);
    int w = dims.width, h = dims.height; // upright: visible rows of the output become columns
    if (w <= 0 || h <= 0) {
        frame_done();
        return false;
    }
    SDL_GPUTexture *rows_tex = nullptr;
    uint32_t src_th = src->th;
    if (row_off) {
        src_th = out_h * uint32_t(src->scale);
        rows_tex = acquire_staging_tex(src->tw, src_th);
        if (!rows_tex) {
            frame_done();
            return false;
        }
    }

    SDL_LockMutex(lcd_lock);
    LcdFrames &f = lcd[out];
    if (f.w != w || f.h != h) {
        for (auto *&t : f.tex) {
            retire_lcd_texture_locked(t);
            t = nullptr;
            for (int tries = 0; !t && !card_lost && tries < 2; tries++) { // (no CardLost thrown here: lcd_lock is held)
                if (tries) out_of_gpu_memory();
                t = try_make_texture(uint32_t(w), uint32_t(h), SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
            }
            if (!t && !card_lost) fatal("GPU texture %dx%d: %s", w, h, SDL_GetError());
        }
        f.w = w, f.h = h, f.latest = -1;
    }
    int slot = f.next;
    f.next = (f.next + 1) % 3;
    SDL_GPUTexture *lcd_target = f.tex[slot];
    // while interpolating, the screen's frames also go to its queue: the in-between ones, unless
    // the camera cut (most of the 3D is elsewhere, or new)
    bool queue = mo && mo->on;
    bool mid = queue && !row_off && mo->moving && twin_live(src) && !(mo->lost_3d * 2 > mo->seen_3d);
    Queue &q = mo ? mo->queue : motion[0].queue;
    int qslot = -1;
    SDL_GPUTexture *q_slot_tex = nullptr;
    std::vector<int> qmids;
    std::vector<SDL_GPUTexture *> q_mid_tex;
    if (queue) {
        const size_t size = queue_size(mo->clock);
        mo->screen_px = double(w) * h;
        if (q.w != w || q.h != h || q.tex.size() != size) {
            for (auto *&t : q.tex) retire_lcd_texture_locked(t);
            q.tex.assign(size, nullptr), q.solid_black.assign(size, 0);
            for (auto *&t : q.tex) {
                t = try_make_texture(uint32_t(w), uint32_t(h), SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                     SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
                if (!t) mo->no_memory = true;
                if (!t) break;
            }
            q.w = w, q.h = h, q.next = 0, q.reset();
            if (mo->no_memory) q.drop(), queue = mid = false; // this frame is shown as the game made it
        }
    }
    if (mo && !mo->on && !q.tex.empty()) q.drop();
    if (queue) {
        for (int m = 0; mid && m < mo->between.count; m++) {
            qmids.push_back(q.take_slot());
            q_mid_tex.push_back(q.tex[size_t(qmids.back())]);
        }
        qslot = q.take_slot();
        q_slot_tex = q.tex[size_t(qslot)];
    }
    if (!lcd_target) {
        SDL_UnlockMutex(lcd_lock);
        release_staging_busy(rows_tex);
        frame_done();
        return false;
    }
    ++lcd_blits_in_flight;
    SDL_UnlockMutex(lcd_lock);

    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    if (!cmd) {
        SDL_LockMutex(lcd_lock);
        --lcd_blits_in_flight;
        SDL_UnlockMutex(lcd_lock);
        release_staging_busy(rows_tex);
        frame_done();
        return false;
    }
    // the rows shown, copied into a texture of their own (GPU to GPU), which the blit reads whole
    if (rows_tex) {
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureLocation from{};
        from.texture = src->tex, from.y = (uint32_t(row_off) + uint32_t(src->margin)) * uint32_t(src->scale);
        SDL_GPUTextureLocation to{};
        to.texture = rows_tex;
        SDL_CopyGPUTextureToTexture(copy, &from, &to, src->tw, src_th, 1, true);
        SDL_EndGPUCopyPass(copy);
    }
    SDL_GPUTexture *const shown = rows_tex ? rows_tex : src->tex;
    auto blit = [&](SDL_GPUTexture *from, SDL_GPUTexture *target) {
        SDL_GPUColorTargetInfo ct{};
        ct.texture = target;
        ct.load_op = SDL_GPU_LOADOP_DONT_CARE, ct.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, blit_pipeline);
        SDL_GPUTextureSamplerBinding b{from, (hs || vs) ? linear_clamp : nearest_clamp};
        SDL_BindGPUFragmentSamplers(pass, 0, &b, 1);
        BlitUniforms u{{float(w), float(h), float(src->tw), float(src_th)}, {int32_t(flags & 1), int32_t(hs), int32_t(vs), 0}};
        SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    };
    blit(shown, lcd_target);
    for (size_t m = 0; m < q_mid_tex.size(); m++)
        if (q_mid_tex[m]) blit(src->twins[m], q_mid_tex[m]);
    if (queue && q_slot_tex) blit(shown, q_slot_tex);
    submit(cmd);
    if (scr == ScreenKind::Bottom || (scr == ScreenKind::Top && !top_has_3d())) watch_picture(watches[scr == ScreenKind::Bottom], lcd_target, w, h); // (still counted in lcd_blits_in_flight)
    release_staging_busy(rows_tex); // (copied with cycling: its next use doesn't wait on this one)

    SDL_LockMutex(lcd_lock);
    --lcd_blits_in_flight;
    if (auto it = lcd.find(out); it != lcd.end() && it->second.tex[slot] == lcd_target) {
        it->second.solid_black[slot] = is_blank;
        it->second.latest = slot;
    }
    // (another thread may have dropped them meanwhile: invalidate)
    bool kept = queue && q_slot_tex && size_t(qslot) < q.tex.size() && q.tex[size_t(qslot)] == q_slot_tex;
    for (size_t m = 0; kept && m < qmids.size(); m++) kept = q_mid_tex[m] && q.tex[size_t(qmids[m])] == q_mid_tex[m];
    if (kept) {
        if (mid) interp_stats.mids += int(qmids.size());
        else if (!mo->moving) interp_stats.not_planned++;
        else if (!twin_live(src)) interp_stats.no_twin++;
        else interp_stats.cut++;
        q.solid_black[size_t(qslot)] = is_blank;
        for (int m : qmids) q.solid_black[size_t(m)] = is_blank;
        if (mo->clock.rate()) {
            const double now = mo->clock.now(SDL_GetTicksNS());
            if (!mo->moving) { // a frame every VBlank: shown at once
                q.add(qslot, int64_t(std::floor(now / mo->clock.step())));
            } else {
                int64_t tick = mo->between.first + mo->clock.came(now);
                for (int m : qmids) q.add(m, tick++);
                // (without in-between frames, the game's from the first on; else after them, until the
                // next frame's first)
                q.add(qslot, tick);
            }
        } else if (!mo->moving) { // a frame every VBlank: shown at the next one
            q.ready.clear(), q.depth = 1;
            q.ready.push_back({qslot, 0});
        } else {
            q.depth = 3;
            q.ready.push_back({mid ? qmids[0] : qslot, 0}); // no in-between frame: the game's, twice
            q.ready.push_back({qslot, 0});
        }
        q.last_push = vblanks.load(), q.addr = out;
    }
    SDL_UnlockMutex(lcd_lock);
    frame_done();
    if (top) finish_top_frame_timing(now_ns() - t0, src->scale, top_has_3d() || bottom_has_3d());
    return true;
}

void watch_screen(int screen, int width, int height, ScreenPlaces seen) {
    watches[screen].w = uint32_t(width), watches[screen].h = uint32_t(height), watches[screen].seen = seen;
}

void before_cpu_read(uint32_t addr, uint32_t size) {
    if (!ok.load(std::memory_order_acquire) || card_lost || !size) return;
    apply_pending_invalidations();
    uint32_t p = to_physical(addr);
    const uint64_t p_end = uint64_t(p) + size;
    // draws still in the batch are what the read wants, and a surface only counts as drawn once
    // they're sent: the Yo-kai Lens copies its view out right after drawing it, which otherwise
    // found the view untouched and read the (previous frame's) top screen around it instead
    auto overlaps = [&](const Surface *s) {
        return uint64_t(p) < uint64_t(s->addr) + s->bytes() && uint64_t(s->addr) < p_end;
    };
    if (std::any_of(batch.begin(), batch.end(), [&](const DrawRec &d) { return overlaps(d.color); })) flush();
    // A read of exactly one surface's buffer only needs that surface. The Yo-kai Lens draws its
    // small view at the top screen's own address and copies it out every frame; downloading the
    // whole (upscaled, widescreen) top screen along with it each time made the Lens crawl.
    bool exact = std::any_of(surfaces.begin(), surfaces.end(), [&](const std::unique_ptr<Surface> &s) {
        return !s->depth && s->drawn && s->addr == p && s->bytes() == size;
    });
    for (auto &s : surfaces) {
        if (s->depth || !s->drawn || !overlaps(s.get())) continue;
        if (exact && (s->addr != p || s->bytes() != size)) continue;
        if (!overwritten(s.get(), true)) download_surface(s.get());
    }
}

void invalidate(uint32_t addr, uint32_t size) {
    if (!ok.load(std::memory_order_acquire)) return;
    const uint32_t p = to_physical(addr);
    const uint64_t inv_end = uint64_t(addr) + size;
    SDL_LockMutex(lcd_lock);
    // Queue surface reload for the GX thread (avoids racing on `surfaces` / `list_hashes`).
    pending_invalidations.push_back({p, size});
    // Retire and drop any GPU LCD framebuffers written/freed on the CPU side so no VRAM leaks.
    for (auto it = lcd.begin(); it != lcd.end();) {
        if (it->first == addr || (size > 0 && it->first >= addr && uint64_t(it->first) < inv_end)) {
            for (auto *t : it->second.tex) retire_lcd_texture_locked(t);
            it = lcd.erase(it);
        } else {
            ++it;
        }
    }
    for (Motion &m : motion)
        if (m.queue.addr == addr || (size > 0 && m.queue.addr >= addr && uint64_t(m.queue.addr) < inv_end)) m.queue.reset();
    SDL_UnlockMutex(lcd_lock);
}

void vblank(uint64_t idle_ns) {
    const uint64_t count = ++vblanks;
    if (!ok.load(std::memory_order_acquire)) return;
    static const bool fixed_clock = std::getenv("YW2_FIXED_CLOCK") != nullptr; // speed does not count
    static Headroom headroom;
    if (fixed_clock) {
        room = Headroom::All;
    } else if (headroom.vblank(SDL_GetTicksNS(), idle_ns, interp_wanted.load(std::memory_order_acquire))) {
        static const char *const kNames[] = {"none", "one between two frames", "all those asked for"};
        LOG("[video] smooth 3D: the game waits %.0f%% of the time; in-between pictures: %s", headroom.share() * 100,
            kNames[headroom.level()]);
    }
    if (!fixed_clock) room = headroom.level();
    SDL_LockMutex(lcd_lock);
    bool moves = false;
    for (Motion &m : motion) {
        advance_queue(m);
        moves |= m.on && m.moving && count - m.queue.last_push < 8;
    }
    any_moving = moves;
    SDL_UnlockMutex(lcd_lock);
}

SDL_GPUTexture *screen_frame(int screen, int *width, int *height, bool *solid_black) {
    if (solid_black) *solid_black = false;
    if (!ok.load(std::memory_order_acquire)) return nullptr;
    SDL_LockMutex(lcd_lock);
    SDL_GPUTexture *t = nullptr;
    Motion &m = motion[screen & 1];
    Queue &q = m.queue;
    // only while the game's frames keep coming (not when it shows something drawn by the CPU)
    if (interp_wanted.load(std::memory_order_acquire) && q.latest >= 0 && vblanks.load() - q.last_push < 8) {
        t = q.tex[size_t(q.latest)], *width = q.w, *height = q.h;
        if (solid_black) *solid_black = q.solid_black[size_t(q.latest)];
    }
    q.shown = t != nullptr;
    SDL_UnlockMutex(lcd_lock);
    return t;
}

void drop_waiting_pictures(int screen) {
    if (!ok.load(std::memory_order_acquire)) return;
    SDL_LockMutex(lcd_lock);
    Queue &q = motion[screen & 1].queue;
    q.reset(), q.shown = false;
    SDL_UnlockMutex(lcd_lock);
}

SDL_GPUTexture *screen_frame_now(int screen, int *width, int *height, bool *solid_black) {
    if (!ok.load(std::memory_order_acquire) || !rate_shown.load(std::memory_order_acquire)) return nullptr;
    SDL_LockMutex(lcd_lock);
    SDL_GPUTexture *t = nullptr;
    Motion &m = motion[screen & 1];
    Queue &q = m.queue;
    if (m.clock.rate() && q.shown) {
        const bool any = q.go_to(m.clock.show(m.clock.now(SDL_GetTicksNS())));
        any ? interp_stats.shown++ : interp_stats.repeats++;
        if (q.latest >= 0) {
            t = q.tex[size_t(q.latest)], *width = q.w, *height = q.h;
            *solid_black = q.solid_black[size_t(q.latest)];
        }
    }
    SDL_UnlockMutex(lcd_lock);
    return t;
}

SDL_GPUTexture *lcd_frame(uint32_t addr, int *width, int *height, bool *solid_black) {
    if (solid_black) *solid_black = false;
    if (!ok.load(std::memory_order_acquire)) return nullptr;
    SDL_LockMutex(lcd_lock);
    SDL_GPUTexture *t = nullptr;
    auto it = lcd.find(addr);
    if (it != lcd.end() && it->second.latest >= 0) {
        t = it->second.tex[it->second.latest];
        *width = it->second.w, *height = it->second.h;
        if (solid_black) *solid_black = it->second.solid_black[it->second.latest];
    }
    SDL_UnlockMutex(lcd_lock);
    return t;
}

void take_retired_lcd_textures(std::vector<SDL_GPUTexture *> &out) {
    if (!ok.load(std::memory_order_acquire)) return;
    SDL_LockMutex(lcd_lock);
    if (lcd_blits_in_flight == 0 && !retired_lcd_textures.empty()) {
        out.insert(out.end(), retired_lcd_textures.begin(), retired_lcd_textures.end());
        retired_lcd_textures.clear();
    }
    SDL_UnlockMutex(lcd_lock);
}

void release_lcd_texture(SDL_GPUTexture *texture) {
    if (ok.load(std::memory_order_acquire) && dev && texture) SDL_ReleaseGPUTexture(dev, texture);
}

} // namespace pica::gpu

namespace pica {
void set_frame_interpolation(bool on) { gpu::interp_wanted.store(on, std::memory_order_release); }
void set_picture_rate(double rate) { gpu::rate_wanted.store(rate, std::memory_order_release); }
double picture_rate() { // (a screen the game no longer draws keeps its own)
    const double wanted = gpu::rate_wanted.load(std::memory_order_acquire);
    if (!gpu::interp_wanted.load(std::memory_order_acquire) || wanted < gpu::SmoothClock::kFrom) return 0;
    return std::min(wanted, gpu::rate_shown.load(std::memory_order_acquire));
}
bool pictures_move() { return gpu::any_moving.load(std::memory_order_acquire); }
bool toggle_texture_dump() {
    bool cur = gpu::dumping.load(std::memory_order_relaxed);
    while (!gpu::dumping.compare_exchange_weak(cur, !cur, std::memory_order_acq_rel)) {}
    return !cur;
}
} // namespace pica
