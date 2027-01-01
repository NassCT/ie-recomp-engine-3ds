// The letters of the name entry: where the page puts the game's keys, and where the arrows go. No game here
// (runtime/tests/test_name_rules.cpp).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace game::name {

// The game's keyboard: two squares a letter across, five lines of letters, then the keys that do something, which have
// numbers of their own in the place of a letter.
constexpr int kAcross = 24, kDown = 6, kSquares = kAcross * kDown;
constexpr uint16_t kAllCapitals = 0xA082, kOneCapital = 0xA282, kSpace = 0xA482, kAccents = 0xA682, kErase = 0xA882;

enum class KeyKind : uint8_t { Letter, Capitals, Accents, Space, Erase, Ok };
struct Key {
    KeyKind kind = KeyKind::Letter;
    int row = 0;
    float x = 0, width = 1; // in keys of a letter
    uint16_t letter = 0; // the game's, or the number of what it does
    int column = 0, line = 0; // on the game's keyboard
};
constexpr int kColumns = 12, kRows = 5;

inline const uint16_t *find(const uint16_t *squares, uint16_t letter) {
    for (int i = 0; i < kSquares; i++)
        if (squares[i] == letter) return squares + i;
    return nullptr;
}

// The page's keys: `shown` is the keyboard the game shows, `plain` the one with the small letters, which says where a
// letter is. French has its own order of the letters.
inline std::vector<Key> keys(const uint16_t *shown, const uint16_t *plain, bool accents, bool french) {
    std::vector<Key> out;
    const auto letter = [&](int at, int row, float x) {
        const uint16_t c = shown[at];
        if (c && c != ' ') out.push_back({KeyKind::Letter, row, x, 1, c, at % kAcross, at / kAcross});
    };
    constexpr std::string_view kFrench[3] = {"azertyuiop", "qsdfghjklm", "wxcvbn"}, kGame[3] = {"qwertyuiop", "asdfghjkl;", "zxcvbnm"};
    for (int row = 0; row < kRows - 1; row++)
        for (int x = 0; x < kColumns; x++) {
            int at = row * kAcross + 2 * x;
            if (french && !accents && row && x < int(kGame[row - 1].size())) { // the signs stay where they are
                const uint16_t c = x < int(kFrench[row - 1].size()) ? uint8_t(kFrench[row - 1][size_t(x)]) : ';';
                if (const uint16_t *const place = find(plain, c)) at = int(place - plain);
            }
            letter(at, row, float(x));
        }
    const auto special = [&](KeyKind kind, uint16_t does, float x, float width) {
        if (const uint16_t *const place = find(shown, does)) out.push_back({kind, kRows - 1, x, width, does, int(place - shown) % kAcross, int(place - shown) / kAcross});
    };
    special(KeyKind::Capitals, kOneCapital, 0, 2);
    special(KeyKind::Accents, kAccents, 2, 2);
    special(KeyKind::Space, kSpace, 4, 4);
    special(KeyKind::Erase, kErase, 8, 2);
    out.push_back({KeyKind::Ok, kRows - 1, 10, 2});
    return out;
}

// The key on the line above or below that is nearest, or the next one of the line; around at the ends.
inline int next(const std::vector<Key> &keys, int from, int dx, int dy) {
    const Key &k = keys[size_t(from)];
    const float middle = k.x + k.width / 2;
    int best = from;
    for (int line = 1; line <= kRows && best == from; line++) {
        float far = 1000;
        const int row = dy ? (k.row + dy * line + 2 * kRows) % kRows : k.row;
        for (int i = 0; i < int(keys.size()); i++) {
            const Key &to = keys[size_t(i)];
            if (to.row != row || i == from) continue;
            float d = std::abs(to.x + to.width / 2 - middle);
            if (dy) d = middle >= to.x && middle < to.x + to.width ? 0 : d;
            else if ((to.x > k.x) != (dx > 0)) d = 100 - d; // past the end
            if (d < far) far = d, best = i;
        }
    }
    return best;
}

} // namespace game::name
