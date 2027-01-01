// The page in the place of the game's maps to travel by (map_view.h). The game's screen runs behind it and keeps its menu:
// which places are open, where the arrows go, where each one leads (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "map_view.h"

namespace game::map_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(MapView &out);
// The map the game shows on the touch screen, without its names; none: another scene. From any thread.
struct OwnMap {
    int region = -1;
    TeamPicture picture; // 320 x 240, RGBA; none: not in this cartridge
};
OwnMap own();
void press(int area);

} // namespace game::map_page
