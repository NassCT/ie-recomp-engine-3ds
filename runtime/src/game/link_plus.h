// "Link + (Ogres)", in Multiplayer on the title screen: with another console that ran Lightning Bolt or Bomber, it gave
// 32 lots of items and 76 players, all of them on the cartridge (docs/CLOSED-SERVICES.md). The port opens the game's own
// lists without that console.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace game::link_plus {

// The table of a list: a record for each gift, with what the other console's team had to have.
struct Table {
    uint32_t record, asks, asks_size; // bytes of a record; where in it what it asks for is
};
constexpr Table kItems{36, 4, 32};    // 4 players and their level, 4 techniques and their level
constexpr Table kPlayers{60, 28, 32}; // the same, after its text

// Leaves every gift without anything asked. False: nothing was.
inline bool ask_nothing(const Table &table, uint8_t *records, uint32_t count) {
    bool asked = false;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *asks = records + i * table.record + table.asks;
        for (uint32_t b = 0; b < table.asks_size; b++) {
            asked |= asks[b] != 0;
            asks[b] = 0;
        }
    }
    return asked;
}

void install(); // once the game is loaded, before it starts

} // namespace game::link_plus
