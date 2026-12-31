// The boards of friendly matches: what the save says of a square, the two halves of a board side by side, the arrows
// (game/friendly_rules.h). The places are made up, on the game's kind of grid.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <cstdio>

#include "game/friendly_rules.h"

using namespace game::friendly;

static int failures = 0;
#define CHECK(what) \
    do { \
        if (!(what)) std::printf("line %d: %s\n", __LINE__, #what), failures++; \
    } while (0)

static void words() {
    CHECK(rank(0x02) == 0 && wins(0x02) == 0); // seen
    CHECK(rank(0x26) == 1 && wins(0x26) == 1);
    CHECK(rank(0x4A) == 2 && wins(0x4A) == 2);
    CHECK(rank(0x6E) == 3 && wins(0x6E) == 3);
    CHECK(!to_take(0x0000, false)); // nothing reached
    CHECK(to_take(0x2000, false) && !to_take(0x2000, true)); // every match won
    CHECK(to_take(0x4000, true));
    CHECK(taken(0x3000, false) && !to_take(0x3000, false));
    CHECK(taken(0x4800, true) && !to_take(0x4800, true));
}

static std::vector<Square> grid() { // two rows on each half: 0 to 2 then 3, 4 above; 5 below 1, 6 below 3; 7 is nothing
    std::vector<Square> s(8);
    const auto put = [&](size_t i, int page, int x, int y) { s[i].kind = Kind::Match, s[i].page = page, s[i].x = x, s[i].y = y; };
    put(0, 0, 30, 28), put(1, 0, 80, 28), put(2, 0, 130, 28), put(3, 1, 30, 28), put(4, 1, 80, 28), put(5, 0, 80, 128), put(6, 1, 30, 128);
    return s;
}

static void places() {
    std::vector<Square> s = grid();
    place(s);
    CHECK(s[0].x == 0 && s[2].x == 100 && s[3].x == 150 && s[4].x == 200 && s[5].x == 50 && s[6].x == 150); // the columns go on at the same step
    CHECK(s[3].page == 0 && s[7].x == 0);
    s = grid();
    s[5].x = 92, s[6].x = 58; // nearly under 1: in its column; between 3 and 4: one of its own
    place(s);
    CHECK(s[5].x == 50 && s[3].x == 150 && s[6].x == 200 && s[4].x == 250);
    std::vector<Square> none(4);
    place(none);
    CHECK(none[0].x == 0);
}

static void arrows() {
    std::vector<Square> s = grid();
    place(s);
    CHECK(step(s, 0, 1, 0) == 1 && step(s, 2, 1, 0) == 3 && step(s, 3, -1, 0) == 2);
    CHECK(step(s, 1, 0, 1) == 5 && step(s, 5, 0, -1) == 1);
    CHECK(step(s, 5, 1, 0) == 6);
    CHECK(step(s, 0, 0, 1) == 5); // nothing right below: the nearest that way
    CHECK(step(s, 0, -1, 0) == 0 && step(s, 0, 0, -1) == 0 && step(s, 4, 1, 0) == 4);
    for (size_t i = 0; i < 7; i++) CHECK(step(s, int(i), 1, 0) != 7);

    CHECK(step_way(0, 1, 0) == kTogether && step_way(kTogether, -1, 0) == 0 && step_way(0, -1, 0) == 0);
    CHECK(step_way(0, 0, 1) == 1 && step_way(kTogether, 0, 1) == 3 && step_way(0, 0, -1) == 0);
    CHECK(step_way(1, -1, 0) == 1 && step_way(1, 1, 0) == 2 && step_way(3, 1, 0) == 3);
    CHECK(step_way(1, 0, -1) == 0 && step_way(2, 0, -1) == 0 && step_way(3, 0, -1) == kTogether);
}

int main() {
    words(), places(), arrows();
    if (!failures) std::printf("ok\n");
    return failures != 0;
}
