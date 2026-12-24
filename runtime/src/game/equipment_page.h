// The page in the place of the game's "Equipment" screen (equipment_view.h): what the players wear and what the bag has,
// read in the game's memory, and its library called to put a thing on or take it off. The game's screen runs behind it
// (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "equipment_view.h"

namespace game::equipment_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(EquipView &out);
// The mouse on one of the page's areas (EquipArea), one for each of its next frames.
void press(int area);

} // namespace game::equipment_page
