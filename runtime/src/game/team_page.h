// The page in the place of the game's "Friends" screen (team_view.h): kept from the game's own functions.
//
// The game's screen runs behind it, without its buttons and its touch: the page writes the players' places in the
// screen's list as they change, and it is the game that puts the team in this order when the screen closes. A savestate
// or a rewind made with the page open brings the screen back, and the page with it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "team_view.h"

namespace game::team_page {

// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

// Whether the page takes the place of the game's screen: from the next time it opens, or once it is back in its plain list.
void set_on(bool value);

// From the window's thread. False: the page is not open.
bool shown(TeamView &out);
// The mouse on one of the page's areas (TeamArea), or a letter typed: one for each of its next frames, in order.
void press(int area);
// Another state of the game was loaded: what waited for the page before is dropped.
void forget();

} // namespace game::team_page
