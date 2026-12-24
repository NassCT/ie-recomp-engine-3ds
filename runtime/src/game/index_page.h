// The page in the place of the game's index of players (index_view.h): the players and the teams of the cartridge, what
// the game knows of them, the "new" marks it takes away. The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "index_view.h"

namespace game::index_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(IndexView &out);
void press(int area);

} // namespace game::index_page
