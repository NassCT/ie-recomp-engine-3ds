// The game's "Items" screen as one page of the window (docs/NATIVE-PAGES.md): the bag on the left, and the team on the
// right, the most tired first, with what the chosen item would give each of them. What the page shows and what a click on
// it is; items_page.cpp keeps it, by the rules of items_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_view.h"

namespace game {

constexpr int kItemsLines = 8;                          // of the bag, shown at once, with the titles of its groups
constexpr int kItemsPlayers = 16, kItemsColumns = 2;    // the team, on two columns
constexpr int kItemsOptions = 4;                        // throw away, equipment, techniques, formation

constexpr int kItemsToUse = 0, kItemsKept = 1, kItemsTabs = 2;  // the tabs

// The page's areas.
enum ItemsArea {
    kItemsPrevious = 0x0B, kItemsNext = 0x0C,  // the wheel
    kItemsYes = 0x1A, kItemsNo = 0x1B,
    kItemsBack = 0x34, kItemsOk = 0x36, kItemsOptionsOpen = 0x37, kItemsHeal = 0x3B,
    kItemsOption = 0x40,   // + line of the menu
    kItemsTab = 0x50,      // + the tab
    kItemsGive = 0x100,    // + place in the list of players
    kItemsPick = 0x2000,   // + line of the bag
    kItemsMenu = 0x2200,   // + line: its menu
};

enum class ItemsMode { List, Who, Options, Discard, Heal };
constexpr int kItemsAll = 0xFFFF;  // `given_to`: the whole team

struct ItemsLine {
    int item = 0;  // 0: no line
    std::string name;
    int kind = 0;    // of the cartridge's list: 1 drink, 2 food, 3 meal, 9 a map, 11 and 12 the story's things
    int count = 0;
    int points = 0;  // given back; 999: all of them
};

struct ItemsPlayer {
    TeamPlayer who;
    int fp = 0, fp_max = 0, tp = 0, tp_max = 0;
    int gain_fp = 0, gain_tp = 0;  // with the chosen item
    bool can = false;              // the game would take it
};

struct ItemsView {
    bool ready = false;
    float dark = 0;
    ItemsMode mode = ItemsMode::List;
    int tab = 0;
    ItemsLine shown[kItemsLines];
    int count = 0, scroll = 0, line = 0;  // lines of the tab
    ItemsLine chosen;
    std::string about;                    // the cartridge's words on it, on two lines
    bool usable = false, can_use = false, can_discard = false;
    ItemsPlayer players[kItemsPlayers];
    int player = 0;
    bool can_heal = false;                // the whole team at once
    std::vector<ItemsLine> spent;         // Heal: with these, `count` of each
    int option = 0;
    bool yes = false;
    float fresh = 0;                      // the last gift, 1 to 0
    int given_to = 0, given_fp = 0, given_tp = 0;
    std::string given_name;
};

}  // namespace game
