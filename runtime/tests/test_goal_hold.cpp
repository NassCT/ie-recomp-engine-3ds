// The score told before the film of a goal has shown it (game/goal_hold.h), on made-up frames of a match.
#include <cstdio>

#include "game/goal_hold.h"

using game::goal_hold::Hold;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    const int none[2] = {0, 0}, one[2] = {0, 1}, late[2] = {2, 1}, next[2] = {3, 1};
    Hold h;
    h.frame(late, false, false, false); // a match joined late: its score as it is
    CHECK(!h.held() && h.shown[0] == 2 && h.shown[1] == 1);

    h.reset();
    h.frame(none, false, false, false);
    h.frame(one, false, false, false); // decided; the film starts a few frames later
    CHECK(h.held() && h.shown[1] == 0);
    for (int i = 0; i < 4; i++) h.frame(one, false, false, false);
    for (int i = 0; i < 280; i++) h.frame(one, true, false, false);
    CHECK(h.held() && h.shown[1] == 0);
    h.frame(one, true, true, false); // the word of the goal
    CHECK(!h.held() && h.shown[1] == 1);
    for (int i = 0; i < 100; i++) h.frame(one, true, false, false);
    CHECK(!h.held() && h.shown[1] == 1);

    h.reset(); // no film: a few seconds later, not at once
    h.frame(none, false, false, false);
    h.frame(one, false, false, false);
    for (int i = 0; i < 200; i++) h.frame(one, false, false, false);
    CHECK(h.held());
    for (int i = 0; i < 60; i++) h.frame(one, false, false, false);
    CHECK(!h.held() && h.shown[1] == 1);

    h.reset(); // a film without its word never holds for ever
    h.frame(none, false, false, false);
    for (int i = 0; i < Hold::kLongest + 5; i++) h.frame(one, true, false, false);
    CHECK(!h.held() && h.shown[1] == 1);

    h.reset(); // a state loaded with one goal more, and back in time while a goal is held
    h.frame(late, false, false, false);
    h.frame(next, false, false, true);
    CHECK(!h.held() && h.shown[0] == 3);
    h.reset();
    h.frame(none, false, false, false);
    h.frame(one, true, false, false);
    CHECK(h.held());
    h.frame(one, true, false, true); // back in time, the film still on
    CHECK(h.held() && h.shown[1] == 0);
    h.frame(none, true, false, true);
    CHECK(!h.held() && h.shown[1] == 0);

    std::printf(g_failed ? "test_goal_hold: %d failed\n" : "test_goal_hold: all checks passed\n", g_failed);
    return g_failed != 0;
}
