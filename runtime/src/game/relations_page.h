// The page in the place of the game's "Relations" screen (relations_view.h): the map it read, what the save says of it, its
// own functions to recruit a player and open a chest. The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "relations_view.h"

namespace game::relations_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(RelationsView &out);
void press(int area);

} // namespace game::relations_page
