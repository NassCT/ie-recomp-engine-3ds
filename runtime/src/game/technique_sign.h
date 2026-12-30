// Special technique capability marks from the IE3 command table, not permission to use a move.
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string_view>

namespace game {

// Keep the existing roster interpretation of the record's byte 0x13.
constexpr char technique_sign(uint8_t effect) {
    return effect & 6 ? 'B' : effect & 8 ? 'C' : effect & 1 ? 'L' : '\0';
}

// Only active special techniques (5..8) on the native list get a mark.
// Plain actions, passive skills and unknown kinds never get one.
constexpr char match_technique_sign(int raw_kind, uint8_t effect) {
    return raw_kind >= 5 && raw_kind <= 8 ? technique_sign(effect) : '\0';
}

// L is the existing neutral IE3 roster marker. In the French match HUD,
// use T for tir de loin. Keep it separate from the technique's growth (L2).
constexpr char match_technique_label(char sign, std::string_view language) {
    if (sign == 'L') return language == "fr" ? 'T' : 'L';
    return sign == 'B' || sign == 'C' ? sign : '\0';
}

} // namespace game
