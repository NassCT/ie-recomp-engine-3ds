// The game's players index ("Infos" of the field's menu) as one page of the window (docs/NATIVE-PAGES.md): the players of
// the club by letter, the teams played against, the places where players are found. What the page shows and what a click
// on it is; index_page.cpp keeps it, by the rules of index_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_view.h"

namespace game {

enum IndexTab { kIndexClub, kIndexRivals, kIndexPlaces };
constexpr int kIndexTabs = 3;
enum class IndexMode { Grid, Groups, Typing };  // the cursor in the grid or in the column of letters and teams; the search

constexpr int kIndexRows = 4, kIndexMostColumns = 11, kIndexShown = kIndexRows * kIndexMostColumns;
constexpr int index_columns(int tab) { return tab == kIndexClub ? kIndexMostColumns : 8; }  // names take more room than letters
constexpr int kIndexGroupsShown = 13, kIndexSearchMost = 12;

enum IndexArea : int {
    kIndexBack = 1, kIndexNew,
    kIndexPrevious = 0x0B, kIndexNext = 0x0C,  // the wheel
    kIndexTab = 0x10,     // + the tab
    kIndexGroup = 0x100,  // + the group
    kIndexCell = 0x200,   // + the place in the grid shown
};  // the search: kTeamSearch and the areas after it, as in "Players"

struct IndexCell {
    enum class Known { No, Met, Whole } known = Known::No;  // met: their name and face; whole: everything
    bool fresh = false;  // the game's "new"
    TeamPlayer who;
};

struct IndexGroup {
    std::string name;
    bool on = true;  // something of it can be shown
    bool fresh = false;
};

struct IndexView {
    bool ready = false;
    float dark = 0;
    IndexMode mode = IndexMode::Grid;
    bool tabs[kIndexTabs] = {};
    int tab = 0;
    bool only_new = false;
    std::string search;
    int seen = 0, all = 0;  // players of the tab
    std::vector<IndexGroup> groups;
    int group = 0, group_scroll = 0;
    int count = 0, line = 0, scroll = 0;  // in the list; its first row shown
    IndexCell shown[kIndexShown];
    IndexCell chosen;
    std::string full_name, about;  // empty: not known yet
    std::string way, place, machine, coin;  // how they join the club, where they are met
};

}  // namespace game
