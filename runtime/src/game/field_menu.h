// The menu of the X button in the field, and the bag that opens it, drawn by the port (docs/NATIVE-PAGES.md).
//
// Unlike the other pages, the game still runs its own menu: its lists, the cursor, the sounds, what the story has not
// given yet, the screen a line opens and the list it comes back to. Only its drawing is left out. A click on any line,
// even of a list that is not open, is played on the game's.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

#include "field_menu_view.h"

namespace game::field_menu {

void install(); // before the game starts
void set_on(bool value); // the window shows the touch screen, where the button is
void state_loaded();

// From the window's thread. False: the menu is closed.
bool shown(FieldMenuView &out);
void press(int area); // field_menu_view.h
bool dark(); // the game's two screens are faded to black
bool settings_asked(); // once: the line of the settings was chosen, which the pause menu has (game_settings.h)

// Where the player is, whoever draws it: in the town and free to open the menu, or in its lists. From the window's thread,
// as button_play::reading().
enum class Place { Elsewhere, Town, Lists };
Place place();

std::string objective(); // of the story; from the game's thread

// The game shows its bag, which the window draws a button for; its light, 0 when there is none.
float bag();

} // namespace game::field_menu
