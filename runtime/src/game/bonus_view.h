// "Bonus" of the title screen as pages of the window (docs/NATIVE-PAGES.md): its menu, the videos, the collection's menus and
// its soundtrack. What they show and what a click on them is; bonus_page.cpp reads it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "emblem_view.h"

namespace game {

constexpr int kBonusLines = 3;
constexpr int kBonusColumns = 5, kBonusRows = 5; // of the videos shown at once
constexpr int kSongLists = 3, kSongsEach = 20;

enum class BonusPlace { Menu, Videos, Collection, Illustrations, Music };

enum BonusArea : int {
    kBonusBack = 1, kBonusOk,
    kBonusPrevious = 0x0B, kBonusNext = 0x0C, // the wheel
    kBonusLine = 0x10, // + the line of a menu
    kBonusVideo = 0x100, kBonusSong = 0x200, // + its number
};

struct BonusVideo {
    std::string title;
    bool seen = false;
    Emblem picture;
};

struct BonusView {
    bool ready = false;
    float dark = 0;
    BonusPlace place = BonusPlace::Menu;
    bool free = false; // it waits for the player
    int lines = 0, line = 0; // of a menu; else the chosen video or song
    bool locked[kBonusLines] = {};

    std::vector<BonusVideo> videos;
    int scroll = 0, seen = 0; // the first row shown; how many were seen

    std::vector<std::string> songs; // the lists one after the other
    int playing = -1;
};

} // namespace game
