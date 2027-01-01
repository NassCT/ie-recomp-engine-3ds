// Who the cartridge knows, by the number the game gives them: the players (logic/unitbase.dat) and the people of the story
// (logic/unitbase_npc.dat). What a page shows of somebody who is not in the team.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

#include "roster.h"
#include "team_view.h"

namespace game {

struct Unit {
    roster::Person person; // position, element, girl, and the pictures of the portrait
    std::string name, nickname;
    uint16_t profile = 0; // the line of unitbase.STR
};

// A player's line of unitbase.dat, 0: none. On the game's thread, as all that follows.
uint16_t unit_line(uint16_t uid);
Unit unit_at(uint16_t line);
// A player or not. False: nobody.
bool find_unit(uint16_t uid, Unit &out);

// What a player has at a level, before any training and with nothing worn.
struct UnitLevel {
    uint16_t fp = 0, tp = 0;
    uint8_t stats[7] = {}; // in the sheet's order
    struct Known {
        uint16_t technique = 0;
        uint8_t stage = 0; // it starts at: 0 the first, 2 or 3 for V2 and V3, 2 to 5 for L2 to L5
    } techniques[4]; // those learnt by then, in the sheet's order; 0: none
};
UnitLevel unit_at_level(uint16_t line, int level);

// Their name and their face in this shirt. Returns true when the face had to be made; with `unpack` off it waits.
bool show_unit(const roster::Memory &m, const Unit &unit, const roster::Shirt &worn, bool unpack, TeamPlayer &out);

} // namespace game
