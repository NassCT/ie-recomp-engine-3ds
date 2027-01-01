#pragma once
// Phone layout and virtual 3DS controls. Geometry and finger ownership are deliberately
// SDL-independent: the same hit regions are drawn, sampled and tested on the desktop.
#include "screen_layout.h"

#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace frontend::phone {

enum class Arrangement { Auto, Stacked, SideBySide };
enum class Control { Circle, Dpad, A, B, X, Y, L, R, Rewind, Turbo, Start, Select, Menu, Layout, FastForward, Hide, Count };
enum class Shape { Round, Pill, Cross };
struct Button {
    Control control;
    Shape shape;
    float x, y, rx, ry;
    const char *label;
    bool hit(float px, float py) const {
        const float dx = (px - x) / rx, dy = (py - y) / ry;
        if (shape == Shape::Round) return dx * dx + dy * dy <= 1;
        return std::abs(dx) <= 1 && std::abs(dy) <= 1;
    }
};
struct Geometry {
    ScreenLayoutResult screens;
    std::vector<Button> buttons;
    Rect safe;
    bool stacked = true;
    bool visible = true;
};

// A menu finger starts as a prospective tap. Commit to one axis only after
// a small movement; vertical swipes never send a click to a setting.
// A replay offer is tappable only where its last visible card was drawn.
struct NoticeHit {
    Rect rect{};
    void clear() { rect = {}; }
    void update(Rect r, float opacity) { rect = opacity > .35f ? r : Rect{}; }
    bool hit(float x,float y) const {
        return rect.w > 0 && rect.h > 0 && x >= rect.x && x < rect.x+rect.w && y >= rect.y && y < rect.y+rect.h;
    }
};

// Own one UI finger, including a synthetic mouse button. An interrupted drag
// must release the button exactly once; a cancelled tap must never click. Old
// motion/up events cannot acquire ownership after a focus or layout change.
template <class Id> struct MenuPointer {
    std::optional<Id> owner;
    bool mouse_down = false;
    bool accept(Id id, bool down, bool enabled = true) {
        if (!enabled) return false;
        if (down) {
            if (owner) return false;
            owner = id;
            mouse_down = false;
        }
        return owner && *owner == id;
    }
    void press() { if (owner) mouse_down = true; }
    bool finish() {
        const bool release = mouse_down;
        mouse_down = false;
        owner.reset();
        return release;
    }
};

enum class Gesture { Tap, Horizontal, Vertical };
struct MenuGesture {
    Gesture kind = Gesture::Tap;
    float start_x = 0, start_y = 0, last_y = 0;
    void begin(float x, float y) { kind = Gesture::Tap; start_x = x; start_y = last_y = y; }
    Gesture move(float x, float y, float threshold) {
        if (kind == Gesture::Tap) {
            const float dx = std::abs(x - start_x), dy = std::abs(y - start_y);
            if (std::max(dx, dy) >= threshold) kind = dy > dx ? Gesture::Vertical : Gesture::Horizontal;
        }
        return kind;
    }
    float scroll(float y, float pixels_per_line) {
        const float delta = (y - last_y) / std::max(1.0f, pixels_per_line);
        last_y = y;
        return delta;
    }
};

// A finger on one of the game's pages. It clicks when it is lifted where it was put down; when it moves, the page is asked
// whether something there can be dragged (its next picture answers), else the list under it goes along.
struct PageFinger {
    enum class Does { Away, Tap, Ask, Drag, Scroll };
    Does does = Does::Away;
    bool along = false; // up or down rather than sideways
    float start_x = 0, start_y = 0, rest = 0;
    void down(float x, float y) { *this = {Does::Tap, false, x, y, y}; }
    // The lines the list goes by, above 0 towards its top.
    int move(float x, float y, float threshold, float line) {
        if (does == Does::Tap) {
            const float dx = std::abs(x - start_x), dy = std::abs(y - start_y);
            if (std::max(dx, dy) < threshold) return 0;
            does = Does::Ask, along = dy > dx;
        }
        if (does != Does::Scroll) return 0;
        const int lines = int((y - rest) / std::max(1.0f, line));
        rest += float(lines) * line;
        return lines;
    }
    // After a picture of the page. True: nothing is under the finger any more.
    bool drawn(bool dragging) {
        if (does == Does::Ask) does = dragging ? Does::Drag : Does::Scroll;
        return does == Does::Away || does == Does::Scroll;
    }
    void up() { does = Does::Away; }
};

inline float fade_alpha(int delay_seconds, float elapsed, bool held) {
    if (delay_seconds <= 0 || held) return 1.0f;
    return std::clamp(1.0f - (elapsed - delay_seconds) / .3f, 0.0f, 1.0f);
}

inline bool use_stacked(Arrangement a, const Rect &safe, bool controls) {
    if (a == Arrangement::Stacked) return true;
    if (a == Arrangement::SideBySide) return false;
    // With controls, landscape stacks the screens centrally and leaves both thumbs
    // their own area. Without controls the two pictures use the extra width.
    return safe.h >= safe.w || controls;
}

inline Geometry make_layout(float w, float h, Rect safe, float top_w, float bottom_w,
                            Arrangement arrangement, bool visible, bool swap = false, float size = 1.0f, bool show_handle = true,
                            bool rewind_enabled = true, bool left_handed = false) {
    Geometry out;
    out.screens.w = w;
    out.screens.h = h;
    if (!(w > 0) || !(h > 0) || !(top_w > 0) || !(bottom_w > 0)) return out;
    if (!(safe.w > 0) || !(safe.h > 0)) safe = {0, 0, w, h};
    const float right = std::clamp(safe.x + safe.w, 0.0f, w), bottom = std::clamp(safe.y + safe.h, 0.0f, h);
    safe.x = std::clamp(safe.x, 0.0f, right);
    safe.y = std::clamp(safe.y, 0.0f, bottom);
    safe.w = right - safe.x;
    safe.h = bottom - safe.y;
    if (!(safe.w > 0) || !(safe.h > 0)) safe = {0, 0, w, h};
    out.safe = safe;
    out.stacked = use_stacked(arrangement, safe, visible);
    out.visible = visible;
    const float gap = std::min(safe.w, safe.h) * 0.015f;
    const bool flank = visible && out.stacked && safe.w / safe.h > 1.35f;
    const bool below = visible && !flank;
    Rect area = safe;
    if (!visible && show_handle) {
        const float u = std::min(safe.w, safe.h) * .047f;
        area.y += 1.8f * u;
        area.h -= 1.8f * u; // the persistent handle must not cover the touchscreen
    }
    Rect left{}, right_panel{};
    if (flank) {
        const float side = std::min(safe.w * 0.29f, safe.h * 0.60f);
        left = {safe.x, safe.y, side, safe.h};
        right_panel = {safe.x + safe.w - side, safe.y, side, safe.h};
        area = {safe.x + side, safe.y, safe.w - 2 * side, safe.h};
    } else if (below) {
        const float panel = std::min(safe.h * 0.46f, safe.w * 0.76f);
        area.h -= panel;
        left = {safe.x, safe.y + area.h, safe.w / 2, panel};
        right_panel = {safe.x + safe.w / 2, left.y, safe.w / 2, panel};
    }
    const float widths[2] = {top_w, bottom_w};
    const int first = swap ? 1 : 0, second = 1 - first;
    // Both screens retain their native aspect ratios, including a widened lower
    // 3D picture. Never stretch or draw a touch control on top of either picture.
    const float total_w = out.stacked ? std::max(top_w, bottom_w) : top_w + bottom_w;
    const float total_h = out.stacked ? 2 * float(SCREEN_HEIGHT) : float(SCREEN_HEIGHT);
    const float k = std::max(0.0f, std::min((area.w - (out.stacked ? 2 : 3) * gap) / total_w,
                                           (area.h - (out.stacked ? 3 : 2) * gap) / total_h));
    const float fw = total_w * k + (out.stacked ? 0 : gap);
    const float fh = total_h * k + (out.stacked ? gap : 0);
    float x = area.x + (area.w - fw) / 2;
    float y = area.y + (area.h - fh) / 2;
    if (below && out.stacked) y = std::max(area.y + gap, y);
    for (int i : {first, second}) {
        const float sw = widths[i] * k, sh = SCREEN_HEIGHT * k;
        out.screens.rect[i] = {out.stacked ? x + (fw - sw) / 2 : x, y, sw, sh};
        out.screens.src[i] = {0, 0, widths[i], float(SCREEN_HEIGHT)};
        out.screens.shown[i] = k > 0;
        if (out.stacked) y += sh + gap;
        else x += sw + gap;
    }
    out.screens.first = first;
    auto add = [&](Control c, Shape s, float cx, float cy, float rx, float ry, const char *label) {
        out.buttons.push_back({c, s, cx, cy, rx, ry, label});
    };
    if (!visible) {
        // Small, persistent handle in the gap at the safe area's upper edge.
        const float u = std::min(safe.w, safe.h) * 0.047f;
        if (show_handle) add(Control::Hide, Shape::Pill,
                             left_handed ? safe.x + 1.3f * u : safe.x + safe.w - 1.3f * u,
                             safe.y + u, u, 0.57f * u, "PAD");
        return out;
    }
    const float u = std::max(0.1f, std::min({left.w / 5.4f, left.h / 8.6f, std::min(safe.w, safe.h) * .069f * std::clamp(size, .5f, 2.0f)}));
    const float lx = left.x + left.w * 0.5f, rx = right_panel.x + right_panel.w * 0.5f;
    const float sy = left.y + 0.58f * u;
    auto pill = [&](Control c, float cx, float cy, const char *label) { add(c, Shape::Pill, cx, cy, 1.02f * u, .43f * u, label); };
    auto round = [&](Control c, float cx, float cy, float radius, const char *label) { add(c, Shape::Round, cx, cy, radius * u, radius * u, label); };
    pill(Control::L, lx - 1.15f * u, sy, "L");
    if (rewind_enabled) pill(Control::Rewind, lx + 1.15f * u, sy, "<<");
    pill(Control::Turbo, rx - 1.15f * u, sy, "A*");
    pill(Control::R, rx + 1.15f * u, sy, "R");
    const float y_circle = left.y + left.h * .32f, y_dpad = left.y + left.h * .70f;
    round(Control::Circle, lx, y_circle, 1.34f, "");
    add(Control::Dpad, Shape::Cross, lx, y_dpad, 1.32f * u, 1.32f * u, "");
    const float y_face = right_panel.y + right_panel.h * .48f;
    round(Control::X, rx, y_face - 1.38f * u, .61f, "X");
    round(Control::A, rx + 1.38f * u, y_face, .61f, "A");
    round(Control::B, rx, y_face + 1.38f * u, .61f, "B");
    round(Control::Y, rx - 1.38f * u, y_face, .61f, "Y");
    const float last = left.y + left.h - .58f * u;
    pill(Control::Select, lx, last, "SELECT");
    pill(Control::Start, rx, last, "START");
    // Action buttons fit beside the left/right controls; the pause action does
    // not depend on the user's keyboard/controller bindings.
    round(Control::Menu, left.x + .68f * u, y_circle, .45f, "II");
    round(Control::FastForward, left.x + left.w - .68f * u, y_dpad, .45f, ">>");
    round(Control::Layout, right_panel.x + .68f * u, right_panel.y + right_panel.h * .77f, .45f, "[]");
    round(Control::Hide, right_panel.x + right_panel.w - .68f * u, right_panel.y + right_panel.h * .77f, .45f, "-");
    if (left_handed) {
        // Reflect the occupied control targets across the safe area's
        // centre. The two screen rectangles and HID coordinates stay
        // unchanged. Keep A/B/X/Y, L/R and Start/Select in their
        // conventional order inside the moved clusters, as on DS.
        for (auto &b : out.buttons) b.x = 2 * safe.x + safe.w - b.x;
        auto exchange_x = [&](Control a, Control b) {
            Button *first = nullptr, *second = nullptr;
            for (auto &button : out.buttons) {
                if (button.control == a) first = &button;
                if (button.control == b) second = &button;
            }
            if (first && second) std::swap(first->x, second->x);
        };
        exchange_x(Control::A, Control::Y);
        exchange_x(Control::L, Control::R);
        exchange_x(Control::Start, Control::Select);
    }
    return out;
}

// A replay has no game input. Give it four explicit touch targets instead
// of advertising desktop keys that a phone cannot press.
enum class ReplayAction { Slower, Pause, Faster, Exit };
struct ReplayButton { ReplayAction action; Button button; };
inline std::vector<ReplayButton> replay_buttons(const Geometry &g) {
    std::vector<ReplayButton> buttons;
    const auto &r = g.safe;
    const float u = std::min(r.w / 13.0f, r.h / 12.0f);
    const float cy = r.y + r.h - .85f * u;
    const float cx = r.x + r.w * .5f;
    buttons.push_back({ReplayAction::Slower, {Control::Layout, Shape::Pill, cx - 3.6f*u, cy, 1.03f*u, .55f*u, "-"}});
    buttons.push_back({ReplayAction::Pause, {Control::Menu, Shape::Pill, cx - 1.2f*u, cy, 1.03f*u, .55f*u, "II"}});
    buttons.push_back({ReplayAction::Faster, {Control::FastForward, Shape::Pill, cx + 1.2f*u, cy, 1.03f*u, .55f*u, "+"}});
    buttons.push_back({ReplayAction::Exit, {Control::Hide, Shape::Pill, cx + 3.6f*u, cy, 1.03f*u, .55f*u, "X"}});
    return buttons;
}

inline uint32_t button_bit(Control c) {
    switch (c) {
    case Control::A: return BTN_A; case Control::B: return BTN_B;
    case Control::X: return BTN_X; case Control::Y: return BTN_Y;
    case Control::L: return BTN_L; case Control::R: return BTN_R;
    case Control::Start: return BTN_START; case Control::Select: return BTN_SELECT;
    default: return 0;
    }
}

using FingerId = std::pair<uint64_t, uint64_t>;
struct Held { Control control; float x, y; };

class Pad {
public:
    void reset() { fingers_.clear(); stylus_.reset(); stylus_pulse_.reset(); pulse_ = direction_pulse_ = 0; circle_pulse_.reset(); action_.reset(); }
    bool any_held() const { return !fingers_.empty() || stylus_.has_value(); }
    bool pressed(Control c) const {
        for (const auto &[id, f] : fingers_) if (f.control == c) return true;
        return false;
    }
    std::pair<float, float> direction(const Geometry &g, Control c) const {
        for (const auto &[id, f] : fingers_) if (f.control == c) {
            for (const auto &b : g.buttons) if (b.control == c) return direction_of(b, f.x, f.y);
        }
        return {0, 0};
    }
    bool down(const Geometry &g, FingerId id, float x, float y) {
        if (fingers_.contains(id) || (stylus_ && stylus_->first == id)) return false;
        for (const auto &button : g.buttons) {
            if (!button.hit(x, y)) continue;
            const auto c = button.control;
            if ((c == Control::Circle || c == Control::Dpad) && pressed(c)) return false;
            fingers_.emplace(id, Held{c, x, y});
            pulse_ |= button_bit(c);
            if (c == Control::Circle) circle_pulse_ = direction_of(button, x, y);
            if (c == Control::Dpad) direction_pulse_ |= dpad_bits(direction_of(button, x, y));
            if (c == Control::Menu || c == Control::Layout || c == Control::FastForward || c == Control::Turbo || c == Control::Hide) action_ = c;
            return true;
        }
        float tx, ty;
        int16_t beside = 0;
        if (!stylus_ && map_touch(g.screens, x, y, tx, ty, &beside)) {
            stylus_ = std::make_pair(id, std::make_pair(x, y));
            stylus_pulse_ = Stylus{tx, ty, beside};
        }
        return false;
    }
    void move(FingerId id, float x, float y) {
        if (auto it = fingers_.find(id); it != fingers_.end()) it->second.x = x, it->second.y = y;
        if (stylus_ && stylus_->first == id) stylus_->second = {x, y};
    }
    void up(FingerId id, bool cancelled = false) {
        if (auto it = fingers_.find(id); it != fingers_.end()) {
            if (cancelled) {
                pulse_ &= ~button_bit(it->second.control);
                if (it->second.control == Control::Dpad) direction_pulse_ = 0;
                if (it->second.control == Control::Circle) circle_pulse_.reset();
            }
            fingers_.erase(it);
        }
        if (stylus_ && stylus_->first == id) {
            stylus_.reset();
            if (cancelled) stylus_pulse_.reset();
        }
    }
    std::optional<Control> action() { return std::exchange(action_, std::nullopt); }
    Input sample(const Geometry &g) {
        Input in;
        in.buttons = std::exchange(pulse_, 0u);
        for (const auto &[id, f] : fingers_) in.buttons |= button_bit(f.control);
        auto circle_tap = std::exchange(circle_pulse_, std::nullopt);
        const auto [cx, cy] = !pressed(Control::Circle) && circle_tap ? *circle_tap : direction(g, Control::Circle);
        in.circle_x = int16_t(std::lround(cx * 156));
        in.circle_y = int16_t(std::lround(-cy * 156));
        const uint32_t dpad_tap = std::exchange(direction_pulse_, 0u);
        in.buttons |= pressed(Control::Dpad) ? dpad_bits(direction(g, Control::Dpad)) : dpad_tap;
        auto touch = std::exchange(stylus_pulse_, std::nullopt);
        if (stylus_ && g.screens.shown[1]) {
            auto [x, y] = stylus_->second;
            const Rect &r = g.screens.rect[1];
            // A stroke retains the stylus until lift, even if it strays
            // past the screen's edge; it cannot start on an on-screen button.
            float tx, ty;
            int16_t beside = 0;
            if (r.w > .001f && r.h > .001f && map_touch(g.screens,
                    std::clamp(x, r.x, r.x + r.w - .001f), std::clamp(y, r.y, r.y + r.h - .001f), tx, ty, &beside)) touch = Stylus{tx, ty, beside};
        }
        if (touch) {
            in.touching = true;
            in.touch_x = uint16_t(touch->x);
            in.touch_y = uint16_t(touch->y);
            in.touch_beside = touch->beside;
        }
        return in;
    }
private:
    static std::pair<float,float> direction_of(const Button &b, float px, float py) {
        float x = (px - b.x) / b.rx, y = (py - b.y) / b.ry;
        const float length = std::hypot(x, y);
        if (length < .19f) return {0, 0};
        if (length > 1) x /= length, y /= length;
        return {x, y};
    }
    static uint32_t dpad_bits(std::pair<float,float> dir) {
        const auto [dx,dy] = dir;
        uint32_t bits = 0;
        // Eight directions; a diagonal is retained until the finger is
        // moved toward one axis. A central touch is neutral.
        if (std::abs(dx) >= .27f && std::abs(dx) >= std::abs(dy) * .52f) bits |= dx > 0 ? BTN_RIGHT : BTN_LEFT;
        if (std::abs(dy) >= .27f && std::abs(dy) >= std::abs(dx) * .52f) bits |= dy > 0 ? BTN_DOWN : BTN_UP;
        return bits;
    }
    std::map<FingerId, Held> fingers_;
    std::optional<std::pair<FingerId, std::pair<float,float>>> stylus_;
    struct Stylus { float x, y; int16_t beside; };
    std::optional<Stylus> stylus_pulse_;
    uint32_t pulse_ = 0, direction_pulse_ = 0;
    std::optional<std::pair<float,float>> circle_pulse_;
    std::optional<Control> action_;
};

} // namespace frontend::phone
