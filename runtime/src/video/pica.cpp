// PICA200 command processor: register writes from command lists, shader uploads, vertex
// loading, vertex shading and primitive assembly. Triangles go to raster.cpp.
#include "clean_pictures.h"
#include "gx_capture.h"
#include "internal.h"
#include "page_columns.h"
#include "pica.h"
#include "pitch_marks.h"
#include "round_models.h"
#include "soft_shadows.h"
#include "state_io.h"
#include "cloud_shadows.h"
#include "snow_cover.h"
#include "gpu/gpu.h"
#include "audio/weather_heard.h"

#include "log.h"
#include "memory.h"
#include "kernel/kernel.h"
#include "pool.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace pica {

namespace {
// The added light and weather (daylight.h, weather.h): asked for by the settings, drawn by the game thread.
std::atomic<bool> daylight_game{false};
std::atomic<daylight::Mode> daylight_mode{daylight::Mode::Default};
std::atomic<weather::Mode> weather_mode{weather::Mode::Default};
std::atomic<bool> sky_seasons{false}; // the changing weather: only what the month has
std::atomic<float> sky_ease{0}; // how much lighter the weather is made (sky_effort.h)
std::atomic<bool> sky_drawn{false};
}
void set_daylight_supported(bool supported) { daylight_game.store(supported, std::memory_order_relaxed); }
namespace {
std::atomic<bool> flat_pitch_game{true};
}
void set_flat_pitch_supported(bool supported) { flat_pitch_game.store(supported, std::memory_order_relaxed); }
bool flat_pitch_supported() { return flat_pitch_game.load(std::memory_order_relaxed); }
bool daylight_supported() { return daylight_game.load(std::memory_order_relaxed); }
void set_daylight_mode(const std::string &name) { daylight_mode.store(daylight::mode_from_name(name), std::memory_order_relaxed); }
void set_weather_mode(const std::string &name) { weather_mode.store(weather::mode_from_name(name), std::memory_order_relaxed); }
void set_sky_seasons(bool on) { sky_seasons.store(on, std::memory_order_relaxed); }
void set_sky_ease(float ease) { sky_ease.store(ease, std::memory_order_relaxed); }
bool sky_shown() { return sky_drawn.load(std::memory_order_relaxed); }

bool draw_fills_screen = false;
bool draw_holds_panels = false;
DrawFrom draw_from = DrawFrom::Elsewhere;
int draw_anchor = 0;
DrawGeom draw_geom;
bool draw_flat_world = false;

uint32_t regs[REG_COUNT];
ShaderSetup vs;
uint32_t lighting_lut[24][256];
uint32_t lighting_lut_version = 0;
uint32_t fog_lut[128];

void before_save() {
    wide_sync_all();
    gpu::before_cpu_read(mem::VRAM_BASE, mem::VRAM_SIZE);
    gpu::before_cpu_read(mem::LINEAR_BASE, mem::LINEAR_SIZE);
}

void after_load(bool drop_host_images) {
    clear_texture_cache();
    if (drop_host_images) {
        wide_drop_all();
        gpu::invalidate(mem::VRAM_BASE, mem::VRAM_SIZE);
        gpu::invalidate(mem::LINEAR_BASE, mem::LINEAR_SIZE);
    }
    vs.code_version++;
    lighting_lut_version++;
}

uint32_t to_virtual(uint32_t paddr) {
    if (paddr >= 0x18000000 && paddr < 0x18000000 + mem::VRAM_SIZE) return paddr - 0x18000000 + mem::VRAM_BASE;
    if (paddr >= 0x20000000 && paddr < 0x28000000) return paddr - 0x20000000 + mem::LINEAR_BASE;
    return 0;
}

uint8_t *phys(uint32_t paddr, uint32_t size) {
    uint32_t v = to_virtual(paddr);
    if (!v || !size) return v ? mem::ptr(v) : nullptr;
    uint64_t end = uint64_t(v) + uint64_t(size);
    if (end > (uint64_t(1) << 32)) return nullptr;
    for (uint64_t page = mem::page_down(v); page < end; page += mem::PAGE)
        if (!mem::is_committed(uint32_t(page))) return nullptr;
    return mem::ptr(v);
}

namespace {

void count_draw(bool is_3d);
bool scene_flat_world = false; // of the bottom frame being drawn (FlatWorld)

// ---- uniform and program uploads ----

uint32_t float_buffer[4];
int float_words = 0;
uint32_t fixed_buffer[3];
int fixed_words = 0;

// default values of fixed (non-array) attributes, and the immediate-mode vertex being built
Vec4 fixed_attr[16];
Vec4 immediate[16];
int immediate_count = 0;

// unpacks four f24 values from three words (w in the high bits of the first)
Vec4 unpack_f24x4(const uint32_t *w) {
    return {{f24(w[2] & 0xFFFFFF), f24(((w[1] & 0xFFFF) << 8) | (w[2] >> 24)), f24(((w[0] & 0xFF) << 16) | (w[1] >> 16)),
             f24(w[0] >> 8)}};
}

void write_float_uniform(uint32_t value) {
    bool f32 = regs[VS_FLOAT_INDEX] >> 31;
    if (float_words < 0 || float_words >= 4) float_words = 0;
    float_buffer[float_words++] = value;
    if (float_words < (f32 ? 4 : 3)) return;
    float_words = 0;
    uint32_t index = regs[VS_FLOAT_INDEX] & 0xFF;
    Vec4 v;
    if (f32) {
        for (int i = 0; i < 4; i++) std::memcpy(&v[i], &float_buffer[3 - i], 4);
    } else {
        v = unpack_f24x4(float_buffer);
    }
    if (index < 96) vs.f[index] = v;
    regs[VS_FLOAT_INDEX] = (regs[VS_FLOAT_INDEX] & ~0xFFu) | ((index + 1) & 0xFF);
}

// ---- vertex loading ----

struct AttrSource {
    const uint8_t *data;
    uint32_t stride, type, count;
};

uint32_t attr_type_size(uint32_t type) { return type == 3 ? 4 : type == 2 ? 2 : 1; }

struct VertexLoader {
    AttrSource attrs[12] = {};
    uint32_t attr_count = 0, fixed_mask = 0;
    bool ok = true;

    VertexLoader() {
        uint32_t base = (regs[ATTR_BASE] & 0x1FFFFFFE) << 3;
        uint64_t formats = regs[ATTR_FORMAT_LO] | (uint64_t(regs[ATTR_FORMAT_HI] & 0xFFFF) << 32);
        fixed_mask = (regs[ATTR_FORMAT_HI] >> 16) & 0xFFF;
        attr_count = (regs[ATTR_FORMAT_HI] >> 28) + 1;
        for (uint32_t l = 0; l < 12; l++) {
            const uint32_t *r = &regs[ATTR_LOADER + 3 * l];
            uint32_t comps = r[2] >> 28, stride = (r[2] >> 16) & 0xFF;
            uint64_t list = r[1] | (uint64_t(r[2] & 0xFFFF) << 32);
            uint32_t offset = 0;
            for (uint32_t c = 0; c < comps; c++) {
                uint32_t attr = (list >> (4 * c)) & 0xF;
                if (attr >= 12) { // padding of 4, 8, 12 or 16 bytes
                    offset += (attr - 11) * 4;
                    continue;
                }
                uint32_t f = (formats >> (4 * attr)) & 0xF, type = f & 3, count = (f >> 2) + 1;
                uint32_t size = attr_type_size(type);
                offset = (offset + size - 1) & ~(size - 1);
                attrs[attr] = {nullptr, stride, type, count};
                uint32_t addr = base + r[0] + offset;
                // array data is validated lazily by `read` against the committed range
                uint32_t v = to_virtual(addr);
                attrs[attr].data = v && mem::is_committed(mem::page_down(v)) ? mem::ptr(v) : nullptr;
                offset += size * count;
            }
        }
    }

    void read(uint32_t index, Vec4 out[16]) const {
        for (uint32_t i = 0; i < attr_count && i < 12; i++) {
            const AttrSource &a = attrs[i];
            if ((fixed_mask >> i) & 1 || !a.data) {
                out[i] = fixed_attr[i];
                continue;
            }
            Vec4 v = {{0, 0, 0, 1}};
            const uint8_t *p = a.data + size_t(index) * a.stride;
            for (uint32_t c = 0; c < a.count; c++) {
                switch (a.type) {
                case 0: v[c] = float(int8_t(p[c])); break;
                case 1: v[c] = float(p[c]); break;
                case 2: v[c] = float(int16_t(load16(p + 2 * c))); break;
                default: std::memcpy(&v[c], p + 4 * c, 4);
                }
            }
            out[i] = v;
        }
    }

    // The same for `n` vertices, a row a component: attribute i goes to register dst[i].
    template <class IndexOf>
    void read_rows(int n, IndexOf &&index_of, uint32_t attributes, const uint8_t dst[16], ShaderRegisters &out) const {
        for (uint32_t i = 0; i < attributes; i++) {
            auto &to = out.v[dst[i]];
            const AttrSource *a = i < attr_count && i < 12 ? &attrs[i] : nullptr;
            if (!a) { // not loaded: zeros
                for (auto &row : to) std::fill_n(row, n, 0.0f);
                continue;
            }
            if ((fixed_mask >> i) & 1 || !a->data) {
                for (int c = 0; c < 4; c++) std::fill_n(to[c], n, fixed_attr[i][c]);
                continue;
            }
            const uint8_t *p[SHADER_BLOCK];
            for (int v = 0; v < n; v++) p[v] = a->data + size_t(index_of(v)) * a->stride;
            for (uint32_t c = 0; c < 4; c++) {
                float *row = to[c];
                if (c >= a->count) {
                    std::fill_n(row, n, c == 3 ? 1.0f : 0.0f);
                    continue;
                }
                switch (a->type) {
                case 0:
                    for (int v = 0; v < n; v++) row[v] = float(int8_t(p[v][c]));
                    break;
                case 1:
                    for (int v = 0; v < n; v++) row[v] = float(p[v][c]);
                    break;
                case 2:
                    for (int v = 0; v < n; v++) row[v] = float(int16_t(load16(p[v] + 2 * c)));
                    break;
                default:
                    for (int v = 0; v < n; v++) std::memcpy(&row[v], p[v] + 4 * c, 4);
                }
            }
        }
    }
};

// ---- vertex shading and primitive assembly ----

// vertex shader outputs -> semantics, per the output map registers
struct OutputMap {
    struct Entry {
        uint8_t reg, comp, sem;
    };
    Entry entries[64];
    int count = 0;
    uint32_t mask = 0;
    uint32_t entry = 0;
    uint32_t inputs = 0;
    uint8_t input_dst[16] = {};
    bool identity_inputs = true;

    OutputMap() {
        entry = regs[VS_ENTRY] & 0xFFFF;
        inputs = (regs[VS_INPUT_CONFIG] & 0xF) + 1;
        uint64_t input_map = regs[VS_INPUT_MAP_LO] | (uint64_t(regs[VS_INPUT_MAP_HI]) << 32);
        for (uint32_t i = 0; i < inputs; i++) {
            input_dst[i] = uint8_t((input_map >> (4 * i)) & 0xF);
            if (input_dst[i] != i) identity_inputs = false;
        }
        const uint32_t loader_attrs = std::min(((regs[ATTR_FORMAT_HI] >> 28) & 0xFu) + 1u, 12u);
        if (loader_attrs > inputs) identity_inputs = false;
        mask = regs[VS_OUTPUT_MASK] & 0xFFFF;
        uint32_t out_count = regs[VS_OUTPUT_COUNT] & 7, reg = 0;
        for (uint32_t k = 0; k < out_count; k++) {
            while (reg < 16 && !((mask >> reg) & 1)) reg++;
            if (reg >= 16) break;
            uint32_t m = regs[VS_OUTPUT_MAP + k];
            for (int c = 0; c < 4; c++) {
                uint32_t sem = (m >> (8 * c)) & 0x1F;
                if (sem < SEMANTIC_COUNT) entries[count++] = {uint8_t(reg), uint8_t(c), uint8_t(sem)};
            }
            reg++;
        }
    }
};

// colors are clamped to [0, 1] by magnitude
void clamp_color(Vertex &v) {
    for (int c = 0; c < 4; c++) v.a[COLOR + c] = std::fmin(std::fabs(v.a[COLOR + c]), 1.0f);
}

Vertex shade(const Vec4 attrs[16], const OutputMap &map) {
    Vec4 out[16] = {};
    if (map.identity_inputs) {
        run_shader(vs, map.entry, attrs, out);
    } else {
        Vec4 in[16] = {};
        for (uint32_t i = 0; i < map.inputs; i++) in[map.input_dst[i]] = attrs[i];
        run_shader(vs, map.entry, in, out);
    }

    Vertex v{};
    for (int i = 0; i < map.count; i++) {
        const auto &e = map.entries[i];
        v.a[e.sem] = out[e.reg][e.comp];
    }
    clamp_color(v);
    return v;
}

// `n` vertices, a block at a time where their program allows it; index_of(k): the k-th one's index
template <class IndexOf>
void shade_all(const VertexLoader &loader, const OutputMap &map, size_t n, IndexOf &&index_of, Vertex *to) {
    using namespace simd;
    static thread_local ShaderRegisters in = {}; // the registers nothing is loaded into stay zero
    ShaderRegisters out;
    static constexpr uint8_t IN_ORDER[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    const uint8_t *dst = map.identity_inputs ? IN_ORDER : map.input_dst;
    const uint32_t attributes = map.identity_inputs ? std::min(loader.attr_count, 12u) : map.inputs;
    const F4 one = splat(1.0f);
    bool together = true;
    for (size_t k = 0; k < n; k += SHADER_BLOCK) {
        const int count = int(std::min<size_t>(SHADER_BLOCK, n - k)), groups = (count + 3) / 4;
        // the last group is filled up with the last vertex again
        loader.read_rows(4 * groups, [&](int v) { return index_of(k + size_t(std::min(v, count - 1))); }, attributes, dst, in);
        for (uint32_t r = 0; r < 16; r++)
            if ((map.mask >> r) & 1) // what the program does not write
                for (auto &row : out.v[r]) std::fill_n(row, 4 * groups, 0.0f);
        const bool all = together && run_shader_block(vs, map.entry, in, out, 0, groups);
        together = all || n < 64; // a program that sends its vertices different ways may do it again
        for (int g = 0; g < groups; g++) {
            const int first = 4 * g, last = std::min(first + 4, count);
            if (!all && !run_shader_block(vs, map.entry, in, out, g, 1)) {
                for (int v = first; v < last; v++) {
                    Vec4 one_in[16], one_out[16] = {};
                    for (int r = 0; r < 16; r++)
                        for (int c = 0; c < 4; c++) one_in[r][c] = in.v[r][c][v];
                    run_shader(vs, map.entry, one_in, one_out);
                    for (int r = 0; r < 16; r++)
                        for (int c = 0; c < 4; c++) out.v[r][c][v] = one_out[r][c];
                }
            }
        }
        for (int v = 0; v < count; v++) to[k + size_t(v)] = Vertex{};
        for (int i = 0; i < map.count; i++) {
            const auto &e = map.entries[i];
            float *row = out.v[e.reg][e.comp];
            alignas(16) float value[SHADER_BLOCK];
            if (e.sem >= COLOR && e.sem < COLOR + 4) { // clamp_color
                for (int g = 0; g < groups; g++) {
                    const F4 x = load(row + 4 * g);
                    store(value + 4 * g, least(most(x, negate(x)), one));
                }
                row = value;
            }
            for (int v = 0; v < count; v++) to[k + size_t(v)].a[e.sem] = row[v];
        }
    }
    for (uint32_t i = 0; i < attributes; i++) std::memset(in.v[dst[i]], 0, sizeof in.v[0]);
}

// Widescreen: whether a draw fills the screen can only be told from all of its triangles (a
// tint drawn as a grid of quads, or as a camera-facing quad in 3D), so top-screen draws are
// collected first and passed on once the draw is complete.
std::vector<const Vertex *> deferred; // whole triangles, of the draw's vertices
bool deferring = false;

// every vertex on the original screen, together spanning its whole width and at least half its
// height as one mostly solid layer (a sunlight wedge covers ~83% of its bounding box and stops
// above the "Objective" bar; the bar itself is a thin strip, which keeps its size). The top screen is rotated: clip y runs along its width.
bool fills_screen(const std::vector<const Vertex *> &tris) {
    if (tris.empty()) return false;
    float xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f, area = 0;
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        float x[3], y[3];
        for (int k = 0; k < 3; k++) {
            const float *a = tris[i + size_t(k)]->a;
            if (a[POS + 3] <= 0) return false;
            x[k] = a[POS] / a[POS + 3], y[k] = a[POS + 1] / a[POS + 3];
            if (std::fabs(x[k]) > 1.02f || std::fabs(y[k]) > 1.02f) return false;
            xlo = std::min(xlo, x[k]), xhi = std::max(xhi, x[k]), ylo = std::min(ylo, y[k]), yhi = std::max(yhi, y[k]);
        }
        area += std::fabs((x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0])) / 2;
    }
    float height = xhi - xlo;
    if (screen_quarter(xlo, xhi, ylo, yhi)) return area >= 0.98f;
    if (ylo > -0.98f || yhi < 0.98f) return false;
    // reaching all four edges: a frame around the screen (e.g. the name entry's backdrop ring),
    // however little of the middle it covers
    if (xlo <= -0.98f && xhi >= 0.98f) return true;
    return height >= 1.0f && area >= 0.75f * height * (yhi - ylo);
}

// A flat draw that leaves some of the height free: panels, not a background, a fade or a frame around the screen.
bool panels(const std::vector<const Vertex *> &tris) {
    float xlo = 1e9f, xhi = -1e9f;
    for (const Vertex *v : tris) {
        if (std::fabs(v->a[POS + 3] - 1.0f) > 1e-4f) return false;
        xlo = std::min(xlo, v->a[POS]), xhi = std::max(xhi, v->a[POS]);
    }
    return xlo > -0.98f || xhi < 0.98f;
}

// ---- draw log: every draw of one frame, written with an F12 capture ----

std::mutex draw_log_lock;
std::string draw_log_path, draw_log_text;
std::atomic<int> draw_log_state{0}; // 0 off, 1 armed (starts with the next top frame), 2 recording
struct DrawStats {
    uint32_t tris, behind; // triangles, and those with a vertex behind the eye (w <= 0)
    float xlo, xhi, ylo, yhi; // normalized device coordinates of the vertices in front
    bool fills;
    int anchor; // widescreen: the side a 2D draw keeps its distance from (see side_of)
} stats;

void log_triangle(const Vertex *const v[3]) {
    stats.tris++;
    bool behind = false;
    for (int k = 0; k < 3; k++) {
        float w = v[k]->a[POS + 3];
        if (w <= 0) {
            behind = true;
            continue;
        }
        float x = std::clamp(v[k]->a[POS] / w, -9.0f, 9.0f), y = std::clamp(v[k]->a[POS + 1] / w, -9.0f, 9.0f);
        stats.xlo = std::min(stats.xlo, x), stats.xhi = std::max(stats.xhi, x);
        stats.ylo = std::min(stats.ylo, y), stats.yhi = std::max(stats.yhi, y);
    }
    stats.behind += behind;
}

void log_draw_begin() {
    stats = {0, 0, 1e9f, -1e9f, 1e9f, -1e9f, false, 0};
}

void log_draw_end(uint32_t n, bool indexed, float w) {
    if (draw_log_state.load(std::memory_order_relaxed) != 2) return;
    char line[512];
    std::snprintf(line, sizeof line,
                  "fb=%08x %ux%u n=%u%s topo=%u 3d=%d tris=%u behind=%u x=[%.2f,%.2f] y=[%.2f,%.2f] fills=%d anchor=%d "
                  "cull=%u depth=%x scissor=%u tex0=%08x %ux%u f%u blend=%u mask=%x vs=%x\n",
                  regs[COLOR_ADDR] << 3, regs[FB_DIM] & 0x7FF, ((regs[FB_DIM] >> 12) & 0x3FF) + 1, n,
                  indexed ? "i" : "", (regs[PRIMITIVE_CONFIG] >> 8) & 3, n && std::fabs(w - 1.0f) > 1e-4f, stats.tris,
                  stats.behind, stats.xlo, stats.xhi, stats.ylo, stats.yhi, stats.fills, stats.anchor, regs[CULL_MODE] & 3,
                  regs[DEPTH_COLOR_MASK] & 0x10F1, regs[SCISSOR_MODE] & 3, regs[TEX0_ADDR] << 3,
                  (regs[TEX0_DIM] >> 16) & 0x7FF, regs[TEX0_DIM] & 0x7FF, regs[TEX0_FORMAT] & 0xF,
                  (regs[COLOR_OP] >> 8) & 1, (regs[DEPTH_COLOR_MASK] >> 8) & 0xF, regs[VS_ENTRY] & 0xFFFF);
    std::lock_guard lk(draw_log_lock);
    draw_log_text += line;
}

// Which side a 2D draw is anchored to: -1 or 1 if it reaches that edge of the screen's width (an
// area name in the corner), sits in that half against the top or bottom edge (the loading
// screen's Jibanyan), or is drawn over something anchored (its text, if drawn apart); 0 for
// everything else: pieces that merely sit to one side of a centered element (a dialogue box's
// "continue" arrow), things reaching one edge but past the middle (most of a dialogue box), and 3D.
struct AnchoredBox {
    float xlo, xhi, ylo, yhi;
    int side;
};
std::vector<AnchoredBox> anchored; // this frame's, cleared when the top screen's frame is done
// this frame's 2D draws that reach neither side: something reaching a side but drawn over one of
// them is part of a centered whole (a talk sprite's body after its face) and stays with it
std::vector<AnchoredBox> centered;

// One half of a band across the touch screen, drawn in two pieces that meet in the middle (Inazuma
// Eleven 3's red "Entrée en frénésie !"): from one edge to the exact middle, with a strip of a
// picture drawn out at least four times. A panel over half the screen has a picture of its size.
bool half_band(const std::vector<const Vertex *> &tris, float ylo, float yhi) {
    const TargetGeometry tg = current_target_geometry();
    if (tg.screen != ScreenKind::Bottom || !(regs[TEX_CONFIG] & 1) || tris.size() != 6) return false; // one quad
    const bool left = std::fabs(ylo + 1.0f) < 0.01f && std::fabs(yhi) < 0.005f;
    const bool right = std::fabs(yhi - 1.0f) < 0.01f && std::fabs(ylo) < 0.005f;
    if (!left && !right) return false;
    // how much of the picture goes from one end of the piece to the other, by two corners at one
    // height; past its border a picture held there (wrap modes 0 and 1) only draws that border out
    const auto across = [](float from, float to, uint32_t size, uint32_t wrap) {
        if ((wrap & 3) < 2) from = std::clamp(from, 0.0f, 1.0f), to = std::clamp(to, 0.0f, 1.0f);
        return (to - from) * float(size);
    };
    for (const Vertex *a : tris)
        for (const Vertex *b : tris)
            if (std::fabs(a->a[POS + 1] - ylo) < 1e-4f && std::fabs(b->a[POS + 1] - yhi) < 1e-4f && std::fabs(a->a[POS] - b->a[POS]) < 1e-4f) {
                const float texels = std::hypot(across(a->a[TEX0], b->a[TEX0], (regs[TEX0_DIM] >> 16) & 0x7FF, (regs[TEX0_PARAM] >> 12) & 7),
                                                across(a->a[TEX0 + 1], b->a[TEX0 + 1], regs[TEX0_DIM] & 0x7FF, (regs[TEX0_PARAM] >> 8) & 7));
                return texels * 4.0f <= (yhi - ylo) / 2.0f * float(tg.visible_h);
            }
    return false;
}

int side_of(const std::vector<const Vertex *> &tris) {
    float xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
    for (const Vertex *t : tris) {
        const Vertex &v = *t;
        if (std::fabs(v.a[POS + 3] - 1.0f) > 1e-4f) return 0;
        xlo = std::min(xlo, v.a[POS]), xhi = std::max(xhi, v.a[POS]);
        ylo = std::min(ylo, v.a[POS + 1]), yhi = std::max(yhi, v.a[POS + 1]);
    }
    auto overlaps = [&](const AnchoredBox &b) { return xlo < b.xhi && b.xlo < xhi && ylo < b.yhi && b.ylo < yhi; };
    bool at_side = ylo <= -0.97f || yhi >= 0.97f, at_top_or_bottom = xlo <= -0.97f || xhi >= 0.97f;
    // across the whole width (a banner along the bottom, a menu's title bar): it stretches to the
    // new edges, so it takes no side, and what's on it keeps to its own (an icon at the banner's end)
    if ((ylo <= -0.95f && yhi >= 0.95f) || half_band(tris, ylo, yhi)) {
        stats.anchor = 0;
        draw_geom = {true, xlo, xhi, ylo, yhi, 0, 0, false, true, true};
        return 0;
    }
    // particles scattered over the scene (Blasters' battle sparkles: one draw, many small quads),
    // not a piece of HUD: over half the screen both ways, made of triangles far smaller than that.
    // Its box overlaps everything, so it neither takes a side nor keeps the HUD it covers from its
    // own. A menu window as large has large triangles and still holds its pieces together
    if (xhi - xlo > 1.0f && yhi - ylo > 1.0f && tris.size() >= 24) {
        float largest = 0;
        for (size_t i = 0; i + 2 < tris.size(); i += 3) {
            const float *a = tris[i]->a, *b = tris[i + 1]->a, *c = tris[i + 2]->a;
            largest = std::max(largest, std::fabs((b[POS] - a[POS]) * (c[POS + 1] - a[POS + 1]) -
                                                  (b[POS + 1] - a[POS + 1]) * (c[POS] - a[POS])) / 2);
        }
        if (largest < 0.02f * (xhi - xlo) * (yhi - ylo)) {
            stats.anchor = 0;
            draw_geom = {true, xlo, xhi, ylo, yhi, 0, 0, false, true, false};
            return 0;
        }
    }
    // On the widened bottom touch screen, keep 2D touch controls and menus centered at their
    // exact 4:3 touch coordinates (anchor = 0); full-width bars only stretch when 3D is active.
    if (current_target_geometry().screen == ScreenKind::Bottom ||
        (!top_has_3d() && !screen_widescreen_3d(ScreenKind::Top))) {
        stats.anchor = 0;
        draw_geom = {true, xlo, xhi, ylo, yhi, 0, 0, false, false, false};
        return 0;
    }
    int side = 0;
    if (ylo <= -0.97f && yhi < 0.0f) side = -1;
    else if (yhi >= 0.97f && ylo > 0.0f) side = 1;
    else if (at_top_or_bottom && !at_side && (yhi < 0.0f || ylo > 0.0f)) side = yhi < 0.0f ? -1 : 1;
    int own = side;
    if (!side && !at_side) // drawn over an anchored element?
        for (const AnchoredBox &b : anchored)
            if (overlaps(b)) side = b.side;
    if (side && at_side)
        for (const AnchoredBox &b : centered)
            if (overlaps(b)) side = 0;
    if (side) anchored.push_back({xlo, xhi, ylo, yhi, side});
    else if (!at_side) centered.push_back({xlo, xhi, ylo, yhi, 0});
    stats.anchor = side;
    draw_geom = {true, xlo, xhi, ylo, yhi, side, own, at_side && !own, false, false};
    return side;
}

// The vertex program asks whether the projection is flat, by the last number of its w row, and has the model's place in its
// own rows: Inazuma Eleven 3's, for all its 3D. See photo::move_scene.
bool tells_flat() {
    static uint32_t version = 0;
    static bool tells = false;
    if (version == vs.code_version) return tells;
    version = vs.code_version;
    bool asks = false, places = false;
    for (const uint32_t op : vs.code) {
        const uint32_t from = (op >> 12) & 0x7F; // the first source, 0x20 and up: a constant
        asks = asks || (op >> 26 == 0x13 && from == 0x20 + photo::kProjection + 3);
        places = places || (op >> 26 == 0x02 && from == 0x20 + photo::kModelView);
    }
    return tells = asks && places;
}

// Photo mode's free camera, around one draw: the projection the program reads is the moved one.
class PhotoDraw {
public:
    PhotoDraw() {
        if (!photo::camera) return;
        const ScreenKind kind = current_target_geometry().screen;
        if (kind != ScreenKind::Top && kind != ScreenKind::Bottom) return;
        screen_ = kind == ScreenKind::Top ? 0 : 1;
        std::memcpy(kept_, vs.f[photo::kProjection].v, sizeof kept_);
        std::memcpy(rows_, kept_, sizeof rows_);
        if (!photo::is_perspective(rows_)) return;
        std::memcpy(place_, vs.f[photo::kModelView].v, sizeof place_);
        const photo::View &view = photo::camera->view;
        const double pivot = photo::camera->pivot[screen_];
        if (tells_flat()) {
            float place[3][4];
            std::memcpy(place, place_, sizeof place);
            photo::move_scene(rows_, place, view, pivot);
            std::memcpy(vs.f[photo::kModelView].v, place, sizeof place);
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 3; c++) shift_[r] += rows_[r][c] * (place[c][3] - place_[c][3]);
        } else {
            photo::move_projection(rows_, view, pivot);
        }
        std::memcpy(vs.f[photo::kProjection].v, rows_, sizeof rows_);
        moved_ = true;
    }
    ~PhotoDraw() {
        if (moved_) std::memcpy(vs.f[photo::kProjection].v, kept_, sizeof kept_), std::memcpy(vs.f[photo::kModelView].v, place_, sizeof place_);
        measuring = nullptr;
    }
    PhotoDraw(const PhotoDraw &) = delete;
    PhotoDraw &operator=(const PhotoDraw &) = delete;

    // From a place the game's camera sees to the picture: the projection, with what was moved in the model's place.
    void whole(round_models::Rows &rows) const {
        for (int r = 0; r < 4; r++) rows[size_t(r)][3] += shift_[r];
    }

    // After its vertices: true when it is left out of the picture.
    bool hidden(const std::vector<Vertex> &vertices) {
        if (screen_ < 0) return false;
        photo::Camera &camera = *photo::camera;
        bool flat = true;
        for (size_t i = 0; i < vertices.size() && flat; i++) flat = std::fabs(vertices[i].a[POS + 3] - 1.0f) <= 1e-4f;
        if (flat) return camera.flat_hidden[screen_];
        if (moved_) camera.draws_3d[screen_]++;
        for (size_t i = 0; i < vertices.size() && moved_; i += 16)
            if (vertices[i].a[POS + 3] > 0) camera.depths[screen_].push_back(vertices[i].a[POS + 3]);
        measuring = moved_ && camera.measures ? &camera.seen[screen_] : nullptr;
        return false;
    }

    static void measure(const Vertex &a, const Vertex &b, const Vertex &c) {
        float p[3][3];
        const Vertex *const from[3] = {&a, &b, &c};
        for (int i = 0; i < 3; i++) p[i][0] = from[i]->a[POS], p[i][1] = from[i]->a[POS + 1], p[i][2] = from[i]->a[POS + 3];
        measuring->triangle(p);
    }
    static inline photo::Depths *measuring = nullptr;

private:
    int screen_ = -1;
    bool moved_ = false;
    float kept_[4][4], rows_[4][4], place_[3][4], shift_[4] = {};
};

// The pitch of a match, on the touch screen: a scene seen straight from above, whose vertices all have w = 1 as 2D has.
// It writes the depth, which the 2D does not, and goes beside the 4:3 picture. The picture is then widened as for 3D, but
// it is not said to have 3D: what the frontend puts in front (a technique on the top screen) is chosen with that.
class FlatWorld {
public:
    void start() {
        maybe_ = flat_pitch_game.load(std::memory_order_relaxed) && current_target_geometry().screen == ScreenKind::Bottom && (regs[DEPTH_COLOR_MASK] & 0x1001) == 0x1001;
        draw_flat_world = false;
        lo_ = 1e9f, hi_ = -1e9f;
    }
    void add(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
        if (!maybe_) return;
        for (const Vertex *v : {&v0, &v1, &v2}) {
            if (std::fabs(v->a[POS + 3] - 1.0f) > 1e-4f) {
                maybe_ = draw_flat_world = false;
                return;
            }
            const float y = v->a[POS + 1];
            draw_flat_world |= std::fabs(y) > 1.05f;
            lo_ = std::min(lo_, y), hi_ = std::max(hi_, y);
        }
    }
    // Whether the draw was part of it. The triangles given one vertex at a time, after it, are not looked at.
    bool finish() {
        const bool was = draw_flat_world;
        maybe_ = draw_flat_world = false;
        if (was) columns.add(lo_, hi_);
        return was;
    }
    SceneColumns columns; // of the bottom frame being drawn

private:
    bool maybe_ = false;
    float lo_ = 0, hi_ = 0;
} flat_world;

// The added light and weather, on the game thread. Once per picture of the lower screen: where the game is and what is in
// the air there. The mist goes on each draw of the world through the PICA's fog stage; the light and what falls are drawn
// once, between the world and the first flat layer over it (menus, texts and fades stay above, untouched).
struct GuestMem {
    bool readable(uint32_t addr, uint32_t count) const {
        return count && addr <= UINT32_MAX - (count - 1) && mem::is_committed(addr) && mem::is_committed(addr + count - 1);
    }
    uint8_t u8(uint32_t addr) const { return *mem::ptr(addr); }
    uint32_t u32(uint32_t addr) const { uint32_t value; std::memcpy(&value, mem::ptr(addr), sizeof value); return value; }
};
struct Atmosphere {
    bool looked = false, here = false; // this picture: the place was read; something is added to it
    float sun = 0;                     // how much of the sun is on it (lighting = full)
    bool world = false, done = false;  // its world has begun; what falls in it has been drawn
    bool match = false, flat = false;  // a match; its pitch seen from above, on this picture
    ScreenKind screen = ScreenKind::Bottom; // where that world is
    double seconds = 0;
    bool aimed = false; // the memory has a camera
    bool exact = false; // the camera is the one the ground was drawn with
    daylight::Tint painted;
    weather::Sky sky;
    weather::Air air; // over this picture: none when a technique has left the stadium for a place of its own
    weather::Stadium stadium;
    weather::Camera camera;
    std::array<uint32_t, 17> frame{}; // the registers of kFrame as the world had them: the flat layers have their own
    // the mist's table, made again when the mist, the camera's distance or its projection moves
    std::shared_ptr<const weather::Lut> table;
    weather::Depth table_depth;
    float table_look = 0, table_fog = -1, table_cover = 0;
    // the draw under way
    bool misty = false;
    weather::Fog fog;
    weather::DrawGuard guard;
    bool deep = false; // the scenery is being measured for the weather that knows it
    weather::Volume volume;
    daylight::Look looks;
    std::array<char, 7> map{};
    std::vector<std::array<uint32_t, 9>> cloths; // the registers of kCloth, for each draw measured
    bool cloth = false;                          // the draw under way has its own
} atmosphere;

// How the world lands on the screen: where it is drawn, its window, its depths and what it may write.
constexpr std::array<uint32_t, 17> kFrame = {COLOR_ADDR, DEPTH_ADDR, FB_DIM, COLOR_FORMAT, DEPTH_FORMAT, VIEWPORT_WIDTH, VIEWPORT_HEIGHT, VIEWPORT_XY, SCISSOR_MODE, SCISSOR_MIN, SCISSOR_MAX, DEPTH_SCALE,
                                             DEPTH_OFFSET, DEPTHMAP_ENABLE, COLOR_WRITE_ALLOW, DEPTH_STENCIL_READ_ALLOW, DEPTH_STENCIL_WRITE_ALLOW};
// What a draw is painted with: the first texture, its test and the sides it shows.
constexpr std::array<uint32_t, 9> kCloth = {TEX_CONFIG, TEX0_BORDER, TEX0_DIM, TEX0_PARAM, TEX0_PARAM + 1, TEX0_ADDR, TEX0_FORMAT, ALPHA_TEST, CULL_MODE};
constexpr int kModelView = 3; // where the programs of the game keep a model turned into the view, 3 rows
constexpr int kModelPlace = 26; // and its place in the world: this row ends with its height

void next_atmosphere() {
    sky_drawn.store(atmosphere.here && atmosphere.world, std::memory_order_relaxed);
    audio::weather_air.show(atmosphere.here && atmosphere.world ? atmosphere.sky.air : weather::Air{});
    if (!atmosphere.world || atmosphere.flat || !atmosphere.match) atmosphere.stadium.leave(); // the next scene starts in it
    atmosphere.looked = atmosphere.here = atmosphere.world = atmosphere.done = atmosphere.flat = false;
}

// The player's clock and date. NTR_SKY_AT: seconds since 1970, for tests; the game's own time then goes on from there.
weather::When when_it_is(double seconds) {
    static const char *const asked = std::getenv("NTR_SKY_AT");
    static const double from = (asked ? std::atof(asked) : double(std::time(nullptr))) - seconds;
    static weather::When when;
    static std::time_t read = -1;
    when.date = from + seconds;
    const std::time_t now = asked ? std::time_t(when.date) : std::time(nullptr);
    if (now != read) {
        read = now;
        if (const std::tm *local = std::localtime(&now)) when.minutes = local->tm_hour * 60 + local->tm_min, when.month = local->tm_mon + 1;
    }
    when.seasons = sky_seasons.load(std::memory_order_relaxed);
    return when;
}

void look_at_atmosphere() {
    Atmosphere &a = atmosphere;
    a.looked = true, a.deep = false;
    const auto hour = daylight_mode.load(std::memory_order_relaxed);
    const auto weather_now = weather_mode.load(std::memory_order_relaxed);
    if (!daylight_supported() || console_look()) return;
    a.seconds = double(kernel::ticks()) / 268111856.0; // the game's clock: pauses hold it, fast-forward carries it
    a.sun = 0;
    const bool sunny = soft_shadows::sunny.load(std::memory_order_relaxed);
    if (!sunny && hour == daylight::Mode::Default && weather_now == weather::Mode::Default && !a.sky.active() && a.volume.puddles.wet() <= 0 && a.volume.snow.much() <= 0) return a.sky.rest(a.seconds);
    const daylight::Where w = daylight::where(GuestMem{});
    if (w.place == daylight::Place::None) return;
    a.sky.step(w, weather_now, hour, a.seconds, when_it_is(a.seconds));
    a.painted = daylight::painted(w.place);
    a.match = w.match, a.air = a.match && a.stadium.away() ? weather::Air{} : a.sky.air;
    a.sun = sunny ? weather::sunlight(a.sky, w) : 0;
    a.looks = daylight::look_of(GuestMem{});
    const bool aimed = a.camera.aim(a.looks);
    if (a.match) a.camera.look = weather::kSceneLook;
    static const bool volume = !std::getenv("NTR_WEATHER_VOLUME") || std::strcmp(std::getenv("NTR_WEATHER_VOLUME"), "0") != 0; // 0: without it, to compare
    const bool known = volume && !a.match && weather::volume_place(w.name());
    if (known && !daylight::cold(w.name())) { // the snow country is white as the game made it
        const bool settled = a.seconds >= a.sky.since + weather::kChange;
        a.volume.puddles.pass(w.name(), a.sky.air.rain, settled, a.seconds);
        // none lies on a pitch, as in the match that follows
        a.volume.snow.pass(w.name(), a.sky.air.snow > 0 && !daylight::stadium(w.name()) ? .7f + .3f * a.sky.air.snow : 0, settled, a.seconds, 90, a.sky.air.rain > 0 ? 40 : 150);
        if (a.volume.snow.much() <= 0) a.volume.prints.clear();
    } else {
        a.volume.puddles.clear(), a.volume.snow.clear(), a.volume.prints.clear();
    }
    a.volume.lamps = {weather::nearest(weather::lamps_of(w.name()), a.looks.at[0], a.looks.at[2], a.volume.near), weather::Lamplight::needed(weather::over_world(a.sky))};
    a.map = w.map;
    // the water stays a while after the rain, and the snow
    const bool lies = a.volume.puddles.wet() > 0 || a.volume.snow.much() > 0;
    a.here = (a.sky.active() || lies) && (aimed || a.match);
    a.aimed = aimed, a.exact = false;
    a.deep = known && a.here && (a.sky.air.fog > 0 || a.sky.air.rain > 0 || a.sky.air.petals > 0 || lies || a.volume.lamps.lit());
    a.volume.seen.clear(), a.volume.marks.clear(), a.cloths.clear();
}

void start_mist() {
    Atmosphere &a = atmosphere;
    const unsigned test = (regs[DEPTH_COLOR_MASK] >> 4) & 7u;
    // the game's own fog always wins; the depth must grow with the distance, as everywhere in this game
    const float cover = a.match ? std::round(weather::cover_of(a.air) * 64) / 64 : 0;
    if ((a.air.fog <= 0 && cover <= 0) || (regs[TEV_BUFFER_CONFIG] & 7u) == 5u || (test != 4 && test != 5)) return;
    const weather::Depth depth = weather::depth_of(a.camera.projection, f24(regs[DEPTH_SCALE]), f24(regs[DEPTH_OFFSET]), !(regs[DEPTHMAP_ENABLE] & 1));
    if (!depth.valid()) return;
    // by steps, not to make and upload a table for each breath of the camera
    const float look = std::exp(std::round(std::log(a.camera.look) * 50) / 50), fog = std::round(a.air.fog * 64) / 64;
    if (fog <= 0 && cover <= 0) return;
    if (!a.table || look != a.table_look || fog != a.table_fog || cover != a.table_cover || depth != a.table_depth) {
        a.table = std::make_shared<const weather::Lut>(weather::make_lut(depth, look, fog, cover));
        a.table_look = look, a.table_fog = fog, a.table_cover = cover, a.table_depth = depth;
    }
    // light added to the picture fades into the mist, rather than turning into it
    const bool adds = ((regs[COLOR_OP] >> 8) & 1) && ((regs[BLEND_FUNC] >> 20) & 0xF) == 1;
    const daylight::Tint colour = adds ? daylight::Tint{0, 0, 0} : (a.match ? weather::mist_of_match(a.sky.light) : weather::kMist) * a.painted;
    a.fog = {a.table, {uint8_t(std::lround(255 * colour.r)), uint8_t(std::lround(255 * colour.g)), uint8_t(std::lround(255 * colour.b))}};
    a.misty = true;
}

// The sun as the picture's camera has it: the world's, then turned with the free camera of the photo mode.
void shine_sun() {
    const Atmosphere &a = atmosphere;
    const bool large = a.screen == ScreenKind::Top;
    if (a.match && a.stadium.away()) return soft_shadows::shine(large, {});
    float way[3] = {};
    for (int r = 0; r < 3; r++)
        for (int i = 0; i < 3; i++) way[r] += a.camera.view[r][i] * soft_shadows::kSunWay[i];
    if (photo::camera && photo::camera->view.moved()) {
        double m[4][4];
        photo::scene_transform(photo::camera->view, photo::camera->pivot[large ? 0 : 1], m);
        const float still[3] = {way[0], way[1], way[2]};
        for (int r = 0; r < 3; r++) way[r] = float(m[r][0] * still[0] + m[r][1] * still[1] + m[r][2] * still[2]);
    }
    soft_shadows::shine(large, {way[0], way[1], way[2], a.sun});
}

// Before each draw: does it belong to the world, and is this the moment for what falls in it?
void draw_falling();
void start_atmosphere() {
    Atmosphere &a = atmosphere;
    a.misty = false, a.fog = {}, a.guard = {}, a.cloth = false;
    const ScreenKind screen = current_target_geometry().screen;
    if ((a.looked && !a.here && a.sun <= 0) || (screen != ScreenKind::Bottom && screen != ScreenKind::Top)) return;
    if (!a.looked) look_at_atmosphere();
    // the towns are on the lower screen; a match has its pitch there and its scenes on the upper one
    if ((!a.here && a.sun <= 0) || a.done || screen != (a.world ? a.screen : a.match ? screen : ScreenKind::Bottom)) return;
    float projection[4][4];
    std::memcpy(projection, vs.f[photo::kProjection].v, sizeof projection);
    float rows[3][4];
    std::memcpy(rows, vs.f[kModelView].v, sizeof rows);
    if (weather::Pitch pitch; a.match && !a.world && screen == ScreenKind::Bottom && !photo::is_perspective(projection)) {
        if ((regs[DEPTH_COLOR_MASK] & 1u) && weather::pitch_rows(rows, pitch) && weather::over_pitch(a.camera, pitch)) {
            a.world = a.flat = true, a.screen = screen;
            a.stadium.leave(), a.air = a.sky.air; // the technique before it may have ended elsewhere
            for (size_t i = 0; i < kFrame.size(); i++) a.frame[i] = regs[kFrame[i]];
        }
    } else if (a.flat) {
        if (weather::panel_rows(rows)) a.done = true, a.here ? draw_falling() : void();
    } else if (photo::is_perspective(projection)) {
        if (!(regs[DEPTH_COLOR_MASK] & 1u) || !a.aimed) return; // a sky drawn first, behind everything
        if (!a.world) std::memcpy(a.camera.projection, projection, sizeof projection), a.world = true, a.screen = screen;
        if (!a.exact) a.exact = a.match ? a.camera.take_scene(rows) : a.camera.take(rows);
        for (size_t i = 0; i < kFrame.size(); i++) a.frame[i] = regs[kFrame[i]];
        if (a.match && a.stadium.pass(vs.f[kModelPlace].v[3], regs[TEX0_ADDR])) a.air = a.stadium.away() ? weather::Air{} : a.sky.air;
        if (a.sun > 0) shine_sun();
        if (!a.here) return;
        start_mist();
    } else if (a.world) {
        a.done = true;
        if (a.here) draw_falling();
    }
}

void draw_with_atmosphere(const Vertex &a, const Vertex &b, const Vertex &c) {
    if (atmosphere.misty) {
        const bool world = !draw_fills_screen && weather::world_triangle(a.a[POS + 3], b.a[POS + 3], c.a[POS + 3]);
        atmosphere.guard.triangle(world);
        if (world)
            for (const Vertex *v : {&a, &b, &c}) atmosphere.guard.vertex(&v->a[POS]);
    }
    const bool hides = (regs[DEPTH_COLOR_MASK] & 0x1000u) != 0;
    auto &list = hides ? atmosphere.volume.seen : atmosphere.volume.marks;
    if (atmosphere.deep && atmosphere.world && !atmosphere.done && !draw_fills_screen && current_target_geometry().screen == atmosphere.screen &&
        weather::world_triangle(a.a[POS + 3], b.a[POS + 3], c.a[POS + 3]) && (hides ? list.size() < weather::Volume::kMost : list.size() < weather::Volume::kMostMarks && atmosphere.volume.snow.much() > 0)) {
        if (!atmosphere.cloth) {
            atmosphere.cloth = true;
            auto &kept = atmosphere.cloths.emplace_back();
            for (size_t i = 0; i < kCloth.size(); i++) kept[i] = regs[kCloth[i]];
        }
        weather::Volume::Shape &shape = list.emplace_back();
        shape.cloth = uint32_t(atmosphere.cloths.size() - 1);
        const Vertex *v[3] = {&a, &b, &c};
        for (int i = 0; i < 3; i++) std::memcpy(shape.clip[i], &v[i]->a[POS], 16), std::memcpy(shape.paint[i], &v[i]->a[TEX0], 8);
    }
    draw_triangle(a, b, c);
}

// The light of the hour over the whole world, then the mist's banks and what falls, tested against the world's depth.
void draw_falling() {
    Atmosphere &a = atmosphere;
    static uint32_t kept[REG_COUNT];
    std::memcpy(kept, regs, sizeof kept);
    const uint32_t depth_test = 4u << 4 | 1u; // closer than what is there; no depth written
    for (size_t i = 0; i < kFrame.size(); i++) regs[kFrame[i]] = a.frame[i];
    regs[TEX_CONFIG] = 0, regs[TEV_BUFFER_CONFIG] = 0, regs[LIGHTING_OFF] = 1;
    static constexpr uint32_t stages[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
    for (uint32_t stage : stages) { // the corners' colour, then the same through the other stages
        regs[stage] = stage == stages[0] ? 0 : 0x000F000F;
        for (uint32_t i = 1; i < 5; i++) regs[stage + i] = 0;
    }
    regs[CULL_MODE] = 0, regs[ALPHA_TEST] = 0, regs[STENCIL_TEST] = 0;
    regs[COLOR_OP] = (regs[COLOR_OP] & ~0x3FFu) | 0x100u;
    const bool filled = draw_fills_screen;
    const int anchor = draw_anchor;
    draw_anchor = 0;

    a.air.ease = photo::camera ? 0 : sky_ease.load(std::memory_order_relaxed); // a photo has the time
    a.misty = false; // a world with nothing flat over it still had it: ours is not to be veiled twice
    const daylight::Tint left = a.match && a.stadium.away() ? a.sky.light : weather::over_world(a.sky);
    // one colour over the whole picture, the margins of a wide screen too
    const auto cover = [&](daylight::Tint colour, float alpha, uint32_t blend) {
        regs[BLEND_FUNC] = blend, regs[DEPTH_COLOR_MASK] = 0x700u;
        draw_fills_screen = true;
        begin_draw();
        Vertex v[4]{};
        for (int i = 0; i < 4; i++) {
            v[i].a[POS] = i & 1 ? 1.0f : -1.0f, v[i].a[POS + 1] = i & 2 ? 1.0f : -1.0f, v[i].a[POS + 2] = -.5f, v[i].a[POS + 3] = 1;
            v[i].a[COLOR] = colour.r, v[i].a[COLOR + 1] = colour.g, v[i].a[COLOR + 2] = colour.b, v[i].a[COLOR + 3] = alpha;
        }
        draw_triangle(v[0], v[1], v[2]), draw_triangle(v[1], v[3], v[2]);
        end_draw();
    };
    constexpr uint32_t over = 1u << 28 | 0u << 24 | 7u << 20 | 6u << 16;
    if (left.active()) cover(left, 1, 1u << 28 | 0u << 24 | 2u << 20 | 0u << 16); // what is there times ours; alpha: kept
    if (a.flat && a.air.fog > 0) cover(weather::mist_of_match(a.sky.light) * a.painted * a.sky.light, weather::kPitchVeil * a.air.fog, over);
    draw_fills_screen = false;
    weather::Camera camera = a.camera;
    if (photo::camera) photo::move_projection(camera.projection, photo::camera->view, photo::camera->pivot[a.screen == ScreenKind::Top ? 0 : 1]);
    const auto dress = [&](uint32_t cloth) {
        for (size_t i = 0; i < kCloth.size(); i++) regs[kCloth[i]] = a.cloths[cloth][i];
    };
    const auto undress = [&] { regs[TEX_CONFIG] = 0, regs[ALPHA_TEST] = 0, regs[CULL_MODE] = 0; };
    std::vector<Texture> textures;
    const auto paint = [&](uint32_t cloth, float u, float v) {
        if (textures.empty()) textures.resize(a.cloths.size());
        Texture &t = textures[cloth];
        if (!t.data) dress(cloth), t = load_texture(0), undress();
        if (!t.data) return daylight::Tint{0, 0, 0};
        const Rgba c = sample_texture(t, u, v);
        return daylight::Tint{float(c.r), float(c.g), float(c.b)};
    };
    const bool deep = a.deep && a.volume.settle(camera, a.looks, a.air, {a.map.data(), a.map.size()}, a.seconds, paint);
    regs[DEPTH_COLOR_MASK] = 0x700u | (a.flat ? 0 : depth_test); // the pitch has one depth: over it all
    int triangles = 0;
    const auto out = [&](uint32_t id, const weather::Corner &p, const weather::Corner &q, const weather::Corner &r) {
        Vertex v[3]{};
        const weather::Corner *corners[3] = {&p, &q, &r};
        for (int i = 0; i < 3; i++) std::memcpy(&v[i].a[POS], corners[i]->clip, 16), std::memcpy(&v[i].a[COLOR], corners[i]->rgba, 16);
        if (gpu::active()) gpu::drifting(id);
        draw_triangle(v[0], v[1], v[2]);
        triangles++;
    };
    // What stands there, a draw for each of the game's: the texture gives its holes, the corners their colour.
    uint32_t cloth = UINT32_MAX;
    const auto again = [&](const weather::Volume::Shape &shape, const weather::Corner (&k)[3], const float (&on)[3][2]) {
        if (shape.cloth != cloth) {
            if (cloth != UINT32_MAX) end_draw();
            cloth = shape.cloth, dress(cloth);
            if (regs[BLEND_FUNC] == over) regs[ALPHA_TEST] = 0; // thin snow is drawn too
            begin_draw();
        }
        Vertex v[3]{};
        for (int i = 0; i < 3; i++) std::memcpy(&v[i].a[POS], k[i].clip, 16), std::memcpy(&v[i].a[COLOR], k[i].rgba, 16), std::memcpy(&v[i].a[TEX0], on[i], 8);
        draw_triangle(v[0], v[1], v[2]);
        triangles++;
    };
    const auto all_again = [&] {
        if (cloth != UINT32_MAX) end_draw();
        cloth = UINT32_MAX, undress();
    };
    // On a scene of a match only the ground takes them, the players stand in front of it; seen from above, all of it does.
    if (const float shade = weather::cloud_shade(a.air, a.sky.light * a.painted); shade > 0) {
        const uint32_t mask = regs[DEPTH_COLOR_MASK];
        regs[BLEND_FUNC] = 1u << 28 | 0u << 24 | 2u << 20 | 0u << 16, regs[DEPTH_COLOR_MASK] = 0x700u | (a.match && !a.flat ? depth_test : 0);
        begin_draw();
        weather::cloud_shadows(camera, a.match ? 0 : a.looks.at[1], a.match ? 15.0f : 7.5f, shade, a.sky.travel, out);
        if (gpu::active()) gpu::drifting(weather::kCloudTriangles);
        end_draw();
        regs[DEPTH_COLOR_MASK] = mask;
    }
    // where the game painted the evening, the snow would look like sand: only some of that colour
    const daylight::Tint snowy = left * daylight::mix(a.painted, {.72f, .74f, .80f}, a.painted.r > a.painted.b ? .85f : 0);
    if (deep && a.volume.snow.much() > 0) {
        regs[BLEND_FUNC] = over, regs[0x0C0] = 3u << 16, regs[0x0C2] = 1u << 16; // alpha: the corners' times the texture's
        static_assert(kCloth[7] == ALPHA_TEST);
        const auto holes = [&](const weather::Volume::Shape &shape) { return (a.cloths[shape.cloth][7] & 1u) != 0; };
        weather::find_shadows(a.volume, camera), weather::tread(a.volume, a.air.snow, a.seconds);
        weather::snow_cover(a.volume, camera, a.air, snowy, gpu::active(), holes, again);
        all_again(), regs[0x0C0] = 0, regs[0x0C2] = 0;
        begin_draw();
        weather::footprints(a.volume, camera, a.air, snowy, out);
        if (gpu::active()) gpu::drifting(weather::Footprints::kMost * weather::kPrintTriangles);
        end_draw();
    }
    if (deep && a.volume.lamps.lit()) {
        regs[BLEND_FUNC] = 1u << 28 | 0u << 24 | 1u << 20 | 4u << 16; // what is there, and ours times it; alpha: kept
        begin_draw();
        weather::lamplight(a.volume, camera, out);
        if (gpu::active()) gpu::drifting(weather::kPoolTriangles);
        end_draw();
        regs[0x0C0] = 3u << 16;
        weather::lamplit(a.volume, camera, gpu::active(), again);
        all_again(), regs[0x0C0] = 0;
    }
    regs[BLEND_FUNC] = over;
    if (a.air.active() || deep) {
        begin_draw();
        const daylight::Tint lit = left * a.painted;
        if (deep) weather::surroundings(a.volume, camera, a.air, lit, a.seconds, [&](uint32_t id, const auto &...k) { out(weather::kFallingTriangles + id, k...); });
        weather::falling(camera, a.air, lit, a.sky.travel, out, deep ? &a.volume.relief : nullptr, deep ? a.volume.lamps : weather::Lamplight{});
        if (gpu::active()) gpu::drifting(weather::kFallingTriangles + (deep ? weather::kVolumeTriangles : 0));
        end_draw();
    }
    LOG_GPU("added sky: light %.2f/%.2f/%.2f fog %.2f rain %.2f snow %.2f leaves %.2f petals %.2f clouds %.2f wind %.2f, %d triangles", double(left.r),
            double(left.g), double(left.b), double(a.air.fog), double(a.air.rain), double(a.air.snow),
            double(a.air.leaves), double(a.air.petals), double(a.air.clouds), double(a.air.wind), triangles);
    draw_fills_screen = filled, draw_anchor = anchor;
    std::memcpy(regs, kept, sizeof kept);
}
// The box of a 2D draw on the touch screen, for the columns its page draws on (page_columns.h), in widescreen only, and for
// a page of Inazuma Eleven GO over a match.
class PageDraw {
public:
    void start() {
        int margin = 0, scale = 1;
        requested_enhancement(&margin, &scale);
        wide_ = margin > 0;
        flat_ = (wide_ || !flat_pitch_supported()) && current_target_geometry().screen == ScreenKind::Bottom;
        xlo_ = ylo_ = 1e9f, xhi_ = yhi_ = -1e9f, alpha_ = 1.0f, bands_.clear();
    }
    void add(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
        if (!flat_) return;
        for (const Vertex *v : {&v0, &v1, &v2}) {
            if (std::fabs(v->a[POS + 3] - 1.0f) > 1e-4f) {
                flat_ = false;
                return;
            }
            xlo_ = std::min(xlo_, v->a[POS]), xhi_ = std::max(xhi_, v->a[POS]);
            ylo_ = std::min(ylo_, v->a[POS + 1]), yhi_ = std::max(yhi_, v->a[POS + 1]);
            alpha_ = std::min(alpha_, v->a[COLOR + 3]);
        }
        if (flat_pitch_supported()) return;
        const auto [xlo, xhi] = std::minmax({v0.a[POS], v1.a[POS], v2.a[POS]});
        const auto [ylo, yhi] = std::minmax({v0.a[POS + 1], v1.a[POS + 1], v2.a[POS + 1]});
        bands_.add(xlo, xhi, ylo, yhi, {v0.a[TEX0], v1.a[TEX0], v2.a[TEX0]}, {v0.a[TEX0 + 1], v1.a[TEX0 + 1], v2.a[TEX0 + 1]});
    }
    void finish() {
        if (flat_ && xlo_ <= xhi_) {
            if (wide_) page_columns.add(xlo_, xhi_, ylo_, yhi_);
            // (the first stage of the combiner reads the first texture: not a veil of one colour)
            const bool picture = (regs[0xC0] & 0xF) == 3 || ((regs[0xC0] >> 4) & 0xF) == 3;
            const float alpha = alpha_ * float(1u << ((regs[0xC4] >> 16) & 3)); // (the stage's scale: GO's 0.5 is all of it)
            covered.add(xlo_, xhi_, ylo_, yhi_, picture,
                        picture && alpha > 0.99f && !flat_pitch_supported() && CoveredScene::whole(xlo_, xhi_, ylo_, yhi_) && solid());
        }
        flat_ = false;
    }
    PageColumns page_columns; // of the bottom frame being drawn
    CoveredScene covered;

private:
    // Nothing of what is there stays: the picture is not added nor mixed, and its alpha is its own to the last stage.
    bool solid() const {
        const uint32_t blend = regs[BLEND_FUNC], under = (blend >> 20) & 15; // as in gpu.cpp (`over`)
        if (((regs[COLOR_OP] >> 8) & 1) && ((blend & 7) != 0 || (under != 0 && under != 7))) return false;
        if (((regs[DEPTH_COLOR_MASK] >> 8) & 7) != 7) return false;
        for (const uint32_t stage : {0x0C8u, 0x0D0u, 0x0D8u, 0x0F0u, 0x0F8u})
            if (((regs[stage] >> 16) & 15) != 15 || ((regs[stage + 2] >> 16) & 15) != 0) return false;
        const uint32_t size = regs[TEX0_DIM], width = (size >> 16) & 0x7FF, height = size & 0x7FF;
        if (width <= 256 && height <= 256 && bands_.whole()) {
            const Texture sheet = load_texture(0);
            return sheet.data && bands_.all([&](float u, float v) { return sample_texture(sheet, u, v).a == 255; });
        }
        const uint32_t at = to_virtual(regs[TEX0_ADDR] << 3), bytes = width * height * 4;
        const bool there = at && mem::is_committed(at) && mem::is_committed(at + bytes - 1);
        return solid_picture(there ? mem::ptr(at) : nullptr, width, height, regs[TEX0_FORMAT] & 0xF);
    }
    bool flat_ = false, wide_ = false;
    float xlo_ = 0, xhi_ = 0, ylo_ = 0, yhi_ = 0, alpha_ = 1;
    Bands bands_;
} page_draw;

// The same box for a card of help (page_columns.h), in any shape of window.
class CardDraw {
public:
    void start() {
        flat_ = flat_pitch_supported() && current_target_geometry().screen == ScreenKind::Bottom;
        xlo_ = ylo_ = 1e9f, xhi_ = yhi_ = -1e9f, triangles_ = 0;
    }
    void add(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
        if (!flat_) return;
        triangles_++;
        for (const Vertex *v : {&v0, &v1, &v2}) {
            if (std::fabs(v->a[POS + 3] - 1.0f) > 1e-4f) {
                flat_ = false;
                return;
            }
            xlo_ = std::min(xlo_, v->a[POS]), xhi_ = std::max(xhi_, v->a[POS]);
            ylo_ = std::min(ylo_, v->a[POS + 1]), yhi_ = std::max(yhi_, v->a[POS + 1]);
        }
    }
    void finish() {
        if (flat_ && xlo_ <= xhi_) { // one picture, not a sheet of small ones: the combiner reads the first texture
            const bool picture = triangles_ == 2 && ((regs[0xC0] & 0xF) == 3 || ((regs[0xC0] >> 4) & 0xF) == 3);
            card.add(xlo_, xhi_, ylo_, yhi_, picture, int((regs[0x82] >> 16) & 0x7FF), int(regs[0x82] & 0x7FF));
        }
        flat_ = false;
    }
    HelpCard card; // of the bottom frame being drawn

private:
    bool flat_ = false;
    int triangles_ = 0;
    float xlo_ = 0, xhi_ = 0, ylo_ = 0, yhi_ = 0;
} card_draw;

// Rounder models (round_models.h): the command list is read once to know all its triangles, then again to draw them.
namespace rounding {
bool enabled = [] {
    const char *v = std::getenv("NTR_SMOOTH_MODELS");
    return v && *v == '1';
}();
round_models::Models models;
bool looking = false, known = false; // reading the list for its triangles; they are known, it is being drawn
uint32_t draws = 0;                  // of the list, so far

// the draw under way
bool wanted = false, cut = false;
uint32_t triangle = 0, triangles = 0;
round_models::Rows rows;
const Vertex *first = nullptr; // looking: its vertices
size_t count = 0;
uint32_t extra = 0;
std::vector<Vertex> seen;      // the vertices of the list's draws, one after the other: shaded once for both readings
std::vector<size_t> seen_from; // where those of each draw start, and an end
std::vector<Vertex> pieces;    // cut: the corners of its triangles' pieces, where they stay until it is drawn

void begin_draw() {
    if (!looking && !known) return;
    draws++, triangle = 0, extra = 0, cut = false;
    std::memcpy(rows.data(), vs.f[photo::kProjection].v, sizeof rows);
    wanted = (regs[DEPTH_COLOR_MASK] & 1) && photo::is_perspective(reinterpret_cast<const float(*)[4]>(rows.data()));
    if (!wanted) return;
    if (looking) {
        const uint64_t what = uint64_t(regs[TEX0_ADDR]) << 32 ^ uint64_t(regs[VERTEX_COUNT]) << 24 ^ regs[INDEX_BUFFER] ^
                              uint64_t(regs[ATTR_LOADER]) * 0x9E3779B97F4A7C15ull ^ uint64_t(regs[VERTEX_OFFSET]) << 16;
        wanted = models.draw(draws, rows, regs[COLOR_ADDR], what);
    } else {
        cut = models.cuts(draws, triangles);
        if (cut) pieces.clear(), pieces.reserve(size_t(triangles) * std::size(round_models::Models::Pieces{}.corner));
    }
}

void found(const std::vector<Vertex> &vertices) {
    first = vertices.data(), count = vertices.size();
    for (const Vertex &v : vertices) models.corner(&v.a[POS]);
}

// A vertex of the draw, or one kept from the draw before.
uint32_t corner_of(const Vertex &v) {
    if (&v >= first && &v < first + count) return uint32_t(&v - first);
    models.corner(&v.a[POS]);
    return uint32_t(count + extra++);
}

void show(const Vertex &v0, const Vertex &v1, const Vertex &v2);
} // namespace rounding

void put_triangle(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
    if (!deferring) return draw_with_atmosphere(v0, v1, v2);
    deferred.push_back(&v0), deferred.push_back(&v1), deferred.push_back(&v2);
}

// The pieces of the next triangle of a draw that is cut.
void rounding::show(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
    static round_models::Models::Pieces p;
    const Vertex *v[3] = {&v0, &v1, &v2}, *corner[std::size(p.corner)];
    models.cut(triangle++, rows, p);
    for (size_t i = 0; i < std::size(p.corner); i++) {
        const auto &c = p.corner[i];
        if (c.same >= 0) {
            corner[i] = v[c.same];
            continue;
        }
        Vertex &to = pieces.emplace_back();
        for (int k = 0; k < SEMANTIC_COUNT; k++) to.a[k] = v0.a[k] * c.part[0] + v1.a[k] * c.part[1] + v2.a[k] * c.part[2];
        for (int k = 0; k < 4; k++) to.a[POS + k] = float(c.clip[k]);
        corner[i] = &to;
    }
    for (const auto &of : p.of) put_triangle(*corner[of[0]], *corner[of[1]], *corner[of[2]]);
}

void emit_triangle(const Vertex &v0, const Vertex &v1, const Vertex &v2) {
    if (rounding::looking) {
        if (rounding::wanted) {
            const uint32_t a = rounding::corner_of(v0), b = rounding::corner_of(v1), c = rounding::corner_of(v2);
            rounding::models.triangle(a, b, c);
        }
        return;
    }
    flat_world.add(v0, v1, v2);
    page_draw.add(v0, v1, v2), card_draw.add(v0, v1, v2);
    if (draw_log_state.load(std::memory_order_relaxed) == 2) {
        const Vertex *v[3] = {&v0, &v1, &v2};
        log_triangle(v);
    }
    if (PhotoDraw::measuring) PhotoDraw::measure(v0, v1, v2);
    if (rounding::cut && rounding::triangle < rounding::triangles) return rounding::show(v0, v1, v2);
    put_triangle(v0, v1, v2);
}

void start_deferring() {
    const TargetGeometry tg = current_target_geometry();
    deferring = active_widescreen_margin(tg.screen) > 0;
    draw_fills_screen = false;
    flat_world.start();
    page_draw.start(), card_draw.start();
}

void finish_deferring() {
    draw_geom.valid = false;
    page_draw.finish(), card_draw.finish();
    if (!deferring) return;
    // Stretch full-screen 2D layers (fades, sky, speed lines) when 3D is active on the widened screen;
    // keep Bottom 2D touch controls centered (anchor = 0), while Top-3D HUD elements may anchor cleanly.
    const TargetGeometry tg = current_target_geometry();
    const bool is_top = tg.screen == ScreenKind::Top;
    const bool allow_stretch = is_top ? (top_has_3d() || screen_widescreen_3d(ScreenKind::Top))
                                      : (bottom_has_3d() || screen_widescreen_3d(ScreenKind::Bottom));
    draw_fills_screen = stats.fills = allow_stretch && fills_screen(deferred);
    draw_anchor = 0;
    if (allow_stretch && !draw_fills_screen) {
        const int side = side_of(deferred);
        if (is_top) draw_anchor = side;
    }
    draw_holds_panels = !is_top && !flat_pitch_supported() && (draw_fills_screen || (draw_geom.valid && draw_geom.full_width)) && panels(deferred);
    for (size_t i = 0; i + 2 < deferred.size(); i += 3) draw_with_atmosphere(*deferred[i], *deferred[i + 1], *deferred[i + 2]);
    deferred.clear();
    deferring = draw_fills_screen = draw_holds_panels = false;
    draw_anchor = 0;
}

// triangle lists, strips and fans; strips alternate which buffered vertex is replaced so every
// triangle keeps the same winding
struct Assembler {
    const Vertex *buffer[2] = {}; // vertices of the draw under way, or `kept`
    int next = 0;
    bool ready = false; // two vertices buffered (strip/fan)
    int list_count = 0;
    Vertex kept[2];

    void reset() { next = 0, ready = false, list_count = 0; }

    // `v` must stay where it is until keep()
    void push(const Vertex &v) {
        uint32_t topology = (regs[PRIMITIVE_CONFIG] >> 8) & 3;
        if (topology == 1 || topology == 2) {
            if (ready) emit_triangle(*buffer[0], *buffer[1], v);
            buffer[next] = &v;
            ready |= next == 1;
            next = topology == 1 ? 1 - next : 1;
            return;
        }
        // list (and geometry-shader topology, treated as a list without a GS)
        if (list_count < 2) {
            buffer[list_count++] = &v;
            return;
        }
        emit_triangle(*buffer[0], *buffer[1], v);
        list_count = 0;
    }

    // At the end of a draw, whose vertices go: the next one may go on with its last ones.
    void keep() {
        Vertex last[2];
        for (int i = 0; i < 2; i++)
            if (buffer[i]) last[i] = *buffer[i];
        for (int i = 0; i < 2; i++) kept[i] = last[i], buffer[i] = &kept[i];
    }
} assembler;

std::atomic<bool> draws_off{false};

// The triangles of a draw, and nothing drawn (rounding).
void look(bool indexed) {
    const uint32_t n = regs[VERTEX_COUNT];
    const bool wide = regs[INDEX_BUFFER] >> 31;
    const uint8_t *indices = nullptr;
    if (indexed) {
        const uint64_t bytes = uint64_t(n) * (wide ? 2u : 1u);
        const uint32_t base = (regs[ATTR_BASE] & 0x1FFFFFFE) << 3;
        indices = bytes <= 0x10000000ull ? phys(base + (regs[INDEX_BUFFER] & 0x0FFFFFFF), uint32_t(bytes)) : nullptr;
        if (!indices) {
            rounding::seen_from.push_back(rounding::seen.size());
            return;
        }
    }
    // Its strip may go on with the last vertices of the draw before, a flat one's too: all are shaded.
    VertexLoader loader;
    OutputMap map;
    prepare_shader(vs);
    static std::vector<Vertex> shaded;
    static std::vector<uint32_t> unique, at;
    static std::vector<int32_t> slot;
    if (indexed) {
        unique.clear(), at.clear();
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t index = wide ? load16(indices + 2 * i) : indices[i];
            if (index >= slot.size()) slot.resize(index + 1, -1);
            if (slot[index] < 0) slot[index] = int32_t(unique.size()), unique.push_back(index);
            at.push_back(uint32_t(slot[index]));
        }
        for (uint32_t index : unique) slot[index] = -1;
        shaded.resize(unique.size());
        shade_all(loader, map, unique.size(), [&](size_t k) { return unique[k]; }, shaded.data());
    } else {
        shaded.resize(n);
        shade_all(loader, map, n, [&](size_t k) { return regs[VERTEX_OFFSET] + uint32_t(k); }, shaded.data());
    }
    rounding::seen.insert(rounding::seen.end(), shaded.begin(), shaded.end()), rounding::seen_from.push_back(rounding::seen.size());
    if (rounding::wanted) rounding::found(shaded);
    for (uint32_t i = 0; i < n; i++) assembler.push(shaded[indexed ? at[i] : i]);
    assembler.keep();
}

void draw(bool indexed) {
    if (draws_off.load(std::memory_order_relaxed)) return;
    if (rounding::looking) {
        rounding::begin_draw();
        return look(indexed);
    }
    atmosphere.misty = false; // the marks are drawn with alpha: the mist of the draw before would show their whole square
    pitch_marks::before_draw();
    auto t_setup = std::chrono::steady_clock::now();
    start_atmosphere();
    rounding::begin_draw();
    if (atmosphere.deep) rounding::cut = false; // the weather measures the scenery as the game made it
    draw_from = indexed ? DrawFrom::Indices : DrawFrom::Arrays;
    begin_draw();
    draw_from = DrawFrom::Elsewhere;
    start_deferring();
    log_draw_begin();
    auto t_shade = std::chrono::steady_clock::now();
    time_setup += std::chrono::duration_cast<std::chrono::nanoseconds>(t_shade - t_setup).count();
    LOG_GPU("draw%s n=%u topo=%u fb=%08x %ux%u fmt=%u tex0=%08x %ux%u f%u type%u tex1=%08x f%u cfg=%x light=%u "
            "fog=%x vs=%x attrs=%u/%x", indexed ? "i" : "", regs[VERTEX_COUNT], (regs[PRIMITIVE_CONFIG] >> 8) & 3,
            regs[COLOR_ADDR] << 3, regs[FB_DIM] & 0x7FF, ((regs[FB_DIM] >> 12) & 0x3FF) + 1,
            (regs[COLOR_FORMAT] >> 16) & 7, regs[TEX0_ADDR] << 3, (regs[TEX0_DIM] >> 16) & 0x7FF,
            regs[TEX0_DIM] & 0x7FF, regs[TEX0_FORMAT] & 0xF, (regs[TEX0_PARAM] >> 28) & 7, regs[0x095] << 3,
            regs[0x096] & 0xF, regs[TEX_CONFIG], !(regs[LIGHTING_OFF] & 1), regs[TEV_BUFFER_CONFIG] & 7,
            regs[VS_ENTRY] & 0xFFFF, (regs[ATTR_FORMAT_HI] >> 28) + 1, (regs[ATTR_FORMAT_HI] >> 16) & 0xFFF);
    if (log_cfg::gpu) {
        static const uint32_t stages[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
        for (uint32_t b : stages)
            LOG("    tev %08x %08x %08x %08x %08x", regs[b], regs[b + 1], regs[b + 2], regs[b + 3], regs[b + 4]);
    }
    VertexLoader loader;
    OutputMap map;
    PhotoDraw photographed;
    if (rounding::cut) std::memcpy(rounding::rows.data(), vs.f[photo::kProjection].v, sizeof rounding::rows), photographed.whole(rounding::rows); // photo mode's
    prepare_shader(vs);
    uint32_t n = regs[VERTEX_COUNT];
    const uint8_t *indices = nullptr;
    bool wide = regs[INDEX_BUFFER] >> 31;
    if (indexed) {
        uint32_t base = (regs[ATTR_BASE] & 0x1FFFFFFE) << 3;
        uint64_t idx_bytes = uint64_t(n) * (wide ? 2u : 1u);
        indices = idx_bytes <= 0x10000000ull ? phys(base + (regs[INDEX_BUFFER] & 0x0FFFFFFF), uint32_t(idx_bytes)) : nullptr;
        if (!indices) {
            LOG("pica: index buffer outside GPU memory; draw skipped");
            deferring = false;
            return;
        }
    }

    float w = 1.0f; // of the last vertex: perspective (3D) draws have w != 1
    // Each distinct vertex is shaded once, then the triangles are put together in order. Only a very big draw goes across
    // the CPU's cores: a vertex takes some 0.2 us, waking the others 10 to 100 us or more, and a frame has hundreds of draws.
    constexpr size_t SHARED = 4096;
    static std::vector<Vertex> shaded;
    const auto shade_range = [&](size_t count, auto &&index_of) {
        if (rounding::known && !photo::camera && rounding::draws < rounding::seen_from.size()) {
            const size_t from = rounding::seen_from[rounding::draws - 1], to = rounding::seen_from[rounding::draws];
            if (to - from == count) return shaded.assign(rounding::seen.begin() + std::ptrdiff_t(from), rounding::seen.begin() + std::ptrdiff_t(to));
        }
        shaded.resize(count);
        const auto slice = [&](size_t begin, size_t end) {
            shade_all(loader, map, end - begin, [&](size_t k) { return index_of(begin + k); }, shaded.data() + begin);
        };
        if (count >= SHARED) worker_pool().run_slices(count, SHARED, slice);
        else slice(0, count);
    };
    if (indexed) {
        static std::vector<int32_t> slot; // vertex index -> position in `unique`, or -1
        static std::vector<uint32_t> unique;
        unique.clear();
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t index = wide ? load16(indices + 2 * i) : indices[i];
            if (index >= slot.size()) slot.resize(index + 1, -1);
            if (slot[index] < 0) {
                slot[index] = int32_t(unique.size());
                unique.push_back(index);
            }
        }
        shade_range(unique.size(), [&](size_t k) { return unique[k]; });
        const bool hidden = photographed.hidden(shaded);
        for (uint32_t i = 0; i < n && !hidden; i++)
            assembler.push(shaded[size_t(slot[wide ? load16(indices + 2 * i) : indices[i]])]);
        if (n) w = shaded[size_t(slot[wide ? load16(indices + 2 * (n - 1)) : indices[n - 1]])].a[POS + 3];
        for (uint32_t index : unique) slot[index] = -1;
    } else {
        const uint32_t first = regs[VERTEX_OFFSET];
        shade_range(n, [&](size_t k) { return first + uint32_t(k); });
        if (!photographed.hidden(shaded))
            for (const Vertex &v : shaded) assembler.push(v);
        if (n) w = shaded.back().a[POS + 3];
    }
    time_vertices += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t_shade).count();
    vertex_count += n;
    finish_deferring();
    assembler.keep();
    end_draw();
    log_draw_end(n, indexed, w);
    count_draw(n && std::fabs(w - 1.0f) > 1e-4f);
    if (flat_world.finish()) scene_flat_world = true;
}

// ---- scene statistics (for the frontend's context-aware layout) ----

std::mutex scene_lock;
SceneInfo scene_published;
SceneInfo scene_building; // the frames being drawn now (top and bottom passes)
// Atomic mirrors of published/building 3D draw counts so top_has_3d() / bottom_has_3d()
// are data-race-free and lock-free from any thread without taking scene_lock.
std::atomic<int> published_top_3d_draws{0};
std::atomic<int> published_bottom_3d_draws{0};
std::atomic<int> building_top_3d_draws{0};
std::atomic<int> building_bottom_3d_draws{0};
// Bottom-screen texture signature hashing is only needed when standalone smart_layout is active.
std::atomic<bool> g_smart_layout_active{false};

// a cheap identity for a texture: size, format and its first bytes
uint64_t texture_signature(const Texture &t) {
    uint64_t h = (uint64_t(t.width) << 40) ^ (uint64_t(t.height) << 24) ^ t.format;
    for (uint32_t i = 0; i < std::min<uint32_t>(t.bytes, 256); i++) h = (h ^ t.data[i]) * 0x100000001b3ull;
    return h;
}

void count_draw(bool is_3d) {
    const ScreenKind scr = current_target_geometry().screen;
    if (scr == ScreenKind::Top) {
        scene_building.top_draws++;
        if (is_3d) {
            scene_building.top_3d_draws++;
            building_top_3d_draws.store(scene_building.top_3d_draws, std::memory_order_relaxed);
        }
    } else if (scr == ScreenKind::Bottom) {
        scene_building.bottom_draws++;
        if (is_3d) {
            page_draw.covered.world(), card_draw.card.world();
            scene_building.bottom_3d_draws++;
            building_bottom_3d_draws.store(scene_building.bottom_3d_draws, std::memory_order_relaxed);
        }
        auto &v = scene_building.bottom_textures;
        if (g_smart_layout_active.load(std::memory_order_relaxed) && v.size() < 64) {
            Texture t = load_texture(0);
            if (t.data) {
                uint64_t sig = texture_signature(t);
                if (std::find(v.begin(), v.end(), sig) == v.end()) v.push_back(sig);
            }
        }
    }
}

// immediate mode: attributes written one by one through the fixed-attribute registers
void write_fixed_attr(uint32_t value) {
    if (fixed_words < 0 || fixed_words >= 3) fixed_words = 0;
    fixed_buffer[fixed_words++] = value;
    if (fixed_words < 3) return;
    fixed_words = 0;
    Vec4 v = unpack_f24x4(fixed_buffer);
    uint32_t index = regs[FIXED_ATTR_INDEX] & 0xF;
    if (index != 0xF) {
        if (index < 16) fixed_attr[index] = v;
        return;
    }
    if (immediate_count < 0) immediate_count = 0;
    if (immediate_count < 16) immediate[immediate_count++] = v;
    if (immediate_count > int(regs[VS_INPUT_LAST] & 0xF) || immediate_count >= 16) {
        immediate_count = 0;
        rounding::wanted = rounding::cut = false; // of the draw before
        if (!rounding::looking) {
            start_atmosphere();
            begin_draw();
        }
        prepare_shader(vs);
        const Vertex v = shade(immediate, OutputMap());
        assembler.push(v);
        assembler.keep();
        if (!rounding::looking) end_draw();
    }
}

// per-register write handling; returns a command list to jump to (index 0/1), or -1
int write(uint32_t id, uint32_t value, uint32_t mask) {
    if (id >= REG_COUNT) return -1;
    regs[id] = (regs[id] & ~mask) | (value & mask);
    value = regs[id];

    switch (id) {
    case DRAW_ARRAYS: draw(false); break;
    case DRAW_INDEXED: draw(true); break;
    case FIXED_ATTR_INDEX:
        fixed_words = 0;
        immediate_count = 0;
        break;
    case FIXED_ATTR_DATA:
    case FIXED_ATTR_DATA + 1:
    case FIXED_ATTR_DATA + 2: write_fixed_attr(value); break;
    case PRIMITIVE_CONFIG:
    case PRIMITIVE_RESTART: assembler.reset(); break;
    case CMDBUF_JUMP0: return 0;
    case CMDBUF_JUMP1: return 1;

    case VS_FLOAT_INDEX: float_words = 0; break;
    case VS_INT:
    case VS_INT + 1:
    case VS_INT + 2:
    case VS_INT + 3:
        for (int c = 0; c < 4; c++) vs.i[id - VS_INT][c] = uint8_t(value >> (8 * c));
        break;
    case VS_BOOL: vs.b = uint16_t(value); break;
    case VS_CODE_INDEX:
    case VS_SWIZZLE_INDEX: break;
    default:
        if (id >= VS_FLOAT_DATA && id < VS_FLOAT_DATA + 8) {
            write_float_uniform(value);
        } else if (id >= VS_CODE_DATA && id < VS_CODE_DATA + 8) {
            uint32_t &at = regs[VS_CODE_INDEX];
            if (vs.code[at & 4095] != value) {
                vs.code[at & 4095] = value;
                if (++vs.code_version == 0) vs.code_version = 1;
            }
            at = (at & ~0xFFFu) | ((at + 1) & 0xFFF);
        } else if (id >= LIGHTING_LUT_DATA && id < LIGHTING_LUT_DATA + 8) {
            // index in bits 0-7 and table in bits 8-12 of the index register, auto-incrementing
            uint32_t &at = regs[LIGHTING_LUT_INDEX];
            uint32_t table = (at >> 8) & 0x1F;
            if (table < 24) lighting_lut[table][at & 0xFF] = value, lighting_lut_version++;
            at = (at & ~0xFFu) | ((at + 1) & 0xFF);
        } else if (id >= FOG_LUT_DATA && id < FOG_LUT_DATA + 8) {
            uint32_t &at = regs[FOG_LUT_INDEX];
            fog_lut[at & 127] = value;
            at = (at & ~0x7Fu) | ((at + 1) & 0x7F);
        } else if (id >= VS_SWIZZLE_DATA && id < VS_SWIZZLE_DATA + 8) {
            uint32_t &at = regs[VS_SWIZZLE_INDEX];
            if (vs.swizzle[at & 127] != value) {
                vs.swizzle[at & 127] = value;
                if (++vs.code_version == 0) vs.code_version = 1;
            }
            at = (at & ~0x7Fu) | ((at + 1) & 0x7F);
        }
    }
    return -1;
}

uint32_t byte_mask(uint32_t nibble) {
    return (nibble & 1 ? 0xFFu : 0) | (nibble & 2 ? 0xFF00u : 0) | (nibble & 4 ? 0xFF0000u : 0) |
           (nibble & 8 ? 0xFF000000u : 0);
}

} // namespace

const weather::Fog *added_mist() { return atmosphere.misty ? &atmosphere.fog : nullptr; }
bool added_mist_allowed() { return atmosphere.misty && atmosphere.guard.allowed(); }

namespace {
void process_command_list(uint32_t addr, uint32_t size) {
    for (int lists = 0; lists < 4096; lists++) {
        uint64_t end64 = uint64_t(addr) + uint64_t(size);
        bool mapped = size > 0 && end64 <= (uint64_t(1) << 32);
        if (mapped) {
            for (uint64_t page = mem::page_down(addr); page < end64; page += mem::PAGE) {
                if (!mem::is_committed(uint32_t(page))) {
                    mapped = false;
                    break;
                }
            }
        }
        if (!mapped) {
            LOG("pica: command list at %08x is unmapped", addr);
            return;
        }
        const uint32_t *p = reinterpret_cast<const uint32_t *>(mem::ptr(addr));
        const uint32_t *end = p + size / 4;
        int jump = -1;
        while (p + 2 <= end && jump < 0) {
            uint32_t value = p[0], header = p[1];
            p += 2;
            uint32_t id = header & 0xFFFF, mask = byte_mask((header >> 16) & 0xF);
            uint32_t extra = (header >> 20) & 0x7FF;
            bool consecutive = header >> 31;
            jump = write(id, value, mask);
            for (uint32_t i = 0; i < extra && p + i < end && jump < 0; i++) {
                if (consecutive) id++;
                jump = write(id, p[i], mask);
            }
            p += extra + (extra & 1);
        }
        if (jump < 0) return;
        // the command buffer "jump" registers switch to another list in GPU memory
        uint32_t target = to_virtual((regs[CMDBUF_ADDR0 + jump] & 0x0FFFFFFF) << 3);
        if (!target) {
            LOG("pica: command buffer jump to unmapped %08x", regs[CMDBUF_ADDR0 + jump] << 3);
            return;
        }
        addr = target;
        size = (regs[CMDBUF_SIZE0 + jump] & 0x1FFFFF) << 3;
    }
}

// What a command list changes, but for the pictures it draws.
struct Before {
    decltype(assembler) assembly;
    int float_words_, fixed_words_, immediate_count_;
    uint32_t code_version, lut_version;
    std::vector<uint8_t> bytes;

    template <class F>
    static void each(F &&f) {
        f(regs), f(vs.code), f(vs.swizzle), f(vs.f), f(vs.i), f(vs.b), f(lighting_lut), f(fog_lut), f(float_buffer), f(fixed_buffer);
        f(fixed_attr), f(immediate);
    }
    void keep() {
        bytes.clear();
        each([&](const auto &x) { bytes.insert(bytes.end(), reinterpret_cast<const uint8_t *>(&x), reinterpret_cast<const uint8_t *>(&x) + sizeof x); });
        assembly = assembler, float_words_ = float_words, fixed_words_ = fixed_words, immediate_count_ = immediate_count;
        code_version = vs.code_version, lut_version = lighting_lut_version;
    }
    void put_back() {
        size_t at = 0;
        each([&](auto &x) { std::memcpy(&x, &bytes[at], sizeof x), at += sizeof x; });
        assembler = assembly, float_words = float_words_, fixed_words = fixed_words_, immediate_count = immediate_count_;
        for (int i = 0; i < 2; i++) // the vertices it kept are in itself
            if (assembler.buffer[i]) assembler.buffer[i] = &assembler.kept[i];
        // a version is never used again for something else
        if (vs.code_version != code_version && ++vs.code_version == 0) vs.code_version = 1;
        if (lighting_lut_version != lut_version) lighting_lut_version++;
    }
};

void look_at_command_list(uint32_t addr, uint32_t size) {
    static Before before;
    before.keep();
    rounding::models.begin();
    rounding::seen.clear(), rounding::seen_from.assign(1, 0);
    rounding::looking = true, rounding::draws = 0;
    process_command_list(addr, size);
    rounding::looking = false;
    before.put_back();
    const double scale = resolution_scale();
    rounding::models.finish(120 * scale, 200 * scale);
    rounding::known = true, rounding::draws = 0;
}

} // namespace

void set_round_models(bool on) { rounding::enabled = on; }

std::atomic<int64_t> time_commands{0}, time_raster{0}, time_transfer{0}, time_setup{0}, time_vertices{0}, vertex_count{0};

// a burst: the next `frames` top frames, one after another, as <dir>/000_draws.txt and on
std::string draw_burst_dir;
int draw_burst_left = 0, draw_burst_at = 0;

void set_draws(bool on) { draws_off.store(!on, std::memory_order_relaxed); }

void request_draw_log(const std::string &path) {
    std::lock_guard lk(draw_log_lock);
    draw_log_path = path, draw_log_text.clear();
    draw_log_state.store(1, std::memory_order_release);
}

bool draw_log_active() { return draw_log_state.load(std::memory_order_relaxed) == 2; }

void draw_log_note(const char *line) {
    if (!draw_log_active()) return;
    std::lock_guard lk(draw_log_lock);
    if (draw_log_state.load(std::memory_order_relaxed) == 2) draw_log_text += line;
}

void request_draw_burst(const std::string &dir, int frames) {
    std::lock_guard lk(draw_log_lock);
    draw_burst_dir = dir, draw_burst_left = frames, draw_burst_at = 0;
    char name[16];
    std::snprintf(name, sizeof name, "/%03d_draws.txt", draw_burst_at++);
    draw_log_path = dir + name, draw_log_text.clear();
    draw_log_state.store(1, std::memory_order_release);
}

namespace {
std::atomic<uint32_t> observed_top_fb_h{0};
std::atomic<uint32_t> observed_bottom_fb_h{0};
std::vector<uint32_t> right_eye_addrs;
} // namespace

void note_display_transfer_target(uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h, uint32_t flags) {
    if (in_w < 240u || in_w > 256u || in_h <= 320u || in_h > 512u) return;
    const ScreenKind scr = classify_display_transfer(out_w, out_h, flags);
    if (scr == ScreenKind::Top && in_h > 400u) {
        observed_top_fb_h.store(in_h, std::memory_order_relaxed);
    } else if (scr == ScreenKind::Bottom && in_h != 400u &&
               observed_top_fb_h.load(std::memory_order_relaxed) != in_h) {
        observed_bottom_fb_h.store(in_h, std::memory_order_relaxed);
    }
}

TargetGeometry current_target_geometry() {
    auto sext10 = [](uint32_t v) { return int32_t(v << 22) >> 22; };
    const uint32_t dim = regs[FB_DIM];
    const uint32_t fb_w = dim & 0x7FFu;
    const uint32_t fb_h = ((dim >> 12) & 0x3FFu) + 1u;
    const float vp_y = float(sext10((regs[VIEWPORT_XY] >> 16) & 0x3FFu));
    const float vp_h = 2.0f * f24(regs[VIEWPORT_HEIGHT]);
    return classify_render_target(fb_w, fb_h, vp_y, vp_h, observed_top_fb_h.load(std::memory_order_relaxed),
                                  observed_bottom_fb_h.load(std::memory_order_relaxed));
}

void register_lcd_buffers(uint32_t screen, uint32_t left_addr, uint32_t right_addr) {
    std::lock_guard lk(scene_lock);
    auto erase_addr = [](uint32_t a) {
        if (!a) return;
        right_eye_addrs.erase(std::remove(right_eye_addrs.begin(), right_eye_addrs.end(), a), right_eye_addrs.end());
    };
    // Any buffer actively presented as a primary/left or bottom screen is not a right-eye-only target.
    erase_addr(left_addr);
    if (screen == 0 && right_addr && right_addr != left_addr) {
        if (std::find(right_eye_addrs.begin(), right_eye_addrs.end(), right_addr) == right_eye_addrs.end()) {
            if (right_eye_addrs.size() >= 8) right_eye_addrs.erase(right_eye_addrs.begin());
            right_eye_addrs.push_back(right_addr);
        }
    }
}

bool is_right_eye_lcd(uint32_t addr) {
    if (!addr) return false;
    std::lock_guard lk(scene_lock);
    return std::find(right_eye_addrs.begin(), right_eye_addrs.end(), addr) != right_eye_addrs.end();
}

namespace {
ScreenWidescreenLatch wide_latch;
std::atomic<bool> wide_latch_top{false};
std::atomic<bool> wide_latch_bottom{false};
bool pending_top_had_3d = false;
bool pending_bottom_had_3d = false;
} // namespace

void note_scene_draw(ScreenKind screen, bool is_3d) {
    if (screen == ScreenKind::Top) {
        scene_building.top_draws++;
        if (is_3d) {
            scene_building.top_3d_draws++;
            building_top_3d_draws.store(scene_building.top_3d_draws, std::memory_order_relaxed);
        }
    } else if (screen == ScreenKind::Bottom) {
        scene_building.bottom_draws++;
        if (is_3d) {
            scene_building.bottom_3d_draws++;
            building_bottom_3d_draws.store(scene_building.bottom_3d_draws, std::memory_order_relaxed);
        }
    }
}

void reset_scene_widescreen_state() {
    std::lock_guard lk(scene_lock);
    scene_published = SceneInfo{};
    scene_building = SceneInfo{};
    published_top_3d_draws.store(0, std::memory_order_release);
    published_bottom_3d_draws.store(0, std::memory_order_release);
    building_top_3d_draws.store(0, std::memory_order_relaxed);
    building_bottom_3d_draws.store(0, std::memory_order_relaxed);
    wide_latch.reset();
    wide_latch_top.store(false, std::memory_order_release);
    wide_latch_bottom.store(false, std::memory_order_release);
    pending_top_had_3d = false;
    pending_bottom_had_3d = false;
    scene_flat_world = false;
}

bool screen_widescreen_3d(ScreenKind screen) {
    if (screen == ScreenKind::Top) return wide_latch_top.load(std::memory_order_acquire);
    if (screen == ScreenKind::Bottom) return wide_latch_bottom.load(std::memory_order_acquire);
    return false;
}

int active_widescreen_margin(ScreenKind screen) {
    int req_margin = 0, req_scale = 1;
    requested_enhancement(&req_margin, &req_scale);
    return screen_widescreen_margin(screen, req_margin, screen_widescreen_3d(screen));
}

void commit_widescreen_frame(ScreenKind screen, bool right_eye) {
    if (right_eye || (screen != ScreenKind::Top && screen != ScreenKind::Bottom)) return;
    std::lock_guard lk(scene_lock);
    const bool had_3d = (screen == ScreenKind::Top) ? pending_top_had_3d : pending_bottom_had_3d;
    wide_latch.on_frame_done(screen, had_3d);
    wide_latch_top.store(wide_latch.top_active, std::memory_order_release);
    wide_latch_bottom.store(wide_latch.bottom_active, std::memory_order_release);
}

void scene_frame_done(ScreenKind screen, bool right_eye) {
    // a world with nothing flat over it, before its screen is shown
    if (atmosphere.world && !atmosphere.done && !right_eye && (screen == ScreenKind::Bottom || (screen == ScreenKind::Top && atmosphere.screen == screen)))
        atmosphere.done = true, atmosphere.here ? draw_falling() : void(), flush_draws();
    if (screen == ScreenKind::Bottom) next_atmosphere();
    if (screen == ScreenKind::Top || screen == ScreenKind::Bottom) {
        anchored.clear(), centered.clear();
        pitch_marks::frame_done(screen == ScreenKind::Top);
        soft_shadows::frame_done(screen == ScreenKind::Top);
    }
    if (screen == ScreenKind::Top) {
        if (right_eye) {
            std::lock_guard lk(scene_lock);
            scene_building.top_draws = scene_building.top_3d_draws = 0;
            building_top_3d_draws.store(0, std::memory_order_relaxed);
            return;
        }
        if (draw_log_state.load(std::memory_order_relaxed)) {
            std::lock_guard lk(draw_log_lock);
            if (draw_log_state.load(std::memory_order_relaxed) == 2) {
                if (FILE *f = std::fopen(draw_log_path.c_str(), "w")) {
                    std::fputs("# every draw of one top-screen frame, in order. x/y: normalized device coordinates of\n"
                               "# the vertices in front of the eye; on the top screen x runs along its height (-1 =\n"
                               "# bottom) and y along its width\n", f);
                    std::fputs(draw_log_text.c_str(), f);
                    std::fclose(f);
                }
                draw_log_state.store(0, std::memory_order_release);
                if (--draw_burst_left > 0) { // the next frame of a burst
                    char name[16];
                    std::snprintf(name, sizeof name, "/%03d_draws.txt", draw_burst_at++);
                    draw_log_path = draw_burst_dir + name, draw_log_text.clear();
                    draw_log_state.store(2, std::memory_order_release);
                }
            } else {
                draw_log_state.store(2, std::memory_order_release);
            }
        }
    }
    std::lock_guard lk(scene_lock);
    if (screen == ScreenKind::Top) {
        scene_published.top_draws = scene_building.top_draws;
        scene_published.top_3d_draws = scene_building.top_3d_draws;
        pending_top_had_3d = scene_published.top_3d_draws > 0;
        published_top_3d_draws.store(scene_published.top_3d_draws, std::memory_order_release);
        scene_building.top_draws = scene_building.top_3d_draws = 0;
        building_top_3d_draws.store(0, std::memory_order_relaxed);
        scene_published.top_serial++;
    } else if (screen == ScreenKind::Bottom) {
        scene_published.bottom_draws = scene_building.bottom_draws;
        scene_published.bottom_3d_draws = scene_building.bottom_3d_draws;
        // (not in Inazuma Eleven 3, whose pitch is flat)
        if (page_draw.covered.finish() && !flat_pitch_supported()) scene_published.bottom_3d_draws = 0;
        scene_published.bottom_card = card_draw.card.finish();
        page_draw.page_columns.finish(scene_published.bottom_left, scene_published.bottom_right);
        scene_published.bottom_pitch = scene_flat_world;
        flat_world.columns.finish(scene_published.bottom_left, scene_published.bottom_right);
        pending_bottom_had_3d = scene_published.bottom_3d_draws > 0 || scene_flat_world;
        scene_flat_world = false;
        published_bottom_3d_draws.store(scene_published.bottom_3d_draws, std::memory_order_release);
        scene_published.bottom_textures = std::move(scene_building.bottom_textures);
        scene_building.bottom_draws = scene_building.bottom_3d_draws = 0;
        building_bottom_3d_draws.store(0, std::memory_order_relaxed);
        scene_building.bottom_textures.clear();
        scene_published.bottom_serial++;
    }
    scene_published.serial++;
}

void scene_frame_done(uint32_t height) {
    ScreenKind scr = height == 400u ? ScreenKind::Top : height == 320u ? ScreenKind::Bottom : ScreenKind::Unknown;
    scene_frame_done(scr, false);
    commit_widescreen_frame(scr, false);
}

bool top_has_3d() {
    return published_top_3d_draws.load(std::memory_order_acquire) > 0 ||
           building_top_3d_draws.load(std::memory_order_relaxed) > 0;
}
bool bottom_has_3d() {
    return published_bottom_3d_draws.load(std::memory_order_acquire) > 0 ||
           building_bottom_3d_draws.load(std::memory_order_relaxed) > 0;
}

SceneInfo scene_info() {
    std::lock_guard lk(scene_lock);
    return scene_published;
}

void set_smart_layout_active(bool on) { g_smart_layout_active.store(on, std::memory_order_relaxed); }
bool smart_layout_active() { return g_smart_layout_active.load(std::memory_order_relaxed); }

namespace {
std::atomic<uint64_t> auto_cmd_ns{0};
std::atomic<uint64_t> auto_raster_ns{0};
FrameTiming published_timing;
uint64_t all_work_ns = 0;
// Default true for standalone/headless hardware-accurate tests; the windowed frontend sets this
// from [video] smooth_textures (default false) so 2D sprites and 3D textures stay crisp at 2x-4x.
bool smooth_by_env(bool on) {
    const char *env = std::getenv("YW2_SMOOTH_TEXTURES");
    if (!env || !*env) env = std::getenv("NTR_SMOOTH_TEXTURES");
    if (env && *env) on = (env[0] == '1' || env[0] == 't' || env[0] == 'T' || env[0] == 'y' || env[0] == 'Y');
    return on;
}
std::atomic<bool> smooth_textures_enabled{smooth_by_env(true)};
bool redrawn_by_env(bool on) {
    const char *env = std::getenv("NTR_REDRAWN");
    return env && *env ? *env == '1' : on;
}
std::atomic<TextLook> text_look_now{TextLook::Console};
std::atomic<bool> redrawn_enabled{redrawn_by_env(false)};
} // namespace

void set_smooth_textures(bool on) { smooth_textures_enabled.store(smooth_by_env(on), std::memory_order_relaxed); }

void set_text_look(TextLook look) { text_look_now.store(look, std::memory_order_relaxed); }
TextLook text_look() { return console_look() ? TextLook::Console : text_look_now.load(std::memory_order_relaxed); }
void set_redrawn_textures(bool on) { redrawn_enabled.store(redrawn_by_env(on), std::memory_order_relaxed); }
bool redrawn_textures() { return !console_look() && redrawn_enabled.load(std::memory_order_relaxed); }

bool smooth_textures() { return console_look() || smooth_textures_enabled.load(std::memory_order_relaxed); }

void record_command_timing(int64_t cmd_ns, int64_t raster_ns) {
    if (cmd_ns > 0) auto_cmd_ns.fetch_add(uint64_t(cmd_ns), std::memory_order_relaxed);
    if (raster_ns > 0) auto_raster_ns.fetch_add(uint64_t(raster_ns), std::memory_order_relaxed);
}

void finish_top_frame_timing(int64_t transfer_ns, int scale, bool drew_3d) {
    const uint64_t cmd = auto_cmd_ns.exchange(0, std::memory_order_relaxed);
    const uint64_t raster = auto_raster_ns.exchange(0, std::memory_order_relaxed);
    const uint64_t xfer = transfer_ns > 0 ? uint64_t(transfer_ns) : 0ull;
    constexpr uint64_t kCapNs = 2'000'000'000ull;
    std::lock_guard lk(scene_lock);
    published_timing.serial++;
    all_work_ns += cmd + raster + xfer;
    published_timing.cmd_ns = std::min(kCapNs, published_timing.cmd_ns + cmd);
    published_timing.scaled_ns = std::min(kCapNs, published_timing.scaled_ns + raster + xfer);
    published_timing.work_ns = std::min(kCapNs, published_timing.work_ns + cmd + raster + xfer);
    published_timing.scale = std::clamp(scale, 1, kMaxResolutionScale);
    published_timing.drew_3d = drew_3d;
}

std::pair<uint64_t, uint64_t> drawn_so_far() {
    std::lock_guard lk(scene_lock);
    return {published_timing.serial, all_work_ns};
}

FrameTiming take_frame_timing() {
    std::lock_guard lk(scene_lock);
    FrameTiming snap = published_timing;
    published_timing.cmd_ns = 0;
    published_timing.scaled_ns = 0;
    published_timing.work_ns = 0;
    return snap;
}

void run_command_list(uint32_t addr, uint32_t size) {
    auto t0 = std::chrono::steady_clock::now();
    clean_pictures::next_list();
    if (gpu::active()) gpu::begin_list();
    else tex_cache_begin_list();
    if (rounding::enabled && !console_look() && !draws_off.load(std::memory_order_relaxed)) look_at_command_list(addr, size);
    process_command_list(addr, size);
    rounding::known = rounding::cut = false;
    auto t1 = std::chrono::steady_clock::now();
    flush_draws(); // the GPU is done with this list once everything in it is drawn
    if (!gpu::active()) tex_cache_end_list();
    auto t2 = std::chrono::steady_clock::now();
    int64_t commands = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
    int64_t raster = std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count();
    time_commands += commands;
    time_raster += raster;
    record_command_timing(commands, raster);
    // YW2_FPS: name what a slow list (over half a 60 fps frame) spent its time on
    static const bool stats = std::getenv("YW2_FPS") != nullptr;
    gpu::Costs &c = gpu::costs;
    if (stats && commands + raster > 8'000'000)
        LOG("slow list: %.1f ms (commands %.1f, submit %.1f) | %d new pipelines %.1f ms, %d texture uploads %.1f ms,"
            " %d readbacks %.1f ms",
            (commands + raster) / 1e6, commands / 1e6, raster / 1e6, c.pipelines, c.pipeline_ns / 1e6, c.textures,
            c.texture_ns / 1e6, c.downloads, c.download_ns / 1e6);
    c = {};
}

void state(state::Io &io) {
    io.section("PICA");
    io.value(regs);
    io.value(vs.code);
    io.value(vs.swizzle);
    io.value(vs.f);
    io.value(vs.i);
    io.value(vs.b);
    io.value(lighting_lut);
    io.value(fog_lut);
    io.value(float_buffer);
    io.value(float_words);
    io.value(fixed_buffer);
    io.value(fixed_words);
    io.value(fixed_attr);
    io.value(immediate);
    io.value(immediate_count);
    if (io.loading()) next_atmosphere(), atmosphere.stadium.leave(); // what was known of the picture under way is of another moment
}

} // namespace pica
