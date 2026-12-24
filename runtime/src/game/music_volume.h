// The volume of a music that is not playing yet.
//
// The game's sound library keeps the voices of a streamed music in a player object. Closing the music forgets
// the voices but not how many there were, so between the opening of the next one and its first sound the player
// counts voices it does not have. A volume set at that moment is written through an empty pointer: the console's
// own code has the defect, and the game stops there ("guest memory fault at 00000140"). The volume is stored for
// the music to start with, as the game does when the player has no voice at all.
//
// This part is the logic alone, for the unit tests; button_play_hook.cpp runs it before the game's function.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "button_play.h"
#include "match_ai.h"

#include <cstdint>
#include <vector>

namespace game::music_volume {

constexpr uint32_t kSetVolume = 0x001532F8u; // (music handle, {.., u16 volume at 12, u16 fade in seconds at 14})

// What to write in place of the game's function; empty: the game's own does it (nearly always).
std::vector<match_ai::Write> waiting(const button_play::Memory &m, uint32_t handle, uint32_t request);

} // namespace game::music_volume
