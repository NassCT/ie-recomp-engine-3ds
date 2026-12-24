// The page in the place of the game's "Save" screen (save_view.h): the game being played and the one in the save, read in
// the game's memory, and its library called to write the save. The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "save_view.h"

namespace game::save_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(SaveView &out);
void press(int area);

} // namespace game::save_page
