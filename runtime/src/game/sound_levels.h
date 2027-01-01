// The music's and the effects' levels, as the port keeps them (percent, [audio] music_volume and effects_volume) and as
// the game does (five steps, in its save data). The arithmetic alone, for the unit tests; game_settings.cpp applies it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace game::sound_levels {

constexpr uint16_t kSteps[] = {0, 0x1F, 0x3F, 0x5F, 0x7F}; // the five of the game's screen
constexpr int kStep = 25;                                  // percent between two of them

// What the game's sound player is told: its own values at 0, 25, 50, 75 and 100.
constexpr uint16_t told(int percent) {
    percent = std::clamp(percent, 0, 100);
    return uint16_t(percent ? std::max(percent * 128 / 100 - 1, 1) : 0);
}

// The step nearest to it, for the save data: the game's screen knows no other.
constexpr uint16_t kept(int percent) { return kSteps[(std::clamp(percent, 0, 100) + kStep / 2) / kStep]; }

// What the save data says, in percent.
constexpr int percent(uint16_t kept) {
    return int(std::min(std::ranges::lower_bound(kSteps, kept), std::end(kSteps) - 1) - std::begin(kSteps)) * kStep;
}

} // namespace game::sound_levels
