#pragma once
// Render-target and display-transfer classification for native and padded PICA200 framebuffers.
//
// Some 3DS titles allocate exact LCD-sized render targets (240x400 top, 240x320 bottom), while
// others (such as Inazuma Eleven 3) allocate padded targets (e.g. 256x512 top -> 240x400 LCD,
// 256x432 bottom -> 240x320 LCD) and render into the active viewport region at the top of memory.
// Header-only and SDL-free so it can be unit-tested standalone (CLOCKWORK_TESTS_ONLY=ON).

#include <array>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace pica {

enum class ScreenKind : uint8_t { Unknown = 0, Top = 1, Bottom = 2 };

struct TargetGeometry {
    ScreenKind screen = ScreenKind::Unknown;
    uint32_t visible_w = 0; // active PICA X extent (screen height, e.g. 240)
    uint32_t visible_h = 0; // active PICA Y extent (screen width, e.g. 400 top / 320 bottom)
    uint32_t pad_y = 0;     // unused PICA Y rows below the active viewport (fb_h - visible_h)
};

// True when DisplayTransfer flags produce a linear RGB LCD image (not tiled / texture output).
inline bool is_lcd_transfer_flags(uint32_t flags) {
    return !(flags & 2u) && !(flags & 0x20u) && (((flags >> 12) & 7u) <= 1u);
}

// Classifies a GX DisplayTransfer by its effective post-downscale output dimensions.
inline ScreenKind classify_display_transfer(uint32_t out_w, uint32_t out_h, uint32_t flags) {
    if (!is_lcd_transfer_flags(flags) || !out_w || !out_h) return ScreenKind::Unknown;
    const uint32_t scale = (flags >> 24) & 3u;
    const uint32_t hs = scale ? 1u : 0u;
    const uint32_t vs = scale == 2u ? 1u : 0u;
    const uint32_t eff_w = out_w >> hs;
    const uint32_t eff_h = out_h >> vs;
    if (eff_w == 240u && eff_h == 400u) return ScreenKind::Top;
    if (eff_w == 240u && eff_h == 320u) return ScreenKind::Bottom;
    return ScreenKind::Unknown;
}

// Classifies a PICA200 render target from its FB_DIM (fb_w x fb_h), current viewport Y origin/span
// (vp_y, vp_h = 2 * VIEWPORT_HEIGHT), and any previously observed padded top/bottom transfer heights.
inline TargetGeometry classify_render_target(uint32_t fb_w, uint32_t fb_h, float vp_y, float vp_h,
                                             uint32_t observed_top_h = 0, uint32_t observed_bottom_h = 0) {
    TargetGeometry g{};
    g.visible_w = fb_w;
    g.visible_h = fb_h;
    if (!fb_w || fb_h < 2u) return g;

    // Exact LCD heights (native 1x, 2x1 AA, or 2x2 AA).
    if (fb_h == 400u) {
        g.screen = ScreenKind::Top;
        g.visible_w = std::min(fb_w, 240u);
        g.visible_h = 400u;
        return g;
    }
    if (fb_h == 320u) {
        g.screen = ScreenKind::Bottom;
        g.visible_w = std::min(fb_w, 240u);
        g.visible_h = 320u;
        return g;
    }
    if (fb_w == 480u && fb_h == 800u) {
        g.screen = ScreenKind::Top;
        g.visible_w = 480u;
        g.visible_h = 800u;
        return g;
    }

    // Padded LCD render targets (e.g. IE3's 256x512 -> 240x400 top and 256x432 -> 240x320 bottom).
    if (fb_w >= 240u && fb_w <= 256u && fb_h > 320u && fb_h <= 512u) {
        const bool vp_at_top = std::isfinite(vp_y) && std::isfinite(vp_h) && vp_h > 0.0f &&
                               (vp_y + vp_h) >= float(fb_h) - 2.0f && (vp_y + vp_h) <= float(fb_h) + 2.0f;
        const bool vp_is_400 = vp_at_top && std::fabs(vp_h - 400.0f) <= 2.0f && fb_h >= 400u;
        const bool vp_is_320 = vp_at_top && std::fabs(vp_h - 320.0f) <= 2.0f;

        if (vp_is_400 || (fb_h >= 400u && observed_top_h == fb_h && !vp_is_320)) {
            g.screen = ScreenKind::Top;
            g.visible_w = 240u;
            g.visible_h = 400u;
            g.pad_y = fb_h - 400u;
            return g;
        }
        if (vp_is_320 || (observed_bottom_h == fb_h && observed_top_h != fb_h)) {
            g.screen = ScreenKind::Bottom;
            g.visible_w = 240u;
            g.visible_h = 320u;
            g.pad_y = fb_h - 320u;
            return g;
        }
    }

    return g;
}

struct LcdBlitDims {
    int width = 0;  // upright LCD width (columns; PICA Y axis)
    int height = 0; // upright LCD height (rows per column; PICA X axis)
    bool widened = false;
};

// Computes the upright LCD image dimensions for a DisplayTransfer out of a (possibly padded,
// upscaled, and/or widened) render target.
inline LcdBlitDims calc_lcd_blit_dims(uint32_t src_w, uint32_t src_h, uint32_t src_vis_h, int src_scale,
                                      int src_margin, uint32_t xfer_out_w, uint32_t xfer_out_h, uint32_t flags) {
    LcdBlitDims d{};
    const uint32_t downscale = (flags >> 24) & 3u;
    const uint32_t hs = downscale ? 1u : 0u;
    const uint32_t vs = downscale == 2u ? 1u : 0u;
    const uint32_t s = uint32_t(std::clamp(src_scale, 1, 8));
    const uint32_t crop_w = (xfer_out_w && xfer_out_w <= src_w) ? xfer_out_w : src_w;
    const uint32_t crop_h = (xfer_out_h && xfer_out_h <= src_h) ? xfer_out_h : src_h;
    const uint32_t expected_vis = src_vis_h ? src_vis_h : src_h;
    const bool apply_margin = src_margin > 0 && crop_h == expected_vis;
    const uint32_t wide_h = crop_h + (apply_margin ? 2u * uint32_t(src_margin) : 0u);
    d.width = int((wide_h * s) >> vs);
    d.height = int((crop_w * s) >> hs);
    d.widened = apply_margin;
    return d;
}

// A DisplayTransfer can start inside a render target rather than at its first row: IE3 shows its
// Level-5 logo and its movies from 112 rows into its 256x512 top target. Returns the row of the
// target the transfer starts at, or -1 when it does not start on a row of tiles inside it (same
// width and pixel size, every output row inside the target). Rows are counted in memory order;
// the PICA's tiled layout keeps 8 rows per row of tiles.
inline int transfer_row_offset(uint32_t target_addr, uint32_t target_w, uint32_t target_h, uint32_t target_bpp,
                               uint32_t in_addr, uint32_t in_w, uint32_t in_bpp, uint32_t xfer_out_w,
                               uint32_t xfer_out_h) {
    if (in_addr <= target_addr || in_w != target_w || in_bpp != target_bpp || !target_w || !target_bpp) return -1;
    const uint64_t delta = uint64_t(in_addr) - target_addr;
    const uint64_t row_bytes = uint64_t(target_w) * target_bpp;
    if (delta % (8u * row_bytes)) return -1;
    const uint64_t row = delta / row_bytes;
    if (!xfer_out_w || xfer_out_w > target_w || !xfer_out_h || row + xfer_out_h > target_h) return -1;
    return int(row);
}

// Parses YW2_WIDESCREEN environment values for the 320x240 bottom screen:
//   "0" / "off" / "false"        -> 0   (320x240, 4:3)
//   "16:10"                      -> 32  (384x240, 16:10)
//   "1" / "on" / "true" / "16:9" -> 54  (428x240, 16:9)
//   "21:9"                       -> 120 (560x240, 21:9)
//   numeric margin (e.g. "54", "120") -> clamped to [0, 120]
// Returns false if val is null or empty.
inline bool parse_widescreen_env(const char *val, int *margin_out) {
    if (!val || !*val || !margin_out) return false;
    std::string s;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(val); *p; ++p) {
        if (!std::isspace(*p)) s.push_back(char(std::tolower(*p)));
    }
    if (s.empty()) return false;
    if (s == "0" || s == "off" || s == "false" || s == "no") {
        *margin_out = 0;
        return true;
    }
    if (s == "16:10") {
        *margin_out = 32;
        return true;
    }
    if (s == "1" || s == "on" || s == "true" || s == "yes" || s == "16:9") {
        *margin_out = 54;
        return true;
    }
    if (s == "21:9") {
        *margin_out = 120;
        return true;
    }
    char *end = nullptr;
    long n = std::strtol(s.c_str(), &end, 10);
    if (end && *end == '\0') {
        *margin_out = int(std::clamp<long>(n, 0, 120));
        return true;
    }
    *margin_out = 54;
    return true;
}

// Maps the requested bottom-screen widescreen margin (0=off, 32=16:10, 54=16:9, 120=21:9)
// to the corresponding margin for the 400x240 (5:3) top screen so both reach the same target
// aspect ratio: off->0 (400), 16:10->0 (400, since 5:3 > 16:10), 16:9->14 (428), 21:9->80 (560).
inline int top_widescreen_margin(int bottom_margin) {
    return std::max(0, std::clamp(bottom_margin, 0, 120) - 40);
}

// Computes the effective widescreen margin (extra PICA Y rows per side) for a screen.
// Pure-2D screens (has_3d == false) always return 0 so 2D title art, minimaps, save select,
// and menus keep exact native 5:3 (400x240) / 4:3 (320x240) proportions without distortion.
inline int screen_widescreen_margin(ScreenKind screen, int bottom_margin, bool has_3d) {
    const int clamped = std::clamp(bottom_margin, 0, 120);
    if (clamped <= 0 || !has_3d) return 0;
    if (screen == ScreenKind::Bottom) return clamped;
    if (screen == ScreenKind::Top) return top_widescreen_margin(clamped);
    return 0;
}

// A 2D draw over exactly one quarter of the screen, from its middle to a corner: a picture of the whole screen that the
// game keeps as one corner and draws four times, turned over (Inazuma Eleven 3's dark veil over a match, while a thought
// is told). In widescreen the four are stretched as one full-screen picture is.
inline bool screen_quarter(float xlo, float xhi, float ylo, float yhi) {
    constexpr float kNear = 0.005f; // less than a pixel
    const auto half = [](float lo, float hi) {
        return (std::fabs(lo) < kNear && std::fabs(hi - 1) < kNear) || (std::fabs(lo + 1) < kNear && std::fabs(hi) < kNear);
    };
    return half(xlo, xhi) && half(ylo, yhi);
}

// A triangle (x, y of its three points, in clip space) over the whole screen: its four corners are inside.
inline bool covers_screen(const std::array<float, 6> &t) {
    for (float x : {-1.0f, 1.0f})
        for (float y : {-1.0f, 1.0f}) {
            bool left = false, right = false;
            for (int i = 0; i < 6; i += 2) {
                const float ax = t[i], ay = t[i + 1], bx = t[(i + 2) % 6], by = t[(i + 3) % 6];
                const float side = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
                left |= side > 0.002f, right |= side < -0.002f;
            }
            if (left == right) return false; // outside, or a triangle with no inside
        }
    return true;
}

// Per-screen latched 3D state for widescreen target allocation (updated only at frame boundaries
// so a screen's render target margin never changes mid-frame). Enters widescreen on the next
// frame after any 3D draw; reverts to native 2D after `off_frames` consecutive 2D-only frames
// (or immediately when 3D moves to the opposite screen), preventing 1-frame flash/fadeout flicker.
struct ScreenWidescreenLatch {
    int off_frames = 2;
    bool top_active = false;
    bool bottom_active = false;
    int top_no_3d_streak = 0;
    int bottom_no_3d_streak = 0;

    void reset() {
        top_active = bottom_active = false;
        top_no_3d_streak = bottom_no_3d_streak = 0;
    }

    bool active_for(ScreenKind screen) const {
        if (screen == ScreenKind::Top) return top_active;
        if (screen == ScreenKind::Bottom) return bottom_active;
        return false;
    }

    void on_frame_done(ScreenKind screen, bool had_3d) {
        if (screen == ScreenKind::Top) {
            if (had_3d) {
                top_active = true;
                top_no_3d_streak = 0;
            } else if (top_active) {
                if (bottom_active || ++top_no_3d_streak >= std::max(1, off_frames)) {
                    top_active = false;
                    top_no_3d_streak = 0;
                }
            }
        } else if (screen == ScreenKind::Bottom) {
            if (had_3d) {
                bottom_active = true;
                bottom_no_3d_streak = 0;
            } else if (bottom_active) {
                if (top_active || ++bottom_no_3d_streak >= std::max(1, off_frames)) {
                    bottom_active = false;
                    bottom_no_3d_streak = 0;
                }
            }
        }
    }
};

} // namespace pica
