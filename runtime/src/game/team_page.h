// The page in the place of the game's "Friends" screen (team_view.h): kept from the game's own functions.
//
// The game's screen runs behind it, without its buttons and its touch (native_page.h): the page writes the players'
// places in the screen's list as they change, and it is the game that puts the team in this order when the screen
// closes. A savestate or a rewind made with the page open brings the screen back, and the page with it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "team_view.h"

namespace game::team_page {

// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

// From the window's thread. False: the page is not open.
bool shown(TeamView &out);
// The mouse on one of the page's areas (TeamArea), or a letter typed: one for each of its next frames, in order.
void press(int area);
// Everything of a player's sheet but the stats, for the other pages that show one.
void read_sheet(uint32_t entry, TeamView &v);
// The same of somebody who is not in the club, as they would come at this level.
void read_sheet(uint16_t uid, int level, TeamView &v);

} // namespace game::team_page
