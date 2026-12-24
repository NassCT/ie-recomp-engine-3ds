// The page in the place of the game's table of the tournament (tournament_view.h). The game's screen runs behind it
// (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "tournament_view.h"

namespace game::tournament_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(TournamentView &out);
void press(int area);

} // namespace game::tournament_page
