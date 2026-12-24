// The tables of the tournament (game/tournament_rules.h) beside the figures of the game's pictures.
#include <cstdio>

#include "game/tournament_rules.h"

using namespace game::tournament;

namespace {

int g_failed = 0;
void check(bool ok, const char *what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

// Of each table, from Japan to Cotarl: the points, won, lost, drawn.
struct Table {
    int number;
    int lines[10][4];
};
constexpr Table kPictures[] = {
    {20, {{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}}},
    {22, {{3, 1, 0, 0}, {3, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 1, 0}, {3, 1, 0, 0}, {3, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 1, 0}, {0, 0, 0, 0}}},
    {24, {{3, 1, 1, 0}, {3, 1, 0, 0}, {3, 1, 0, 0}, {0, 0, 2, 0}, {3, 1, 1, 0}, {6, 2, 0, 0}, {3, 1, 0, 0}, {3, 1, 1, 0}, {0, 0, 2, 0}, {0, 0, 1, 0}}},
    {26, {{6, 2, 1, 0}, {3, 1, 0, 0}, {3, 1, 1, 0}, {0, 0, 2, 0}, {3, 1, 1, 0}, {9, 3, 0, 0}, {3, 1, 1, 0}, {3, 1, 1, 0}, {1, 0, 2, 1}, {1, 0, 1, 1}}},
    {28, {{6, 2, 1, 0}, {6, 2, 0, 0}, {3, 1, 1, 0}, {0, 0, 3, 0}, {3, 1, 1, 0}, {12, 4, 0, 0}, {4, 1, 1, 1}, {3, 1, 2, 0}, {1, 0, 2, 1}, {2, 0, 1, 2}}},
    {30, {{6, 2, 1, 0}, {6, 2, 0, 0}, {3, 1, 1, 0}, {0, 0, 3, 0}, {3, 1, 1, 0}, {12, 4, 0, 0}, {4, 1, 2, 1}, {3, 1, 3, 0}, {4, 1, 2, 1}, {5, 1, 1, 2}}},
    {32, {{6, 2, 1, 0}, {9, 3, 0, 0}, {3, 1, 2, 0}, {3, 1, 3, 0}, {3, 1, 2, 0}, {12, 4, 0, 0}, {4, 1, 2, 1}, {3, 1, 3, 0}, {4, 1, 2, 1}, {5, 1, 1, 2}}},
    {34, {{9, 3, 1, 0}, {9, 3, 1, 0}, {3, 1, 3, 0}, {3, 1, 3, 0}, {6, 2, 2, 0}, {12, 4, 0, 0}, {4, 1, 2, 1}, {3, 1, 3, 0}, {4, 1, 2, 1}, {5, 1, 1, 2}}},
};

void groups() {
    for (const Table &t : kPictures)
        for (int i = 0; i < 10; i++) {
            const Standing s = standing(t.number, i / 5, i % 5);
            const int *const w = t.lines[i];
            if (s.points == w[0] && s.won == w[1] && s.lost == w[2] && s.drawn == w[3]) continue;
            std::printf("table %d, line %d: %d %d %d %d\n", t.number, i, s.points, s.won, s.lost, s.drawn);
            g_failed++;
        }
    CHECK(standing(34, 0, 0).against[4] == Result::Lost && standing(34, 0, 4).against[0] == Result::Won);
    CHECK(standing(34, 0, 0).fresh[1] && !standing(34, 0, 0).fresh[2]);
    CHECK(standing(21, 0, 0).points == 0); // between two tables, the one before
}

void out_in(int number, Stage s, unsigned expected) {
    unsigned gone = 0;
    for (int i = 0; i < teams(s); i++) gone |= unsigned(out(bracket(number), s, i)) << i;
    if (gone == expected) return;
    std::printf("table %d: out %x\n", number, gone);
    g_failed++;
}

void brackets() {
    out_in(0, Stage::Asia, 0);
    out_in(2, Stage::Asia, 0b01100110);
    out_in(4, Stage::Asia, 0b01101110);
    out_in(6, Stage::Asia, 0b11101110);
    out_in(8, Stage::Asia, 0b11111110);
    out_in(50, Stage::Finals, 0);
    out_in(52, Stage::Finals, 0b1000);
    out_in(54, Stage::Finals, 0b1010);
    CHECK(bracket(0).next == kAustralia && bracket(3).number == 2 && bracket(19).number == 8 && bracket(99).number == 54);
    CHECK(stage(19) == Stage::Asia && stage(20) == Stage::Groups && stage(49) == Stage::Groups && stage(50) == Stage::Finals);
}

} // namespace

int main() {
    groups();
    brackets();
    if (!g_failed) std::printf("tournament rules: ok\n");
    return g_failed != 0;
}
