// The page in the place of the game's "Items" screen (items_view.h): the bag and the team read in the game's memory, its
// library called to give an item or throw one away. The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "items_view.h"

namespace game::items_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(ItemsView &out);
bool behind(); // the game says something in front of it
// The mouse on one of the page's areas (ItemsArea), one for each of its next frames.
void press(int area);

} // namespace game::items_page
