// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <cstdio>
#include <initializer_list>
#include "frontend/pad_holds.h"
using H = frontend::PadHolds;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); bad++; } } while (0)

int main() {
    { // View then Menu, Menu then View: the pause menu once, nothing for the game until both are let go
        for (const int first : {int(H::Back), int(H::Start)}) {
            H h;
            const int second = first == H::Back ? H::Start : H::Back;
            CHECK(!h.button(1, first, true, 1000));
            CHECK(!h.shown(1, first, true, 1000)); // it waits for the other
            CHECK(h.button(1, second, true, 1030));
            for (const int b : {first, second}) CHECK(!h.shown(1, b, true, 2000));
            h.button(1, first, false, 2100);
            CHECK(!h.shown(1, second, true, 2200));
            h.button(1, second, false, 2300);
            CHECK(!h.shown(1, H::Start, false, 2301));
            CHECK(!h.button(1, first, true, 3000)); // and again
            CHECK(h.button(1, second, true, 3010));
        }
    }
    for (const int b : {int(H::Start), int(H::Back)}) { // one alone: a little later; let go at once, it still counts
        H h;
        CHECK(!h.button(1, b, true, 1000));
        CHECK(!h.shown(1, b, true, 1049) && h.waiting(1049));
        CHECK(h.shown(1, b, true, 1050));
        h.button(1, b, false, 1200);
        CHECK(!h.shown(1, b, false, 1200));
        h.button(1, b, true, 2000);
        h.button(1, b, false, 2020);
        CHECK(h.shown(1, b, false, 2030) && h.waiting(2030));
        CHECK(!h.shown(1, b, false, 2020 + H::kTapMs) && h.waiting(3000) && !h.waiting(3001)); // asked once more, even late
    }
    { // let go after the wait, but before any frame looked; then a frame later than the tap itself
        H h;
        h.button(1, H::Start, true, 1000);
        CHECK(!h.shown(1, H::Start, true, 1048));
        h.button(1, H::Start, false, 1060);
        CHECK(h.shown(1, H::Start, false, 1064) && !h.shown(1, H::Start, false, 1120));
        h.button(1, H::Back, true, 2000), h.button(1, H::Back, false, 2070);
        CHECK(h.waiting(2300) && h.shown(1, H::Back, false, 2300) && h.shown(1, H::Back, false, 2301) && !h.shown(1, H::Back, false, 2340));
        h.button(1, H::Back, true, 3000), h.button(1, H::Back, false, 3070);
        CHECK(!h.shown(1, H::Back, false, 4100)); // too late to matter
    }
    { // with L and R the four are the game's
        H h;
        for (const int b : {int(H::LeftShoulder), int(H::RightShoulder), int(H::Back)}) CHECK(!h.button(1, b, true, 1000));
        CHECK(!h.button(1, H::Start, true, 1000));
        CHECK(h.shown(1, H::Start, true, 1100) && h.shown(1, H::Back, true, 1100));
    }
    { // two pads do not mix, and one never heard of is left as SDL says
        H h;
        CHECK(!h.button(1, H::Back, true, 1000));
        CHECK(!h.button(2, H::Start, true, 1000));
        CHECK(h.shown(3, H::South, true, 1000) && !h.shown(3, H::South, false, 1000));
        h.unplugged(1);
        CHECK(!h.button(1, H::Start, true, 1100));
    }
    { // the button that closed the menu is ignored until it is let go; the D-pad is not
        H h;
        h.button(1, H::East, true, 1000), h.button(1, 11, true, 1000);
        h.hide_held();
        CHECK(!h.shown(1, H::East, true, 1500) && h.shown(1, 11, true, 1500));
        h.button(1, H::East, false, 1600), h.button(1, H::East, true, 1700);
        CHECK(h.shown(1, H::East, true, 1700));
    }
    { // the player's own menu button is View or Menu: nothing to hold two for
        H h;
        h.together = false;
        CHECK(!h.button(1, H::Start, true, 1000) && h.shown(1, H::Start, true, 1001));
        CHECK(!h.button(1, H::Back, true, 1010) && h.shown(1, H::Back, true, 1011));
    }
    { // held since the launcher, or the press that woke the gamepad: not for the game; pressed again, it is
        H h;
        h.opened(1, 1000);
        CHECK(!h.button(1, H::Start, true, 1020) && !h.shown(1, H::Start, true, 3000));
        CHECK(!h.button(1, H::South, true, 1400) && !h.shown(1, H::South, true, 3000));
        h.button(1, H::Start, false, 3100), h.button(1, H::South, false, 3100);
        h.button(1, H::South, true, 3200), h.button(1, H::Start, true, 3200);
        CHECK(h.shown(1, H::South, true, 3200) && h.shown(1, H::Start, true, 3300));
    }
    if (!bad) std::puts("ok");
    return bad != 0;
}
