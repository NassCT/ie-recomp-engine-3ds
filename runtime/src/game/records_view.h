// The game's records ("System" of the field's menu) as one page of the window (docs/NATIVE-PAGES.md): its two screens, the
// totals and the two rankings. The same page as in the DS games' engine, records_page.cpp has the game's side.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "team_view.h"

namespace game {

constexpr int kRecordsRanked = 10;

enum RecordsArea : int { kRecordsBack = 1 };

struct RecordsLine {
    TeamPlayer who;  // no uid: nobody at this rank
    int rank = 0, count = 0;
};

struct RecordsView {
    bool ready = false;
    float dark = 0;
    int hours = 0, minutes = 0;
    int friendlies = 0, challenges = 0, recruited = 0, members = 0;
    int won = 0;                // of the battles, in hundredths
    int index = 0, shirts = 0;  // in hundredths
    RecordsLine scorers[kRecordsRanked], players[kRecordsRanked];
};

}  // namespace game
