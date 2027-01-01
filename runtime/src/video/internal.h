#pragma once
// Shared state of the PICA200 implementation (command processor, shaders, rasterizer).
#include "simd4.h"
#include "color.h"
#include "target_classify.h"
#include "weather.h"

#include <cstdint>
#include <cstring>
#include <atomic>
#include <memory>

class Pool;

namespace pica {

// Shared worker pool used sequentially by vertex shading (pica.cpp) and software rasterization (raster.cpp).
Pool &worker_pool();

// Register indices (32-bit words). Names follow 3dbrew's GPU/Internal Registers.
enum Reg : uint32_t {
    CULL_MODE = 0x040,
    VIEWPORT_WIDTH = 0x041, // f24, half width
    VIEWPORT_HEIGHT = 0x043,
    DEPTH_SCALE = 0x04D, // f24
    DEPTH_OFFSET = 0x04E,
    VS_OUTPUT_COUNT = 0x04F,
    VS_OUTPUT_MAP = 0x050, // 7 registers, one semantic byte per component
    SCISSOR_MODE = 0x065,
    SCISSOR_MIN = 0x066,
    SCISSOR_MAX = 0x067,
    VIEWPORT_XY = 0x068,
    DEPTHMAP_ENABLE = 0x06D,

    TEX_CONFIG = 0x080,
    TEX0_BORDER = 0x081, // unit 0; units 1 and 2 are at 0x091 and 0x099
    TEX0_DIM = 0x082,
    TEX0_PARAM = 0x083,
    TEX0_ADDR = 0x085,
    TEX0_FORMAT = 0x08E,

    TEV_BUFFER_CONFIG = 0x0E0, // also fog mode (bits 0-2) and fog flip (bit 16)
    FOG_COLOR = 0x0E1,
    FOG_LUT_INDEX = 0x0E6,
    FOG_LUT_DATA = 0x0E8, // 8 registers
    TEV_BUFFER_COLOR = 0x0FD,

    COLOR_OP = 0x100,
    BLEND_FUNC = 0x101,
    LOGIC_OP = 0x102,
    BLEND_COLOR = 0x103,
    ALPHA_TEST = 0x104,
    STENCIL_TEST = 0x105,
    STENCIL_OP = 0x106,
    DEPTH_COLOR_MASK = 0x107,
    COLOR_WRITE_ALLOW = 0x113,
    DEPTH_STENCIL_READ_ALLOW = 0x114,
    DEPTH_STENCIL_WRITE_ALLOW = 0x115,
    DEPTH_FORMAT = 0x116,
    COLOR_FORMAT = 0x117,
    DEPTH_ADDR = 0x11C,
    COLOR_ADDR = 0x11D,
    FB_DIM = 0x11E,

    LIGHT0 = 0x140, // 8 lights of 0x10 registers
    LIGHTING_AMBIENT = 0x1C0,
    LIGHTING_NUM_LIGHTS = 0x1C2,
    LIGHTING_CONFIG0 = 0x1C3,
    LIGHTING_CONFIG1 = 0x1C4,
    LIGHTING_LUT_INDEX = 0x1C5,
    LIGHTING_OFF = 0x1C6, // bit 0 set = fragment lighting off
    LIGHTING_LUT_DATA = 0x1C8, // 8 registers
    LIGHTING_LUT_ABS = 0x1D0,
    LIGHTING_LUT_INPUT = 0x1D1,
    LIGHTING_LUT_SCALE = 0x1D2,
    LIGHTING_PERMUTATION = 0x1D9,

    ATTR_BASE = 0x200,
    ATTR_FORMAT_LO = 0x201,
    ATTR_FORMAT_HI = 0x202,
    ATTR_LOADER = 0x203, // 12 loaders of 3 registers
    INDEX_BUFFER = 0x227,
    VERTEX_COUNT = 0x228,
    VERTEX_OFFSET = 0x22A,
    DRAW_ARRAYS = 0x22E,
    DRAW_INDEXED = 0x22F,
    FIXED_ATTR_INDEX = 0x232,
    FIXED_ATTR_DATA = 0x233, // 3 registers
    CMDBUF_SIZE0 = 0x238,
    CMDBUF_ADDR0 = 0x23A,
    CMDBUF_JUMP0 = 0x23C,
    CMDBUF_JUMP1 = 0x23D,
    VS_INPUT_LAST = 0x242,
    PRIMITIVE_CONFIG = 0x25E,
    PRIMITIVE_RESTART = 0x25F,

    VS_BOOL = 0x2B0,
    VS_INT = 0x2B1, // 4 registers
    VS_INPUT_CONFIG = 0x2B9,
    VS_ENTRY = 0x2BA,
    VS_INPUT_MAP_LO = 0x2BB,
    VS_INPUT_MAP_HI = 0x2BC,
    VS_OUTPUT_MASK = 0x2BD,
    VS_FLOAT_INDEX = 0x2C0,
    VS_FLOAT_DATA = 0x2C1, // 8 registers
    VS_CODE_INDEX = 0x2CB,
    VS_CODE_DATA = 0x2CC, // 8 registers
    VS_SWIZZLE_INDEX = 0x2D5,
    VS_SWIZZLE_DATA = 0x2D6, // 8 registers

    REG_COUNT = 0x300,
};

extern uint32_t regs[REG_COUNT];

// lookup tables uploaded through registers: 24 lighting LUTs of 256 entries (12-bit value,
// signed 12-bit difference to the next entry) and the 128-entry fog LUT
extern uint32_t lighting_lut[24][256];
extern uint32_t fog_lut[128];

// 24-bit float: sign, 7-bit exponent (bias 63), 16-bit mantissa; no infinities or NaNs
inline float f24(uint32_t v) {
    if ((v & 0x7FFFFF) == 0) return (v & 0x800000) ? -0.0f : 0.0f;
    uint32_t bits = ((v & 0x800000) << 8) | ((((v >> 16) & 0x7F) + 64) << 23) | ((v & 0xFFFF) << 7);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

struct Vec4 {
    float v[4];
    float &operator[](int i) { return v[i]; }
    float operator[](int i) const { return v[i]; }
};

// Vertex attributes after the vertex shader, indexed by output semantic
enum Semantic : int {
    POS = 0,      // x y z w
    QUAT = 4,     // x y z w
    COLOR = 8,    // r g b a
    TEX0 = 12,    // u v
    TEX1 = 14,    // u v
    TEX0_W = 16,
    VIEW = 18,    // x y z
    TEX2 = 22,    // u v
    SEMANTIC_COUNT = 24,
};
struct Vertex {
    float a[SEMANTIC_COUNT];
};

// Vertex shader program and uniforms
struct ShaderSetup {
    uint32_t code[4096];
    uint32_t swizzle[128];
    Vec4 f[96];
    uint8_t i[4][4]; // loop count, initial aL, increment, unused
    uint16_t b;
    uint32_t code_version = 1; // incremented on VS_CODE_DATA / VS_SWIZZLE_DATA writes
};
extern ShaderSetup vs;

// pre-decodes `s` on the GPU command thread before parallel run_shader calls
void prepare_shader(const ShaderSetup &s);
// runs the vertex shader from `entry` on input registers v0-v15, writing o0-o15
void run_shader(const ShaderSetup &s, uint32_t entry, const Vec4 in[16], Vec4 out[16]);
// The same for a block of vertices at once: a component of a register is a row of floats, one a vertex.
constexpr int SHADER_BLOCK = 32; // a multiple of 4, at most 32 (run_shader_block keeps a bit a vertex)
struct alignas(16) ShaderRegisters {
    float v[16][4][SHADER_BLOCK];
};
// `groups` groups of four vertices, from the group `first` of the rows. `s` must be `vs`, prepared. False (and `out`
// means nothing there) when they do not all go the same way: fewer of them may, and run_shader does them one by one.
bool run_shader_block(const ShaderSetup &s, uint32_t entry, const ShaderRegisters &in, ShaderRegisters &out, int first,
                      int groups);

// A texture unit's configuration, latched at draw time
struct Texture {
    const uint8_t *data = nullptr; // null when disabled or outside GPU memory
    uint32_t addr = 0, bytes = 0;  // GPU physical address and size of the texel data
    uint32_t width = 0, height = 0, format = 0, wrap_s = 0, wrap_t = 0;
    bool mag_linear = false, min_linear = false;
    bool clean = false; // clean_pictures.h: its pixels are ours, always smoothed
    bool pow2_w = false, pow2_h = false;
    bool border_s = false, border_t = false;
    Rgba border{};
    // cached linear RGBA8 buffer in fetch order (row 0 = v = 0, i.e. bottom row), owned for queued draws
    std::shared_ptr<const Rgba[]> decoded_owner;
    const Rgba *decoded = nullptr;
};
// A texture's identity, whatever its address: the name of its file in an HD pack (gpu/gpu.cpp), and what
// game/control_words.h knows it by.
inline uint64_t hash_bytes(const uint8_t *p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}
// latches texture unit 0-2 from the registers
Texture load_texture(int unit);
// populates `t.decoded` from the software decoded-texture cache (hashes and decodes on miss/change)
void ensure_decoded_texture(Texture &t);
// scopes per-command-list texture hash reuse (cleared between lists and on guest writes)
void tex_cache_begin_list();
void tex_cache_end_list();
// samples at normalized coordinates (v = 0 is the bottom row, as on the PICA)
Rgba sample_texture(const Texture &t, float u, float v);

inline int wrap_coord_fast(int c, int size, uint32_t mode, bool pow2) {
    switch (mode & 7u) {
    case 2:
    case 6:
    case 7:
        if (pow2) return c & (size - 1);
        return ((c % size) + size) % size;
    case 3: {
        const int period = size << 1;
        const int p = pow2 ? (c & (period - 1)) : (((c % period) + period) % period);
        return p < size ? p : period - 1 - p;
    }
    default: return c < 0 ? 0 : (c >= size ? size - 1 : c);
    }
}

// Exact floor for finite x already clamped to [-1e6f, 1e6f] (within exact 24-bit integer float range).
inline int floor_clamped_i(float x) {
    const int i = int(x);
    return i - int(x < float(i));
}

bool smooth_textures();

// The centre of a texel, less half a step: the weights of the smoothing, in 1/256, are rounded and not cut. Cut, a pixel
// that falls on a texel took a little of the next one, which the console does not do.
inline constexpr float TEXEL_CENTRE = 0.5f - 1.0f / 512.0f;

// Inline bit-exact fast path of sample_texture when t.decoded != nullptr (used in raster.cpp inner loops).
inline Rgba sample_texture_cached(const Texture &t, float u, float v) {
    const Rgba *dec = t.decoded;
    if (!dec) return sample_texture(t, u, v);
    float s = u * float(t.width), tt = v * float(t.height);
    if (!((s == s) && (s - s == 0.0f) && (tt == tt) && (tt - tt == 0.0f))) return {0, 0, 0, 0};
    if (s < -1e6f) s = -1e6f;
    else if (s > 1e6f) s = 1e6f;
    if (tt < -1e6f) tt = -1e6f;
    else if (tt > 1e6f) tt = 1e6f;

    const int w = int(t.width), h = int(t.height);
    if (!(t.clean || (t.mag_linear && smooth_textures()))) {
        const int x = floor_clamped_i(s), y = floor_clamped_i(tt);
        if (uint32_t(x) < t.width && uint32_t(y) < t.height) return dec[size_t(y) * t.width + size_t(x)];
        if ((t.border_s && (x < 0 || x >= w)) || (t.border_t && (y < 0 || y >= h))) return t.border;
        const int wx = wrap_coord_fast(x, w, t.wrap_s, t.pow2_w);
        const int wy = wrap_coord_fast(y, h, t.wrap_t, t.pow2_h);
        return dec[size_t(wy) * t.width + size_t(wx)];
    }

    s -= TEXEL_CENTRE, tt -= TEXEL_CENTRE;
    const int x = floor_clamped_i(s), y = floor_clamped_i(tt);
    const int wx = int((s - float(x)) * 256.0f), wy = int((tt - float(y)) * 256.0f);

    Rgba c00, c10, c01, c11;
    if (x >= 0 && x + 1 < w && y >= 0 && y + 1 < h) {
        const Rgba *r0 = dec + size_t(y) * t.width + size_t(x);
        const Rgba *r1 = r0 + t.width;
        c00 = r0[0];
        c10 = r0[1];
        c01 = r1[0];
        c11 = r1[1];
    } else {
        const bool bx0 = t.border_s && (x < 0 || x >= w);
        const bool bx1 = t.border_s && (x + 1 < 0 || x + 1 >= w);
        const bool by0 = t.border_t && (y < 0 || y >= h);
        const bool by1 = t.border_t && (y + 1 < 0 || y + 1 >= h);
        const int x0 = bx0 ? 0 : wrap_coord_fast(x, w, t.wrap_s, t.pow2_w);
        const int x1 = bx1 ? 0 : wrap_coord_fast(x + 1, w, t.wrap_s, t.pow2_w);
        const int y0 = by0 ? 0 : wrap_coord_fast(y, h, t.wrap_t, t.pow2_h);
        const int y1 = by1 ? 0 : wrap_coord_fast(y + 1, h, t.wrap_t, t.pow2_h);
        const Rgba *r0 = dec + size_t(y0) * t.width;
        const Rgba *r1 = dec + size_t(y1) * t.width;
        c00 = (bx0 || by0) ? t.border : r0[x0];
        c10 = (bx1 || by0) ? t.border : r0[x1];
        c01 = (bx0 || by1) ? t.border : r1[x0];
        c11 = (bx1 || by1) ? t.border : r1[x1];
    }
    if ((wx | wy) == 0) return c00;
    const int w00 = (256 - wx) * (256 - wy);
    const int w10 = wx * (256 - wy);
    const int w01 = (256 - wx) * wy;
    const int w11 = wx * wy;
    return {uint8_t((c00.r * w00 + c10.r * w10 + c01.r * w01 + c11.r * w11 + 32768) >> 16),
            uint8_t((c00.g * w00 + c10.g * w10 + c01.g * w01 + c11.g * w11 + 32768) >> 16),
            uint8_t((c00.b * w00 + c10.b * w10 + c01.b * w01 + c11.b * w11 + 32768) >> 16),
            uint8_t((c00.a * w00 + c10.a * w10 + c01.a * w01 + c11.a * w11 + 32768) >> 16)};
}
// decodes the whole texture to RGBA bytes, rows in memory order (row 0 is v = 1)
void decode_texture(const Texture &t, uint8_t *rgba);

// the widescreen margin and resolution scale the user asked for
void requested_enhancement(int *margin, int *scale);
void limit_resolution_scale(int scale); // the graphics card has no memory for more, until another size is asked for
// the HUD size the user asked for (1 = the game's own; GPU renderer only)
float hud_scale();
// widescreen: the factor 3D (perspective) triangles are drawn at (see set_camera_zoom)
float camera_zoom();
// whether the top screen shows 3D (last frame, or so far in this one): on the game thread. Without
// it, the top screen is a menu, all of it UI, and the HUD size leaves it alone
bool top_has_3d();
// per-frame render timing hooks for AutoResolution (separate from YW2_FPS counters)
void record_command_timing(int64_t cmd_ns, int64_t raster_ns);
void finish_top_frame_timing(int64_t transfer_ns, int scale, bool drew_3d);

// display transfer between host buffers (dims as in the GX command; output dims pre-scaling)
void convert_transfer(const uint8_t *src, uint32_t in_w, uint32_t in_h, uint8_t *dst, uint32_t out_w, uint32_t out_h,
                      uint32_t flags);

// ---- widescreen (widescreen.cpp) ----
extern int wide_margin; // extra rows on each side of top-screen targets; 0 = off
// widescreen: the current draw covers the whole (original) screen, like a fade, a tint or a
// light overlay, so it is stretched into the margins as one layer, whatever its triangles
extern bool draw_fills_screen;
// widescreen: the current draw holds panels side by side, from one side of the screen to the other (a menu of Inazuma Eleven GO
// over its match): only its bands that go from one side to the other are stretched, each panel stays under what is written on it
extern bool draw_holds_panels;
// Whether a triangle from `lo` to `hi` (clip space, along the width) of a stretched draw is one of its panels, and keeps its place.
inline bool panel_of_draw(float lo, float hi) { return draw_holds_panels && (lo > -0.99f || hi < 0.99f); }
// widescreen: the side a 2D draw is anchored to (-1, 0 or 1 along clip y, the top screen's width; see side_of). HUD on
// the sides moves out to the new edges (an area name in the top-left corner stays in the corner);
// what's in the middle stays centered
extern int draw_anchor;
// widescreen: the last 2D draw's box (clip space, before any shift) and how it was placed, for the
// GPU renderer to place pieces that belong together the same way once the frame is drawn (a
// speech bubble's background, its text and its portrait; see anchor_groups in gpu.cpp)
struct DrawGeom {
    bool valid = false; // a 2D draw on the top screen, not a full-screen layer
    float xlo, xhi, ylo, yhi;
    int applied; // the side it was shifted to when drawn
    int own;     // the side its own position says (touching an edge), ignoring its neighbours
    bool pins;   // reaches past the middle (a dialogue box): what it's part of stays centered
    bool alone;      // part of no group: particles spread over the scene, or a full-width bar (see side_of)
    bool full_width; // reaches both sides (a banner, a title bar): stretched to the wide screen's edges
};
extern DrawGeom draw_geom;
// the draw is part of a scene without perspective that goes beside the 4:3 picture: it is not stretched
extern bool draw_flat_world;

struct ShadowTarget {
    uint8_t *color, *depth;
    uint32_t width, height;     // in shadow pixels
    uint32_t vis_height, pad_y; // active unscaled rows (400/320) and unused bottom padding (fb_h - vis_height)
    int scale, margin;          // resolution factor; extra (unscaled) rows on each side
};
// Records the source framebuffer dimensions observed in a DisplayTransfer to an LCD screen.
void note_display_transfer_target(uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h, uint32_t flags);
// Classifies the active PICA200 render target (FB_DIM + viewport + observed DisplayTransfers).
TargetGeometry current_target_geometry();
// Publishes scene counters on display transfer (right_eye resets building state without publishing).
void scene_frame_done(ScreenKind screen, bool right_eye);
bool bottom_has_3d();
// Frame-latched per-screen 3D widescreen state (constant across a frame; committed after transfer).
bool screen_widescreen_3d(ScreenKind screen);
int active_widescreen_margin(ScreenKind screen);
void commit_widescreen_frame(ScreenKind screen, bool right_eye);
void note_scene_draw(ScreenKind screen, bool is_3d);
void reset_scene_widescreen_state();
// redirects a top/bottom render target to its enhanced shadow; false if this target isn't enhanced
bool wide_target(uint32_t color_addr, uint32_t depth_addr, uint32_t width, uint32_t height, uint32_t color_format,
                 uint32_t depth_format, ShadowTarget *out);
// call before a draw samples a texture at `addr`, so render-to-texture sees current pixels
void wide_before_texture(uint32_t addr);
// savestates: every shadow written back to the game's buffers / every shadow dropped
void wide_sync_all();
void wide_drop_all();
// display-transfer hook: makes the wide/upscaled frame and syncs the game's buffer (if `in` is shadowed)
void wide_display_transfer(uint32_t in, uint32_t out, uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h,
                           uint32_t flags);

// Fragment lighting: a snapshot of the lighting registers and LUTs, taken per draw (and reused
// while they don't change), so queued draws keep the lighting they were issued with
struct LightingState;
std::shared_ptr<const LightingState> latch_lighting();
// computes the primary (diffuse) and secondary (specular) fragment colors from the
// interpolated normal quaternion and view vector; `tex` holds texture units 0-3
void fragment_lighting(const LightingState &ls, const float quat[4], const float view[3], const Rgba tex[4],
                       Rgba &primary, Rgba &secondary);
// the same for `n` pixels in a row, rounded up to a multiple of four; a unit without a picture is null
void fragment_lighting_span(const LightingState &ls, const float *const quat[4], const float *const view[3],
                            const Rgba *const tex[4], int n, Rgba *primary, Rgba *secondary);
extern uint32_t lighting_lut_version; // bumped by every LUT write

// clips, rasterizes and shades one triangle (clip-space vertices) into the current render target
void draw_triangle(const Vertex &v0, const Vertex &v1, const Vertex &v2);
// called when a draw starts, to latch per-draw state (render target, textures, TEV)
// Where the vertices of the draw being made come from: the game's arrays, by their order or by indices, or elsewhere.
enum class DrawFrom { Elsewhere, Arrays, Indices };
extern DrawFrom draw_from;

void begin_draw();
// The mist added to the world (weather.h), if the draw under way may take it: its table is ready before the vertices
// arrive, but the draw only takes it at its end, once every triangle is known to be the world's.
const weather::Fog *added_mist();
bool added_mist_allowed();
// wall-clock time spent per stage, for YW2_FPS (nanoseconds)
extern std::atomic<int64_t> time_commands, time_raster, time_transfer, time_setup, time_vertices, vertex_count;

// queues the triangles collected since begin_draw
void end_draw();
// Draws pixel by pixel, the plain way the spans are compared with (tests only).
void set_reference_raster(bool on);
// rasterizes all queued draws (in parallel); called when a command list ends
void flush_draws();

} // namespace pica
