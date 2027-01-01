// The tables of the transfers and the teams open to them (game/other_versions.h), on made-up data.
#include <cstdio>
#include <string>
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

// A script of `code` and of these strings, each of line i.
static std::vector<uint8_t> script(const std::vector<uint8_t> &code, const std::vector<std::string> &strings) {
    std::vector<uint8_t> out = {'S', 'S', 'D', 0};
    out.resize(32);
    out.insert(out.end(), code.begin(), code.end());
    const size_t start = out.size();
    for (size_t i = 0; i < strings.size(); i++) {
        const size_t size = 4 + (strings[i].size() + 4) / 4 * 4, at = out.size();
        out.insert(out.end(), {uint8_t(i), 0, 1, uint8_t(size)});
        out.insert(out.end(), strings[i].begin(), strings[i].end());
        out.resize(at + size);
    }
    out[8] = uint8_t(out.size()), out[16] = uint8_t(code.size()), out[20] = uint8_t(out.size() - start);
    return out;
}

static void texts() {
    std::vector<uint8_t> ours = script({1, 2, 3, 4}, {"@0,28", "a.SAD", "@28,92", "@732,96", "mr33b08"});
    const std::vector<uint8_t> before = ours;
    CHECK(!take_places(ours, script({9}, {"@0,28", "@28,60"}))); // fewer
    CHECK(!take_places(ours, script({9}, {"@0,28", "@28,60", "@88,8", "@96,8"}))); // more
    std::vector<uint8_t> cut = script({9}, {"@0,28", "@28,60", "@700,132"});
    cut.pop_back();
    CHECK(!take_places(ours, cut));
    cut = {'S', 'S', 'D', 0};
    CHECK(!take_places(ours, cut));
    CHECK(!take_places(cut, ours));
    CHECK(ours == before);
    CHECK(take_places(ours, script({9, 9, 9, 9, 9, 9, 9, 9}, {"b", "@0,28", "@28,60", "@700,132"}))); // one string is longer
    CHECK(ours == script({1, 2, 3, 4}, {"@0,28", "a.SAD", "@28,60", "@700,132", "mr33b08"}));

    const std::vector<uint8_t> stored = store_lz10({1, 2, 3, 4, 5, 6, 7, 8, 9});
    CHECK((stored == std::vector<uint8_t>{0x10, 9, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 0, 9}));

    std::vector<uint8_t> head(48 + 24), data(20, 7);
    head[48] = 5, head[56] = 20, head[60] = 6, head[64] = 4;
    CHECK(!put_packed(head, data, 7, {1}));
    CHECK(data.size() == 20);
    CHECK(put_packed(head, data, 6, {1, 2, 3}));
    CHECK(head[60] == 6 && head[64] == 32 && head[68] == 3 && head[48] == 5 && head[52] == 0);
    CHECK(data.size() == 48 && data[19] == 7 && data[32] == 1 && data[34] == 3);
}

int main() {
    texts();
    std::vector<uint8_t> search, expected;
    for (uint16_t uid = 3395; uid < 3440; uid++) {
        const bool theirs = (uid >= 3401 && uid <= 3411) || (uid >= 3421 && uid <= 3431);
        line(search, uid, 0xFC), line(expected, uid, theirs ? 0x0A : 0xFC);
    }
    CHECK(offer_players(search) == 22);
    CHECK(search == expected);
    CHECK(offer_players(search) == 0);

    std::vector<uint8_t> list = {19, 19, 0, 0, 29, 63, 0, 0};
    list.resize(32);
    CHECK(list_teams(list)); // six lines, the last team again
    CHECK((list == std::vector<uint8_t>{19, 19, 0, 0, 29, 63, 0, 0, 62, 62, 0, 0, 63, 63, 0, 0, 63, 63, 0, 0, 63, 63, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}));
    const std::vector<uint8_t> full = list;
    CHECK(!list_teams(list)); // two lines left for six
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
