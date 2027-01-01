#pragma once
// Pure 3DS screen layout geometry and touch-coordinate transformation (SDL-independent).
// Supports Hybrid (widescreen side-by-side: large primary screen beside smaller secondary screen
// without overlap or aspect distortion), Stacked, Side by side, and Single screen with PiP inset.

#include "frontend.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>

namespace frontend {

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct PipSpot {
    const char *name;
    float fx, fy;
};

inline constexpr PipSpot kPipSpots[] = {
    {"top-left", 0.0f, 0.0f},     {"top-center", 0.5f, 0.0f},    {"top-right", 1.0f, 0.0f},
    {"middle-left", 0.0f, 0.5f},  {"middle-right", 1.0f, 0.5f},
    {"bottom-left", 0.0f, 1.0f},  {"bottom-center", 0.5f, 1.0f}, {"bottom-right", 1.0f, 1.0f},
};

inline bool point_in_rect(const Rect &r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

inline bool rects_overlap(const Rect &a, const Rect &b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

// True when a screen frame of src_w x src_h texels is drawn into fewer output pixels than it has
// (dst_px_w x dst_px_h, in real window pixels). The small inset shows the 400x240 top screen in
// about 340x200 pixels in a 1088x612 window, and a 3D frame rendered at x4 (1712x960) is larger
// than a 1080p screen area. Nearest and pixel-art sampling then skip whole texel columns and rows:
// text loses strokes ("Raimon Gate" read "Ralmcn Gate") and thin field lines break up. The
// presenter minifies such frames with linear filtering and keeps the chosen filter otherwise.
inline bool present_minifies(float src_w, float src_h, float dst_px_w, float dst_px_h) {
    if (!(src_w > 0.0f) || !(src_h > 0.0f) || !(dst_px_w > 0.0f) || !(dst_px_h > 0.0f)) return false;
    return src_w > dst_px_w + 0.5f || src_h > dst_px_h + 0.5f;
}

// Whether the presenter must switch to linear filtering for a screen whose native size is
// native_w x native_h (400 x 240 top, 320/384/428/560 x 240 bottom), drawn in dst_px_w x dst_px_h
// window pixels. Only when the area is smaller than the native screen: then whole native pixels
// (1-pixel text strokes, thin lines) would be skipped. A x2-x4 frame that is merely larger than its
// area (x4 = 1712 x 960 in a 1088 x 612 hybrid screen, x3 = 1284 in 1280 pixels) keeps every
// native pixel with the chosen filter; linear there blurs 2D sprites and text (owner, 2026-12-17).
inline bool present_needs_linear(float native_w, float native_h, float dst_px_w, float dst_px_h) {
    return present_minifies(native_w, native_h, dst_px_w, dst_px_h);
}

// Whether the frame's pixels do not each cover a whole number of window pixels: 240 rows in 540 make rows of two and
// of three, and a line one row thick is bold here and thin there. Sampling must then share the pixels between two rows.
// Not for a frame larger than its area (a 3D drawn at x3), whose nearest pixels are as fine as the window's.
inline bool present_needs_even(float frame_h, float dst_px_h) {
    if (!(frame_h > 0.0f) || !(dst_px_h > frame_h + 0.5f)) return false;
    const float times = dst_px_h / frame_h, whole = float(int(times + 0.5f));
    return (times > whole ? times - whole : whole - times) * frame_h > 0.5f;
}

inline Rect pip_rect_for_spot(int spot_idx, float canvas_w, float canvas_h, float small_w, float small_h,
                              int size_pct) {
    constexpr float kMargin = 4.0f;
    float h = canvas_h * (float(std::clamp(size_pct, 10, 60)) / 100.0f);
    float w = h * (small_w / small_h);
    const float max_w = std::max(16.0f, canvas_w - 2.0f * kMargin);
    const float max_h = std::max(16.0f, canvas_h - 2.0f * kMargin);
    if (w > max_w) {
        h *= max_w / w;
        w = max_w;
    }
    if (h > max_h) {
        w *= max_h / h;
        h = max_h;
    }
    const float free_x = std::max(0.0f, canvas_w - w - 2.0f * kMargin);
    const float free_y = std::max(0.0f, canvas_h - h - 2.0f * kMargin);
    const PipSpot &sp = kPipSpots[std::clamp(spot_idx, 0, int(std::size(kPipSpots)) - 1)];
    return {kMargin + sp.fx * free_x, kMargin + sp.fy * free_y, w, h};
}

inline Rect pip_rect_from_params(const std::string &pip_spot, float pip_x, float pip_y, int pip_size, float canvas_w,
                                 float canvas_h, float small_w, float small_h) {
    constexpr float kMargin = 4.0f;
    if (pip_spot == "custom") {
        Rect base = pip_rect_for_spot(7, canvas_w, canvas_h, small_w, small_h, pip_size);
        const float max_x = std::max(kMargin, canvas_w - base.w - kMargin);
        const float max_y = std::max(kMargin, canvas_h - base.h - kMargin);
        base.x = std::clamp((pip_x / 100.0f) * canvas_w, kMargin, max_x);
        base.y = std::clamp((pip_y / 100.0f) * canvas_h, kMargin, max_y);
        return base;
    }
    int spot_idx = 7; // bottom-right
    for (int i = 0; i < int(std::size(kPipSpots)); ++i) {
        if (pip_spot == kPipSpots[i].name) {
            spot_idx = i;
            break;
        }
    }
    return pip_rect_for_spot(spot_idx, canvas_w, canvas_h, small_w, small_h, pip_size);
}

// Tracks which 3DS screen currently carries the sole 3D scene (e.g. IE3 overworld/pitch on Bottom
// vs 3D Hissatsu / 3D shots / 3D cutscenes on Top) with hysteresis so 1-frame fadeouts or flashes
// never cause screen-swap flicker in Hybrid and Single layouts.
struct ActiveScreenTracker {
    int promote_frames = 2; // consecutive (top_3d && !bottom_3d) frames to promote Top
    int revert_frames = 3;  // consecutive (!top_3d || bottom_3d) frames to revert to Bottom
    int picture_frames = 2; // the same without 3D, when the bottom screen is black and the top one is not
    bool top_3d_focus = false;
    int streak = 0;
    bool picture = false; // what the streak counts: pictures without 3D

    void reset() {
        top_3d_focus = false;
        streak = 0;
    }

    // Feeds one frame's 3D status; returns true iff `top_3d_focus` changed.
    // With no 3D on either screen, the picture decides: the screen showing something goes big when
    // the other one is solid black (IE3's Level-5 logo and "Now Loading" on the top screen over a
    // black bottom one were shown small next to a big black screen); both black keeps the layout.
    bool update(bool top_has_3d, bool bottom_has_3d, bool top_black = false, bool bottom_black = false) {
        if (!top_has_3d && !bottom_has_3d && top_black && bottom_black) {
            streak = 0;
            return false;
        }
        const bool only_top_shows = !top_has_3d && !bottom_has_3d && bottom_black && !top_black;
        const bool want_top = (top_has_3d && !bottom_has_3d) || only_top_shows;
        if (want_top == top_3d_focus) {
            streak = 0;
            return false;
        }
        // (two different waits: one does not count for the other)
        if (picture_frames != promote_frames && only_top_shows != picture) streak = 0;
        picture = only_top_shows;
        ++streak;
        const int needed = want_top ? std::max(1, only_top_shows ? picture_frames : promote_frames) : std::max(1, revert_frames);
        if (streak >= needed) {
            top_3d_focus = want_top;
            streak = 0;
            return true;
        }
        return false;
    }
};

// Returns true iff every pixel in a row-major RGBA32 image has RGB == (0, 0, 0) (alpha ignored).
// Probes center/quarters first so non-black frames early-out in nanoseconds, then verifies every
// pixel so a single lit pixel (e.g. cursor or loading dot) is never misclassified as blank.
inline bool is_rgba_solid_black(const uint8_t *rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return true;
    const size_t n = size_t(width) * size_t(height);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    constexpr uint32_t kRgbMask = 0xFFFFFF00u;
#else
    constexpr uint32_t kRgbMask = 0x00FFFFFFu;
#endif
    const size_t probes[5] = {n / 2, n / 4, (n * 3) / 4, 0, n - 1};
    for (size_t idx : probes) {
        uint32_t px = 0;
        std::memcpy(&px, rgba + idx * 4, 4);
        if ((px & kRgbMask) != 0) return false;
    }
    for (size_t i = 0; i < n; ++i) {
        uint32_t px = 0;
        std::memcpy(&px, rgba + i * 4, 4);
        if ((px & kRgbMask) != 0) return false;
    }
    return true;
}

// Auto-hides an all-black secondary PiP inset in Single layout (e.g. solid-black bottom screen
// during a promoted Top-3D Hissatsu or cutscene). Hides after `hide_frames` consecutive solid-black
// frames to avoid 1-frame fade flicker, and unhides immediately (0-frame latency) on the first
// non-black frame, screen swap, layout change, or while the user interacts with the PiP.
struct BlankPipTracker {
    int hide_frames = 2;
    bool hidden = false;
    int blank_streak = 0;
    int tracked_screen = -1;

    void reset() {
        hidden = false;
        blank_streak = 0;
        tracked_screen = -1;
    }

    // Feeds one frame's blank status; returns true iff `hidden` changed.
    bool update(bool secondary_black, bool single_pip_eligible, bool user_interacting, int secondary_screen = -1) {
        const bool was_hidden = hidden;
        if (!single_pip_eligible || user_interacting) {
            hidden = false;
            blank_streak = 0;
            tracked_screen = single_pip_eligible ? secondary_screen : -1;
            return hidden != was_hidden;
        }
        if (secondary_screen != tracked_screen) {
            tracked_screen = secondary_screen;
            hidden = false;
            blank_streak = 0;
        }
        if (!secondary_black) {
            hidden = false;
            blank_streak = 0;
            return hidden != was_hidden;
        }
        const int needed = std::max(1, hide_frames);
        if (blank_streak < needed) ++blank_streak;
        if (blank_streak >= needed) hidden = true;
        return hidden != was_hidden;
    }
};

// The small screen leaves what the player reads on the large one, as on the DS games: while a dialogue, the field's
// menu or the commands of a match are under it, it goes up to the top of the window, on its side. It comes back a
// moment after, not between two lines.
struct SmallScreenLift {
    static constexpr float kMove = 0.22f, kDownAfter = 0.6f; // seconds
    float at = 0.0f, quiet = 0.0f;
    bool wanted = false, first = true;

    // One picture of the window, `dt` seconds after the last one; `reading`: something to read is down there.
    // True when the small screen moved.
    bool update(float dt, bool reading) {
        dt = std::clamp(dt, 0.0f, 0.05f); // a pause is no jump
        quiet = reading ? 0.0f : quiet + dt;
        if (reading) wanted = true;
        else if (quiet >= kDownAfter) wanted = false;
        const float was = at;
        if (first) at = wanted ? 1.0f : 0.0f; // the first picture: at its place at once
        else at = wanted ? std::min(1.0f, at + dt / kMove) : std::max(0.0f, at - dt / kMove);
        first = false;
        return at != was;
    }
    void restart() { *this = SmallScreenLift{}; }
    float up() const { return at * at * (3.0f - 2.0f * at); }
};

// What the player reads (a dialogue's window and its answers, the commands of a match) starts below this height of
// the 240 of the screen.
inline constexpr float kReadingTop = 100.0f;

inline Rect raised_pip(const Rect &home, float up) {
    const float h = std::min(home.h, kReadingTop - 8.0f), w = home.w * h / home.h;
    const Rect top = {home.x + home.w - w, 4.0f, w, h};
    const auto mix = [up](float a, float b) { return a + (b - a) * up; };
    return {mix(home.x, top.x), mix(home.y, top.y), mix(home.w, top.w), mix(home.h, top.h)};
}

// The large picture, `centered` in the window, moved beside `small` when that uncovers all of it: as little as
// needed, at least at kSmallest of its size. A small screen in the middle leaves it where it is.
inline constexpr float kSmallest = 0.85f;
inline Rect beside_pip(const Rect &centered, const Rect &small, float canvas_w) {
    constexpr float kGap = 4.0f;
    if (small.x >= centered.x + centered.w || small.x + small.w <= centered.x) return centered;
    const bool right = small.x + small.w / 2 >= canvas_w / 2;
    const float from = right ? 0.0f : small.x + small.w + kGap;
    const float room = right ? small.x - kGap : canvas_w - from;
    const float k = std::min(1.0f, room / centered.w);
    if (k < kSmallest - 1e-3f) return centered;
    const float w = centered.w * k, h = centered.h * k, middle = centered.x + (centered.w - w) / 2;
    return {right ? std::min(middle, room - w) : std::max(middle, from), centered.y + (centered.h - h) / 2, w, h};
}

// The width of the window's picture for a shape, for 240 of height.
inline float shape_width(const std::string &shape) {
    return shape == "16:10" ? 384.0f : shape == "16:9" ? 428.0f : shape == "21:9" ? 560.0f : 0.0f;
}

// The layout in use, as on the DS games: with Widescreen on (a shape other than "off"), one screen
// large with the other small over it (Single screen and its small screen), whatever the chosen
// layout; the chosen layout (Stacked, Side by side, Single screen, Hybrid) only applies with
// Widescreen off. The second window keeps the chosen layout for when it is closed.
inline std::string effective_screen_layout(const std::string &layout, const std::string &widescreen_shape,
                                           bool second_window) {
    if (!second_window && !widescreen_shape.empty() && widescreen_shape != "off") return "single";
    return layout;
}

struct ScreenLayoutInput {
    std::string layout = "hybrid";            // hybrid, stacked, side-by-side, single
    std::string widescreen_shape = "16:9";    // off, 16:10, 16:9, 21:9
    float top_width = float(TOP_WIDTH);       // 400 (native 5:3), 428 (16:9 Top-3D), 560 (21:9 Top-3D)
    float bottom_width = float(BOTTOM_WIDTH); // 320 (4:3), 384 (16:10), 428 (16:9), 560 (21:9)
    bool second_window = false;
    bool swap_screens = false;
    bool top_3d_focus = false; // dynamic Top promotion during Top-3D Hissatsu/cutscenes (Hybrid & Single only)
    // Inazuma Eleven GO moves its action from one screen to the other: the screen that has it (top_3d_focus) takes
    // the first place in every layout, and the small screen stays at the top, off the dialogues and the task's line.
    bool fixed_places = false;   // Inazuma Eleven GO: a picture that widens or not moves nothing (stacked, side by side)
    bool action_first = false;
    bool film_words = false; // ... and the bottom screen has a film's words only: over the film's lower edge, as subtitles
    bool one_picture = false; // ... and the two screens are one tall page: whole, in the middle of the window
    bool pip = true;
    bool small_left = true;      // hybrid: the small screen on the window's left (video.wide_side), as on DS
    bool hide_blank_pip = false; // auto-hide solid-black secondary PiP in Single layout only
    std::string pip_spot = "bottom-right";
    float pip_x = 70.0f;
    float pip_y = 65.0f;
    int pip_size = 30;
    float pip_up = 0.0f; // 0: the small screen at its place, 1: at the top of the window (SmallScreenLift)
};

struct ScreenLayoutResult {
    float w = 0.0f;
    float h = 0.0f;
    Rect rect[2]{};
    Rect src[2]{};
    float alpha[2] = {1.0f, 1.0f};
    bool shown[2] = {true, true};
    bool framed = false;
    int first = 0;
};

// Where the window has room for a line of help without covering the game: the largest free band beside,
// above or under the screens, or beside the touch screen's own 320 columns when its picture is widened
// (the game keeps its buttons in the middle). `window` and `rects` in the same units; empty (w = 0)
// when there is no such place.
inline Rect free_band(const Rect &window, const ScreenLayoutResult &l, const Rect (&rects)[2]) {
    Rect busy[2], bands[6];
    int shown = 0, n = 0;
    float x0 = window.x + window.w, y0 = window.y + window.h, x1 = window.x, y1 = window.y;
    for (int i = 0; i < 2; i++) {
        const Rect &r = rects[i];
        if (!l.shown[i] || !(r.w > 0) || !(r.h > 0)) continue;
        Rect middle = r;
        if (i == 1 && l.src[1].w > float(BOTTOM_WIDTH)) {
            const float side = (l.src[1].w - float(BOTTOM_WIDTH)) / 2 * r.w / l.src[1].w;
            middle = {r.x + side, r.y, r.w - 2 * side, r.h};
            bands[n++] = {r.x, r.y, side, r.h};
            bands[n++] = {middle.x + middle.w, r.y, side, r.h};
        }
        busy[shown++] = middle;
        x0 = std::min(x0, r.x), y0 = std::min(y0, r.y);
        x1 = std::max(x1, r.x + r.w), y1 = std::max(y1, r.y + r.h);
    }
    if (!shown) return {};
    const float wx1 = window.x + window.w, wy1 = window.y + window.h;
    bands[n++] = {window.x, window.y, window.w, y0 - window.y};
    bands[n++] = {window.x, y1, window.w, wy1 - y1};
    bands[n++] = {window.x, window.y, x0 - window.x, window.h};
    bands[n++] = {x1, window.y, wx1 - x1, window.h};
    Rect best{};
    for (int i = 0; i < n; i++) {
        const Rect &b = bands[i];
        if (b.w < 40 || b.h < 16 || b.w * b.h <= best.w * best.h) continue;
        bool free = true;
        for (int k = 0; k < shown; k++) {
            const Rect &q = busy[k];
            free = free && !(b.x < q.x + q.w - 0.5f && q.x < b.x + b.w - 0.5f && b.y < q.y + q.h - 0.5f && q.y < b.y + b.h - 0.5f);
        }
        if (free) best = b;
    }
    return best;
}

inline ScreenLayoutResult compute_screen_layout(const ScreenLayoutInput &in) {
    ScreenLayoutResult out;
    const float top_w = (in.top_width >= 1.0f && std::isfinite(in.top_width)) ? in.top_width : float(TOP_WIDTH);
    const float bot_w =
        (in.bottom_width >= 1.0f && std::isfinite(in.bottom_width)) ? in.bottom_width : float(BOTTOM_WIDTH);
    const float W[2] = {top_w, bot_w};
    const float H = float(SCREEN_HEIGHT);
    const float wide = in.fixed_places ? shape_width(in.widescreen_shape) : 0.0f;
    const float S[2] = {std::max(W[0], wide), std::max(W[1], wide)}; // the place each one has, its picture in the middle
    out.src[0] = {0.0f, 0.0f, W[0], H};
    out.src[1] = {0.0f, 0.0f, W[1], H};
    out.alpha[0] = out.alpha[1] = 1.0f;
    out.framed = false;

    if (in.second_window || in.layout == "second_window" || in.layout == "second-window" ||
        in.layout == "separate") {
        // Bottom touch screen carries the main 3D gameplay; top screen is the secondary monitor.
        const int primary = in.swap_screens != (in.action_first && in.top_3d_focus) ? 0 : 1;
        const int secondary = 1 - primary;
        // the window keeps its shape when the action changes screens
        out.w = in.action_first ? std::max(W[0], W[1]) : S[primary];
        out.h = H;
        out.rect[primary] = {(out.w - W[primary]) / 2, 0.0f, W[primary], H};
        out.rect[secondary] = {0.0f, 0.0f, 0.0f, 0.0f};
        out.shown[primary] = true;
        out.shown[secondary] = false;
        out.first = primary;
        out.framed = false;
        return out;
    }

    if (in.one_picture) {
        // in the window's shape, and not in the page's: nothing else of the game changes size around it
        const float shape = shape_width(in.widescreen_shape);
        out.h = 2.0f * H;
        out.w = in.layout == "stacked" ? std::max(W[0], W[1]) : std::max(2.0f * (shape > 0.0f ? shape : 428.0f), W[0]);
        for (int i = 0; i < 2; i++) out.rect[i] = {(out.w - W[i]) * 0.5f, H * float(i), W[i], H};
        out.first = 1;
        return out;
    }

    if (in.layout == "stacked") {
        const int top = in.swap_screens != (in.action_first && !in.top_3d_focus) ? 1 : 0;
        const int bot = 1 - top;
        out.w = std::max(S[0], S[1]);
        out.h = 2.0f * H;
        out.rect[top] = {(out.w - W[top]) * 0.5f, 0.0f, W[top], H};
        out.rect[bot] = {(out.w - W[bot]) * 0.5f, H, W[bot], H};
        out.shown[0] = out.shown[1] = true;
        out.first = top;
        return out;
    }

    if (in.layout == "side-by-side") {
        constexpr float kGap = 4.0f;
        const int left = in.swap_screens != (in.action_first && !in.top_3d_focus) ? 1 : 0;
        const int right = 1 - left;
        out.w = S[left] + kGap + S[right];
        out.h = H;
        out.rect[left] = {(S[left] - W[left]) * 0.5f, 0.0f, W[left], H};
        out.rect[right] = {S[left] + kGap + (S[right] - W[right]) * 0.5f, 0.0f, W[right], H};
        out.shown[0] = out.shown[1] = true;
        out.first = left;
        return out;
    }

    if (in.layout == "single") {
        const bool top_primary = (in.swap_screens != in.top_3d_focus);
        const int big = top_primary ? 0 : 1;
        const int small = 1 - big;
        // A 4:3 page (a menu, the name's keyboard, the teams) in a wide window keeps the window's shape, with the
        // small screen on the side it leaves free.
        const bool page = big == 1 && shape_width(in.widescreen_shape) > W[big] + 1.0f;
        const bool automatic = in.pip_spot == "bottom-right"; // not a place the player chose
        out.w = page ? shape_width(in.widescreen_shape) : W[big];
        out.h = H;
        out.rect[big] = {(out.w - W[big]) * 0.5f, 0.0f, W[big], H};
        Rect &inset = out.rect[small];
        inset = pip_rect_from_params(in.pip_spot, in.pip_x, in.pip_y, in.pip_size, out.w, out.h, W[small], H);
        if (page && in.pip && !in.hide_blank_pip) {
            // GO's pages have the figures on the top screen: as large as the page leaves room for
            if (automatic && in.action_first)
                inset = pip_rect_from_params(in.pip_spot, in.pip_x, in.pip_y, std::max(in.pip_size, 45), out.w, out.h, W[small], H);
            if (const float most = out.w - W[big] * kSmallest - 8.0f; automatic && inset.w > most) {
                const float h = inset.h * most / inset.w;
                inset = {inset.x + inset.w - most, inset.y + inset.h - h, most, h};
            }
            out.rect[big] = beside_pip(out.rect[big], inset, out.w);
        } else if (automatic && in.film_words && small == 1) {
            // their lines are all between these rows of the bottom screen; what is left out is black
            constexpr float kFrom = 78.0f, kRows = 84.0f, kTall = 72.0f; // as go_screens::kWordsFrom, kWordsTo
            const float wide = W[1] * kTall / kRows;
            out.src[1].y = kFrom, out.src[1].h = kRows;
            inset = {(out.w - wide) / 2, H - kTall - 4.0f, wide, kTall};
            out.alpha[1] = 0.85f;
        } else if (automatic && in.action_first) {
            inset = raised_pip(inset, 1.0f);
            // a match has its two buttons to touch in the upper right corner
            if (big == 1) inset.x = out.w - inset.x - inset.w;
        } else if (big == 1 && automatic && in.pip_up > 0.0f) {
            inset = raised_pip(inset, in.pip_up);
        }
        out.shown[big] = true;
        out.shown[small] = in.pip && !in.hide_blank_pip;
        out.first = big;
        out.framed = true;
        return out;
    }

    // Dedicated widescreen 3DS Hybrid layout: large primary screen (bottom touch screen by default,
    // or top screen when promoted for Top-3D Hissatsu / 3D shots) beside the smaller secondary
    // screen (on its left by default, video.wide_side, as on DS) inside a 16:10, 16:9, or 21:9
    // canvas — zero overlap, exact aspect.
    if (in.widescreen_shape == "21:9") {
        out.w = 840.0f;
        out.h = 360.0f;
    } else if (in.widescreen_shape == "16:10") {
        out.w = 576.0f;
        out.h = 360.0f;
    } else {
        // 16:9 (also the default canvas when widescreen is off, matching the DS Hybrid window).
        out.w = 640.0f;
        out.h = 360.0f;
    }

    constexpr float kPad = 4.0f;
    constexpr float kGap = 6.0f;
    constexpr float kMinSmallRatio = 0.50f;
    constexpr float kMaxSmallRatio = 0.65f;

    const float avail_w = out.w - 2.0f * kPad;
    const float avail_h = out.h - 2.0f * kPad;
    const bool top_primary = (in.swap_screens != in.top_3d_focus);
    const int big = top_primary ? 0 : 1;
    const int small = 1 - big;
    const float a_big = W[big] / H;
    const float a_small = W[small] / H;

    const float h_big = std::min(avail_h, (avail_w - kGap) / (a_big + kMinSmallRatio * a_small));
    const float w_big = h_big * a_big;
    const float rem_w = std::max(0.0f, avail_w - kGap - w_big);
    const float h_small = std::min(h_big * kMaxSmallRatio, rem_w / a_small);
    const float w_small = h_small * a_small;

    const float total_w = w_big + kGap + w_small;
    const float x0 = (out.w - total_w) * 0.5f;
    const float y_big = (out.h - h_big) * 0.5f;
    const float y_small = y_big + h_big - h_small;

    if (in.small_left) {
        out.rect[small] = {x0, y_small, w_small, h_small};
        out.rect[big] = {x0 + w_small + kGap, y_big, w_big, h_big};
    } else {
        out.rect[big] = {x0, y_big, w_big, h_big};
        out.rect[small] = {x0 + w_big + kGap, y_small, w_small, h_small};
    }
    out.shown[0] = out.shown[1] = true;
    out.first = big;
    out.framed = false;
    return out;
}

// Whether a canvas is the window's shape within half a percent: 428 x 240 is a hair wider than 16:9, and a full screen
// kept a black line above and below it. Such a picture fills the window.
inline bool fills_window(float win_w, float win_h, float canvas_w, float canvas_h) {
    if (win_w <= 0.0f || win_h <= 0.0f || canvas_w <= 0.0f || canvas_h <= 0.0f) return false;
    return std::fabs(win_w * canvas_h - win_h * canvas_w) <= 0.005f * win_h * canvas_w;
}

// Where a canvas is in its window: centered at its own shape, or all of the window when it is that shape.
inline Rect canvas_in_window(float win_w, float win_h, float canvas_w, float canvas_h) {
    if (fills_window(win_w, win_h, canvas_w, canvas_h)) return {0.0f, 0.0f, win_w, win_h};
    const float scale = std::min(win_w / canvas_w, win_h / canvas_h);
    return {(win_w - canvas_w * scale) * 0.5f, (win_h - canvas_h * scale) * 0.5f, canvas_w * scale, canvas_h * scale};
}

// Converts window pixel coordinates to logical canvas coordinates under letterbox presentation.
// Returns false if the point lies in the black letterbox/pillarbox bars.
inline bool window_to_logical(float win_w, float win_h, float canvas_w, float canvas_h, float wx, float wy, float &lx,
                              float &ly) {
    if (win_w <= 0.0f || win_h <= 0.0f || canvas_w <= 0.0f || canvas_h <= 0.0f) return false;
    const Rect at = canvas_in_window(win_w, win_h, canvas_w, canvas_h);
    if (!point_in_rect(at, wx, wy)) return false;
    lx = (wx - at.x) * canvas_w / at.w;
    ly = (wy - at.y) * canvas_h / at.h;
    return true;
}

// Maps logical canvas coordinates to native bottom-screen touch coordinates [0, 320) x [0, 240).
// When the bottom screen is widened (src[1].w > 320), the centered 4:3 touch area maps 1:1 and
// touches in the widened left/right 3D margins clamp cleanly to 0 or 319.9999.
// `beside` gets how far into a margin they are (below 0 on the left), 0 for the 4:3 area.
// Returns false if the bottom screen is hidden, occluded by a top-screen PiP, or missed.
inline int16_t beside_touch(float x) {
    const int column = int(std::floor(x));
    return int16_t(column - std::clamp(column, 0, BOTTOM_WIDTH - 1));
}
inline bool map_touch(const ScreenLayoutResult &layout, float lx, float ly, float &tx, float &ty,
                      int16_t *beside = nullptr) {
    if (!layout.shown[1]) return false;
    if (layout.framed && layout.first == 1 && layout.shown[0] && point_in_rect(layout.rect[0], lx, ly)) return false;
    const Rect &r = layout.rect[1];
    const Rect &c = layout.src[1];
    if (r.w <= 0.0f || r.h <= 0.0f || !point_in_rect(r, lx, ly)) return false;
    const float nx = (lx - r.x) / r.w;
    const float ny = (ly - r.y) / r.h;
    const float margin = std::max(0.0f, (c.w - float(BOTTOM_WIDTH)) * 0.5f);
    tx = std::clamp(c.x + nx * c.w - margin, 0.0f, float(BOTTOM_WIDTH) - 1e-4f);
    if (beside) *beside = beside_touch(c.x + nx * c.w - margin);
    ty = std::clamp(c.y + ny * c.h, 0.0f, float(SCREEN_HEIGHT) - 1e-4f);
    return true;
}

inline bool map_window_touch(const ScreenLayoutResult &layout, float win_w, float win_h, float wx, float wy, float &tx,
                             float &ty, int16_t *beside = nullptr) {
    float lx = 0.0f, ly = 0.0f;
    if (!window_to_logical(win_w, win_h, layout.w, layout.h, wx, wy, lx, ly)) return false;
    return map_touch(layout, lx, ly, tx, ty, beside);
}

} // namespace frontend
