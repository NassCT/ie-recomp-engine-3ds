// The rules of the techniques index's page (game/binder_rules.h), without the game.
#include <cstdio>

#include "game/binder_rules.h"

using namespace game;
using namespace game::binder;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

Book book() {  // twenty shots, sorted by name the other way round, and one dribble
    Book b;
    for (int i = 0; i < 21; i++) {
        Entry e;
        e.technique = uint16_t(100 + i);
        e.order[kBinderByCost] = int16_t(i), e.order[kBinderByName] = int16_t(50 - i), e.order[kBinderByElement] = 0;
        e.tab = i == 20;
        b.push_back(e);
    }
    return b;
}

void lists() {
    const Book b = book();
    CHECK(list_of(b, 0, kBinderByCost).front() == 0 && list_of(b, 0, kBinderByCost).size() == 20);
    CHECK(list_of(b, 0, kBinderByName).front() == 19);
    CHECK(list_of(b, 0, kBinderByElement).front() == 0);  // equal ones keep the book's order
    CHECK(list_of(b, 1, kBinderByCost).size() == 1 && list_of(b, 4, kBinderByCost).empty());
}

void cursor() {
    const Book b = book();
    Page p;
    CHECK(press(p, b, 0, kDown, 0).sound == list::kSoundMove && p.at.line == 1);
    press(p, b, 0, kRight, 0), keep_in_range(p, b, 0);
    CHECK(p.at.line == 1 + kBinderLines && p.at.scroll == 2);
    CHECK(press(p, b, 0, kY, 0).sound == list::kSoundOk && p.sort == kBinderByName && p.at.line == 19 - 11);  // the same technique
    press(p, b, 0, kY, 0), press(p, b, 0, kY, 0);
    CHECK(p.sort == kBinderByCost && p.at.line == 11);
    CHECK(press(p, b, 0, kR, 0).sound && p.tab == 1 && p.at.line == 0);
    CHECK(press(p, b, 0, kDown, 0).sound == 0);
    press(p, b, 0, kL, 0), press(p, b, 0, kL, 0);
    CHECK(p.tab == kBinderTabs - 1);
    CHECK(press(p, b, 0, kY, 0).sound == list::kSoundOk && press(p, b, 0, kDown, 0).sound == 0 && p.at.line == 0);  // an empty list
    CHECK(click(p, b, 0, kBinderTab).sound && p.tab == 0 && click(p, b, 0, kBinderTab).sound == 0);
    CHECK(click(p, b, 0, kBinderLine + 3).sound && p.at.line == 3 && click(p, b, 0, kBinderPrevious).sound && p.at.line == 2);
    CHECK(press(p, b, 0, kB, 0).leave && click(p, b, 0, kBinderBack).leave);
}

void people() {
    const Book b = book();
    Page p;
    CHECK(press(p, b, 1, kA, 0).sound == list::kSoundNo && p.people == 0);
    CHECK(press(p, b, 3, kA, 0).sound && press(p, b, 3, kX, 0).sound && p.people == 2);
    click(p, b, 3, kBinderMore);
    CHECK(p.people == 0);
    press(p, b, 3, kA, 0), press(p, b, 3, kDown, 0);
    CHECK(p.people == 0);  // another technique: from the first ones
    p.people = 9, p.tab = 99, p.sort = 99, p.at = {-4, 700};  // another savestate's
    keep_in_range(p, b, 2);
    CHECK(p.people == 0 && p.tab == kBinderTabs - 1 && p.sort == kBinderSorts - 1 && p.at.line == 0 && p.at.scroll == 0);
}

}  // namespace

int main() {
    lists();
    cursor();
    people();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
