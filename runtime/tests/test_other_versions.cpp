// The tables of the transfers and the teams open to them (game/other_versions.h), on made-up data.
#include <cstdio>
#include <vector>

#include "game/other_versions.h"

using namespace game::other_versions;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

static void line(std::vector<uint8_t> &out, uint16_t uid, uint8_t way) {
    const size_t at = out.size();
    out.resize(at + 44, 0xFC);
    out[at + 0x24] = uint8_t(uid), out[at + 0x25] = uint8_t(uid >> 8), out[at + 0x26] = way;
}

int main() {
    std::vector<uint8_t> search, expected;
    for (uint16_t uid = 3395; uid < 3440; uid++) {
        const bool theirs = (uid >= 3401 && uid <= 3411) || (uid >= 3421 && uid <= 3431);
        line(search, uid, 0xFC), line(expected, uid, theirs ? 0x0A : 0xFC);
    }
    CHECK(offer_players(search) == 22);
    CHECK(search == expected);
    CHECK(offer_players(search) == 0);

    std::vector<uint8_t> list = {19, 19, 0, 0, 29, 63, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(list_teams(list));
    CHECK((list == std::vector<uint8_t>{19, 19, 0, 0, 29, 63, 0, 0, 62, 62, 0, 0, 63, 63, 0, 0, 0, 0, 0, 0}));
    const std::vector<uint8_t> full = list;
    CHECK(!list_teams(list)); // one line left for two
    CHECK(list == full);
    list.resize(19);
    CHECK(!list_teams(list));

    uint8_t open[4] = {51};
    CHECK(open_teams(open, 1, 4, 0) == 1);
    CHECK(open_teams(open, 1, 4, 1ull << 63) == 2);
    CHECK(open[1] == 63);
    CHECK(open_teams(open, 2, 4, 3ull << 62) == 3); // already there: not twice
    CHECK(open[2] == 62);
    CHECK(open_teams(open, 2, 2, 3ull << 62) == 2);
    return g_failed != 0;
}
