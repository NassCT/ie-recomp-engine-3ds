#pragma once
// The controller's stylus, for players without a mouse (Steam Deck, a TV), as on the DS games:
// a stick ([gamepad] cursor_stick) moves a cursor over the touch screen, the "touch" shortcut
// (held) puts the stylus down at it, so moving the cursor meanwhile drags it, and "touch_tap"
// taps there. Its speed and acceleration are [gamepad] cursor_speed and cursor_acceleration.
// SDL-free, so the unit tests drive it (test_stylus_cursor).

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace frontend {

struct StylusCursor {
    static constexpr float kWidth = 320.0f, kHeight = 240.0f; // the 3DS touch screen
    static constexpr float kDeadZone = 0.2f;
    static constexpr int kTapFrames = 6;        // long enough for every touch the game reads
    static constexpr uint64_t kShownNs = 3'000'000'000ull; // the cursor fades out after 3 s unused

    float x = kWidth / 2, y = kHeight / 2; // touch-screen pixels
    float reach = 0;            // how far beside them it goes, on each side: the columns of widescreen
    int stick = 1;              // 0 off, 1 right, 2 left
    float speed = 4;            // 1-10: touch-screen pixels per frame with the stick all the way
    bool accelerate = true;
    int held_frames = 0;        // frames the stick has stayed pushed far, for the acceleration
    int tap_left = 0;           // frames left of a tap
    bool pen = false;           // the stylus is down this frame
    bool tap_was_held = false;  // the tap input on the previous frame (a tap starts on a press)
    uint64_t seen_until = 0;    // the cursor shows until this time (ns)

    // "right", "left" or "off"
    static int stick_from_name(const char *name) {
        if (!name) return 1;
        const char c = name[0];
        if (c == 'l' || c == 'L') return 2;
        if ((c == 'o' || c == 'O') && (name[1] == 'f' || name[1] == 'F')) return 0;
        return 1;
    }

    // One frame: (ax, ay) the chosen stick in -1..1 (y down), `touch_held` the touch input,
    // `tap_held` the tap input, `now` a clock in ns. Returns true while the stylus is down.
    bool tick(float ax, float ay, bool touch_held, bool tap_held, uint64_t now) {
        if (stick == 0) ax = ay = 0;
        const float tilt = std::sqrt(ax * ax + ay * ay);
        bool moved = false;
        if (tilt > kDeadZone) {
            const float d = std::min(1.0f, (tilt - kDeadZone) / (1 - kDeadZone));
            float step = speed * (accelerate ? d * d : d);
            if (accelerate) {
                held_frames = d > 0.9f ? held_frames + 1 : 0;
                step *= 1 + std::min(1.5f, float(held_frames) / 40.0f);
            }
            x += ax / tilt * step;
            y = std::clamp(y + ay / tilt * step, 0.0f, kHeight - 0.01f);
            moved = true;
        } else {
            held_frames = 0;
        }
        x = std::clamp(x, -reach, kWidth + reach - 0.01f);
        if (tap_held && !tap_was_held) tap_left = kTapFrames;
        tap_was_held = tap_held;
        pen = touch_held || tap_left > 0;
        if (tap_left > 0) tap_left--;
        if (moved || pen) seen_until = now + kShownNs;
        return pen;
    }

    // The touch point the game gets; `touch_beside`: Input's.
    uint16_t touch_x() const { return uint16_t(std::clamp(int(x), 0, int(kWidth) - 1)); }
    int16_t touch_beside() const { return int16_t(int(std::floor(x)) - int(touch_x())); }
    uint16_t touch_y() const { return uint16_t(std::clamp(int(y), 0, int(kHeight) - 1)); }

    // How visible the cursor is at `now`: 1, fading over its last half second, 0 when hidden.
    float alpha(uint64_t now) const {
        if (stick == 0 && !pen) return 0.0f;
        if (now >= seen_until) return 0.0f;
        return std::min(1.0f, float(seen_until - now) / 5e8f);
    }
};

// Where the cursor is drawn: the bottom screen drawn at (rx, ry, rw, rh) shows the part
// (src_x, src_w) of a picture `src_w` wide whose middle 320 pixels are the touch screen (wider
// in widescreen). False when that point is outside the drawn part.
inline bool stylus_draw_point(float tx, float ty, float rx, float ry, float rw, float rh, float src_x, float src_w,
                              float &out_x, float &out_y) {
    if (!(rw > 0.0f) || !(rh > 0.0f) || !(src_w > 0.0f)) return false;
    const float margin = std::max(0.0f, (src_w - StylusCursor::kWidth) * 0.5f);
    const float px = tx + 0.5f + margin - src_x; // picture pixels from the drawn part's left edge
    out_x = rx + px * rw / src_w;
    out_y = ry + (ty + 0.5f) * rh / StylusCursor::kHeight;
    return out_x >= rx && out_x < rx + rw && out_y >= ry && out_y < ry + rh;
}

} // namespace frontend
