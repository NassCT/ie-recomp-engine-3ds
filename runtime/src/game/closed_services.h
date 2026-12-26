// What the game gave through the Nintendo Network, closed since 2024: 32 things for a shop and 60 players to recruit, all
// of them on the cartridge (docs/CLOSED-SERVICES.md). The player asks for them where the game always did, in Multiplayer on
// the title screen, and its own screens do the rest.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace game::closed_services {

// What the service sent, as the game reads it: how many of the 60 players, then a bit for each thing (three u16), then six
// bytes for each thing, which stay 0.
constexpr uint32_t kSentSize = 206;
constexpr uint8_t kPlayers = 60;
constexpr uint16_t kThings[3] = {0xFFFF, 0xFFFF, 0}; // 1 to 32: item.dat names no other

// Whether a save lacks some of it; `things`: its three u16, `players`: its count.
inline bool missing(const uint16_t (&things)[3], uint8_t players) {
    for (int i = 0; i < 3; i++)
        if (kThings[i] & ~things[i]) return true;
    return players < kPlayers;
}

void install(); // once the game is loaded, before it starts

} // namespace game::closed_services
