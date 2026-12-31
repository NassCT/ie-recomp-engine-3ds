#pragma once
// Pure layout, touch-routing, sizing, and focus logic for Second Window Mode
// ([video] second_window, roadmap 2.5.c) on Nintendo 3DS.
// SDL-independent so standalone unit tests exercise it directly without a display.

#include "screen_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace frontend::second_win {

inline int primary_screen(bool swap_screens) { return swap_screens ? 0 : 1; }
inline int secondary_screen(bool swap_screens) { return swap_screens ? 1 : 0; }

inline float sanitized_top_width(float top_width) {
    return (top_width >= 1.0f && std::isfinite(top_width)) ? top_width : float(TOP_WIDTH);
}

inline float sanitized_bottom_width(float bottom_width) {
    return (bottom_width >= 1.0f && std::isfinite(bottom_width)) ? bottom_width : float(BOTTOM_WIDTH);
}

inline float native_screen_width(int screen, float top_width, float bottom_width = float(BOTTOM_WIDTH)) {
    return screen == 0 ? sanitized_top_width(top_width) : sanitized_bottom_width(bottom_width);
}

inline bool is_second_window_layout_alias(const std::string &layout_lc) {
    return layout_lc == "second_window" || layout_lc == "second-window" || layout_lc == "separate";
}

// Largest rectangle of `aspect` (width / height) centered inside `box`.
inline Rect fit_aspect(const Rect &box, float aspect) {
    if (box.w <= 0.0f || box.h <= 0.0f || !(aspect > 0.0f) || !std::isfinite(aspect)) {
        return {box.x, box.y, 0.0f, 0.0f};
    }
    float w = box.w;
    float h = w / aspect;
    if (h > box.h) {
        h = box.h;
        w = h * aspect;
    }
    return {box.x + (box.w - w) * 0.5f, box.y + (box.h - h) * 0.5f, w, h};
}

// Centers a single 3DS screen (width `screen_w`, height `screen_h`) inside a window of
// `win_w` x `win_h` pixels with exact aspect-ratio preservation.
inline Rect fit_single_screen(float win_w, float win_h, float screen_w, float screen_h = float(SCREEN_HEIGHT)) {
    win_w = std::max(win_w, 1.0f);
    win_h = std::max(win_h, 1.0f);
    screen_w = (screen_w >= 1.0f && std::isfinite(screen_w)) ? screen_w : float(BOTTOM_WIDTH);
    screen_h = (screen_h >= 1.0f && std::isfinite(screen_h)) ? screen_h : float(SCREEN_HEIGHT);
    return fit_aspect({0.0f, 0.0f, win_w, win_h}, screen_w / screen_h);
}

// Computes an initial resizable window size for the secondary screen (default ~2x-3x native,
// clamped to 80% of the target display's usable bounds while preserving exact aspect ratio).
inline void initial_size(int screen, float top_width, int scale, int usable_w, int usable_h, int &out_w, int &out_h,
                         float bottom_width = float(BOTTOM_WIDTH)) {
    scale = std::clamp(scale, 1, 8);
    const int base_w = std::max(1, int(std::lround(native_screen_width(screen, top_width, bottom_width))));
    const int base_h = SCREEN_HEIGHT;
    int w = base_w * scale;
    int h = base_h * scale;
    const int max_w = std::max(base_w, usable_w * 80 / 100);
    const int max_h = std::max(base_h, usable_h * 80 / 100);
    if (w > max_w) {
        w = max_w;
        h = int(std::lround(double(w) * double(base_h) / double(base_w)));
    }
    if (h > max_h) {
        h = max_h;
        w = int(std::lround(double(h) * double(base_w) / double(base_h)));
    }
    out_w = std::max(w, base_w);
    out_h = std::max(h, base_h);
}

// Maps window coordinates `(wx, wy)` in the second window (`win_w` x `win_h`) to native
// 3DS bottom-screen touch coordinates [0, 320) x [0, 240).
// Returns false when not swapped (second window holds top screen) or outside the screen rect
// (unless `clamp_outside` is true for an active drag that originated on the bottom screen).
inline bool map_second_window_touch(float win_w, float win_h, float wx, float wy, bool swap_screens,
                                    bool clamp_outside, float &tx, float &ty,
                                    float bottom_width = float(BOTTOM_WIDTH), int16_t *beside = nullptr) {
    if (secondary_screen(swap_screens) != 1) return false;
    if (win_w <= 0.0f || win_h <= 0.0f) return false;
    const float bw = sanitized_bottom_width(bottom_width);
    const Rect r = fit_single_screen(win_w, win_h, bw, float(SCREEN_HEIGHT));
    if (r.w <= 0.0f || r.h <= 0.0f) return false;
    if (!clamp_outside && !point_in_rect(r, wx, wy)) return false;
    const float nx = std::clamp((wx - r.x) / r.w, 0.0f, 1.0f);
    const float ny = std::clamp((wy - r.y) / r.h, 0.0f, 1.0f);
    const float margin = std::max(0.0f, (bw - float(BOTTOM_WIDTH)) * 0.5f);
    tx = std::clamp(nx * bw - margin, 0.0f, float(BOTTOM_WIDTH) - 1e-4f);
    if (beside) *beside = beside_touch(nx * bw - margin);
    ty = std::clamp(ny * float(SCREEN_HEIGHT), 0.0f, float(SCREEN_HEIGHT) - 1e-4f);
    return true;
}

// Maps logical coordinates `(lx, ly)` in the second window (under letterbox presentation
// with logical dimensions `bottom_width x SCREEN_HEIGHT`) to touch coordinates.
inline bool map_second_window_logical_touch(float lx, float ly, bool swap_screens, bool clamp_outside, float &tx,
                                            float &ty, float bottom_width = float(BOTTOM_WIDTH)) {
    if (secondary_screen(swap_screens) != 1) return false;
    const float bw = sanitized_bottom_width(bottom_width);
    const Rect r{0.0f, 0.0f, bw, float(SCREEN_HEIGHT)};
    if (!clamp_outside && !point_in_rect(r, lx, ly)) return false;
    const float margin = std::max(0.0f, (bw - float(BOTTOM_WIDTH)) * 0.5f);
    tx = std::clamp(lx - margin, 0.0f, float(BOTTOM_WIDTH) - 1e-4f);
    ty = std::clamp(ly, 0.0f, float(SCREEN_HEIGHT) - 1e-4f);
    return true;
}

// Routes pointer input from either the main window or the optional second window into
// native 3DS bottom-screen touch coordinates, clamping cleanly during an active drag.
struct TouchRouter {
    uint32_t drag_window_id = 0;

    void reset() { drag_window_id = 0; }
    bool dragging() const { return drag_window_id != 0; }

    void on_window_closed(uint32_t window_id) {
        if (drag_window_id == window_id) drag_window_id = 0;
    }

    bool map_window_point(uint32_t window_id, uint32_t main_window_id, uint32_t sub_window_id,
                          const ScreenLayoutResult &main_layout, float main_win_w, float main_win_h,
                          float sub_win_w, float sub_win_h, float wx, float wy, bool swap_screens,
                          bool button_down, float &tx, float &ty, int16_t *beside = nullptr) {
        if (!button_down) {
            drag_window_id = 0;
            return false;
        }
        const bool clamp = (drag_window_id != 0 && drag_window_id == window_id);
        bool hit = false;
        if (sub_window_id != 0 && window_id == sub_window_id) {
            const float bw = sanitized_bottom_width(main_layout.src[1].w);
            hit = map_second_window_touch(sub_win_w, sub_win_h, wx, wy, swap_screens, clamp, tx, ty, bw, beside);
        } else if (window_id == main_window_id) {
            if (clamp && main_layout.shown[1] && main_layout.rect[1].w > 0.0f && main_layout.rect[1].h > 0.0f &&
                main_win_w > 0.0f && main_win_h > 0.0f && main_layout.w > 0.0f && main_layout.h > 0.0f) {
                const float scale = std::min(main_win_w / main_layout.w, main_win_h / main_layout.h);
                const float vp_x = (main_win_w - main_layout.w * scale) * 0.5f;
                const float vp_y = (main_win_h - main_layout.h * scale) * 0.5f;
                const float lx = (wx - vp_x) / scale;
                const float ly = (wy - vp_y) / scale;
                const Rect &r = main_layout.rect[1];
                const Rect &c = main_layout.src[1];
                const float nx = std::clamp((lx - r.x) / r.w, 0.0f, 1.0f);
                const float ny = std::clamp((ly - r.y) / r.h, 0.0f, 1.0f);
                const float margin = std::max(0.0f, (c.w - float(BOTTOM_WIDTH)) * 0.5f);
                tx = std::clamp(c.x + nx * c.w - margin, 0.0f, float(BOTTOM_WIDTH) - 1e-4f);
                if (beside) *beside = beside_touch(c.x + nx * c.w - margin);
                ty = std::clamp(c.y + ny * c.h, 0.0f, float(SCREEN_HEIGHT) - 1e-4f);
                hit = true;
            } else {
                hit = map_window_touch(main_layout, main_win_w, main_win_h, wx, wy, tx, ty, beside);
            }
        }
        if (hit && drag_window_id == 0) drag_window_id = window_id;
        return hit;
    }
};

// Tracks focus across both windows so mute-when-unfocused and keyboard shortcuts treat
// either window as focused while the second window is open.
struct FocusState {
    bool primary = true;
    bool secondary = false;
    bool secondary_open = false;

    bool any() const { return primary || (secondary_open && secondary); }

    void set_primary(bool focused) { primary = focused; }
    void set_secondary(bool focused) { secondary = secondary_open && focused; }
    void set_secondary_open(bool open) {
        secondary_open = open;
        if (!open) secondary = false;
    }
};

// Guards against stale/zero frame texture dimensions or zero/minimized window output sizes
// during live resize or GPU resolution scale transitions (H4).
inline bool valid_frame_dims(int w, int h) { return w > 0 && h > 0 && w <= 16384 && h <= 16384; }

// Whether `bytes` of RGBA pixels hold a whole frame of that size. A frame drawn by the GPU gives its size without
// its pixels, and its texture can be taken away (a quick load) before the game draws the next one.
inline bool has_frame_pixels(size_t bytes, int w, int h) {
    return valid_frame_dims(w, h) && bytes >= size_t(w) * size_t(h) * 4;
}

inline bool can_present_window(bool minimized, int win_w, int win_h, int out_w, int out_h) {
    return !minimized && win_w > 0 && win_h > 0 && out_w > 0 && out_h > 0;
}

// Applies the fallback state when the user closes the second window: falls back cleanly
// to the single-window hybrid layout without quitting the game.
inline void apply_dismiss_fallback(bool &second_window, std::string &screen_layout) {
    second_window = false;
    screen_layout = "hybrid";
}

} // namespace frontend::second_win
