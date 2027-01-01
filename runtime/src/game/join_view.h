// What the page of a new member shows: who joins, compared with the member under the cursor, and the whole club, one of
// whom leaves when it is full. The same as in the DS games' engine (native_join.h there).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_view.h"

namespace game {

constexpr int kJoinColumns = 6, kJoinRows = 4; // of the club, as shown

enum JoinArea : int {
    kJoinBack = 1, kJoinOk, kJoinYes, kJoinNo,
    kJoinPrevious = 0x0B, kJoinNext = 0x0C, // the wheel: a row
    kJoinPlace = 0x100, // + the place
};

struct JoinView {
    bool ready = false;
    float dark = 0;
    TeamView sheet; // of the one who joins, when `known`
    bool known = false;
    std::vector<TeamPlayer> places; // the free one first when there is one (nobody), then the members; faces for those shown
    int place = 0, first_row = 0;
    int members = 0, most = 0;
    bool room = false, can_refuse = false;
    bool playing = false; // the member under the cursor is one of the sixteen
    std::string question; // the game's; empty: none
    bool yes = false;
};

} // namespace game
