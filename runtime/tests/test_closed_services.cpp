// What a save lacks of the gifts of the closed Nintendo Network (game/closed_services.h).
#include <cstdio>

#include "game/closed_services.h"

using game::closed_services::missing;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    const uint16_t none[3] = {0, 0, 0}, all[3] = {0xFFFF, 0xFFFF, 0}, more[3] = {0xFFFF, 0xFFFF, 1};
    const uint16_t first[3] = {0xFFFE, 0xFFFF, 0}, last[3] = {0xFFFF, 0x7FFF, 0};
    CHECK(missing(none, 0));
    CHECK(!missing(all, 60));
    CHECK(!missing(more, 61)); // more than the engine gives is not less
    CHECK(missing(first, 60) && missing(last, 60)); // one thing, updated from a real service long ago
    CHECK(missing(all, 59));
    return g_failed != 0;
}
