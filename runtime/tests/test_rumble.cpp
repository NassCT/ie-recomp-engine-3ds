// The vibrations of a match (frontend/rumble.h).
#include <cstdio>

#include "frontend/rumble.h"

using namespace frontend;
using R = MatchRumble;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); bad++; } } while (0)

static bool same(const RumblePulse& a, const RumblePulse& b) { return a.low == b.low && a.high == b.high && a.ms == b.ms; }

// Two players a side: 0 (keeper) and 1, 16 (keeper) and 17; the ball in the middle.
static MatchSample still(int holder = 1) {
    MatchSample s;
    s.open_play = true;
    for (const int i : {0, 1, 16, 17}) s.team[i] = i >= 16, s.tp[i] = 50, s.who[i] = i + 1;
    s.have_keeper[0] = s.have_keeper[1] = true;
    s.keeper_y[0] = 1000, s.keeper_y[1] = -1000;
    s.holder = holder, s.holder_team = holder < 0 ? -1 : holder >= 16, s.holder_keeper = holder == 0 || holder == 16;
    return s;
}

int main() {
    const int none[2] = {0, 0};
    { // nothing happens: nothing is felt, and a match joined with a score is not a goal
        R r;
        const int late[2] = {2, 1};
        MatchSample s = still();
        s.goals[0] = 2, s.goals[1] = 1;
        for (int i = 0; i < 100; i++) CHECK(!r.frame(s, false, late));
    }
    { // a technique, its shot, the save; then an ordinary shot
        R r;
        r.frame(still(), false, none);
        MatchSample s = still();
        s.tp[1] = 30;
        CHECK(same(r.frame(s, false, none), R::kTechnique));
        CHECK(!r.frame(s, false, none));
        MatchSample flight = still(-1);
        flight.tp[1] = 30, flight.ball_y = -980;
        CHECK(same(r.frame(flight, false, none), R::kPowerShot));
        CHECK(!r.frame(flight, false, none));
        MatchSample held = still(16);
        held.tp[1] = 30;
        CHECK(same(r.frame(held, false, none), R::kSave));
        MatchSample theirs = still(17);
        theirs.tp[1] = 30;
        r.frame(theirs, false, none);
        flight.ball_y = 980;
        CHECK(same(r.frame(flight, false, none), R::kShot));
    }
    { // a goal: when it is shown, not when it is decided; the draw of a shoot-out written at once is none
        R r;
        r.frame(still(), false, none);
        MatchSample s = still(-1);
        s.goals[0] = 1;
        CHECK(!r.frame(s, false, none)); // decided: nothing tells it
        CHECK(!r.frame(s, false, none));
        const int one[2] = {1, 0}, lost[2] = {1, 1}, three[2] = {3, 1}, unknown[2] = {-1, -1};
        CHECK(same(r.frame(s, false, one), R::kGoal));
        CHECK(!r.frame(s, false, unknown));
        CHECK(!r.frame(s, false, one));
        CHECK(same(r.frame(s, false, lost), R::kGoalAgainst));
        CHECK(!r.frame(s, false, three));
    }
    { // a duel, won then lost, then a foul: nobody has the ball
        R r;
        r.frame(still(), false, none);
        MatchSample ask = still();
        ask.open_play = false;
        for (int i = 0; i < 50; i++) CHECK(!r.frame(ask, true, none));
        for (int i = 0; i < 200; i++) CHECK(!r.frame(ask, false, none)); // its scene
        CHECK(same(r.frame(still(1), false, none), R::kDuelWon));
        CHECK(!r.frame(still(1), false, none));
        r.frame(ask, true, none);
        CHECK(same(r.frame(still(17), false, none), R::kDuelLost));
        r.frame(ask, true, none);
        for (int i = 0; i < R::kDuelFrames; i++) r.frame(still(-1), false, none);
        CHECK(!r.frame(still(17), false, none));
    }
    { // a state loaded: what changed meanwhile is not felt
        R r;
        r.frame(still(), false, none);
        r.reset();
        MatchSample s = still();
        s.tp[1] = 10;
        const int one[2] = {1, 0};
        s.goals[0] = 1;
        CHECK(!r.frame(s, false, one) && !r.frame(s, false, one));
    }
    { // the motors: off, the strength, one pulse at a time, never long, stopped
        RumbleMotors m;
        RumbleMotors::Order o;
        CHECK(rumble_strength("off") == 0 && rumble_strength("") == 0 && rumble_strength("strong") == 1);
        CHECK(!m.play(R::kGoal, 0, 1000, o) && !m.play({}, 1, 1000, o) && !m.stop(1000));
        CHECK(m.play(R::kShot, 0.5f, 1000, o) && o.low == 16383 && o.high == 9830 && o.ms == 150);
        CHECK(!m.play(R::kDuelWon, 1, 1050, o));
        CHECK(m.play(R::kGoal, 1, 1100, o) && o.low == 65535);
        CHECK(!m.play(R::kGoal, 1, 1500, o));
        CHECK(m.stop(1500) && !m.stop(1501));
        CHECK(m.play(R::kDuelWon, 1, 1502, o));
        CHECK(!m.stop(1502 + R::kDuelWon.ms));
        for (const RumblePulse& p : {R::kGoal, R::kGoalAgainst, R::kSave, R::kPowerShot, R::kShot, R::kTechnique, R::kTechniqueAgainst, R::kDuelWon, R::kDuelLost})
            CHECK(p.ms <= 500 && p.low <= 1 && p.high <= 1);
    }
    std::printf(bad ? "%d failed\n" : "ok\n", bad);
    return bad != 0;
}
