// The game's "Special Moves" screen as one page of the window (docs/NATIVE-PAGES.md): the team on a line, the six
// techniques of the chosen player, the manuals of the bag with who can learn them, and the partners of a technique done
// by several. What the page shows and what a click on it is; techniques_page.cpp keeps it, by the rules of
// techniques_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

#include "team_view.h"

namespace game {

constexpr int kTechLines = 8;    // manuals shown at once
constexpr int kTechPlayers = 16;
constexpr int kTechSlots = 6;    // four of the player's own, two for the manuals
constexpr int kTechOwn = 4;
constexpr int kTechMates = 2;    // partners at most
constexpr int kTechOptions = 4;  // learn, items, equipment, formation
constexpr int kTechManuals = 400;

// The page's areas.
enum TechArea {
    kTechPrevious = 0x0B, kTechNext = 0x0C, // the wheel
    kTechYes = 0x1A, kTechNo = 0x1B,
    kTechBack = 0x34, kTechOk = 0x36, kTechOptionsOpen = 0x37, kTechPlayerBefore = 0x38, kTechPlayerAfter = 0x39,
    kTechOption = 0x40, // + line of the menu
    kTechSlot = 0x50,   // + technique
    kTechPlayer = 0x60, // + player
    kTechPlace = 0x70,  // + partner's place
    kTechMate = 0x100,  // + who takes it: 0 nobody, then the players from 1
    kTechLearn = 0x2000, // + line of the manuals
    kTechOver = 0x2200, // + line: the mouse is over it, what it teaches shows
};

// Forget: two manuals are already learnt, which one goes. Sure: yes or no.
enum class TechMode { Slots, Manuals, Options, Forget, Sure, Places, Mates };

// Whether the chosen player can learn a manual.
enum class TechCan : uint8_t { Yes, Known, No };

struct TechSlot {
    bool known = false;
    TeamTechnique what;
    int needs = 0;              // partners
    bool can_set = false;
    int mate[kTechMates] = {-1, -1};  // players, -1: nobody chosen
    bool fits[kTechMates] = {};       // still can be
};

struct TechManual {
    bool there = false;
    TeamTechnique what;
    int count = 0, needs = 0;
    TechCan can = TechCan::No;
};

struct TechView {
    bool ready = false;
    float dark = 0;
    TechMode mode = TechMode::Slots;
    TeamPlayer players[kTechPlayers + 1];
    int count = 0, player = 0;
    bool no_learning = false;      // the game refuses every manual
    bool alone = false;            // one of the reserve, players[count]: no other player nor screen from here
    int tp = 0, tp_max = 0;
    TechSlot slots[kTechSlots];
    int slot = 0;
    TechManual shown[kTechLines];
    int lines = 0, scroll = 0, line = 0;
    std::string about;             // the cartridge's words on the chosen technique
    int option = 0;
    int place = 0, mate = 0;       // the partner's place, and the line of who could take it
    bool can_mate[kTechPlayers + 1] = {};
    std::string learning, forgetting; // asked: this one, in the place of that one
    bool yes = false;
    float fresh = 0;               // the chosen technique has just been learnt, or its partners chosen; 1 to 0
};

} // namespace game
