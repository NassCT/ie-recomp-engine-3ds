// The friendly matches as one page of the window (docs/NATIVE-PAGES.md): the whole board of a person, then who plays the
// chosen match. What the page shows and what a click on it is; friendly_page.cpp has the game's side. The same page as in
// the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "emblem_view.h"
#include "friendly_rules.h"

namespace game {

enum FriendlyArea : int { kFriendlyBack = 1, kFriendlyOk, kFriendlyYes, kFriendlyNo, kFriendlyWay = 0x10, kFriendlySquare = 0x100 };
// What the game says over the page: a prize, a match that cannot start, or a question.
enum class FriendlyWord { None, Prize, Refused, Save };

struct FriendlySquare {
    std::string name; // of the team
    Emblem emblem; // once known
    bool known = false, open = false; // it can be chosen
    int wins = 0, rank = 0;
    bool ranks = false, taken = false; // of a chest: for an S everywhere
    std::string prize; // once taken
};

struct FriendlyView {
    bool ready = false;
    float dark = 0;
    std::vector<friendly::Square> places;
    std::vector<FriendlySquare> squares; // as many
    int square = 0; // the chosen one
    std::string condition; // what its match asks for
    int way = -1; // who plays; -1: still choosing the match
    bool alone = false; // the match was asked for in town: no board to go back to
    bool with = false; // two consoles: `way` is the team they take
    FriendlyWord word = FriendlyWord::None;
    friendly::Refused why = friendly::Refused::Condition;
    bool yes = true; // the answer lit
    bool wait = false; // the tune of a prize still plays: the game does not go on before
};

} // namespace game
