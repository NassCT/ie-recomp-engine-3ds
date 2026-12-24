// The page in the place of the game's "Formation" screen (formation_view.h): the team's places and the club's formations read
// in the game's memory, and its library called to swap two players, to take a formation and to name the key player. The
// game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "formation_view.h"

namespace game::formation_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(FormationView &out);
// The mouse on one of the page's areas (FormationArea), one for each of its next frames.
void press(int area);

} // namespace game::formation_page
