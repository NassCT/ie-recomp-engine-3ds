// The game's index of techniques ("Infos" of the field's menu) as one page of the window (docs/NATIVE-PAGES.md): the
// techniques of a kind on the left, the one under the cursor and who knows it on the right. What the page shows and what
// a click on it is; binder_page.cpp keeps it, by the rules of binder_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_view.h"

namespace game {

constexpr int kBinderLines = 10, kBinderPeople = 10;  // shown at once: techniques, players
constexpr int kBinderTabs = 5;                        // shots, dribbles, blocks, saves, skills: the cartridge's order

enum BinderSort : uint8_t { kBinderByCost, kBinderByName, kBinderByElement, kBinderSorts };

enum BinderArea : int {
    kBinderBack = 1, kBinderSortNext, kBinderMore,  // the next players
    kBinderPrevious = 0x0B, kBinderNext = 0x0C,     // the wheel
    kBinderTab = 0x40,                              // + the kind
    kBinderLine = 0x100,                            // + the place in the list shown
};

struct BinderLine {
    bool known = false;  // else nothing of it is told
    std::string name;
    int element = 0, cost = 0, players = 0, manuals = 0;
    char sign = 0;  // the game's letter after its name: B, C or L
};

struct BinderView {
    bool ready = false;
    float dark = 0;
    int tab = 0, sort = 0;
    int count = 0, known = 0, line = 0, scroll = 0;
    BinderLine shown[kBinderLines], chosen;
    std::string about;
    int page = 0, pages = 0;  // of who knows it
    std::vector<TeamPlayer> people;
};

}  // namespace game
