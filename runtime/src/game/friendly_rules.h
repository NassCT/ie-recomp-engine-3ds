// A board of friendly matches: the squares as the game's file has them, where the page puts them, and where the arrows go.
// No game here (runtime/tests/test_friendly_rules.cpp).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace game::friendly {

enum class Kind : uint8_t { None, Start, Match, Away, Chest }; // Away: played elsewhere, the board only has its result
enum class Refused : uint8_t { Condition, MultiEmpty, MultiEmblem, TooFew }; // the game's numbers

constexpr int kSquares = 33, kLinks = 4;
constexpr int kMultiTeams = 3, kTogether = kMultiTeams + 1, kWays = kTogether + 1; // who plays: ours, these, two consoles

struct Square {
    Kind kind = Kind::None;
    int page = 0, x = 0, y = 0; // on the game's screen; place() makes one page of its two
    int links[kLinks] = {-1, -1, -1, -1};
};

// What the save keeps of a square: how far it is, then the wins of a match.
constexpr int wins(uint16_t word) { return word >> 5; }
constexpr int rank(uint16_t word) { return std::min(word >> 2 & 7, 3); } // 1 to 3: B, A, S
// A chest holds one prize: for every match before it won, or for an S in each.
constexpr uint16_t kTakenWins = 0x1000, kTakenRanks = 0x800;
constexpr bool taken(uint16_t word, bool ranks) { return word & (ranks ? kTakenRanks : kTakenWins); }
constexpr bool to_take(uint16_t word, bool ranks) { return !taken(word, ranks) && word >> 13 >= (ranks ? 2 : 1); }

// The second page after the first, as far as two columns are.
inline void place(std::vector<Square> &squares) {
    int last = -1, first = 1 << 16, step = 1 << 16;
    for (const Square &a : squares) {
        if (a.kind == Kind::None) continue;
        if (a.page == 0) last = std::max(last, a.x);
        else first = std::min(first, a.x);
        for (const Square &b : squares)
            if (b.kind != Kind::None && b.page == a.page && b.x - a.x > 20) step = std::min(step, b.x - a.x);
    }
    if (last < 0 || first == 1 << 16 || step == 1 << 16) return;
    for (Square &s : squares)
        if (s.kind != Kind::None && s.page) s.x += last + step - first, s.page = 0;
}

// The square an arrow goes to: the nearest that way, one in line before another; `from` when there is none.
inline int step(const std::vector<Square> &squares, int from, int dx, int dy) {
    const Square &a = squares[size_t(from)];
    int best = from, least = 1 << 30;
    for (size_t i = 0; i < squares.size(); i++) {
        const Square &b = squares[i];
        if (b.kind == Kind::None) continue;
        const int along = (b.x - a.x) * dx + (b.y - a.y) * dy, aside = std::abs((b.x - a.x) * dy) + std::abs((b.y - a.y) * dx);
        if (along <= 0 || aside > along * 2) continue;
        if (const int far = along + 3 * aside; far < least) best = int(i), least = far;
    }
    return best;
}

// Ours and the two consoles, over the three teams of the multiplayer.
constexpr int step_way(int way, int dx, int dy) {
    if (way == 0 || way == kTogether) {
        if (dy > 0) return way ? kMultiTeams : 1;
        return dx < 0 ? 0 : dx > 0 ? kTogether : way;
    }
    if (dy < 0) return way == kMultiTeams ? kTogether : 0;
    return dx ? std::clamp(way + dx, 1, kMultiTeams) : way;
}

} // namespace game::friendly
