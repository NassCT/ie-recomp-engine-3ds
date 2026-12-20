// frontend/perf_warning.h on its own (the DS engine's slowdown warning, with the 3DS scales ×1 to
// ×4). A simulated session, one call per second: the frames over a frame's time, the times the
// sound ran out, and the shown frames' work (rest + cost * scale², the second part drawn at the
// 3D resolution).
#include "frontend/perf_warning.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

using frontend::SlowWarning;

constexpr uint64_t kFrameNs = 16'666'667;
constexpr uint64_t kSecond = SlowWarning::kSecond;

struct Second {
    int late = 0, starves = 0;
    double rest_ms = 4, cost_ms = 1.0; // per shown frame: rest + cost * scale²
    int shown = 20;
    bool restart = false; // the pause menu was opened during it
};

struct Result {
    int offers = 0;
    double at_s = -1;
    int from = 0, to = 0;
};

Result simulate(int seconds, int scale, const std::function<Second(int)> &at) {
    SlowWarning w;
    w.configure(0);
    Result r;
    for (int t = 1; t <= seconds; t++) {
        const Second s = at(t);
        const uint64_t now = uint64_t(t) * kSecond;
        if (s.restart) w.restart(now - kSecond / 2);
        const double scaled = s.cost_ms * scale * scale;
        for (int i = 0; i < s.shown; i++) w.frame(uint64_t((s.rest_ms + scaled) * 1e6), uint64_t(scaled * 1e6));
        if (w.second(now, scale, s.late, s.starves, kFrameNs)) {
            r.offers++;
            if (r.at_s < 0) r.at_s = t;
            r.from = w.from();
            r.to = w.to();
        }
    }
    return r;
}

Second slow(double rest_ms = 4, double cost_ms = 1.0) {
    Second s;
    s.late = 16;
    s.starves = 12;
    s.rest_ms = rest_ms;
    s.cost_ms = cost_ms;
    return s;
}

Second fine() {
    Second s;
    s.shown = 60;
    s.cost_ms = 0.05;
    return s;
}

} // namespace

int main() {
    // ×4 on a slow PC: told once, after the first 20 s and ten slow seconds. ×3 (4 + 9 = 13 ms)
    // is over 70 % of a frame (11.7 ms), ×2 (4 + 4 = 8 ms) fits: ×2 offered.
    {
        const Result r = simulate(16 * 60, 4, [](int) { return slow(); });
        CHECK(r.offers == 1);
        CHECK(r.at_s >= 20 && r.at_s <= 35);
        CHECK(r.from == 4 && r.to == 2);
    }
    // A lighter 3D: ×3 fits 70 % of a frame (4 + 0.8 * 9 = 11.2 ms), ×3 offered.
    {
        const Result r = simulate(120, 4, [](int) { return slow(4, 0.8); });
        CHECK(r.offers == 1 && r.from == 4 && r.to == 3);
    }
    // Only the sound running out (the frames on time) is enough.
    {
        const Result r = simulate(120, 3, [](int) {
            Second s = slow();
            s.late = 0;
            return s;
        });
        CHECK(r.offers == 1 && r.from == 3 && r.to == 2);
    }
    // Nothing fits: ×2 (the default) is offered, never ×1.
    CHECK(simulate(120, 4, [](int) { return slow(10, 3); }).to == 2);
    // At ×2 (the default) or ×1, never told: nothing lower is offered.
    CHECK(simulate(300, 2, [](int) { return slow(10, 3); }).offers == 0);
    CHECK(simulate(300, 1, [](int) { return slow(10, 3); }).offers == 0);
    // A PC that keeps up: never told.
    CHECK(simulate(600, 4, [](int) { return fine(); }).offers == 0);
    // Slow only during the first 20 s (the game loading): not told.
    CHECK(simulate(300, 4, [](int t) { return t <= 20 ? slow() : fine(); }).offers == 0);
    // Scene loads of 5 s every 30 s: not told.
    CHECK(simulate(600, 4, [](int t) { return t % 30 < 5 ? slow() : fine(); }).offers == 0);
    // 8 slow seconds out of 10: told; 7 out of 10: not told.
    CHECK(simulate(120, 4, [](int t) { return t % 5 == 0 ? fine() : slow(); }).offers == 1);
    CHECK(simulate(300, 4, [](int t) { return t % 10 < 3 ? fine() : slow(); }).offers == 0);
    // Slow, but not because of the 3D resolution: not told.
    CHECK(simulate(300, 4, [](int) { return slow(30, 0.1); }).offers == 0);
    // The pause menu opened every 8 s: the window starts over each time, never told.
    CHECK(simulate(300, 4, [](int t) {
              Second s = slow();
              s.restart = t % 8 == 0;
              return s;
          }).offers == 0);
    // Too few frames shown to judge (a hang): not told.
    CHECK(simulate(300, 4, [](int) {
              Second s = slow();
              s.shown = 2;
              return s;
          }).offers == 0);
    // After the offer, never again this session; stop() ends it before one too.
    {
        SlowWarning w;
        w.configure(0);
        int offers = 0;
        for (int t = 1; t <= 600; t++) {
            const int scale = t < 200 ? 4 : 3;
            const double scaled = 1.0 * scale * scale;
            for (int i = 0; i < 20; i++) w.frame(uint64_t((4 + scaled) * 1e6), uint64_t(scaled * 1e6));
            offers += w.second(uint64_t(t) * kSecond, scale, 16, 12, kFrameNs) ? 1 : 0;
        }
        CHECK(offers == 1);
        SlowWarning q;
        q.configure(0);
        q.stop();
        bool told = false;
        for (int t = 1; t <= 120; t++) {
            for (int i = 0; i < 20; i++) q.frame(20'000'000, 16'000'000);
            told |= q.second(uint64_t(t) * kSecond, 4, 16, 12, kFrameNs);
        }
        CHECK(!told);
    }
    std::printf("test_perf_warning: ok\n");
    return 0;
}
