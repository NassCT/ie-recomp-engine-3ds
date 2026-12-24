// The rules of the help's page (game/help_rules.h), without the game.
#include <cstdio>

#include "game/help_rules.h"

using namespace game;
using namespace game::help;
using enum game::team::Key;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

void subjects() {
    const Tabs tabs = {{{true, 3}, {false, 2}, {true, 1}}, {{true, 2}, {true, 4}}};
    Page p;
    CHECK(act(p, tabs, kA, 0, -1).sound == list::kSoundOk && p.page == 1);
    act(p, tabs, kRight, 0, -1), act(p, tabs, kA, 0, -1);
    CHECK(p.page == 0);  // round again
    act(p, tabs, kLeft, 0, -1);
    CHECK(p.page == 2);
    CHECK(act(p, tabs, 0, kDown, -1).sound == list::kSoundMove && p.line[0] == 1 && p.page == 0);
    CHECK(act(p, tabs, kA, 0, -1).sound == list::kSoundNo && p.page == 0);  // not explained yet
    act(p, tabs, kUp, 0, -1), act(p, tabs, kUp, 0, -1);
    CHECK(p.line[0] == 2);
    CHECK(act(p, tabs, kA, 0, -1).sound == 0);  // one page only
    CHECK(act(p, tabs, kR, 0, -1).sound == list::kSoundMove && p.tab == 1 && p.line[1] == 0);
    CHECK(act(p, tabs, 0, 0, kHelpSubject + 1).sound == list::kSoundMove && p.line[1] == 1);
    CHECK(act(p, tabs, 0, 0, kHelpSubject + 5).sound == 0 && p.line[1] == 1);
    act(p, tabs, 0, 0, kHelpWheelUp);
    CHECK(p.page == 3);
    CHECK(act(p, tabs, 0, 0, kHelpTab).sound == list::kSoundMove && p.tab == 0 && p.line[0] == 2 && p.page == 0);
    CHECK(act(p, tabs, kB, 0, -1).leave && act(p, tabs, 0, 0, kHelpBack).leave);
}

void range() {
    const Tabs none, one = {{{true, 2}}, {}};
    Page p{7, 9, {40, -3}};
    keep_in_range(p, one);
    CHECK(p.tab == 1 && p.page == 0 && p.line[0] == 0 && p.line[1] == 0);
    CHECK(act(p, one, kDown, 0, -1).sound == 0 && act(p, one, kA, 0, -1).sound == list::kSoundNo);
    p = {0, 9, {40, 0}};
    keep_in_range(p, one);
    CHECK(p.page == 1 && p.line[0] == 0);
    CHECK(act(p, one, kL, 0, -1).sound == 0 && p.tab == 0);  // nothing in the other
    keep_in_range(p, none);
    CHECK(p.page == 0 && act(p, none, kUp, 0, -1).sound == 0 && act(p, none, kB, 0, -1).leave);
}

}  // namespace

int main() {
    subjects();
    range();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
