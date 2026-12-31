// A capsule machine of the game as one page of the window (docs/NATIVE-PAGES.md): the coins, the handle, the capsule and
// who or what is in it. What the page shows and what a click on it is; capsule_page.cpp reads it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

#include "team_view.h"

namespace game {

constexpr int kCapsuleCoins = 3; // red, blue, gold
constexpr int kCapsuleStats = 7; // in the sheet's order

enum class CapsuleStep {
    Choose, // which coin
    Inserted, // the handle can be turned
    Turning,
    Fallen,
    Player, // who was in it
    Item
};

enum CapsuleArea : int {
    kCapsuleOk = 1, kCapsuleBack, kCapsuleYes, kCapsuleNo,
    kCapsuleCoin = 0x10, // + the coin
};

struct CapsuleView {
    bool ready = false;
    float dark = 0;
    CapsuleStep step = CapsuleStep::Choose;
    std::string name; // of the machine
    std::string words; // what the game says of the capsule, of what it gave, or asks
    std::string coin_name[kCapsuleCoins];
    int coins[kCapsuleCoins] = {}; // ours
    int coin = 0; // the chosen one
    int frames = 0; // of the game, since this step began
    bool empty = false; // the machine has nothing for the coin that is in
    bool free = false; // it waits for the player
    bool asks = false, yes = false; // `words` is a question
    TeamPlayer who;
    std::string full_name, about;
    int stats[kCapsuleStats] = {}, fp = 0, tp = 0;
    std::string item;
    int item_kind = 0;
};

} // namespace game
