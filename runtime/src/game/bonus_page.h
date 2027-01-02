// The pages in front of "Bonus" of the title screen (bonus_view.h), in the themes only. The game's own screens play the
// videos and the music, and show the illustrations (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "bonus_view.h"

namespace game::bonus_page {

void install(); // before the game starts

// From the window's thread. False: none of them is open.
bool shown(BonusView &out);
void press(int area);

} // namespace game::bonus_page
