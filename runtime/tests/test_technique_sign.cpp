// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game/technique_sign.h"

using namespace game;

constexpr bool exact_roster_mapping() {
    for (int i = 0; i < 256; ++i) {
        const char expected = i & 6 ? 'B' : i & 8 ? 'C' : i & 1 ? 'L' : '\0';
        if (technique_sign(uint8_t(i)) != expected) return false;
        for (int kind = 0; kind <= 20; ++kind)
            if (match_technique_sign(kind, uint8_t(i)) != (kind >= 5 && kind <= 8 ? expected : '\0')) return false;
    }
    return true;
}
static_assert(exact_roster_mapping());
static_assert(match_technique_label('L', "fr") == 'T');
static_assert(match_technique_label('L', "en") == 'L');
static_assert(match_technique_label('C', "fr") == 'C');
static_assert(match_technique_label('B', "ja") == 'B');
static_assert(match_technique_label('\0', "fr") == '\0');
static_assert(match_technique_label('?', "fr") == '\0');

int main() { return exact_roster_mapping() ? 0 : 1; }
