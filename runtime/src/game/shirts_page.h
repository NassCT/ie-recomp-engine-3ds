// The page in the place of the game's screen of the shirts (shirts_view.h). The game's screen runs behind it
// (native_page.h): it draws in 3D the player who tries them on, which the page shows, and moves its own cursor.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "shirts_view.h"

namespace game::shirts_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(ShirtsView &out);
void press(int area);

} // namespace game::shirts_page
