// The music's and the effects' levels, as the port keeps them (percent, [audio] music_volume and effects_volume) and as
// the game does (five steps, in its save data). The arithmetic alone, for the unit tests; game_settings.cpp applies it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string_view>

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

// The recorded voices, among the streams the game plays (V0501a01.SAD); the others are music, jingles and the videos' sound.
constexpr bool voice(std::string_view stream) {
    return stream.size() > 1 && (stream[0] == 'V' || stream[0] == 'v') && stream[1] >= '0' && stream[1] <= '9';
}

// What the game asks for one of its streams, by its own arithmetic: `level` and `master` are at most 127, `fade` 1000; `over` how long it takes.
constexpr uint32_t asked(uint32_t level, uint32_t master, uint32_t fade, uint32_t over) {
    const uint32_t loud = (level * master * fade >> 7) / 1000;
    return loud | (loud ? over << 16 : 0);
}

} // namespace game::sound_levels
