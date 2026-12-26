// What "Link + (Ogres)" asks of the other console's team (game/link_plus.h).
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "game/link_plus.h"

using namespace game::link_plus;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    for (const Table &table : {kItems, kPlayers}) {
        uint8_t records[3 * 60], before[sizeof records];
        for (uint32_t i = 0; i < sizeof records; i++) records[i] = uint8_t(i % 250 + 1);
        std::memcpy(before, records, sizeof records);
        const uint32_t size = 2 * table.record; // two of them: what follows is not theirs
        CHECK(ask_nothing(table, records, 2));
        for (uint32_t i = 0; i < sizeof records; i++) {
            const uint32_t in = i % table.record;
            const bool asked = i < size && in >= table.asks && in < table.asks + table.asks_size;
            CHECK(records[i] == (asked ? 0 : before[i]));
        }
        CHECK(!ask_nothing(table, records, 2)); // nothing left: the list is not filled again
        CHECK(!ask_nothing(table, records, 0));
    }
    return g_failed != 0;
}
