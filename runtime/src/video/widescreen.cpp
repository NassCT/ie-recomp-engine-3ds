// Enhanced screen rendering: widescreen (bottom touch screen) and higher internal resolution (top & bottom).
//
// Draws to a top- or bottom-screen render target (native 240x400 / 240x320 or padded such as IE3's
// 256x512 / 256x432) go to a host-side "shadow" copy of the target that is `scale` times larger in
// both directions and, for the bottom screen, has `margin` extra rows on each side (0 for native 4:3,
// 32 for 16:10, 54 for 16:9, 120 for 21:9). Perspective (3D) triangles are clipped against a correspondingly
// wider frustum, so the extra columns show more of the scene rather than a stretched picture. The
// game's own buffer is kept in sync (downsampled, visible rows only) before anything reads it, and
// display transfers out of the shadow also produce the full-size frame for the window.
#include "internal.h"
#include "pica.h"

#include "memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <vector>

namespace pica {

int wide_margin = 0;

namespace {

// set from the window thread; the game thread adopts them at the start of a draw, so a draw
// never sees them change halfway
std::atomic<int> requested_margin{0}, requested_scale{1};
std::atomic<int> scale_limit{kMaxResolutionScale};
std::atomic<bool> console_look_now{false};
int asked_scale() { return console_look_now.load(std::memory_order_relaxed) ? 1 : requested_scale.load(std::memory_order_relaxed); }
int scale = 1;

struct Shadow {
    uint32_t color_addr = 0, depth_addr = 0;               // GPU physical addresses of the game's buffers
    uint32_t width = 0, height = 0;                        // game framebuffer dimensions (unscaled)
    uint32_t vis_height = 0, pad_y = 0;                    // active rows (400/320) and unused bottom padding
    uint32_t color_format = 0, depth_format = 0;
    std::vector<uint8_t> color, depth;                     // columns() x rows(), tiled like the originals
    int margin = 0, scale = 1;
    uint64_t last_used = 0;
    bool drawn = false; // drawn into since the game's buffer last got its pixels (sync_to_guest)
    bool depth_started = false; // a draw with depth came since the buffers were made

    uint32_t rows() const { return (height + 2u * uint32_t(margin)) * uint32_t(scale); }
    uint32_t columns() const { return width * uint32_t(scale); }
};

std::vector<Shadow> shadows;
uint64_t shadow_clock = 0;
constexpr size_t kMaxShadows = 4;

// The buffers the game cleared last (physical addresses), for a shadow made after the clear.
std::array<uint32_t, 16> clears{};
size_t next_clear = 0;
bool cleared(uint32_t addr) { return addr && std::find(clears.begin(), clears.end(), addr) != clears.end(); }

// repeats the pattern a clear wrote at the start of the game's buffer over a shadow's
void repeat_first(uint32_t addr, std::vector<uint8_t> &buf, uint32_t bpp) {
    const uint8_t *p = phys(addr, bpp);
    if (!p) return;
    for (size_t i = 0; i + bpp <= buf.size(); i += bpp) std::memcpy(&buf[i], p, bpp);
}

struct WideFrame {
    std::vector<uint8_t> pixels; // LCD layout: one row of `column_height` pixels per screen column
    uint32_t columns, column_height, stride, format;
};
std::map<uint32_t, WideFrame> wide_frames; // by LCD framebuffer address

uint32_t to_physical(uint32_t addr) {
    if (addr >= mem::VRAM_BASE && addr < mem::VRAM_BASE + mem::VRAM_SIZE) return addr - mem::VRAM_BASE + 0x18000000;
    if (addr >= mem::LINEAR_BASE && addr < mem::LINEAR_BASE + mem::LINEAR_SIZE) return addr - mem::LINEAR_BASE + 0x20000000;
    return addr;
}

uint32_t depth_bpp(uint32_t format) { return format == 0 ? 2 : format == 3 ? 4 : 3; }

// copies the visible rows of a shadow color buffer into the game's buffer, averaging each
// scale x scale block; `all_rows` also copies the padding rows below them (a padded target such as
// IE3's 256x512 can be shown from an offset inside it, e.g. its logos and movies)
void sync_to_guest(Shadow &sh, bool all_rows = false) {
    if (sh.color.empty()) return;
    sh.drawn = false;
    const uint32_t fmt = sh.color_format, bpp = fb_bpp(fmt);
    const uint32_t w = sh.width, vh = all_rows ? sh.height : sh.vis_height ? sh.vis_height : sh.height;
    const uint32_t m = uint32_t(sh.margin), s = uint32_t(sh.scale), sw = sh.columns(), n = s * s;
    uint8_t *guest = phys(sh.color_addr, w * vh * bpp);
    if (!guest) return;
    for (uint32_t y = 0; y < vh; y++) {
        for (uint32_t x = 0; x < w; x++) {
            uint8_t *dst = guest + tiled_index(x, y, w) * bpp;
            if (s == 1) {
                std::memcpy(dst, sh.color.data() + tiled_index(x, y + m, sw) * bpp, bpp);
                continue;
            }
            uint32_t r = 0, g = 0, b = 0, a = 0;
            for (uint32_t j = 0; j < s; j++) {
                for (uint32_t i = 0; i < s; i++) {
                    Rgba c = fb_decode(fmt, sh.color.data() + tiled_index(x * s + i, (y + m) * s + j, sw) * bpp);
                    r += c.r, g += c.g, b += c.b, a += c.a;
                }
            }
            fb_encode(fmt, {uint8_t(r / n), uint8_t(g / n), uint8_t(b / n), uint8_t(a / n)}, dst);
        }
    }
    invalidate_texture_cache(sh.color_addr, w * vh * bpp);
}

Shadow &acquire_shadow(uint32_t color_addr, uint32_t width, uint32_t height) {
    for (Shadow &sh : shadows) {
        if (sh.color_addr == color_addr && sh.width == width && sh.height == height) {
            sh.last_used = ++shadow_clock;
            return sh;
        }
    }
    if (shadows.size() >= kMaxShadows) {
        auto victim = std::min_element(shadows.begin(), shadows.end(),
                                       [](const Shadow &a, const Shadow &b) { return a.last_used < b.last_used; });
        *victim = Shadow{};
        victim->last_used = ++shadow_clock;
        return *victim;
    }
    shadows.emplace_back();
    shadows.back().last_used = ++shadow_clock;
    return shadows.back();
}

} // namespace

void set_console_look(bool on) { console_look_now.store(on, std::memory_order_relaxed); }
bool console_look() { return console_look_now.load(std::memory_order_relaxed); }

void set_widescreen(bool on) { requested_margin = on ? 54 : 0; } // 428 columns: 16:9 from 320x240 bottom screen
// Extra columns per side on the 320x240 bottom screen: 0 = off (320x240), 32 = 16:10 (384x240),
// 54 = 16:9 (428x240), 120 = 21:9 (560x240).
void set_widescreen_margin(int margin) { requested_margin = std::clamp(margin, 0, 120); }
void set_resolution_scale(int s) {
    s = std::clamp(s, 1, kMaxResolutionScale);
    if (requested_scale.exchange(s) != s) scale_limit = kMaxResolutionScale;
}
void limit_resolution_scale(int s) { scale_limit = std::clamp(s, 1, kMaxResolutionScale); }
int resolution_scale() { return std::min(asked_scale(), scale_limit.load(std::memory_order_relaxed)); }
void requested_enhancement(int *margin, int *s) { *margin = requested_margin, *s = resolution_scale(); }

namespace {
std::atomic<int> hud_percent{100};
}
void set_hud_scale(float scale) {
    hud_percent.store(int(std::clamp(scale, 0.4f, 1.2f) * 100.0f + 0.5f), std::memory_order_relaxed);
}
float hud_scale() { return float(hud_percent.load(std::memory_order_relaxed)) / 100.0f; }

namespace {
std::atomic<int> zoom_percent{100};
}
void set_camera_zoom(float zoom) {
    zoom_percent.store(int(std::clamp(zoom, 0.6f, 1.2f) * 100.0f + 0.5f), std::memory_order_relaxed);
}
float camera_zoom() { return float(zoom_percent.load(std::memory_order_relaxed)) / 100.0f; }

bool wide_target(uint32_t color_addr, uint32_t depth_addr, uint32_t width, uint32_t height, uint32_t color_format,
                 uint32_t depth_format, ShadowTarget *out) {
    const int req_margin = requested_margin.load(std::memory_order_relaxed);
    const int req_scale = asked_scale();
    wide_margin = req_margin, scale = req_scale;
    if (!color_addr) return false;

    const TargetGeometry tg = current_target_geometry();
    if (tg.screen != ScreenKind::Top && tg.screen != ScreenKind::Bottom) return false;
    const int target_margin = screen_widescreen_margin(tg.screen, req_margin, screen_widescreen_3d(tg.screen));
    if (!target_margin && scale == 1) {
        for (Shadow &sh : shadows) {
            if (sh.color_addr == color_addr && sh.width == width && sh.height == height) {
                if (!sh.color.empty() || !sh.depth.empty()) {
                    // Queued software draws in raster.cpp hold raw pointers into sh.color/sh.depth.
                    flush_draws();
                    sync_to_guest(sh);
                    sh.color.clear();
                    sh.depth.clear();
                }
            }
        }
        return false;
    }

    Shadow *existing = nullptr;
    for (Shadow &sh : shadows) {
        if (sh.color_addr == color_addr && sh.width == width && sh.height == height) {
            existing = &sh;
            break;
        }
    }
    const bool will_mutate_storage =
        !existing || existing->color.empty() || existing->depth.empty() || existing->vis_height != tg.visible_h ||
        existing->pad_y != tg.pad_y || existing->color_format != color_format ||
        existing->depth_format != depth_format || existing->margin != target_margin || existing->scale != scale;
    if (will_mutate_storage) {
        // Flush any queued software draws before LRU eviction or vector reallocation frees backing memory.
        flush_draws();
    }

    Shadow &sh = acquire_shadow(color_addr, width, height);
    if (sh.color.empty() || sh.depth.empty() || sh.color_addr != color_addr || sh.width != width ||
        sh.height != height || sh.vis_height != tg.visible_h || sh.pad_y != tg.pad_y ||
        sh.color_format != color_format || sh.depth_format != depth_format || sh.margin != target_margin ||
        sh.scale != scale) {
        sh.color_addr = color_addr, sh.width = width, sh.height = height;
        sh.vis_height = tg.visible_h, sh.pad_y = tg.pad_y;
        sh.margin = target_margin, sh.scale = scale;
        sh.color_format = color_format, sh.depth_format = depth_format;
        // tiled surfaces are stored in whole 8-row tiles (428 rows take 432 rows of memory)
        size_t pixels = size_t(sh.columns()) * ((sh.rows() + 7u) & ~7u);
        sh.color.assign(pixels * fb_bpp(color_format), 0);
        sh.depth.assign(pixels * depth_bpp(depth_format), 0);
        sh.depth_started = false;
        // cleared before it existed (the first frame at a resolution): cleared here too
        if (cleared(color_addr)) repeat_first(color_addr, sh.color, fb_bpp(color_format));
    }
    if (depth_addr && !sh.depth_started) {
        sh.depth_started = true;
        if (cleared(depth_addr)) repeat_first(depth_addr, sh.depth, depth_bpp(depth_format));
    }
    if (depth_addr) sh.depth_addr = depth_addr; // remembered across draws without depth, for clears
    sh.drawn = true;
    out->color = sh.color.data();
    out->depth = depth_addr ? sh.depth.data() : nullptr;
    out->width = sh.columns(), out->height = sh.rows();
    out->vis_height = sh.vis_height, out->pad_y = sh.pad_y;
    out->scale = sh.scale, out->margin = sh.margin;
    return true;
}

void wide_before_texture(uint32_t addr) {
    for (Shadow &sh : shadows) {
        if (!sh.color.empty() && addr == sh.color_addr) sync_to_guest(sh);
    }
}

void wide_sync_all() {
    for (Shadow &sh : shadows)
        if (!sh.color.empty()) sync_to_guest(sh);
}

void wide_drop_all() {
    shadows.clear();
    wide_frames.clear();
    clears.fill(0);
}

void wide_memory_filled(uint32_t start, uint32_t end) {
    start = to_physical(start), end = to_physical(end);
    if (end <= start) return;
    if (!cleared(start)) clears[next_clear++ % clears.size()] = start;
    for (Shadow &sh : shadows) {
        if (sh.color.empty()) continue;
        if (start == sh.color_addr) repeat_first(start, sh.color, fb_bpp(sh.color_format));
        if (start == sh.depth_addr) repeat_first(start, sh.depth, depth_bpp(sh.depth_format));
    }
}

namespace {
// writes back every shadow drawn into since its last sync whose buffer overlaps [start, start + bytes)
void sync_shadows_overlapping(uint32_t start, uint64_t bytes) {
    const uint64_t end = uint64_t(start) + bytes;
    for (Shadow &sh : shadows) {
        if (sh.color.empty() || !sh.drawn) continue;
        const uint64_t sh_end = uint64_t(sh.color_addr) + uint64_t(sh.width) * sh.height * fb_bpp(sh.color_format);
        if (uint64_t(start) < sh_end && uint64_t(sh.color_addr) < end) sync_to_guest(sh, true);
    }
}
} // namespace

void wide_display_transfer(uint32_t in, uint32_t out, uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h,
                           uint32_t flags) {
    const uint32_t phys_in = to_physical(in);
    Shadow *sh = nullptr;
    for (Shadow &cand : shadows) {
        if (!cand.color.empty() && cand.color_addr == phys_in && cand.width == in_w && cand.height == in_h) {
            sh = &cand;
            break;
        }
    }
    const ScreenKind scr = classify_display_transfer(out_w, out_h, flags);
    const int target_margin = active_widescreen_margin(scr);
    const int cur_scale = asked_scale();
    if (!sh || !is_lcd_transfer_flags(flags) || (!target_margin && cur_scale == 1) || sh->margin != target_margin ||
        sh->scale != cur_scale || (!sh->margin && sh->scale == 1)) {
        wide_frames.erase(out); // this framebuffer now holds an ordinary frame
        // ...read from the game's buffer: draws still only in a shadow overlapping it must land there
        // first. IE3 shows its logos and movies from 112 rows into its 256x512 top target (the quad is
        // drawn in the padded end), which no shadow starts at: read unsynced, they were black at 2x.
        sync_shadows_overlapping(phys_in, uint64_t(in_w) * in_h * fb_bpp((flags >> 8) & 7u));
        return;
    }
    const LcdBlitDims dims =
        calc_lcd_blit_dims(sh->width, sh->height, sh->vis_height, sh->scale, sh->margin, out_w, out_h, flags);
    if (dims.width <= 0 || dims.height <= 0) {
        wide_frames.erase(out);
        sync_shadows_overlapping(phys_in, uint64_t(in_w) * in_h * fb_bpp((flags >> 8) & 7u));
        return;
    }
    const uint32_t out_fmt = (flags >> 12) & 7u;
    const uint32_t s = uint32_t(sh->scale);
    const uint32_t crop_w = (out_w && out_w <= sh->width) ? out_w : sh->width;
    const uint32_t crop_h = (out_h && out_h <= sh->height) ? out_h : sh->height;
    const uint32_t wide_h = crop_h + (dims.widened ? 2u * uint32_t(sh->margin) : 0u);

    WideFrame &f = wide_frames[out];
    f.columns = uint32_t(dims.width);
    f.column_height = uint32_t(dims.height);
    f.stride = f.column_height * fb_bpp(out_fmt);
    f.format = out_fmt;
    f.pixels.assign(size_t(f.stride) * f.columns, 0);
    convert_transfer(sh->color.data(), sh->columns(), sh->rows(), f.pixels.data(), crop_w * s, wide_h * s, flags);
    sync_to_guest(*sh);
}

const uint8_t *wide_lcd(uint32_t addr, uint32_t *columns, uint32_t *column_height, uint32_t *stride,
                        uint32_t *format) {
    if (!requested_margin.load(std::memory_order_relaxed) && asked_scale() == 1)
        return nullptr;
    auto it = wide_frames.find(addr);
    if (it == wide_frames.end()) return nullptr;
    const WideFrame &f = it->second;
    *columns = f.columns, *column_height = f.column_height, *stride = f.stride, *format = f.format;
    return f.pixels.data();
}

} // namespace pica
