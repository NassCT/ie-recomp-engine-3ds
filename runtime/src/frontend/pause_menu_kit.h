// What the menu's drawing shares with the other pictures made of its fonts (control_art.cpp).
#pragma once
#include <string>

struct ImFont;

namespace frontend::pause_menu {

struct Kit {
    ImFont *bold = nullptr, *heavy = nullptr, *label = nullptr; // null before the menu's init
    bool pad = false;    // a gamepad was used last (or the icons are set to one)
    int family = 0;      // of its face buttons: 0 Xbox, 1 PlayStation, 2 Nintendo
    bool stylus = false; // the mouse or a finger was used last, on the game
};
Kit kit();
// "LB", "R2", "ZL"... for the gamepad of kit(); a key's short name ("Esc", "↑", "W").
std::string kit_pad_label(int code);
std::string kit_key_label(int scancode);

} // namespace frontend::pause_menu
