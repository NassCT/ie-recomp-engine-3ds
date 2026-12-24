// The game's shirts of the friendly matches ("Infos" of the field's menu) as one page of the window
// (docs/NATIVE-PAGES.md). The same page as in the DS games' engine, shirts_page.cpp has the game's side.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

namespace game {

enum ShirtsArea : int { kShirtsBack = 1, kShirtsWear, kShirtsKeeper, kShirtsPlayerBefore, kShirtsPlayerNext, kShirtsLine = 0x100 };

struct ShirtsLine {
    std::string name;
    bool worn = false;
};

struct ShirtsView {
    bool ready = false;
    float dark = 0;
    std::vector<ShirtsLine> lines;
    int line = 0;
    std::string about;  // of the shirt under the cursor
    std::string player; // who tries it on, drawn in 3D by the game on its small screen
    bool keeper = false;
};

} // namespace game
