// The yellow frame around the item of the pause menu that has the focus: it shows only to who moves it,
// after an arrow, Tab or a gamepad, and leaves when the mouse is used (as on the DS games).
#pragma once
#include <cmath>

namespace frontend::pause_menu {

enum class NavInput { Arrow, OtherKey, Gamepad, MouseMove, MouseButton };

// Whether the frame shows after `input`; `moved` is how far the mouse went, in window pixels (a hand
// resting on the desk moves it by one or two).
inline bool nav_ring_after(bool shown, NavInput input, float moved = 0) {
    switch (input) {
    case NavInput::Arrow:
    case NavInput::Gamepad: return true;
    case NavInput::MouseButton: return false;
    case NavInput::MouseMove: return shown && std::fabs(moved) <= 2;
    case NavInput::OtherKey: break;
    }
    return shown;
}

} // namespace frontend::pause_menu
