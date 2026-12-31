// The keys of the entry of a name (game/name_rules.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "game/name_rules.h"

using namespace game::name;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) std::printf("FAILED: %s\n", what), failures++;
}

std::vector<uint16_t> board(const std::string_view (&rows)[4]) {
    std::vector<uint16_t> out(size_t(kSquares), uint16_t(' '));
    for (int row = 0; row < 4; row++)
        for (size_t i = 0; i < rows[row].size(); i++) out[size_t(row * kAcross) + 2 * i] = out[size_t(row * kAcross) + 2 * i + 1] = uint8_t(rows[row][i]);
    const uint16_t special[5] = {kAllCapitals, kOneCapital, kSpace, kAccents, kErase};
    for (int i = 0; i < 5; i++) out[size_t(5 * kAcross + 4 * i)] = special[i];
    return out;
}

std::string row_of(const std::vector<Key> &keys, int row) {
    std::string out;
    for (const Key &k : keys)
        if (k.row == row && k.kind == KeyKind::Letter) out += char(k.letter);
    return out;
}
int at(const std::vector<Key> &keys, int letter) {
    return int(std::find_if(keys.begin(), keys.end(), [&](const Key &k) { return k.kind == KeyKind::Letter && k.letter == letter; }) - keys.begin());
}
} // namespace

int main() {
    const auto small = board({"1234567890-=", "qwertyuiop[]", "asdfghjkl;'", "zxcvbnm,./"}), capital = board({"1234567890-=", "QWERTYUIOP[]", "ASDFGHJKL;'", "ZXCVBNM,./"});
    const std::vector<Key> plain = keys(small.data(), small.data(), false, false), french = keys(small.data(), small.data(), false, true), upper = keys(capital.data(), small.data(), false, true);
    check(row_of(plain, 1) == "qwertyuiop[]" && row_of(plain, 3) == "zxcvbnm,./", "the game's order");
    check(row_of(french, 1) == "azertyuiop[]" && row_of(french, 2) == "qsdfghjklm'" && row_of(french, 3) == "wxcvbn;,./", "the French order");
    check(row_of(upper, 1) == "AZERTYUIOP[]", "the French order in capitals");
    std::set<int> all;
    for (const Key &k : french)
        if (k.kind != KeyKind::Ok) all.insert(k.line * kAcross + k.column);
    check(french.size() == plain.size() && all.size() + 1 == french.size(), "every key once");
    check(at(french, 'a') < int(french.size()) && french[size_t(at(french, 'a'))].line == 2, "a letter keeps its square of the game");

    check(plain[size_t(next(plain, at(plain, 'q'), 1, 0))].letter == 'w' && plain[size_t(next(plain, at(plain, 'q'), -1, 0))].letter == ']', "along a line, around");
    check(plain[size_t(next(plain, at(plain, ']'), 1, 0))].letter == 'q', "around on the right");
    check(plain[size_t(next(plain, at(plain, 'q'), 0, 1))].letter == 'a', "down");
    check(plain[size_t(next(plain, at(plain, 'v'), 0, 1))].kind == KeyKind::Capitals || plain[size_t(next(plain, at(plain, 'v'), 0, 1))].kind == KeyKind::Accents, "down to a wide key");
    check(plain[size_t(next(plain, at(plain, '1'), 0, -1))].kind == KeyKind::Capitals, "up from the top, around");
    for (size_t from = 0; from < plain.size(); from++) { // every key can be reached
        std::vector<bool> seen(plain.size());
        std::vector<int> todo{int(from)};
        while (!todo.empty()) {
            const int i = todo.back();
            todo.pop_back();
            if (seen[size_t(i)]) continue;
            seen[size_t(i)] = true;
            for (const auto [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) todo.push_back(next(plain, i, dx, dy));
        }
        check(std::find(seen.begin(), seen.end(), false) == seen.end(), "every key can be reached");
    }
    std::printf(failures ? "%d failures\n" : "name rules: ok\n", failures);
    return failures != 0;
}
