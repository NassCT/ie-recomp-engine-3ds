// Software rasterizer: clipping, triangle setup with 4-bit subpixel precision, texture units,
// the six-stage TEV color combiner, alpha/stencil/depth tests and blending, writing tiled
// pixels straight into the render target in guest memory.
//
// Fixed-point details (combiner and blend math in 8-bit integers, depth formats) follow the
// hardware as documented by 3dbrew and Citra. Fragment lighting is in lighting.cpp. Not yet
// implemented: procedural textures, shadow and cube textures, mipmapping, gas.
//
// Speed: all register state is decoded once per draw (begin_draw), textures are cached in
// linear RGBA8, no-op TEV stages are compacted, opaque pixels use early depth rejection, and
// a command list's draws are rasterized in parallel by a thread pool (controllable via
// YW2_3D_THREADS) over interleaved 8-row strips so every pixel sees its triangles in exact order.
#include "clean_pictures.h"
#include "internal.h"
#include "soft_shadows.h"
#include "pica.h"

#include "gpu/gpu.h"
#include "log.h"
#include "pool.h"
#include "simd4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <unordered_map>
#include <vector>

namespace pica {
namespace {

constexpr uint32_t TEV_STAGE[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};

// Morton bit-spread tables for x & 7 and y & 7 inside an 8x8 tile
constexpr uint32_t MORTON_X8[8] = {0, 1, 4, 5, 16, 17, 20, 21};
constexpr uint32_t MORTON_Y8[8] = {0, 2, 8, 10, 32, 34, 40, 42};

// exact floor(x / 255) for 0 <= x < 65535
inline int div255(int x) { return (x + 1 + (x >> 8)) >> 8; }

inline uint8_t comb_operands(uint8_t comb) {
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
}

enum class TevFast : uint8_t {
    General = 0,
    ModPrimTex0Rgba,
    ModPrimTex0RgbConstA,
    ModTex0ConstRgba,
    Tex0,
    Primary,
    Constant,
};

enum class BlendFast : uint8_t {
    General = 0,
    AlphaOverSrcA,          // RGB: ADD(SA, 1-SA), A: ADD(1, 0)
    AlphaOverStandard,      // RGB: ADD(SA, 1-SA), A: ADD(SA, 1-SA)
    AlphaOverKeepDstA,      // RGB: ADD(SA, 1-SA), A: ADD(0, 1)
    AlphaOverOneMinusSrcA,  // RGB: ADD(SA, 1-SA), A: ADD(1, 1-SA)
    AdditiveSrcAKeepDstA,   // RGB: ADD(SA, 1),    A: ADD(0, 1)
    MultiplyKeepDstA,       // RGB: ADD(0, S),     A: ADD(0, 1)
    LightenKeepDstA,        // RGB: ADD(D, 1),     A: ADD(0, 1)
};

struct TevStage {
    uint8_t csrc[3], cop[3], asrc[3], aop[3];
    uint8_t ccomb, acomb, cscale, ascale;
    uint8_t c_ops, a_ops;
    bool update_color, update_alpha;
    Rgba constant;
};

// per-draw state, latched from the registers by begin_draw
struct State {
    uint8_t *color = nullptr, *depth = nullptr;
    uint32_t width = 0, height = 0, color_format = 0, depth_format = 0, color_bpp = 0, depth_bpp = 0;
    Texture tex[3];
    bool sample_tex[3] = {};
    bool use_primary = true;
    bool tex2_uses_tex1 = false, tex0_projected = false;
    TevStage tev[6];
    int tev_count = 0;
    bool tev_reads[16] = {}; // the sources its stages read
    TevFast tev_fast = TevFast::General;
    Rgba tev_buffer_init{};
    bool wbuffer = false;
    bool lighting = false;
    bool fog = false, fog_flip = false;
    Rgba fog_color{};
    // output merger
    bool alpha_test = false;
    uint32_t alpha_func = 0, alpha_ref = 0;
    bool depth_test = false, depth_write = false;
    uint32_t depth_func = 0, depth_max = 0;
    bool stencil = false;
    uint32_t stencil_func = 0, stencil_ops = 0;
    uint8_t stencil_ref = 0, stencil_mask = 0, stencil_write = 0;
    bool early_stencil = false; // a pixel that fails the stencil or the depth test leaves nothing behind
    bool blend = false;
    bool fast_opaque = false;
    BlendFast blend_fast = BlendFast::General;
    // The other blends, when they are a sum that bytes can work out: two factors that make up 255, or one that is 0 or 255
    // (blend_term); false: pixel by pixel.
    bool blend_spans = false;
    uint32_t blend_cfg = 0, logic = 0;
    Rgba blend_const{};
    uint32_t write_mask = 0xF;
    // rasterizer
    uint32_t cull = 0, scissor = 0;
    int sx0 = 0, sy0 = 0, sx1 = 0, sy1 = 0;
    float half_w = 0, half_h = 0, vx = 0, vy = 0, depth_scale = 0, depth_offset = 0;
    bool wide = false;  // drawing into the enhanced shadow of a top- or bottom-screen target
    ScreenKind screen = ScreenKind::Unknown;
    float wide_k = 1.0f; // its width over the original visible width (for the wider 3D frustum)
    bool full_width = false; // wide, and drawn over the whole of the original width
    int scale = 1, margin = 0;
    uint32_t orig_height = 0, pad_y = 0;
    bool skip = true;
    uint32_t color_addr = 0, depth_addr = 0; // the game's target buffers (for batching)
    std::shared_ptr<const LightingState> light;
    std::shared_ptr<const std::array<uint32_t, 128>> fog_lut;
} cur; // the draw being set up

bool reference_raster = false; // set_reference_raster

inline uint8_t u8_of(float f) {
    return std::isfinite(f) ? uint8_t(std::clamp(f * 255.0f + 0.5f, 0.0f, 255.0f)) : uint8_t(0);
}

// ---- TEV combiner ----

struct Rgb {
    int r, g, b;
};

inline Rgb color_operand(Rgba c, uint32_t op) {
    if (op == 0) return {c.r, c.g, c.b};
    switch (op) {
    case 1: return {255 - c.r, 255 - c.g, 255 - c.b};
    case 2: return {c.a, c.a, c.a};
    case 3: return {255 - c.a, 255 - c.a, 255 - c.a};
    case 4: return {c.r, c.r, c.r};
    case 5: return {255 - c.r, 255 - c.r, 255 - c.r};
    case 8: return {c.g, c.g, c.g};
    case 9: return {255 - c.g, 255 - c.g, 255 - c.g};
    case 12: return {c.b, c.b, c.b};
    case 13: return {255 - c.b, 255 - c.b, 255 - c.b};
    default: return {c.r, c.g, c.b};
    }
}

inline int alpha_operand(Rgba c, uint32_t op) {
    if ((op & 7u) == 0) return c.a;
    switch (op & 7u) {
    case 1: return 255 - c.a;
    case 2: return c.r;
    case 3: return 255 - c.r;
    case 4: return c.g;
    case 5: return 255 - c.g;
    case 6: return c.b;
    default: return 255 - c.b;
    }
}

inline int combine(uint32_t op, int a, int b, int c) {
    switch (op) {
    case 0: return a;
    case 1: return div255(a * b);
    case 2: return std::min(a + b, 255);
    case 3: return std::clamp(a + b - 128, 0, 255);
    case 4: return div255(a * c + b * (255 - c));
    case 5: return std::max(a - b, 0);
    case 8: return std::min((a * b + 255 * c) / 255, 255);
    case 9: return div255(std::min(a + b, 255) * c);
    default: return a;
    }
}

inline int dot3(Rgb a, Rgb b) {
    int r = ((a.r * 2 - 255) * (b.r * 2 - 255) + 128) / 256 + ((a.g * 2 - 255) * (b.g * 2 - 255) + 128) / 256 +
            ((a.b * 2 - 255) * (b.b * 2 - 255) + 128) / 256;
    return std::clamp(r, 0, 255);
}

// source ids: 0 primary color, 1-2 fragment lighting, 3-5 textures 0-2, 0xD buffer,
// 0xE constant, 0xF previous; texture 3 (procedural) reads as zero until implemented
Rgba run_tev(const State &st, Rgba primary, Rgba frag_primary, Rgba frag_secondary, const Rgba tex[3]) {
    switch (st.tev_fast) {
    case TevFast::ModPrimTex0RgbConstA:
        return {uint8_t(div255(primary.r * tex[0].r)), uint8_t(div255(primary.g * tex[0].g)),
                uint8_t(div255(primary.b * tex[0].b)), st.tev[0].constant.a};
    case TevFast::ModPrimTex0Rgba:
        return {uint8_t(div255(primary.r * tex[0].r)), uint8_t(div255(primary.g * tex[0].g)),
                uint8_t(div255(primary.b * tex[0].b)), uint8_t(div255(primary.a * tex[0].a))};
    case TevFast::ModTex0ConstRgba: {
        const Rgba &k = st.tev[0].constant;
        return {uint8_t(div255(tex[0].r * k.r)), uint8_t(div255(tex[0].g * k.g)),
                uint8_t(div255(tex[0].b * k.b)), uint8_t(div255(tex[0].a * k.a))};
    }
    case TevFast::Tex0: return tex[0];
    case TevFast::Primary: return primary;
    case TevFast::Constant: return st.tev[0].constant;
    case TevFast::General: break;
    }

    Rgba src[16] = {};
    src[0x0] = primary;
    src[0x1] = frag_primary, src[0x2] = frag_secondary;
    src[0x3] = tex[0], src[0x4] = tex[1], src[0x5] = tex[2];
    Rgba next_buffer = st.tev_buffer_init;
    src[0xD] = st.tev_buffer_init;
    for (int i = 0; i < st.tev_count; i++) {
        const TevStage &s = st.tev[i];
        src[0xE] = s.constant;
        Rgb c[3] = {};
        int a[3] = {};
        for (int k = 0; k < s.c_ops; k++) c[k] = color_operand(src[s.csrc[k]], s.cop[k]);
        for (int k = 0; k < s.a_ops; k++) a[k] = alpha_operand(src[s.asrc[k]], s.aop[k]);
        Rgba out;
        if (s.ccomb == 6 || s.ccomb == 7) {
            int d = std::min(dot3(c[0], c[1]) << s.cscale, 255);
            out = {uint8_t(d), uint8_t(d), uint8_t(d), 0};
        } else {
            out.r = uint8_t(std::min(combine(s.ccomb, c[0].r, c[1].r, c[2].r) << s.cscale, 255));
            out.g = uint8_t(std::min(combine(s.ccomb, c[0].g, c[1].g, c[2].g) << s.cscale, 255));
            out.b = uint8_t(std::min(combine(s.ccomb, c[0].b, c[1].b, c[2].b) << s.cscale, 255));
        }
        out.a = s.ccomb == 7 ? out.r : uint8_t(std::min(combine(s.acomb, a[0], a[1], a[2]) << s.ascale, 255));
        src[0xF] = out;

        // the buffer source lags one stage behind the update, as on hardware
        src[0xD] = next_buffer;
        if (s.update_color) next_buffer.r = out.r, next_buffer.g = out.g, next_buffer.b = out.b;
        if (s.update_alpha) next_buffer.a = out.a;
    }
    return src[0xF];
}

// a stage that outputs the previous stage unchanged (including MODULATE(PREV, 0xFF))
bool is_identity_stage(const TevStage &s) {
    if (s.ccomb == 7 || s.cscale != 0 || s.ascale != 0) return false;
    const bool c_pass =
        (s.ccomb == 0 && s.csrc[0] == 0xF && s.cop[0] == 0) ||
        (s.ccomb == 1 && s.cop[0] == 0 && s.cop[1] == 0 && s.constant.r == 255 && s.constant.g == 255 &&
         s.constant.b == 255 && ((s.csrc[0] == 0xF && s.csrc[1] == 0xE) || (s.csrc[0] == 0xE && s.csrc[1] == 0xF)));
    const bool a_pass =
        (s.acomb == 0 && s.asrc[0] == 0xF && s.aop[0] == 0) ||
        (s.acomb == 1 && s.aop[0] == 0 && s.aop[1] == 0 && s.constant.a == 255 &&
         ((s.asrc[0] == 0xF && s.asrc[1] == 0xE) || (s.asrc[0] == 0xE && s.asrc[1] == 0xF)));
    return c_pass && a_pass;
}

// ---- output merger ----

inline bool test(uint32_t func, uint32_t a, uint32_t b) {
    switch (func & 7) {
    case 0: return false;
    case 1: return true;
    case 2: return a == b;
    case 3: return a != b;
    case 4: return a < b;
    case 5: return a <= b;
    case 6: return a > b;
    default: return a >= b;
    }
}

inline uint8_t stencil_op(uint32_t op, uint8_t old, uint8_t ref) {
    switch (op & 7) {
    case 0: return old;
    case 1: return 0;
    case 2: return ref;
    case 3: return old == 255 ? 255 : uint8_t(old + 1);
    case 4: return old == 0 ? 0 : uint8_t(old - 1);
    case 5: return uint8_t(~old);
    case 6: return uint8_t(old + 1);
    default: return uint8_t(old - 1);
    }
}

inline int blend_factor(uint32_t f, int channel, Rgba src, Rgba dst, Rgba constant) {
    auto ch = [channel](Rgba c) { return channel == 0 ? c.r : channel == 1 ? c.g : channel == 2 ? c.b : c.a; };
    switch (f & 0xF) {
    case 0: return 0;
    case 1: return 255;
    case 2: return ch(src);
    case 3: return 255 - ch(src);
    case 4: return ch(dst);
    case 5: return 255 - ch(dst);
    case 6: return src.a;
    case 7: return 255 - src.a;
    case 8: return dst.a;
    case 9: return 255 - dst.a;
    case 10: return ch(constant);
    case 11: return 255 - ch(constant);
    case 12: return constant.a;
    case 13: return 255 - constant.a;
    case 14: return channel == 3 ? 255 : std::min<int>(src.a, 255 - dst.a);
    default: return 255;
    }
}

inline uint8_t blend_channel(uint32_t eq, int s, int sf, int d, int df) {
    int r;
    switch (eq & 7) {
    case 1: r = (s * sf - d * df) / 255; break;
    case 2: r = (d * df - s * sf) / 255; break;
    case 3: r = std::min(s, d); break;
    case 4: r = std::max(s, d); break;
    default: r = (s * sf + d * df) / 255;
    }
    return uint8_t(std::clamp(r, 0, 255));
}

inline Rgba blend(const State &st, Rgba src, Rgba dst) {
    if (st.blend_fast != BlendFast::General) {
        const int sa = src.a;
        const int inv_sa = 255 - sa;
        switch (st.blend_fast) {
        case BlendFast::AlphaOverSrcA:
            return {uint8_t(div255(src.r * sa + dst.r * inv_sa)), uint8_t(div255(src.g * sa + dst.g * inv_sa)),
                    uint8_t(div255(src.b * sa + dst.b * inv_sa)), src.a};
        case BlendFast::AlphaOverStandard:
            return {uint8_t(div255(src.r * sa + dst.r * inv_sa)), uint8_t(div255(src.g * sa + dst.g * inv_sa)),
                    uint8_t(div255(src.b * sa + dst.b * inv_sa)), uint8_t(div255(sa * sa + dst.a * inv_sa))};
        case BlendFast::AlphaOverKeepDstA:
            return {uint8_t(div255(src.r * sa + dst.r * inv_sa)), uint8_t(div255(src.g * sa + dst.g * inv_sa)),
                    uint8_t(div255(src.b * sa + dst.b * inv_sa)), dst.a};
        case BlendFast::AlphaOverOneMinusSrcA:
            return {uint8_t(div255(src.r * sa + dst.r * inv_sa)), uint8_t(div255(src.g * sa + dst.g * inv_sa)),
                    uint8_t(div255(src.b * sa + dst.b * inv_sa)),
                    uint8_t(std::min(sa + div255(dst.a * inv_sa), 255))};
        case BlendFast::AdditiveSrcAKeepDstA:
            return {uint8_t(std::min(div255(src.r * sa) + dst.r, 255)),
                    uint8_t(std::min(div255(src.g * sa) + dst.g, 255)),
                    uint8_t(std::min(div255(src.b * sa) + dst.b, 255)), dst.a};
        case BlendFast::MultiplyKeepDstA:
            return {uint8_t(div255(src.r * dst.r)), uint8_t(div255(src.g * dst.g)), uint8_t(div255(src.b * dst.b)), dst.a};
        case BlendFast::LightenKeepDstA:
            return {uint8_t(std::min(div255(src.r * dst.r) + dst.r, 255)), uint8_t(std::min(div255(src.g * dst.g) + dst.g, 255)),
                    uint8_t(std::min(div255(src.b * dst.b) + dst.b, 255)), dst.a};
        case BlendFast::General: break;
        }
    }
    uint32_t cfg = st.blend_cfg;
    const Rgba &k = st.blend_const;
    uint32_t eq_rgb = cfg & 7, eq_a = (cfg >> 8) & 7;
    uint32_t sf_rgb = (cfg >> 16) & 0xF, df_rgb = (cfg >> 20) & 0xF, sf_a = (cfg >> 24) & 0xF, df_a = cfg >> 28;
    return {blend_channel(eq_rgb, src.r, blend_factor(sf_rgb, 0, src, dst, k), dst.r, blend_factor(df_rgb, 0, src, dst, k)),
            blend_channel(eq_rgb, src.g, blend_factor(sf_rgb, 1, src, dst, k), dst.g, blend_factor(df_rgb, 1, src, dst, k)),
            blend_channel(eq_rgb, src.b, blend_factor(sf_rgb, 2, src, dst, k), dst.b, blend_factor(df_rgb, 2, src, dst, k)),
            blend_channel(eq_a, src.a, blend_factor(sf_a, 3, src, dst, k), dst.a, blend_factor(df_a, 3, src, dst, k))};
}

inline uint8_t logic_op(uint32_t op, uint8_t s, uint8_t d) {
    switch (op & 0xF) {
    case 0: return 0;
    case 1: return s & d;
    case 2: return s & ~d;
    case 3: return s;
    case 4: return 255;
    case 5: return ~s;
    case 6: return d;
    case 7: return ~d;
    case 8: return ~(s & d);
    case 9: return s | d;
    case 10: return ~(s | d);
    case 11: return s ^ d;
    case 12: return ~(s ^ d);
    case 13: return ~s & d;
    case 14: return s | ~d;
    default: return ~s | d;
    }
}

// ---- triangle setup and scan conversion ----

struct ScreenVertex {
    float x, y, z, inv_w;
    // perspective-divided attributes: color rgba, tex0 uv, tex1 uv, tex2 uv, tex0 w,
    // normal quaternion xyzw, view xyz
    float attr[18];
};
constexpr int ATTR_COUNT = 18;

// where the vertex is; `carry` gives it the rest, which a triangle turned away does not need
void project(const Vertex &v, ScreenVertex &s) {
    const float inv_w = 1.0f / v.a[POS + 3];
    s.x = (v.a[POS] * inv_w + 1.0f) * cur.half_w + cur.vx;
    s.y = (v.a[POS + 1] * inv_w + 1.0f) * cur.half_h + cur.vy;
    s.z = cur.depth_offset + v.a[POS + 2] * inv_w * cur.depth_scale;
    s.inv_w = inv_w;
}

void carry(const Vertex &v, ScreenVertex &s) {
    static constexpr int SRC[ATTR_COUNT] = {COLOR, COLOR + 1, COLOR + 2, COLOR + 3, TEX0, TEX0 + 1, TEX1,
                                            TEX1 + 1, TEX2, TEX2 + 1, TEX0_W, QUAT, QUAT + 1, QUAT + 2,
                                            QUAT + 3, VIEW, VIEW + 1, VIEW + 2};
    for (int i = 0; i < ATTR_COUNT; i++) s.attr[i] = v.a[SRC[i]] * s.inv_w;
}

inline void write_depth_val(const State &st, uint8_t *dp, uint32_t z) {
    if (st.depth_format == 0) {
        store16(dp, z);
    } else {
        dp[0] = uint8_t(z), dp[1] = uint8_t(z >> 8), dp[2] = uint8_t(z >> 16);
    }
}

inline void write_color_pixel(const State &st, uint32_t index, Rgba color) {
    if (!st.color) return;
    uint8_t *cp = st.color + index * st.color_bpp;
    if (st.fast_opaque) {
        fb_encode(st.color_format, color, cp);
        return;
    }
    const uint32_t wm = st.write_mask;
    Rgba dst = fb_decode(st.color_format, cp);
    Rgba out;
    if (st.blend) {
        out = blend(st, color, dst);
    } else {
        uint32_t op = st.logic;
        out = op == 3 ? color
                      : Rgba{logic_op(op, color.r, dst.r), logic_op(op, color.g, dst.g), logic_op(op, color.b, dst.b),
                             logic_op(op, color.a, dst.a)};
    }
    if (wm != 0xF) {
        if (!(wm & 1)) out.r = dst.r;
        if (!(wm & 2)) out.g = dst.g;
        if (!(wm & 4)) out.b = dst.b;
        if (!(wm & 8)) out.a = dst.a;
    }
    fb_encode(st.color_format, out, cp);
}

// The stencil test, then the depth test, and what they leave in the depth buffer; whether the color is written.
bool stencil_pass(const State &st, uint8_t *dp, uint32_t z) {
    const uint32_t stored = st.depth_format == 0 ? load16(dp) : dp[0] | (dp[1] << 8) | (dp[2] << 16);
    const uint8_t stencil = st.depth_format == 3 ? dp[3] : 0;
    auto update_stencil = [&](uint32_t op) {
        uint8_t n = stencil_op(op, stencil, st.stencil_ref);
        dp[3] = uint8_t((stencil & ~st.stencil_write) | (n & st.stencil_write));
    };
    if (st.stencil && !test(st.stencil_func, st.stencil_ref & st.stencil_mask, stencil & st.stencil_mask)) {
        update_stencil(st.stencil_ops);
        return false;
    }
    if (st.depth_test && !test(st.depth_func, z, stored)) {
        if (st.stencil) update_stencil(st.stencil_ops >> 4);
        return false;
    }
    if (st.depth_write) write_depth_val(st, dp, z);
    if (st.stencil) update_stencil(st.stencil_ops >> 8);
    return true;
}

// One pixel, step by step: what a span (below) must give for each of its pixels. Only the tests draw with it.
void shade_pixel(const State &st, uint32_t index, const ScreenVertex &v0, const ScreenVertex &v1, const ScreenVertex &v2,
                 float b0, float b1, float b2) {
    // depth: z/w is linear in screen space; W-buffering multiplies it back by w
    const float inv_w = b0 * v0.inv_w + b1 * v1.inv_w + b2 * v2.inv_w;
    const float w = (std::isfinite(inv_w) && inv_w != 0.0f) ? (1.0f / inv_w) : 0.0f;
    float depth = b0 * v0.z + b1 * v1.z + b2 * v2.z;
    if (st.wbuffer) depth *= w;
    depth = std::isfinite(depth) ? std::clamp(depth, 0.0f, 1.0f) : 0.0f;

    // Early depth rejection (100% bit-exact whenever stencil is off: failing depth never writes
    // depth or color regardless of alpha test, so we can skip texturing/lighting/TEV/fog).
    uint8_t *dp = nullptr;
    uint32_t z = 0;
    const bool early_depth = st.depth && !st.stencil;
    if (early_depth) {
        dp = st.depth + index * st.depth_bpp;
        z = uint32_t(depth * float(st.depth_max));
        if (st.depth_test) {
            const uint32_t stored = st.depth_format == 0 ? load16(dp) : dp[0] | (dp[1] << 8) | (dp[2] << 16);
            if (!test(st.depth_func, z, stored)) return;
        }
    }

    auto attr = [&](int i) { return (b0 * v0.attr[i] + b1 * v1.attr[i] + b2 * v2.attr[i]) * w; };
    Rgba primary{};
    if (st.use_primary) primary = {u8_of(attr(0)), u8_of(attr(1)), u8_of(attr(2)), u8_of(attr(3))};
    Rgba tex[3] = {};
    if (st.sample_tex[0]) {
        float u = attr(4), v = attr(5);
        if (st.tex0_projected) {
            float q = attr(10);
            if (q != 0.0f) u /= q, v /= q;
        }
        tex[0] = sample_texture_cached(st.tex[0], u, v);
    }
    if (st.sample_tex[1]) tex[1] = sample_texture_cached(st.tex[1], attr(6), attr(7));
    if (st.sample_tex[2])
        tex[2] = st.tex2_uses_tex1 ? sample_texture_cached(st.tex[2], attr(6), attr(7))
                                   : sample_texture_cached(st.tex[2], attr(8), attr(9));
    Rgba frag_primary{}, frag_secondary{};
    if (st.lighting) {
        float quat[4] = {attr(11), attr(12), attr(13), attr(14)}, view[3] = {attr(15), attr(16), attr(17)};
        Rgba all_tex[4] = {tex[0], tex[1], tex[2], {}};
        fragment_lighting(*st.light, quat, view, all_tex, frag_primary, frag_secondary);
    }
    Rgba color = run_tev(st, primary, frag_primary, frag_secondary, tex);

    if (st.fog && st.fog_lut) {
        float fog_index = (st.fog_flip ? 1.0f - depth : depth) * 128.0f;
        float i = std::isfinite(fog_index) ? std::clamp(std::floor(fog_index), 0.0f, 127.0f) : 0.0f;
        int idx = std::clamp(int(i), 0, 127);
        uint32_t e = (*st.fog_lut)[size_t(idx)];
        float diff = float(int32_t(e << 19) >> 19) / 2047.0f;
        float raw_f = float((e >> 13) & 0x7FF) / 2047.0f + diff * (fog_index - i);
        float f = std::isfinite(raw_f) ? std::clamp(raw_f, 0.0f, 1.0f) : 0.0f;
        color.r = uint8_t(f * color.r + (1.0f - f) * st.fog_color.r);
        color.g = uint8_t(f * color.g + (1.0f - f) * st.fog_color.g);
        color.b = uint8_t(f * color.b + (1.0f - f) * st.fog_color.b);
    }

    if (st.alpha_test && !test(st.alpha_func, color.a, st.alpha_ref)) return;

    // stencil and depth
    if (early_depth) {
        if (st.depth_write) write_depth_val(st, dp, z);
    } else if (st.depth) {
        if (!stencil_pass(st, st.depth + index * st.depth_bpp, uint32_t(depth * float(st.depth_max)))) return;
    }

    write_color_pixel(st, index, color);
}

// a triangle ready for scan conversion: counter-clockwise, in 4-bit fixed point with precomputed edges
struct Triangle {
    ScreenVertex v[3];
    int64_t e_a[3], e_b[3], e_c[3], e_bias[3];
    int64_t e_a16[3], e_b16[3];
    float inv_area;
    bool small; // the edge values inside it fit 32 bits
    bool flat;  // of one color, `color` at each pixel
    Rgba color;
    int minx, maxx, miny, maxy;
    Triangle() {} // filled by setup: the vector writes no zeros first
};

std::vector<Triangle> triangles; // of the draws waiting (batch), then of the one being set up
size_t triangles_drawn = 0;      // where that one's start

// draws waiting to be rasterized together (one command list's worth): each keeps its state
struct Draw {
    State st;
    size_t first, last; // its triangles
    const Triangle *begin() const { return triangles.data() + first; }
    const Triangle *end() const { return triangles.data() + last; }
};
std::vector<Draw> batch;
int64_t batch_pixels = 0;

// The color of a triangle whose vertices have the same one. The pixels' is worked out from weights and a perspective divide,
// off by some millionths: too little to change the byte (u8_of) unless the color is almost halfway between two.
bool flat_color(const Vertex &a, const Vertex &b, const Vertex &c, Rgba &color) {
    if (std::memcmp(&a.a[COLOR], &b.a[COLOR], 4 * sizeof(float)) != 0 ||
        std::memcmp(&a.a[COLOR], &c.a[COLOR], 4 * sizeof(float)) != 0)
        return false;
    for (int i = 0; i < 4; i++) {
        const float f = a.a[COLOR + i] * 255.0f;
        if (!(f >= 0.0f && f <= 255.0f) || std::fabs(f - std::floor(f) - 0.5f) < 0.01f) return false;
    }
    color = {u8_of(a.a[COLOR]), u8_of(a.a[COLOR + 1]), u8_of(a.a[COLOR + 2]), u8_of(a.a[COLOR + 3])};
    return true;
}

// The fades of IE3 stay over both screens when nothing fades, with an alpha of 0: every pixel goes through the texture and
// the combiner for the alpha test to throw it away, before the depth, the stencil and the color. Half the pixels of a match.
bool draws_nothing(const Triangle &t) {
    return t.flat && t.color.a == 0 && cur.tev_fast == TevFast::ModPrimTex0Rgba && cur.alpha_test &&
           !test(cur.alpha_func, 0, cur.alpha_ref) && !reference_raster;
}

// The corners without their attributes (draw_triangle puts them in); nothing for a triangle turned away, empty or off the picture.
Triangle *setup(const ScreenVertex &a, const ScreenVertex &b, const ScreenVertex &c, bool &swapped) {
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y) ||
        !std::isfinite(c.x) || !std::isfinite(c.y))
        return nullptr;
    auto fx = [](float v) { return int64_t(std::lround(std::clamp(v, -32768.0f, 32768.0f) * 16.0f)); };
    int64_t x[3] = {fx(a.x), fx(b.x), fx(c.x)};
    int64_t y[3] = {fx(a.y), fx(b.y), fx(c.y)};
    int64_t area = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
    // mode 1 keeps clockwise triangles, mode 2 counter-clockwise (y up)
    if ((cur.cull == 1 && area >= 0) || (cur.cull == 2 && area <= 0) || area == 0) return nullptr;
    swapped = area < 0;
    if (swapped) { // make the winding counter-clockwise
        std::swap(x[1], x[2]), std::swap(y[1], y[2]);
        area = -area;
    }
    int minx = std::max(int(std::min({x[0], x[1], x[2]}) >> 4), 0);
    int miny = std::max(int(std::min({y[0], y[1], y[2]}) >> 4), 0);
    int maxx = std::min(int((std::max({x[0], x[1], x[2]}) + 15) >> 4), int(cur.width) - 1);
    int maxy = std::min(int((std::max({y[0], y[1], y[2]}) + 15) >> 4), int(cur.height) - 1);
    if (cur.scissor == 3) {
        minx = std::max(minx, cur.sx0), miny = std::max(miny, cur.sy0);
        maxx = std::min(maxx, cur.sx1), maxy = std::min(maxy, cur.sy1);
    }
    if (minx > maxx || miny > maxy) return nullptr;
    Triangle &t = triangles.emplace_back();
    t.minx = minx, t.maxx = maxx, t.miny = miny, t.maxy = maxy;

    // edge i is opposite vertex i; the tie rule draws shared edges once. A pixel centre exactly on an edge goes to the
    // side the console gives it: compared with captures of the console
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        int64_t dx = x[k] - x[j], dy = y[k] - y[j];
        t.e_a[i] = -dy;
        t.e_b[i] = dx;
        t.e_c[i] = dy * x[j] - dx * y[j];
        t.e_bias[i] = (dy < 0 || (dy == 0 && dx > 0)) ? 0 : -1;
        t.e_a16[i] = t.e_a[i] * 16;
        t.e_b16[i] = t.e_b[i] * 16;
    }
    t.inv_area = 1.0f / float(area);
    t.small = area <= INT32_MAX;
    return &t;
}

// Computes exact covered [dx_lo, dx_hi] relative to t.minx on a scanline from the 3 edge equations.
inline bool clip_scanline_span(int64_t row_w0, int64_t row_w1, int64_t row_w2, const Triangle &t, int64_t &dx_lo,
                               int64_t &dx_hi) {
    dx_lo = 0;
    dx_hi = int64_t(t.maxx - t.minx);
    const int64_t rw[3] = {row_w0, row_w1, row_w2};
    for (int i = 0; i < 3; ++i) {
        const int64_t val = rw[i] + t.e_bias[i];
        const int64_t step = t.e_a16[i];
        if (step == 0) {
            if (val < 0) return false;
        } else if (step > 0) {
            if (val < 0) {
                const int64_t need = (-val + step - 1) / step;
                if (need > dx_lo) dx_lo = need;
            }
        } else {
            if (val < 0) return false;
            const int64_t max_dx = val / (-step);
            if (max_dx < dx_hi) dx_hi = max_dx;
        }
    }
    return dx_lo <= dx_hi;
}

// ---- spans: the pixels of one triangle on one row, a few at a time ----
//
// The same steps as shade_pixel, each done for all the pixels of the span before the next one: weights and depth,
// the depth test (what fails goes no further), attributes, textures, lighting, combiner, fog, output. The arithmetic
// is the same operations in the same order, four pixels or sixteen bytes at a time (simd4.h), so the bytes written
// are the same; test_raster_spans compares the two on random draws.

constexpr int SPAN = 32; // pixels at a time, a multiple of 4

using simd::B16;
using simd::F4;
using simd::I4;

template <class T> struct alignas(16) Lane {
    T v[SPAN];
    T &operator[](int i) { return v[i]; }
    const T &operator[](int i) const { return v[i]; }
};
using Pixels = Lane<Rgba>;

inline uint32_t load32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

inline uint32_t load_depth(uint32_t format, const uint8_t *p) {
    return format == 0 ? load16(p) : format == 3 ? load32(p) & 0xFFFFFFu : p[0] | (p[1] << 8) | (uint32_t(p[2]) << 16);
}

struct Weights {
    const Triangle &t;
    int n;
    Lane<float> b[3], w; // barycentric weights; the perspective divide

    // the attribute the three vertices hold in `at`, at each pixel
    template <class At> F4 plain(int i, At &&at) const {
        using namespace simd;
        return load(&b[0].v[i]) * splat(at(t.v[0])) + load(&b[1].v[i]) * splat(at(t.v[1])) +
               load(&b[2].v[i]) * splat(at(t.v[2]));
    }
    F4 attribute(int i, int k) const {
        return plain(i, [k](const ScreenVertex &v) { return v.attr[k]; }) * simd::load(&w.v[i]);
    }
    void attribute(int k, Lane<float> &out) const {
        for (int i = 0; i < n; i += 4) simd::store(&out.v[i], attribute(i, k));
    }
    void divide() {
        using namespace simd;
        for (int i = 0; i < n; i += 4) {
            const F4 inv_w = plain(i, [](const ScreenVertex &v) { return v.inv_w; });
            store(&w.v[i], if_finite(inv_w, if_nonzero(inv_w, splat(1.0f) / inv_w)));
        }
    }
    void keep(const Lane<uint8_t> &which, int count) { // only these pixels go on
        for (auto &lane : b)
            for (int i = 0; i < count; i++) lane[i] = lane[which[i]];
        n = count;
    }
};

inline I4 color_byte(F4 f) { // u8_of
    using namespace simd;
    return truncate(if_finite(f, least(most(f * splat(255.0f) + splat(0.5f), splat(0.0f)), splat(255.0f))));
}

inline Rgba texel(const Texture &t, int x, int y) {
    if (uint32_t(x) < t.width && uint32_t(y) < t.height) return t.decoded[size_t(y) * t.width + size_t(x)];
    const int w = int(t.width), h = int(t.height);
    if ((t.border_s && (x < 0 || x >= w)) || (t.border_t && (y < 0 || y >= h))) return t.border;
    return t.decoded[size_t(wrap_coord_fast(y, h, t.wrap_t, t.pow2_h)) * t.width +
                     size_t(wrap_coord_fast(x, w, t.wrap_s, t.pow2_w))];
}

// sample_texture_cached at each pixel; `ku` and `kv`: the attributes of the coordinates, `kq` their divisor or -1
void sample_span(const Texture &t, bool linear, const Weights &px, int ku, int kv, int kq, Pixels &out) {
    using namespace simd;
    constexpr int32_t NOWHERE = INT32_MIN; // a coordinate that is not finite: transparent black
    Lane<int32_t> x, y, fx, fy;
    const F4 width = splat(float(t.width)), height = splat(float(t.height));
    const F4 low = splat(-1e6f), high = splat(1e6f), half = splat(TEXEL_CENTRE), steps = splat(256.0f);
    if (!t.decoded || kq >= 0) { // rare: a texture outside the cache, or projected
        Lane<float> u, v, q;
        px.attribute(ku, u), px.attribute(kv, v);
        if (kq >= 0) px.attribute(kq, q);
        for (int i = 0; i < px.n; i++) {
            if (kq >= 0 && q[i] != 0.0f) u[i] /= q[i], v[i] /= q[i];
            out[i] = sample_texture_cached(t, u[i], v[i]);
        }
        return;
    }
    for (int i = 0; i < px.n; i += 4) {
        F4 s = px.attribute(i, ku) * width, r = px.attribute(i, kv) * height;
        const F4 s0 = s, r0 = r;
        s = least(most(s, low), high), r = least(most(r, low), high);
        if (linear) s = s - half, r = r - half;
        const I4 xi = floor_i(s), yi = floor_i(r);
        store(&x.v[i], if_finite2(s0, r0, xi, splat(NOWHERE)));
        store(&y.v[i], yi);
        if (linear) {
            store(&fx.v[i], truncate((s - to_float(xi)) * steps));
            store(&fy.v[i], truncate((r - to_float(yi)) * steps));
        }
    }
    if (!linear) {
        for (int i = 0; i < px.n; i++) out[i] = x[i] == NOWHERE ? Rgba{} : texel(t, x[i], y[i]);
        return;
    }
    const int w = int(t.width), h = int(t.height);
    for (int i = 0; i < px.n; i++) {
        if (x[i] == NOWHERE) {
            out[i] = {};
            continue;
        }
        if (x[i] >= 0 && x[i] + 1 < w && y[i] >= 0 && y[i] + 1 < h) {
            const Rgba *row = t.decoded + size_t(y[i]) * t.width + size_t(x[i]);
            mix_four(row, row + t.width, fx[i], fy[i], &out[i]);
        } else {
            const Rgba row[2] = {texel(t, x[i], y[i]), texel(t, x[i] + 1, y[i])};
            const Rgba under[2] = {texel(t, x[i], y[i] + 1), texel(t, x[i] + 1, y[i] + 1)};
            mix_four(row, under, fx[i], fy[i], &out[i]);
        }
    }
}

inline uint32_t word_of(Rgba c) { return c.r | (c.g << 8) | (c.b << 16) | (uint32_t(c.a) << 24); }
constexpr uint32_t ALPHA_BYTES = 0xFF000000u;

inline B16 color_operand(B16 v, uint32_t op) {
    using namespace simd;
    switch (op) {
    case 1: return invert(v);
    case 2: return spread<3>(v);
    case 3: return invert(spread<3>(v));
    case 4: return spread<0>(v);
    case 5: return invert(spread<0>(v));
    case 8: return spread<1>(v);
    case 9: return invert(spread<1>(v));
    case 12: return spread<2>(v);
    case 13: return invert(spread<2>(v));
    default: return v;
    }
}

inline B16 alpha_operand(B16 v, uint32_t op) { // in the alpha byte; the others mean nothing
    using namespace simd;
    switch (op & 7u) {
    case 0: return v;
    case 1: return invert(v);
    case 2: return spread<0>(v);
    case 3: return invert(spread<0>(v));
    case 4: return spread<1>(v);
    case 5: return invert(spread<1>(v));
    case 6: return spread<2>(v);
    default: return invert(spread<2>(v));
    }
}

inline B16 combine(uint32_t op, uint32_t scale, const B16 v[3]) {
    using namespace simd;
    B16 r = v[0];
    switch (op) {
    case 1: r = mul255(v[0], v[1]); break;
    case 2: r = add_sat(v[0], v[1]); break;
    case 3: r = add_signed(v[0], v[1]); break;
    case 4: r = mix255(v[0], v[1], v[2]); break;
    case 5: r = sub_sat(v[0], v[1]); break;
    case 8: r = add_sat(mul255(v[0], v[1]), v[2]); break;
    case 9: r = mul255(add_sat(v[0], v[1]), v[2]); break;
    default: break;
    }
    for (; scale; scale--) r = add_sat(r, r);
    return r;
}

// run_tev at each pixel; `tex` and the lighting colors are only read when a stage uses them
void tev_span(const State &st, int n, const Pixels &primary, const Pixels *light, const Pixels tex[3], Pixels &out) {
    using namespace simd;
    const B16 alpha = splat_word(ALPHA_BYTES);
    if (st.tev_fast == TevFast::ModPrimTex0Rgba && st.sample_tex[0]) {
        for (int i = 0; i < n; i += 4) store_bytes(&out[i], mul255(load_bytes(&primary[i]), load_bytes(&tex[0][i])));
        return;
    }
    const Pixels *source[6] = {st.tev_reads[0] ? &primary : nullptr,
                               light ? &light[0] : nullptr,
                               light ? &light[1] : nullptr,
                               st.sample_tex[0] ? &tex[0] : nullptr,
                               st.sample_tex[1] ? &tex[1] : nullptr,
                               st.sample_tex[2] ? &tex[2] : nullptr};
    for (int i = 0; i < n; i += 4) {
        B16 src[16];
        for (auto &v : src) v = splat_word(0);
        for (int k = 0; k < 6; k++)
            if (source[k]) src[k] = load_bytes(&(*source[k])[i]);
        B16 next_buffer = splat_word(word_of(st.tev_buffer_init));
        src[0xD] = next_buffer;
        for (int j = 0; j < st.tev_count; j++) {
            const TevStage &s = st.tev[j];
            src[0xE] = splat_word(word_of(s.constant));
            B16 c[3], a[3], r;
            for (int k = 0; k < s.c_ops; k++) c[k] = color_operand(src[s.csrc[k]], s.cop[k]);
            for (int k = 0; k < s.a_ops; k++) a[k] = alpha_operand(src[s.asrc[k]], s.aop[k]);
            if (s.ccomb == 6 || s.ccomb == 7) {
                Rgba p[4], q[4], d[4];
                store_bytes(p, c[0]), store_bytes(q, c[1]);
                for (int k = 0; k < 4; k++) {
                    const uint8_t v = uint8_t(std::min(
                        dot3(Rgb{p[k].r, p[k].g, p[k].b}, Rgb{q[k].r, q[k].g, q[k].b}) << s.cscale, 255));
                    d[k] = {v, v, v, v};
                }
                r = load_bytes(d);
                if (s.ccomb == 6) r = choose(alpha, combine(s.acomb, s.ascale, a), r);
            } else if (s.ccomb == s.acomb && s.cscale == s.ascale) { // the four bytes at once
                for (int k = 0; k < s.c_ops; k++) c[k] = choose(alpha, a[k], c[k]);
                r = combine(s.ccomb, s.cscale, c);
            } else {
                r = choose(alpha, combine(s.acomb, s.ascale, a), combine(s.ccomb, s.cscale, c));
            }
            src[0xF] = r;
            src[0xD] = next_buffer;
            if (s.update_color) next_buffer = choose(alpha, next_buffer, r);
            if (s.update_alpha) next_buffer = choose(alpha, r, next_buffer);
        }
        store_bytes(&out[i], src[0xF]);
    }
}

inline B16 blend_factor(uint32_t f, B16 s, B16 d, B16 constant) {
    using namespace simd;
    switch (f) {
    case 0: return splat_word(0);
    case 2: return s;
    case 3: return invert(s);
    case 4: return d;
    case 5: return invert(d);
    case 6: return spread<3>(s);
    case 7: return invert(spread<3>(s));
    case 8: return spread<3>(d);
    case 9: return invert(spread<3>(d));
    case 10: return constant;
    case 11: return invert(constant);
    case 12: return spread<3>(constant);
    case 13: return invert(spread<3>(constant));
    default: return splat_word(~0u);
    }
}

// Two factors, one after the other and the first even: x and 255 - x.
constexpr bool opposite(uint32_t factors) { return (factors >> 4) == (factors & 0xF) + 1 && !(factors & 1) && (factors & 0xF) != 14; }
constexpr bool blend_in_spans(uint32_t factors) { // the source's in the low four bits, the target's above
    const uint32_t sf = factors & 0xF, df = factors >> 4;
    return sf != 14 && df != 14 && (sf < 2 || df < 2 || opposite(factors));
}
// (s * its factor + d * its own) / 255: with a factor of 0 or 255, the same as the sum of the two, each divided
inline B16 blend_term(uint32_t factors, B16 s, B16 d, B16 constant) {
    using namespace simd;
    const uint32_t sf = factors & 0xF, df = factors >> 4;
    const B16 f = blend_factor(sf, s, d, constant);
    if (df >= 2 && opposite(factors)) return mix255(s, d, f);
    const B16 from = sf == 0 ? f : sf == 1 ? s : mul255(s, f);
    if (df == 0) return from;
    return add_sat(from, df == 1 ? d : mul255(d, blend_factor(df, s, d, constant)));
}

// what write_color_pixel puts in the target, from the colors (`c`, changed) and what is there (`dst`)
void merge_span(const State &st, int n, Pixels &c, const Pixels &dst) {
    using namespace simd;
    const B16 alpha = splat_word(ALPHA_BYTES);
    if (st.blend && st.blend_fast == BlendFast::General && st.blend_spans) {
        const uint32_t cfg = st.blend_cfg, rgb = (cfg >> 16) & 0xFF, a = cfg >> 24;
        const B16 constant = splat_word(word_of(st.blend_const));
        for (int i = 0; i < n; i += 4) {
            const B16 s = load_bytes(&c[i]), d = load_bytes(&dst[i]), r = blend_term(rgb, s, d, constant);
            store_bytes(&c[i], rgb == a ? r : choose(alpha, blend_term(a, s, d, constant), r));
        }
    } else if (st.blend && st.blend_fast == BlendFast::General) {
        for (int i = 0; i < n; i++) c[i] = blend(st, c[i], dst[i]);
    } else if (st.blend) {
        for (int i = 0; i < n; i += 4) {
            const B16 s = load_bytes(&c[i]), d = load_bytes(&dst[i]), sa = spread<3>(s);
            B16 r;
            if (st.blend_fast == BlendFast::AdditiveSrcAKeepDstA) r = add_sat(mul255(s, sa), d);
            else if (st.blend_fast == BlendFast::MultiplyKeepDstA) r = mul255(s, d);
            else if (st.blend_fast == BlendFast::LightenKeepDstA) r = add_sat(mul255(s, d), d);
            else r = mix255(s, d, sa);
            switch (st.blend_fast) {
            case BlendFast::AlphaOverSrcA: r = choose(alpha, s, r); break;
            case BlendFast::AlphaOverKeepDstA:
            case BlendFast::MultiplyKeepDstA:
            case BlendFast::LightenKeepDstA:
            case BlendFast::AdditiveSrcAKeepDstA: r = choose(alpha, d, r); break;
            case BlendFast::AlphaOverOneMinusSrcA: r = choose(alpha, add_sat(s, mul255(d, invert(sa))), r); break;
            default: break;
            }
            store_bytes(&c[i], r);
        }
    } else if (st.logic != 3) {
        for (int i = 0; i < n; i++)
            c[i] = {logic_op(st.logic, c[i].r, dst[i].r), logic_op(st.logic, c[i].g, dst[i].g),
                    logic_op(st.logic, c[i].b, dst[i].b), logic_op(st.logic, c[i].a, dst[i].a)};
    }
    if (st.write_mask != 0xF) {
        uint32_t written = 0;
        for (int k = 0; k < 4; k++)
            if (st.write_mask & (1u << k)) written |= 0xFFu << (8 * k);
        for (int i = 0; i < n; i += 4)
            store_bytes(&c[i], choose(splat_word(written), load_bytes(&c[i]), load_bytes(&dst[i])));
    }
}

// The depths are between 0 and 1 here.
void fog_span(const State &st, int n, const Lane<float> &depth, Pixels &color) {
    using namespace simd;
    Lane<float> base, step;
    Lane<int32_t> at;
    const F4 one = splat(1.0f), last = splat(127.0f), whole = splat(2047.0f);
    for (int k = 0; k < n; k += 4) {
        const F4 d = simd::load(&depth.v[k]);
        store(&at.v[k], truncate(least((st.fog_flip ? one - d : d) * splat(128.0f), last)));
    }
    for (int k = 0; k < n; k++) {
        const uint32_t e = (*st.fog_lut)[size_t(at[k])];
        step[k] = float(int32_t(e << 19) >> 19), base[k] = float((e >> 13) & 0x7FF);
    }
    const F4 r = splat(float(st.fog_color.r)), g = splat(float(st.fog_color.g)), b = splat(float(st.fog_color.b));
    for (int k = 0; k < n; k += 4) {
        const F4 d = simd::load(&depth.v[k]), x = (st.fog_flip ? one - d : d) * splat(128.0f);
        const F4 raw = simd::load(&base.v[k]) / whole + simd::load(&step.v[k]) / whole * (x - to_float(simd::load(&at.v[k])));
        const F4 f = least(most(raw, splat(0.0f)), one), left = one - f;
        const B16 c = load_bytes(&color[k]);
        const auto mixed = [&](I4 from, F4 to) { return truncate(f * to_float(from) + left * to); };
        store_bytes(&color[k], pack_rgba(mixed(channel<0>(c), r), mixed(channel<1>(c), g), mixed(channel<2>(c), b), channel<3>(c)));
    }
}

// `n` pixels (SPAN at most) from column `x`, whose edge values start at w0, w1, w2
void shade_span(const State &st, const Triangle &t, uint32_t row_base, int x, int n, int64_t w0, int64_t w1, int64_t w2) {
    using namespace simd;
    Weights px{t, n, {}, {}};
    const int64_t start[3] = {w0, w1, w2};
    for (int k = 0; k < 3; k++) {
        const int64_t step = t.e_a16[k];
        if (t.small) {
            int32_t first[4];
            for (int i = 0; i < 4; i++) first[i] = int32_t(uint32_t(uint64_t(start[k] + i * step)));
            I4 w = simd::load(first);
            const I4 four = splat(int32_t(uint32_t(uint64_t(4 * step))));
            for (int i = 0; i < n; i += 4, w = w + four) store(&px.b[k].v[i], to_float(w) * splat(t.inv_area));
        } else {
            for (int i = 0; i < n; i++) px.b[k][i] = float(start[k] + i * step) * t.inv_area;
        }
    }
    Lane<uint32_t> index;
    for (int i = 0; i < n; i++)
        index[i] = row_base + ((uint32_t(x + i) & ~7u) << 3) + MORTON_X8[(x + i) & 7];

    bool divided = false;
    Lane<float> depth;
    Lane<int32_t> z;
    if (st.depth || st.fog) {
        if (st.wbuffer) px.divide(), divided = true;
        const F4 most_z = splat(float(st.depth_max));
        for (int i = 0; i < n; i += 4) {
            F4 d = px.plain(i, [](const ScreenVertex &v) { return v.z; });
            if (st.wbuffer) d = d * simd::load(&px.w.v[i]);
            d = if_finite(d, least(most(d, splat(0.0f)), splat(1.0f)));
            store(&depth.v[i], d);
            store(&z.v[i], truncate(d * most_z));
        }
    }
    if (st.depth && (st.stencil ? st.early_stencil : st.depth_test)) {
        // which of below, equal and above pass, by the test's function
        static constexpr uint8_t PASSES[8] = {0, 7, 2, 5, 1, 3, 4, 6};
        const auto pass = [](uint32_t passes, uint32_t a, uint32_t b) { return (passes >> (int(a >= b) + int(a > b))) & 1u; };
        const uint32_t passes = st.depth_test ? PASSES[st.depth_func & 7] : 7u;
        Lane<uint8_t> which;
        int m = 0;
        if (st.stencil) {
            const uint32_t stencil_passes = PASSES[st.stencil_func & 7], ref = st.stencil_ref & st.stencil_mask;
            for (int i = 0; i < n; i++) {
                const uint32_t stored = load32(st.depth + index[i] * 4);
                which[m] = uint8_t(i);
                m += int(pass(passes, uint32_t(z[i]), stored & 0xFFFFFFu) &
                         pass(stencil_passes, ref, (stored >> 24) & st.stencil_mask));
            }
        } else {
            for (int i = 0; i < n; i++) {
                const uint32_t stored = load_depth(st.depth_format, st.depth + index[i] * st.depth_bpp);
                which[m] = uint8_t(i);
                m += int(pass(passes, uint32_t(z[i]), stored));
            }
        }
        if (!m) return;
        if (m != n) {
            px.keep(which, m);
            for (int i = 0; i < m; i++) index[i] = index[which[i]], z[i] = z[which[i]], depth[i] = depth[which[i]];
            if (divided)
                for (int i = 0; i < m; i++) px.w[i] = px.w[which[i]];
            n = m;
        }
    }

    Pixels primary, tex[3], light[2], color;
    if (!divided && (st.use_primary || st.lighting || st.sample_tex[0] || st.sample_tex[1] || st.sample_tex[2])) px.divide();
    if (st.use_primary && t.flat) {
        const B16 flat = splat_word(word_of(t.color));
        for (int i = 0; i < n; i += 4) store_bytes(&primary[i], flat);
    } else if (st.use_primary)
        for (int i = 0; i < n; i += 4)
            store_bytes(&primary[i], pack_rgba(color_byte(px.attribute(i, 0)), color_byte(px.attribute(i, 1)),
                                               color_byte(px.attribute(i, 2)), color_byte(px.attribute(i, 3))));
    // Not a picture stood up in the 3D world, facing the camera (the characters of the towns; gpu.cpp, faces_camera).
    const auto as_far = [&](int i) { return std::fabs(t.v[i].inv_w - t.v[0].inv_w) <= 1e-3f * std::fabs(t.v[0].inv_w); };
    const bool upright = std::fabs(t.v[0].inv_w - 1.0f) > 1e-4f && as_far(1) && as_far(2);
    const bool smooth = smooth_textures() && (!upright || resolution_scale() == 1);
    if (st.sample_tex[0]) sample_span(st.tex[0], st.tex[0].clean || (st.tex[0].mag_linear && smooth), px, 4, 5, st.tex0_projected ? 10 : -1, tex[0]);
    if (st.sample_tex[1]) sample_span(st.tex[1], st.tex[1].clean || (st.tex[1].mag_linear && smooth), px, 6, 7, -1, tex[1]);
    if (st.sample_tex[2])
        sample_span(st.tex[2], st.tex[2].clean || (st.tex[2].mag_linear && smooth), px, st.tex2_uses_tex1 ? 6 : 8, st.tex2_uses_tex1 ? 7 : 9,
                    -1, tex[2]);
    if (st.lighting) {
        Lane<float> q[7];
        for (int k = 0; k < 7; k++) px.attribute(11 + k, q[k]);
        const float *const quat[4] = {q[0].v, q[1].v, q[2].v, q[3].v}, *const view[3] = {q[4].v, q[5].v, q[6].v};
        const Rgba *const all[4] = {st.sample_tex[0] ? tex[0].v : nullptr, st.sample_tex[1] ? tex[1].v : nullptr,
                                    st.sample_tex[2] ? tex[2].v : nullptr, nullptr};
        fragment_lighting_span(*st.light, quat, view, all, n, light[0].v, light[1].v);
    }
    const Pixels *result = &color;
    if (st.tev_fast == TevFast::Tex0 && st.sample_tex[0]) result = &tex[0];
    else tev_span(st, n, primary, st.lighting ? light : nullptr, tex, color);
    if (result != &color) std::memcpy(color.v, result->v, size_t(n) * sizeof(Rgba));
    if (st.fog && st.fog_lut) fog_span(st, n, depth, color);

    if (st.alpha_test || (st.stencil && !st.early_stencil)) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            if (st.alpha_test && !test(st.alpha_func, color[i].a, st.alpha_ref)) continue;
            if (st.stencil && !st.early_stencil && !stencil_pass(st, st.depth + index[i] * st.depth_bpp, uint32_t(z[i]))) continue;
            index[m] = index[i], z[m] = z[i], color[m] = color[i];
            m++;
        }
        if (!m) return;
        n = m;
    }
    if (st.depth && st.depth_write && (!st.stencil || st.early_stencil))
        for (int i = 0; i < n; i++) write_depth_val(st, st.depth + index[i] * st.depth_bpp, uint32_t(z[i]));
    if (const uint32_t op = (st.stencil_ops >> 8) & 7; st.early_stencil && op && st.stencil_write)
        for (int i = 0; i < n; i++) {
            uint8_t &to = st.depth[index[i] * 4 + 3];
            to = uint8_t((to & ~st.stencil_write) | (stencil_op(op, to, st.stencil_ref) & st.stencil_write));
        }
    if (!st.color) return;

    const uint32_t bpp = st.color_bpp, format = st.color_format;
    if (!st.fast_opaque) {
        Pixels dst;
        if (format == FB_RGBA8) {
            for (int i = 0; i < n; i++) std::memcpy(&dst[i], st.color + index[i] * 4, 4);
            for (int i = 0; i < n; i += 4) store_bytes(&dst[i], reverse_words(load_bytes(&dst[i])));
        } else
            for (int i = 0; i < n; i++) dst[i] = fb_decode(format, st.color + index[i] * bpp);
        merge_span(st, n, color, dst);
    }
    if (format == FB_RGBA8) {
        for (int i = 0; i < n; i += 4) store_bytes(&color[i], reverse_words(load_bytes(&color[i])));
        for (int i = 0; i < n; i++) std::memcpy(st.color + index[i] * 4, &color[i], 4);
    } else
        for (int i = 0; i < n; i++) fb_encode(format, color[i], st.color + index[i] * bpp);
}

// scan-converts rows [y0, y1] of a triangle
void rasterize(const State &st, const Triangle &t, int y0, int y1) {
    y0 = std::max(y0, t.miny), y1 = std::min(y1, t.maxy);
    if (y0 > y1) return;

    const int64_t px0 = int64_t(t.minx) * 16 + 8;
    const int64_t py0 = int64_t(y0) * 16 + 8;
    int64_t row[3];
    for (int k = 0; k < 3; k++) row[k] = t.e_a[k] * px0 + t.e_b[k] * py0 + t.e_c[k];
    const bool reference = reference_raster;

    for (int y = y0; y <= y1; y++, row[0] += t.e_b16[0], row[1] += t.e_b16[1], row[2] += t.e_b16[2]) {
        int64_t dx_lo = 0, dx_hi = 0;
        if (!clip_scanline_span(row[0], row[1], row[2], t, dx_lo, dx_hi)) continue;
        const uint32_t ty = st.height - 1u - uint32_t(y);
        const uint32_t row_base = (ty & ~7u) * st.width + MORTON_Y8[ty & 7u];
        const auto draw = [&](int from, int to) { // columns from..to
            for (int n; from <= to; from += n) {
                n = reference ? 1 : std::min(SPAN, to - from + 1);
                const int64_t dx = from - t.minx;
                const int64_t w[3] = {row[0] + dx * t.e_a16[0], row[1] + dx * t.e_a16[1], row[2] + dx * t.e_a16[2]};
                if (reference)
                    shade_pixel(st, row_base + ((uint32_t(from) & ~7u) << 3) + MORTON_X8[from & 7], t.v[0], t.v[1], t.v[2],
                                float(w[0]) * t.inv_area, float(w[1]) * t.inv_area, float(w[2]) * t.inv_area);
                else
                    shade_span(st, t, row_base, from, n, w[0], w[1], w[2]);
            }
        };
        const int from = t.minx + int(dx_lo), to = t.minx + int(dx_hi);
        if (st.scissor == 1 && y >= st.sy0 && y <= st.sy1) { // everything but the box
            draw(from, std::min(to, st.sx0 - 1));
            draw(std::max(from, st.sx1 + 1), to);
        } else {
            draw(from, to);
        }
    }
}

// ---- worker pool ----

constexpr int STRIP = 8; // rows per strip, one memory tile high

int default_raster_threads() {
    if (const char *env = std::getenv("YW2_3D_THREADS"); env && *env) {
        std::string s;
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(env); *p; ++p)
            if (!std::isspace(*p)) s.push_back(char(std::tolower(*p)));
        if (!s.empty() && s != "auto") {
            char *end = nullptr;
            long n = std::strtol(s.c_str(), &end, 10);
            if (end && *end == '\0') return int(std::clamp<long>(n, 1, 8));
        }
    }
    unsigned hw = std::thread::hardware_concurrency();
    return int(std::clamp(hw ? hw : 1u, 1u, 8u));
}

std::unique_ptr<Pool> g_raster_pool;
int g_raster_threads_configured = 0; // 0 = lazy init from default_raster_threads()

Pool &raster_pool() {
    if (!g_raster_pool) {
        const int target = g_raster_threads_configured > 0 ? g_raster_threads_configured : default_raster_threads();
        g_raster_pool = std::make_unique<Pool>(target);
    }
    return *g_raster_pool;
}

// ---- clipping (homogeneous, before the divide) ----

Vertex lerp(const Vertex &a, const Vertex &b, float t) {
    Vertex r;
    for (int i = 0; i < SEMANTIC_COUNT; i++) r.a[i] = a.a[i] + (b.a[i] - a.a[i]) * t;
    return r;
}

// `ky` widens the y planes (the top screen's horizontal axis) for widescreen 3D
float plane_distance(const Vertex &v, int plane, float ky) {
    const float *p = &v.a[POS];
    switch (plane) {
    case 0: return p[3] - p[0];
    case 1: return p[3] + p[0];
    case 2: return ky * p[3] - p[1];
    case 3: return ky * p[3] + p[1];
    case 4: return -p[2];          // z <= 0
    case 5: return p[3] + p[2];    // z >= -w
    default: return p[3] - 1e-5f;  // w > 0
    }
}

void latch_output_merger() {
    uint32_t a = regs[ALPHA_TEST];
    cur.alpha_test = a & 1, cur.alpha_func = (a >> 4) & 7, cur.alpha_ref = (a >> 8) & 0xFF;
    if (cur.alpha_test && cur.alpha_func == 1) cur.alpha_test = false; // ALWAYS passes
    uint32_t dm = regs[DEPTH_COLOR_MASK];
    bool can_write = regs[DEPTH_STENCIL_WRITE_ALLOW] != 0;
    cur.depth_test = dm & 1, cur.depth_func = (dm >> 4) & 7;
    cur.depth_write = ((dm >> 12) & 1) && can_write;
    cur.write_mask = (dm >> 8) & 0xF;
    cur.depth_max = cur.depth_format == 0 ? 0xFFFF : 0xFFFFFF;
    uint32_t s = regs[STENCIL_TEST];
    cur.stencil = cur.depth && cur.depth_format == 3 && (s & 1);
    cur.stencil_func = (s >> 4) & 7, cur.stencil_ref = uint8_t(s >> 16), cur.stencil_mask = uint8_t(s >> 24);
    cur.stencil_write = can_write ? uint8_t(s >> 8) : 0;
    cur.stencil_ops = regs[STENCIL_OP];
    cur.early_stencil = cur.stencil && (!cur.stencil_write || ((cur.stencil_func == 1 || (cur.stencil_ops & 7) == 0) &&
                                                               ((cur.stencil_ops >> 4) & 7) == 0));
    cur.blend = (regs[COLOR_OP] >> 8) & 1;
    cur.blend_cfg = regs[BLEND_FUNC];
    uint32_t b = regs[BLEND_COLOR];
    cur.blend_const = {uint8_t(b), uint8_t(b >> 8), uint8_t(b >> 16), uint8_t(b >> 24)};
    cur.logic = regs[LOGIC_OP] & 0xF;
    // a blend that only replaces (source x 1 + target x 0): what the game's 3D models are drawn with
    if (cur.blend && (cur.blend_cfg & 0xFFFF0707u) == 0x01010000u) cur.blend = false, cur.logic = 3;
    cur.fast_opaque = !cur.blend && cur.logic == 3 && cur.write_mask == 0xF;

    cur.blend_fast = BlendFast::General;
    if (cur.blend) {
        const uint32_t cfg = cur.blend_cfg;
        const uint32_t eq_rgb = cfg & 7, eq_a = (cfg >> 8) & 7;
        const uint32_t sf_rgb = (cfg >> 16) & 0xF, df_rgb = (cfg >> 20) & 0xF;
        const uint32_t sf_a = (cfg >> 24) & 0xF, df_a = cfg >> 28;
        cur.blend_spans = eq_rgb == 0 && eq_a == 0 && blend_in_spans((cfg >> 16) & 0xFF) && blend_in_spans(cfg >> 24);
        if (eq_rgb == 0 && eq_a == 0) {
            if (sf_rgb == 6 && df_rgb == 7) {
                if (sf_a == 1 && df_a == 0) cur.blend_fast = BlendFast::AlphaOverSrcA;
                else if (sf_a == 6 && df_a == 7) cur.blend_fast = BlendFast::AlphaOverStandard;
                else if (sf_a == 0 && df_a == 1) cur.blend_fast = BlendFast::AlphaOverKeepDstA;
                else if (sf_a == 1 && df_a == 7) cur.blend_fast = BlendFast::AlphaOverOneMinusSrcA;
            } else if (sf_rgb == 6 && df_rgb == 1 && sf_a == 0 && df_a == 1) {
                cur.blend_fast = BlendFast::AdditiveSrcAKeepDstA;
            } else if (sf_rgb == 0 && df_rgb == 2 && sf_a == 0 && df_a == 1) {
                cur.blend_fast = BlendFast::MultiplyKeepDstA;
            } else if (sf_rgb == 4 && df_rgb == 1 && sf_a == 0 && df_a == 1) {
                cur.blend_fast = BlendFast::LightenKeepDstA;
            }
        }
    }
}

void latch_rasterizer() {
    auto sext10 = [](uint32_t v) { return int32_t(v << 22) >> 22; };
    cur.cull = regs[CULL_MODE] & 3;
    cur.scissor = regs[SCISSOR_MODE] & 3;
    cur.sx0 = int(regs[SCISSOR_MIN] & 0x3FF), cur.sy0 = int((regs[SCISSOR_MIN] >> 16) & 0x3FF);
    cur.sx1 = int(regs[SCISSOR_MAX] & 0x3FF), cur.sy1 = int((regs[SCISSOR_MAX] >> 16) & 0x3FF);
    cur.half_w = f24(regs[VIEWPORT_WIDTH]), cur.half_h = f24(regs[VIEWPORT_HEIGHT]);
    cur.vx = float(sext10(regs[VIEWPORT_XY] & 0x3FF)), cur.vy = float(sext10((regs[VIEWPORT_XY] >> 16) & 0x3FF));
    cur.depth_scale = f24(regs[DEPTH_SCALE]), cur.depth_offset = f24(regs[DEPTH_OFFSET]);
    cur.wbuffer = !(regs[DEPTHMAP_ENABLE] & 1);
    if (cur.wide) { // scaled up, with the original visible rows centered inside the wider target
        float s = float(cur.scale), m = float(cur.margin);
        cur.half_w *= s, cur.half_h *= s;
        cur.vx *= s, cur.vy = (cur.vy + m) * s;
        if (cur.scissor) {
            bool full = cur.sy0 <= int(cur.pad_y) && cur.sy1 >= int(cur.orig_height) - 1;
            cur.sx0 *= cur.scale, cur.sx1 = (cur.sx1 + 1) * cur.scale - 1;
            cur.sy0 = full ? int(cur.pad_y) * cur.scale : (cur.sy0 + cur.margin) * cur.scale;
            cur.sy1 = full ? int(cur.height) - 1 : (cur.sy1 + cur.margin + 1) * cur.scale - 1;
        }
    }
}

// The clean picture of a texture (clean_pictures.h) in its place, once there is one: only larger, for the sampler.
void use_clean(Texture &t) {
    struct Known {
        std::shared_ptr<const Rgba[]> of;
        uint64_t hash;
    };
    static std::unordered_map<const Rgba *, Known> known; // by the decoded picture, kept so that its address stays its own
    if (!t.decoded) return;
    if (known.size() > 512) known.clear();
    auto [it, fresh] = known.try_emplace(t.decoded);
    if (fresh) it->second = {t.decoded_owner, hash_bytes(t.data, t.bytes)};
    const auto clean = clean_pictures::find(t, it->second.hash, [&](uint8_t *rgba) { std::memcpy(rgba, t.decoded, size_t(t.width) * t.height * 4); });
    if (!clean) return;
    t.decoded_owner = std::shared_ptr<const Rgba[]>(clean, reinterpret_cast<const Rgba *>(clean->rgba.data()));
    t.decoded = t.decoded_owner.get();
    t.clean = true;
    t.width *= clean_pictures::kZoom, t.height *= clean_pictures::kZoom;
}

void latch_tev() {
    uint32_t buffer_config = regs[TEV_BUFFER_CONFIG];
    bool any_buffer_read = false;
    for (int i = 0; i < 6; i++) {
        const uint32_t *r = &regs[TEV_STAGE[i]];
        TevStage &s = cur.tev[i];
        for (int k = 0; k < 3; k++) {
            s.csrc[k] = uint8_t((r[0] >> (4 * k)) & 0xF), s.asrc[k] = uint8_t((r[0] >> (16 + 4 * k)) & 0xF);
            s.cop[k] = uint8_t((r[1] >> (4 * k)) & 0xF), s.aop[k] = uint8_t((r[1] >> (12 + 4 * k)) & 7);
        }
        s.ccomb = uint8_t(r[2] & 0xF), s.acomb = uint8_t((r[2] >> 16) & 0xF);
        s.c_ops = comb_operands(s.ccomb);
        s.a_ops = s.ccomb == 7 ? 0 : comb_operands(s.acomb);
        s.constant = {uint8_t(r[3]), uint8_t(r[3] >> 8), uint8_t(r[3] >> 16), uint8_t(r[3] >> 24)};
        s.cscale = uint8_t(r[4] & 3), s.ascale = uint8_t((r[4] >> 16) & 3);
        if (s.cscale == 3) s.cscale = 2;
        if (s.ascale == 3) s.ascale = 2;
        s.update_color = i < 4 && ((buffer_config >> (8 + i)) & 1);
        s.update_alpha = i < 4 && ((buffer_config >> (12 + i)) & 1);
        for (int k = 0; k < s.c_ops; k++)
            if (s.csrc[k] == 0xD) any_buffer_read = true;
        for (int k = 0; k < s.a_ops; k++)
            if (s.asrc[k] == 0xD) any_buffer_read = true;
    }

    // Compact identity no-op stages (passthrough or MODULATE(PREV, 0xFF)).
    // When no stage reads the TEV buffer (0xD), any middle or trailing identity stage after
    // stage 0 has zero observable effect; otherwise only trailing identity stages are trimmed.
    if (!any_buffer_read) {
        int out_n = 0;
        for (int i = 0; i < 6; i++) {
            if (out_n > 0 && is_identity_stage(cur.tev[i])) continue;
            if (out_n != i) cur.tev[out_n] = cur.tev[i];
            cur.tev[out_n].update_color = false;
            cur.tev[out_n].update_alpha = false;
            out_n++;
        }
        if (out_n == 1 && is_identity_stage(cur.tev[0])) out_n = 0;
        cur.tev_count = out_n;
    } else {
        cur.tev_count = 6;
        while (cur.tev_count > 0 && is_identity_stage(cur.tev[cur.tev_count - 1])) cur.tev_count--;
    }

    uint32_t b = regs[TEV_BUFFER_COLOR];
    cur.tev_buffer_init = {uint8_t(b), uint8_t(b >> 8), uint8_t(b >> 16), uint8_t(b >> 24)};

    // Classify common 1-stage TEV fast paths (covers ~95% of IE3 draws after compaction).
    cur.tev_fast = TevFast::General;
    if (cur.tev_count == 1) {
        const TevStage &s = cur.tev[0];
        if (s.cscale == 0 && s.ascale == 0) {
            const bool c_mod_p_t0 = s.ccomb == 1 && s.cop[0] == 0 && s.cop[1] == 0 &&
                                    ((s.csrc[0] == 0 && s.csrc[1] == 3) || (s.csrc[0] == 3 && s.csrc[1] == 0));
            const bool a_mod_p_t0 = s.acomb == 1 && s.aop[0] == 0 && s.aop[1] == 0 &&
                                    ((s.asrc[0] == 0 && s.asrc[1] == 3) || (s.asrc[0] == 3 && s.asrc[1] == 0));
            if (c_mod_p_t0 && s.acomb == 0 && s.aop[0] == 0 && s.asrc[0] == 0xE) {
                cur.tev_fast = TevFast::ModPrimTex0RgbConstA;
            } else if (c_mod_p_t0 && a_mod_p_t0) {
                cur.tev_fast = TevFast::ModPrimTex0Rgba;
            } else if (s.ccomb == 1 && s.cop[0] == 0 && s.cop[1] == 0 && s.acomb == 1 && s.aop[0] == 0 &&
                       s.aop[1] == 0 &&
                       ((s.csrc[0] == 3 && s.csrc[1] == 0xE) || (s.csrc[0] == 0xE && s.csrc[1] == 3)) &&
                       ((s.asrc[0] == 3 && s.asrc[1] == 0xE) || (s.asrc[0] == 0xE && s.asrc[1] == 3))) {
                cur.tev_fast = TevFast::ModTex0ConstRgba;
            } else if (s.ccomb == 0 && s.cop[0] == 0 && s.csrc[0] == 3 && s.acomb == 0 && s.aop[0] == 0 &&
                       s.asrc[0] == 3) {
                cur.tev_fast = TevFast::Tex0;
            } else if (s.ccomb == 0 && s.cop[0] == 0 && s.csrc[0] == 0 && s.acomb == 0 && s.aop[0] == 0 &&
                       s.asrc[0] == 0) {
                cur.tev_fast = TevFast::Primary;
            } else if (s.ccomb == 0 && s.cop[0] == 0 && s.csrc[0] == 0xE && s.acomb == 0 && s.aop[0] == 0 &&
                       s.asrc[0] == 0xE) {
                cur.tev_fast = TevFast::Constant;
            }
        }
    }

    // only sample the textures and primary color some active stage operand reads (or lighting uses)
    bool (&used)[16] = cur.tev_reads;
    std::fill(std::begin(used), std::end(used), false);
    for (int i = 0; i < cur.tev_count; i++) {
        for (int k = 0; k < cur.tev[i].c_ops; k++) used[cur.tev[i].csrc[k]] = true;
        for (int k = 0; k < cur.tev[i].a_ops; k++) used[cur.tev[i].asrc[k]] = true;
    }
    cur.use_primary = used[0];
    uint32_t c0 = regs[LIGHTING_CONFIG0];
    bool lighting_reads_tex = cur.lighting && ((c0 & 1) || ((c0 >> 28) & 3));
    for (int u = 0; u < 3; u++) {
        cur.sample_tex[u] = (used[3 + u] || lighting_reads_tex) && cur.tex[u].data;
        if (cur.sample_tex[u]) ensure_decoded_texture(cur.tex[u]);
        if (cur.sample_tex[u] && clean_pictures::wanted(cur.tex[u])) use_clean(cur.tex[u]);
    }
}

std::shared_ptr<const std::array<uint32_t, 128>> latch_fog_lut() {
    static std::shared_ptr<std::array<uint32_t, 128>> last;
    if (last && std::memcmp(last->data(), fog_lut, sizeof fog_lut) == 0) return last;
    last = std::make_shared<std::array<uint32_t, 128>>();
    std::memcpy(last->data(), fog_lut, sizeof fog_lut);
    return last;
}

} // namespace

void set_reference_raster(bool on) {
    flush_draws();
    reference_raster = on;
}

void set_raster_threads(int threads) {
    flush_draws();
    if (threads <= 0) {
        g_raster_threads_configured = 0;
        g_raster_pool.reset();
        return;
    }
    const int clamped = std::clamp(threads, 1, 8);
    if (g_raster_pool && g_raster_pool->lane_count() == clamped) {
        g_raster_threads_configured = clamped;
        return;
    }
    g_raster_threads_configured = clamped;
    g_raster_pool = std::make_unique<Pool>(clamped);
}

int raster_threads() { return raster_pool().lane_count(); }

Pool &worker_pool() { return raster_pool(); }

void begin_draw() {
    if (gpu::active()) return gpu::begin_draw();
    cur.skip = true;
    uint32_t dim = regs[FB_DIM];
    cur.width = dim & 0x7FF;
    cur.height = ((dim >> 12) & 0x3FF) + 1;
    if (!cur.width || cur.height < 2) return;
    cur.color_format = (regs[COLOR_FORMAT] >> 16) & 7;
    cur.depth_format = regs[DEPTH_FORMAT] & 3;
    cur.color_bpp = fb_bpp(cur.color_format);
    cur.depth_bpp = cur.depth_format == 0 ? 2 : cur.depth_format == 3 ? 4 : 3;
    uint32_t pixels = cur.width * cur.height;
    uint32_t color_addr = (regs[COLOR_ADDR] & 0x0FFFFFFF) << 3, depth_addr = (regs[DEPTH_ADDR] & 0x0FFFFFFF) << 3;
    cur.color = regs[COLOR_WRITE_ALLOW] ? phys(color_addr, pixels * cur.color_bpp) : nullptr;
    bool depth_used = regs[DEPTH_STENCIL_READ_ALLOW] || regs[DEPTH_STENCIL_WRITE_ALLOW];
    cur.depth = depth_used && regs[DEPTH_ADDR] ? phys(depth_addr, pixels * cur.depth_bpp) : nullptr;
    if (!cur.color && !cur.depth) return;
    for (uint32_t base : {uint32_t(TEX0_ADDR), 0x095u, 0x09Du}) {
        // render-to-texture: draws still queued must land before this one samples them
        uint32_t tex = (regs[base] & 0x0FFFFFFF) << 3;
        for (const Draw &d : batch)
            if (tex && (tex == d.st.color_addr || tex == d.st.depth_addr)) {
                flush_draws();
                break;
            }
        wide_before_texture(tex);
    }
    cur.color_addr = color_addr, cur.depth_addr = depth_addr;
    cur.orig_height = cur.height, cur.pad_y = 0;
    cur.screen = current_target_geometry().screen;
    ShadowTarget shadow;
    // wide_target() calls flush_draws() before any shadow clear, LRU eviction, or reallocation
    // so queued Draw::st.{color,depth} pointers never dangle.
    cur.wide = cur.color && wide_target(color_addr, cur.depth ? depth_addr : 0, cur.width, cur.height, cur.color_format,
                                      cur.depth_format, &shadow);
    if (cur.wide) {
        const uint32_t vis_h = shadow.vis_height ? shadow.vis_height : cur.orig_height;
        cur.wide_k = float(vis_h + 2u * uint32_t(shadow.margin)) / float(vis_h);
        cur.full_width = std::fabs(2.0f * f24(regs[VIEWPORT_HEIGHT]) - float(vis_h)) <= 2.0f;
        cur.color = shadow.color, cur.depth = shadow.depth;
        cur.width = shadow.width, cur.height = shadow.height;
        cur.pad_y = shadow.pad_y;
        cur.scale = shadow.scale, cur.margin = shadow.margin;
    }

    for (int i = 0; i < 3; i++) cur.tex[i] = load_texture(i);
    cur.tex2_uses_tex1 = (regs[TEX_CONFIG] >> 13) & 1;
    cur.tex0_projected = ((regs[TEX0_PARAM] >> 28) & 7) == 3;
    cur.lighting = !(regs[LIGHTING_OFF] & 1);
    cur.light = cur.lighting ? latch_lighting() : nullptr;
    uint32_t fog = regs[TEV_BUFFER_CONFIG];
    cur.fog = (fog & 7) == 5, cur.fog_flip = (fog >> 16) & 1;
    cur.fog_lut = cur.fog ? latch_fog_lut() : nullptr;
    uint32_t fc = regs[FOG_COLOR];
    cur.fog_color = {uint8_t(fc), uint8_t(fc >> 8), uint8_t(fc >> 16), 255};
    latch_output_merger();
    // Texture smoothing is for the 3D world: draws without a depth test (menus, HUD, 2D sprites)
    // keep crisp pixels even when the option is on. At the console's own size, all is as it draws it.
    if (resolution_scale() > 1 && !(cur.depth && cur.depth_test))
        for (auto &t : cur.tex) t.mag_linear = false;
    // Early-out draws whose alpha or depth test unconditionally rejects every pixel without side effects.
    if (cur.alpha_test && cur.alpha_func == 0) return;
    if (cur.depth && cur.depth_test && !cur.stencil && cur.depth_func == 0) return;
    latch_tev();
    latch_rasterizer();
    if (soft_shadows::due(cur.color && cur.depth)) { // the solid parts of the 3D are drawn
        soft_shadows::View view;
        const float zoom = cur.wide && cur.wide_k != 1.0f ? camera_zoom() : 1.0f;
        if (soft_shadows::view_of(cur.vx, cur.half_w, float(cur.height) - cur.vy, -cur.half_h, zoom, view)) {
            flush_draws();
            soft_shadows::darken({cur.color, cur.depth, cur.width, cur.height, cur.color_format, cur.depth_format, cur.wide ? cur.scale : 1},
                                 view, [](void (*work)(int, int)) { raster_pool().run_lanes(work); });
        }
    }
    triangles.resize(triangles_drawn);
    cur.skip = false;
}

void end_draw() {
    if (gpu::active()) return gpu::end_draw();
    if (cur.skip || triangles.size() == triangles_drawn) return;
    if (!cur.fog && cur.depth && added_mist_allowed()) { // the PICA's own fog stage, with our table
        cur.fog = true, cur.fog_flip = false;
        cur.fog_color = {added_mist()->color[0], added_mist()->color[1], added_mist()->color[2], 255};
        cur.fog_lut = added_mist()->table;
    }
    batch.push_back({cur, triangles_drawn, triangles.size()});
    for (const Triangle &t : batch.back()) batch_pixels += int64_t(t.maxx - t.minx + 1) * (t.maxy - t.miny + 1);
    triangles_drawn = triangles.size();
}

void flush_draws() {
    if (gpu::active()) return gpu::flush();
    if (batch.empty()) return;
    static const bool stats = std::getenv("YW2_FPS") != nullptr;
    static int flushes = 0;
    static int64_t draws = 0, pixels = 0;
    if (stats) {
        draws += int64_t(batch.size()), pixels += batch_pixels;
        if (++flushes % 500 == 0) {
            LOG("raster: %.1f draws and %.0f bounding-box pixels per batch", double(draws) / 500, double(pixels) / 500);
            draws = pixels = 0;
        }
    }
    Pool &pool = raster_pool();
    if (batch_pixels < 8192 || pool.lane_count() <= 1) { // small batches or single-thread mode
        for (const Draw &d : batch)
            for (const Triangle &t : d) rasterize(d.st, t, t.miny, t.maxy);
    } else {
        pool.run_lanes([](int lane, int lanes) {
            for (const Draw &d : batch)
                for (const Triangle &t : d) {
                    const int s0 = t.miny / STRIP;
                    int rem = lane - (s0 % lanes);
                    if (rem < 0) rem += lanes;
                    for (int s = s0 + rem; s * STRIP <= t.maxy; s += lanes)
                        rasterize(d.st, t, s * STRIP, s * STRIP + STRIP - 1);
                }
        });
    }
    // Invalidate decoded software textures overlapping any guest render target written by this batch
    // (render-to-texture), avoiding duplicate invalidations for the same color buffer.
    uint32_t last_c_addr = 0, last_c_bytes = 0;
    for (const Draw &d : batch) {
        if (!d.st.wide && d.st.color && d.st.color_addr) {
            const uint32_t bytes = d.st.width * d.st.height * d.st.color_bpp;
            if (d.st.color_addr != last_c_addr || bytes != last_c_bytes) {
                invalidate_texture_cache(d.st.color_addr, bytes);
                last_c_addr = d.st.color_addr, last_c_bytes = bytes;
            }
        }
    }
    batch.clear();
    batch_pixels = 0;
    triangles.erase(triangles.begin(), triangles.begin() + ptrdiff_t(triangles_drawn));
    triangles_drawn = 0;
}

void draw_triangle(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
    if (gpu::active()) return gpu::triangle(v0, v1, v2);
    if (cur.skip) return;
    Vertex buf_a[16], buf_b[16];
    Vertex *in = buf_a, *out = buf_b;
    in[0] = v0, in[1] = v1, in[2] = v2;
    int n = 3;
    // widescreen: 3D (perspective) triangles see a wider frustum; 2D triangles keep their
    // size in the middle, except full-screen layers (backgrounds, fades, tints; see
    // draw_fills_screen), which are stretched; HUD bars that only span the width (like "Objective") keep their size
    float ky = 1.0f;
    if (cur.wide) {
        bool perspective = false;
        float lo = 1e9f, hi = -1e9f, xlo = 1e9f, xhi = -1e9f;
        for (int i = 0; i < 3; i++) {
            float w = in[i].a[POS + 3];
            perspective |= std::fabs(w - 1.0f) > 1e-4f;
            if (std::isfinite(w) && w != 0.0f) {
                lo = std::min(lo, in[i].a[POS + 1] / w), hi = std::max(hi, in[i].a[POS + 1] / w);
                xlo = std::min(xlo, in[i].a[POS] / w), xhi = std::max(xhi, in[i].a[POS] / w);
            }
        }
        const bool allow_2d_stretch =
            (cur.screen == ScreenKind::Top) ? (top_has_3d() || screen_widescreen_3d(ScreenKind::Top))
                                            : (bottom_has_3d() || screen_widescreen_3d(ScreenKind::Bottom));
        const bool stretch_2d = !draw_flat_world && !panel_of_draw(lo, hi) && (
            draw_fills_screen || (!perspective && draw_geom.valid && draw_geom.full_width) ||
            (!perspective && allow_2d_stretch && lo <= -0.99f && hi >= 0.99f && xlo <= -0.99f && xhi >= 0.99f));
        if (stretch_2d) {
            for (int i = 0; i < 3; i++) in[i].a[POS + 1] *= cur.wide_k;
            ky = cur.wide_k;
        } else if (perspective) {
            ky = cur.wide_k;
            if (cur.wide_k != 1.0f) { // the camera pulled back: the 3D scene drawn smaller about the middle
                float z = camera_zoom();
                for (int i = 0; i < 3; i++) in[i].a[POS] *= z, in[i].a[POS + 1] *= z;
            }
        } else if (draw_anchor) { // 2D on the sides keeps its distance from the (new) screen edge
            for (int i = 0; i < 3; i++) in[i].a[POS + 1] += float(draw_anchor) * (cur.wide_k - 1.0f) * in[i].a[POS + 3];
            ky = cur.wide_k; // clipped at the wide screen's edges
        } else if (cur.full_width) { // 2D in the middle may go beside it, as the sprites the game moves there do
            ky = cur.wide_k;
        }
    }
    // clipping is only needed when a vertex is outside
    bool inside = true;
    for (int i = 0; i < 3 && inside; i++)
        for (int plane = 0; plane < 7 && inside; plane++) inside = plane_distance(in[i], plane, ky) >= 0;
    for (int plane = 0; plane < 7 && n >= 3 && !inside; plane++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const Vertex &a = in[i], &b = in[(i + 1) % n];
            float da = plane_distance(a, plane, ky), db = plane_distance(b, plane, ky);
            if (da >= 0) {
                if (m < 15) out[m++] = a;
            }
            if ((da >= 0) != (db >= 0) && m < 15) out[m++] = lerp(a, b, da / (da - db));
        }
        std::swap(in, out);
        n = m;
    }
    if (n < 3) return;
    ScreenVertex s[16];
    bool carried[16] = {};
    for (int i = 0; i < n; i++) project(in[i], s[i]);
    for (int i = 1; i + 1 < n; i++) {
        bool swapped;
        Triangle *t = setup(s[0], s[i], s[i + 1], swapped);
        if (!t) continue;
        t->flat = cur.use_primary && flat_color(in[0], in[i], in[i + 1], t->color);
        if (draws_nothing(*t)) {
            triangles.pop_back();
            continue;
        }
        for (const int k : {0, i, i + 1})
            if (!carried[k]) carry(in[k], s[k]), carried[k] = true;
        t->v[0] = s[0], t->v[1] = s[swapped ? i + 1 : i], t->v[2] = s[swapped ? i : i + 1];
    }
}

} // namespace pica
