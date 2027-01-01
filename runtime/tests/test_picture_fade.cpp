#include "frontend/picture_fade.h"

#include <cstdio>

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++; \
    } while (0)

int main() {
    constexpr uint64_t ms = 1'000'000, t0 = 5'000 * ms;
    {
        FadeClock c;
        c.start(t0, 100);
        CHECK(c.left(t0, 100) == 1.0f);
        CHECK(c.left(t0 + 50 * ms, 100 + FadeClock::kPictures - 1) == 1.0f); // the new picture is on its way
        CHECK(c.left(t0 + 60 * ms, 100 + FadeClock::kPictures) == 1.0f);     // here: it begins
        const float half = c.left(t0 + 60 * ms + FadeClock::kFadeNs / 2, 110);
        CHECK(half > 0.45f && half < 0.55f);
        CHECK(c.left(t0 + 60 * ms + FadeClock::kFadeNs, 120) == 0.0f);
        CHECK(c.left(t0 + 9'000 * ms, 900) == 0.0f);
    }
    {
        FadeClock c; // the game gives no picture (a still page): it does not wait for ever
        c.start(t0, 7);
        CHECK(c.left(t0 + FadeClock::kLongestWaitNs - 1, 7) == 1.0f);
        CHECK(c.left(t0 + FadeClock::kLongestWaitNs, 7) == 1.0f);
        CHECK(c.left(t0 + FadeClock::kLongestWaitNs + FadeClock::kFadeNs, 7) == 0.0f);
    }
    {
        FadeClock c; // pressed again during the fade: from the start
        c.start(t0, 1);
        c.left(t0 + 400 * ms, 20);
        c.start(t0 + 500 * ms, 20);
        CHECK(c.left(t0 + 510 * ms, 21) == 1.0f);
    }
    if (!failures) std::printf("picture fade: ok\n");
    return failures ? 1 : 0;
}
