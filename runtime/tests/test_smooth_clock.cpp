// Smooth 3D on a fast screen: which pictures are made, and which one each refresh shows
// (video/gpu/smooth_clock.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/gpu/headroom.h"
#include "video/gpu/smooth_clock.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using pica::gpu::SmoothClock;

static constexpr double kVblank = 16715000;

struct Result {
    int refreshes = 0, repeated = 0, uneven = 0, backwards = 0;
    double latency = 0;
    bool too_many = false;
};

// A game that draws a frame every second VBlank, each done up to `late_ms` after its VBlank and one in
// `skip` a whole VBlank later, on a screen of `screen_hz` whose presents come back up to `jitter_ms` late.
// A picture's value is the moment of the game it shows, in VBlanks: it must go up evenly.
static Result play(double rate, double screen_hz, double late_ms, int skip, double jitter_ms) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> any(0, 1);
    SmoothClock clock;
    clock.configure(rate, kVblank);
    std::map<int64_t, double> pictures; // by tick
    Result r;
    const double refresh = 1e9 / screen_hz;
    double next_refresh = 3e6, next_vblank = 0, frame_done = 1e18, last = -1;
    int vblanks = 0, frame = 0;
    SmoothClock::Plan plan = clock.plan();
    const double end = 20e9;
    while (std::min({next_refresh, next_vblank, frame_done}) < end) {
        if (next_vblank <= next_refresh && next_vblank <= frame_done) {
            clock.vblank(uint64_t(next_vblank + any(rng) * 3e5));
            if (vblanks % 2 == 0) {
                const bool skipped = skip && frame % skip == skip - 1;
                frame_done = next_vblank + (skipped ? kVblank : 0) + 1e6 + any(rng) * late_ms * 1e6;
            }
            vblanks++;
            next_vblank = vblanks * kVblank;
        } else if (frame_done <= next_refresh) {
            const int64_t first = plan.first + clock.came(clock.now(uint64_t(frame_done)));
            pictures.erase(pictures.lower_bound(first), pictures.end());
            for (int m = 0; m < plan.count; m++) {
                CHECK(plan.at[m] > 0 && plan.at[m] < 1);
                CHECK(m == 0 || plan.at[m] > plan.at[m - 1]);
                pictures[first + m] = (frame - 1 + plan.at[m]) * 2;
            }
            pictures[first + plan.count] = frame * 2;
            frame++;
            frame_done = 1e18;
            plan = clock.plan();
            r.too_many |= clock.too_many();
        } else {
            const double now = next_refresh + any(rng) * jitter_ms * 1e6;
            const int64_t tick = clock.show(clock.now(uint64_t(now)));
            auto it = pictures.upper_bound(tick);
            if (it != pictures.begin() && next_refresh > 2e9) { // two seconds to settle
                const double shown = (--it)->second;
                if (last >= 0) {
                    const double step = refresh / kVblank;
                    r.refreshes++;
                    r.repeated += shown == last;
                    r.backwards += shown < last;
                    r.uneven += std::fabs(shown - last - step) > 0.25 * step;
                    r.latency = std::max(r.latency, now / kVblank - shown);
                }
                last = shown;
            }
            next_refresh += refresh;
        }
    }
    return r;
}

int main() {
    for (double hz : {75.0, 100.0, 120.0, 143.98, 144.0, 165.0, 240.0, 360.0}) {
        const Result r = play(hz, hz, 4, 0, 1);
        std::printf("%.2f Hz: %d refreshes, %d repeated, %d uneven, %d backwards, %.2f VBlanks behind\n", hz, r.refreshes,
                    r.repeated, r.uneven, r.backwards, r.latency);
        CHECK(r.refreshes > hz * 17);
        CHECK(r.backwards == 0);
        CHECK(r.uneven < r.refreshes / 200);
        CHECK(r.latency < 5);
        CHECK(!r.too_many);
    }
    // the screen is a little off the rate it says: now and then a picture is left out or shown twice
    CHECK(play(144, 143.5, 4, 0, 1).uneven < 25);
    const Result off = play(144, 144.5, 4, 0, 1);
    std::printf("144.5 Hz for 144: %d uneven, %d repeated, %d backwards\n", off.uneven, off.repeated, off.backwards);
    std::fflush(stdout);
    CHECK(off.uneven < 25);
    // a frame now and then a VBlank late: it still finds its pictures ready
    const Result skips = play(144, 144, 4, 7, 1);
    std::printf("frames late: %d uneven of %d\n", skips.uneven, skips.refreshes);
    CHECK(skips.uneven < skips.refreshes / 50 && !skips.too_many);
    // no limit: more pictures than the window shows, none out of order
    const Result more = play(1000, 200, 4, 0, 2);
    CHECK(more.backwards == 0 && more.repeated == 0);
    CHECK(play(120, 60, 4, 0, 1).uneven < 12);
    // never more in-between pictures than there is room for
    SmoothClock clock;
    clock.configure(1e6, kVblank);
    CHECK(clock.rate() == SmoothClock::kMost);
    for (int i = 0; i < 100; i++) {
        CHECK(clock.plan().count <= SmoothClock::kMostBetween);
        clock.came(i * 2);
    }
    // a pause: the time stops with the VBlanks, and goes on from there
    clock.configure(144, kVblank);
    clock.vblank(uint64_t(1e9));
    CHECK(clock.now(uint64_t(9e9)) < 3);
    // frames always late: too many pictures for this PC
    clock.configure(240, kVblank);
    bool too_many = false;
    for (int i = 0; i < 200; i++) clock.plan(), clock.came(i * 3.0), too_many |= clock.too_many();
    CHECK(too_many);
    // the game's speed first: no pictures without time left, and not tried again too soon
    using pica::gpu::Headroom;
    Headroom room;
    uint64_t now = 0, idle = 0;
    const auto second = [&](double share) {
        for (int i = 0; i < 60; i++) now += uint64_t(kVblank), idle += uint64_t(kVblank * share), room.vblank(now, idle, true);
    };
    for (int i = 0; i < 20; i++) second(0.0);
    CHECK(room.level() == Headroom::None);
    for (int i = 0; i < 5; i++) second(0.4);
    CHECK(room.level() == Headroom::All);
    for (int i = 0; i < 20; i++) second(0.12); // little, but enough
    CHECK(room.level() == Headroom::All);
    for (int i = 0; i < 5; i++) second(0.0); // a load
    CHECK(room.level() == Headroom::None);
    for (int i = 0; i < 5; i++) second(0.4);
    CHECK(room.level() == Headroom::All);
    int with = 0;
    for (int i = 0; i < 1200; i++) second(room.level() ? 0.0 : 0.3), with += room.level() != Headroom::None;
    std::printf("a PC too slow for them: %d seconds of 1200 with in-between pictures\n", with);
    CHECK(with < 40);
    std::puts("smooth clock: ok");
}
