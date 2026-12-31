// The entry of a name (the player's, the team's, a password) as one page of the window (docs/NATIVE-PAGES.md): written on
// the player's own keyboard, or with the letters shown. What the page shows and what a click on it is; name_page.cpp has
// the game's side. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "name_rules.h"

namespace game {

enum NameArea : int { kNameBack = 1, kNameOk, kNameErase, kNameCapitals, kNameSaid, kNameKey = 0x100 };

enum class NameUse { Player, Team, Password, Other };
// What the game says over the page.
enum class NameWord { None, Refused, Wrong, Right };

struct NameView {
    bool ready = false;
    float dark = 0;
    NameUse use = NameUse::Player;
    std::vector<std::string> letters; // of the name, one each
    int most = 0;
    bool can_leave = true, can_confirm = false;
    bool one_capital = false, capitals = false, accents = false; // the next letter only, all of them; the other letters
    std::vector<name::Key> keys; // a click on one: kNameKey + its place here
    std::vector<std::string> labels; // of the letters, as many
    int cursor = -1; // the key chosen
    NameWord word = NameWord::None;
};

} // namespace game
