// The page in the place of the game's "Special Moves" screen (techniques_view.h): what the players know and the manuals of the
// bag, read in the game's memory, and its library called to teach one or to choose partners. The game's screen runs behind
// it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "roster.h"
#include "techniques_view.h"

namespace game::techniques_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(TechView &out);
// The mouse on one of the page's areas (TechArea), one for each of its next frames.
void press(int area);

// A technique as the pages write it, used `uses` times by its player.
TeamTechnique sheet_line(const roster::Technique &t, int uses);

} // namespace game::techniques_page
