// The weather made lighter on a machine that does not keep up (video/sky_effort.h).
#include "video/sky_effort.h"

#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(x) ((x) ? void() : (std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), void(++failures)))

using pica::SkyEffort;
constexpr uint64_t kMs = 1'000'000;

struct Machine {
    SkyEffort effort;
    uint64_t now = 100 * SkyEffort::kSecond;
    int changes = 0;
    float jump = 0;
    // `heavy` and `light`: a picture's work in milliseconds, as the weather is whole or lighter
    void play(double seconds, double heavy, double light, uint64_t every = 33) {
        for (const uint64_t end = now + uint64_t(seconds * 1e9); now < end;) {
            now += every * kMs;
            const float was = effort.ease();
            changes += effort.drawn(now, uint64_t((heavy + (light - heavy) * double(was)) * 1e6), 1);
            jump = std::max(jump, std::fabs(effort.ease() - was));
        }
    }
};

int main() {
    { // a machine that keeps up is left alone, even close to it
        Machine m;
        m.play(60, 20, 18);
        CHECK(m.changes == 0 && m.effort.ease() == 0);
    }
    { // one that does not: lighter within a few seconds, little by little, and it stays so
        Machine m;
        m.play(2, 27, 24);
        CHECK(m.changes == 1 && m.effort.light() && m.effort.ease() < 1);
        m.play(3, 27, 24);
        CHECK(m.effort.ease() == 1 && m.jump <= .02f);
        m.play(120, 27, 24);
        CHECK(m.changes == 1);
    }
    { // pictures left out: slower, the same way
        Machine m;
        m.play(6, 45, 40, 75);
        CHECK(m.effort.ease() == 1 && m.jump <= .04f);
    }
    { // a single heavy moment changes nothing
        Machine m;
        m.play(5, 12, 12), m.play(.4, 60, 60), m.play(5, 12, 12);
        CHECK(m.changes == 0);
    }
    { // back once the machine has the time, and not before
        Machine m;
        m.play(5, 27, 24), m.play(9, 12, 12);
        CHECK(m.effort.light());
        m.play(5, 12, 12);
        CHECK(!m.effort.light() && m.effort.ease() == 0);
    }
    { // light enough only while it is lighter: each try waits longer than the one before
        Machine m;
        m.play(600, 24, 14);
        CHECK(m.changes < 16 && m.changes > 2);
    }
    { // after a pause nothing is judged on what came before
        Machine m;
        m.play(1.2, 27, 24);
        m.now += 5 * SkyEffort::kSecond;
        m.play(1.2, 27, 24);
        CHECK(m.changes == 0);
    }
    std::puts(failures ? "FAILED" : "ok");
    return failures != 0;
}
