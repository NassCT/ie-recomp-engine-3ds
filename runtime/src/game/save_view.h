// The game's "Save" screen as one page of the window (docs/NATIVE-PAGES.md): the game being played beside the one in the
// save, and one button that writes the first over the second. What the page shows and what a click on it is; save_page.cpp
// keeps it, by the rules of save_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

#include "team_view.h"

namespace game {

constexpr int kSaveFaces = 4;

enum SaveArea { kSaveBack = 1, kSaveDo };

enum class SaveStep : uint8_t {
    Ready,
    Asking, // what is in the save is further than this game, or another player's: a second yes
    Writing,
    Saved,
    Failed,
};

struct SaveCard {
    std::string player, team;
    int chapter = 0, hours = 0, minutes = 0, level = 0, members = 0;
    TeamPlayer faces[kSaveFaces]; // who walks with the hero
};

struct SaveView {
    bool ready = false;
    float dark = 0;
    SaveStep step = SaveStep::Ready;
    bool any = false;   // there is a save
    bool other = false; // it is of another player's game
    int since = -1;     // minutes played since it, less than 0: it is further
    SaveCard now, last;
};

} // namespace game
