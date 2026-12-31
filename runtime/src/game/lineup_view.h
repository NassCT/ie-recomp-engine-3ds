// What the line-up page shows: the 16 of the team, all the players in columns of as many, and who is chosen. For one player
// and for the three teams kept for playing with others.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_view.h"

namespace game {

constexpr int kLineupRows = 16; // of a column: the team, or two pages of the game's list
constexpr int kLineupShown = 2 * kLineupRows; // of the players

enum LineupArea : int {
    kLineupOk = 1, kLineupBack, kLineupCopy, kLineupYes, kLineupNo, kLineupBefore, kLineupAfter,
    kLineupTeam = 0x10, // + the place in the team
    kLineupPlayer = 0x40, // + the number in the list of all the players
};

struct LineupPlayer {
    TeamPlayer who;
    bool taken = false; // of all the players: they are in the team
    bool star = false; // of a team for playing with others: they are in the main one too
    bool held = false; // the one that is moved
    bool refuses = false; // cannot be moved, or cannot take the place of the one that is
};

struct LineupView {
    bool ready = false;
    float dark = 0;
    bool free = false; // it waits for the player
    std::string title, name, main; // the menu's words for the page, for this team and for the main one
    bool copies = false; // the main team can be copied here

    LineupPlayer team[kLineupRows];
    std::vector<LineupPlayer> players; // those shown
    int first = 0, all = 0; // the number of the first, of how many
    bool among = false; // the cursor is among the players
    int line = 0; // from the first of the team, or of all the players
    bool holds = false; // someone is moved
    bool asks = false, yes = false; // the main team, copied over this one?

    TeamView sheet; // of the chosen player, when `known`
    bool known = false;
};

} // namespace game
