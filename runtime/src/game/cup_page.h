// The page in front of the game's knock-out tournaments (cup_view.h), in the themes only. The game's own screen draws the
// teams, starts the matches, gives the prizes and saves behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "cup_view.h"

namespace game::cup_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(CupView &out);
void press(int area);

} // namespace game::cup_page
