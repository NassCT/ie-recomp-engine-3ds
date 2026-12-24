// The game's table of the tournament ("Infos" of the field's menu) as one page of the window (docs/NATIVE-PAGES.md):
// tournament_rules.h has who won what, tournament_page.cpp the game's side.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

#include "emblem_view.h"
#include "tournament_rules.h"

namespace game {

enum TournamentArea : int { kTournamentBack = 1 };

struct TournamentTeam {
    std::string name; // the game's; empty: it has it in its pictures only
    Emblem emblem;
};

struct TournamentView {
    bool ready = false;
    float dark = 0;
    int number = 0; // of the table
    TournamentTeam teams[tournament::kTeams];
};

} // namespace game
