#include "game/sound_levels.h"

#include <cstdio>

using namespace game::sound_levels;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++; \
    } while (0)

int main() {
    // the game's own five steps are told as the game tells them, and come back the same
    for (int i = 0; i < 5; i++) {
        CHECK(told(i * kStep) == kSteps[i]);
        CHECK(kept(i * kStep) == kSteps[i]);
        CHECK(percent(kSteps[i]) == i * kStep);
    }
    for (int p = 1; p <= 100; p++) {
        CHECK(told(p) >= told(p - 1));
        CHECK(told(p) > 0); // only 0 is silent
        CHECK(kept(p) >= kept(p - 1));
    }
    CHECK(kept(90) == 0x7F && kept(85) == 0x5F && kept(5) == 0);
    CHECK(told(-5) == 0 && told(300) == 0x7F);
    CHECK(percent(0x20) == 50 && percent(0xFFFF) == 100); // a value its screen never writes
    CHECK(voice("V0501a01.SAD") && voice("v0101a01.SAD"));
    CHECK(!voice("TITLE.SAD") && !voice("J14.SAD") && !voice("a3m02a.SAD") && !voice("op00f.SAD") && !voice("V") && !voice(""));
    CHECK(asked(127, 127, 1000, 1000) == (126u | 1000u << 16)); // read in the game at its most
    CHECK(asked(0, 127, 1000, 1000) == 0 && asked(127, 127, 0, 1000) == 0 && asked(127, 127, 1000, 0) == 126);
    if (!failures) std::printf("sound levels: ok\n");
    return failures ? 1 : 0;
}
