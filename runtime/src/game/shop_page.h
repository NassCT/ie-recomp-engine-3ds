// The page in the place of the game's shops (shop_view.h): what is sold, the bag, the points and the team read in the
// game's memory, and its library called to buy, to sell or to put a thing on a player. The game's screen runs behind it
// (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "shop_view.h"

namespace game::shop_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(ShopView &out);
void press(int area);

} // namespace game::shop_page
