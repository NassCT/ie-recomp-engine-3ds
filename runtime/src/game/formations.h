// The game's formations (logic/fmt.pkb and fmtsm.dat, the same as in the DS games): the role and the place of each spot,
// for the port's own pages.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "team_pitch.h"

namespace game::team {

constexpr size_t kFormationRecord = 1568, kFormationDrawing = 96;

// The battles' are numbered from here, after the matches' in the cartridge.
constexpr uint32_t kFirstOfFour = 101, kOfEleven = 49;

// Out of the bytes of its record, and of its line of the drawings; nothing for one that does not put that many players on
// the pitch.
inline std::optional<Formation> read_formation(const uint8_t *record, size_t record_size, const uint8_t *drawing, size_t drawing_size, int players = kEleven) {
    if (record_size < kFormationRecord || drawing_size < 2 * kEleven) return std::nullopt;
    constexpr size_t kBlocks = 0x40, kBlock = 136, kName = 5;
    Formation f;
    for (size_t i = kName; i + 1 < kBlocks && record[i]; i += 2) { // full-width Shift-JIS: only figures and lines count
        if (record[i] != 0x82 && record[i] != 0x81) break;
        const uint8_t low = record[i + 1];
        if (record[i] == 0x82 && low >= 0x4F && low <= 0x58) f.name += char('0' + low - 0x4F);
        else if (record[i] == 0x81 && (low == 0x7C || low == 0x5D)) f.name += '-';
        else break;
    }
    int defenders = 0;
    for (size_t i = 0; i < size_t(players); i++) {
        const uint8_t role = record[kBlocks + i * kBlock];
        if (role < 1 || role > 8) return std::nullopt; // one of the battles'
        // 5 to 8 are a few formations' own: a defender in front, then midfielders of three kinds.
        f.role[i] = role == 5 ? 2 : role > 5 ? 3 : role;
        defenders += f.role[i] == 2;
        f.x[i] = drawing[2 * i], f.y[i] = drawing[2 * i + 1];
    }
    // The 6 is one of the defenders where the name counts one more ("5-4-1").
    const int named = !f.name.empty() ? f.name[0] - '0' : 0;
    for (size_t i = 0; i < size_t(players) && defenders < named; i++)
        if (record[kBlocks + i * kBlock] == 6) f.role[i] = 2, defenders++;
    return f;
}

} // namespace game::team
