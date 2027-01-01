// The knock-out tournaments of the game as one page of the window (docs/NATIVE-PAGES.md): a new one or a saved one, its
// eight teams, each match, what it gives and where it is saved. What the page shows and what a click on it is;
// cup_page.cpp reads it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

#include "emblem_view.h"

namespace game {

constexpr int kCupTeams = 8; // ours first; each of an even place meets the next one, then a half of the table the other
constexpr int kCupRounds = 3, kCupSlots = 4, kCupPrizes = 3;

enum class CupStep { Menu, Table, Saved };

enum CupArea : int {
    kCupOk = 1, kCupBack, kCupYes, kCupNo,
    kCupLine = 0x10, // + the line of the menu, or the saved tournament
};

struct CupTeam {
    std::string name;
    Emblem emblem;
    int level = 0;
    int wins = 0; // rounds
    bool out = false;
};

struct CupView {
    bool ready = false;
    float dark = 0;
    CupStep step = CupStep::Menu;
    bool free = false; // it waits for the player
    int line = 0; // the chosen one
    std::string notes[2]; // of the menu's lines

    std::string name; // of the tournament
    bool known = false; // its teams are
    CupTeam teams[kCupTeams];
    int next = -1; // whom we meet, when a match is to be played
    std::string words; // above it: which match
    bool won = false;
    std::string prizes[kCupPrizes]; // empty: not given

    std::string saved[kCupSlots]; // their names
    bool used[kCupSlots] = {};
    bool saving = false; // the one just won

    std::string question; // or what the game says
    bool asks = false, yes = false;
};

} // namespace game
