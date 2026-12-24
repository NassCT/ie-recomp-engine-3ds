// The rules of the players index's page (game/index_rules.h), without the game.
#include <cstdio>

#include "game/index_rules.h"

using namespace game;
using namespace game::index;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

// Thirty players of the club, ten a letter; two teams of sixteen, then one never met.
Book book() {
    Book b;
    b.groups[kIndexClub] = 3, b.groups[kIndexRivals] = 3;
    for (int i = 0; i < 30; i++) {
        Entry e;
        e.uid = uint16_t(100 + i), e.unit = uint16_t(1 + i);
        e.group[kIndexClub] = int16_t(i / 10);
        e.name = "club" + std::string(1, char('a' + i % 26)), e.whole = "whole" + std::to_string(i);
        b.players.push_back(e);
    }
    for (int i = 0; i < 48; i++) {
        Entry e;
        e.uid = uint16_t(500 + i), e.unit = uint16_t(100 + i);
        e.group[kIndexRivals] = int16_t(i / 16);
        e.name = "rival" + std::to_string(i);
        b.players.push_back(e);
    }
    return b;
}
Facts facts(const Book& b) {
    Facts f;
    f.known.assign(b.players.size(), 1), f.fresh.assign(b.players.size(), 0);
    f.open[kIndexClub] = {1, 1, 1}, f.open[kIndexRivals] = {1, 1, 0};
    return f;
}

void lists() {
    const Book b = book();
    Facts f = facts(b);
    Page p;
    CHECK(list_of(p, b, f).size() == 30);
    int seen = 0, all = 0;
    count(p, b, f, seen, all);
    CHECK(seen == 30 && all == 30);
    CHECK(open_tab(p, f, kIndexPlaces).sound == list::kSoundNo && p.tab == kIndexClub);
    CHECK(open_tab(p, f, kIndexRivals).sound == list::kSoundMove);
    CHECK(list_of(p, b, f).size() == 16 && list_of(p, b, f)[0] == 30);  // one team at a time
    count(p, b, f, seen, all);
    CHECK(all == 48);  // the teams not met yet count
}

void cursor() {
    const Book b = book();
    const Facts f = facts(b);
    Page p;
    keep_in_range(p, b, f);
    CHECK(press(p, b, f, kRight, 0).sound == list::kSoundMove && p.line == 1);
    CHECK(press(p, b, f, 0, kDown).sound == list::kSoundMove && p.line == 12);
    keep_in_range(p, b, f);
    CHECK(p.group == 1);
    press(p, b, f, kDown, 0);
    CHECK(p.line == 23);
    CHECK(press(p, b, f, kDown, 0).sound == 0 && p.line == 23);  // the end
    p.line = 21;  // the row above the last one, longer than it
    CHECK(press(p, b, f, kDown, 0).sound == list::kSoundMove && p.line == 29);
    p.line = 11;
    press(p, b, f, kLeft, 0);
    CHECK(mode_of(p) == IndexMode::Groups);
    keep_in_range(p, b, f);
    CHECK(press(p, b, f, kDown, 0).sound == list::kSoundMove && p.line == 20 && p.group == 2);
    CHECK(press(p, b, f, kDown, 0).sound == 0);
    press(p, b, f, kRight, 0);
    CHECK(mode_of(p) == IndexMode::Grid && p.line == 20);
    CHECK(press(p, b, f, kB, 0).leave);
}

void opening() {  // on the first player known, not on a "?"
    const Book b = book();
    Facts f = facts(b);
    Page p;
    std::fill(f.known.begin(), f.known.end(), uint8_t(0));
    to_first_known(p, b, f);
    CHECK(p.line == 0);  // nobody: the first line
    const std::vector<int16_t> shown = list_of(p, b, f);
    f.known[size_t(shown.back())] = 1;
    to_first_known(p, b, f);
    CHECK(chosen(p, list_of(p, b, f)) == shown.back());
}

void teams() {
    const Book b = book();
    const Facts f = facts(b);
    Page p;
    CHECK(press(p, b, f, kR, 0).sound == list::kSoundMove && p.tab == kIndexRivals);
    p.line = 10;
    CHECK(press(p, b, f, kDown, 0).sound == list::kSoundMove && p.group == 1 && p.line == 2);
    CHECK(press(p, b, f, kUp, 0).sound == list::kSoundMove && p.group == 0 && p.line == 10);
    p.group = 1, p.line = 10;
    CHECK(press(p, b, f, kDown, 0).sound == 0 && p.group == 1 && p.line == 10);  // the third is not known yet
    CHECK(click(p, b, f, kIndexGroup + 2).sound == list::kSoundNo && p.group == 1);
    CHECK(click(p, b, f, kIndexGroup).sound == list::kSoundMove && p.group == 0 && p.line == 0);
    CHECK(press(p, b, f, kL, 0).sound == list::kSoundMove && p.tab == kIndexClub);  // over the tab this game does not have
}

void many_groups() {  // more than the column shows
    Book b;
    Facts f;
    b.groups[kIndexRivals] = 20;
    for (int i = 0; i < 20; i++) {
        Entry e;
        e.group[kIndexRivals] = int16_t(i);
        b.players.push_back(e);
    }
    f.known.assign(20, 1), f.fresh.assign(20, 0);
    f.open[kIndexClub] = {1}, f.open[kIndexRivals].assign(20, 1);
    b.groups[kIndexClub] = 1;
    Page p;
    p.tab = kIndexRivals;
    for (int last = kIndexGroupsShown - 1; last < 20; last++) {  // the last one seen, again and again
        click(p, b, f, kIndexGroup + last);
        keep_in_range(p, b, f);
        CHECK(p.group == last && p.group_scroll == std::min(last - kIndexGroupsShown + 2, 20 - kIndexGroupsShown));
    }
}

void new_only() {
    const Book b = book();
    Facts f = facts(b);
    Page p;
    CHECK(press(p, b, f, kY, 0).sound == list::kSoundNo && !p.only_new);
    f.fresh[5] = f.fresh[25] = f.fresh[40] = 1;
    CHECK(press(p, b, f, kY, 0).sound == list::kSoundOk && list_of(p, b, f).size() == 2);
    f.fresh[5] = 0;  // looked at: still there
    CHECK(list_of(p, b, f).size() == 2);
    open_tab(p, f, kIndexRivals);
    CHECK(list_of(p, b, f).size() == 1);
    CHECK(!press(p, b, f, kB, 0).leave && !p.only_new);
}

void search() {
    const Book b = book();
    Facts f = facts(b);
    Page p;
    CHECK(click(p, b, f, kTeamType + 'c').sound == 0 && !p.search[0]);  // not open
    click(p, b, f, kTeamSearch);
    for (const char c : {'C', 'L', 'U', 'B', ' ', 'f'}) click(p, b, f, kTeamType + c);
    CHECK(list_of(p, b, f) == std::vector<int16_t>{5});
    f.known[5] = 0;
    CHECK(list_of(p, b, f).empty());  // nothing is said of who was not met
    click(p, b, f, kTeamSearchClear);
    for (const char c : {'w', 'h', 'o'}) click(p, b, f, kTeamType + c);
    CHECK(list_of(p, b, f).size() == 29);  // the full name too, as the sheet shows it
    std::fill(f.known.begin(), f.known.end(), uint8_t(0));
    f.known[7] = 1;
    CHECK(list_of(p, b, f) == std::vector<int16_t>{7});
    CHECK(!press(p, b, f, kB, 0).leave && mode_of(p) == IndexMode::Grid && p.search[0]);
    CHECK(!press(p, b, f, kB, 0).leave && !p.search[0]);
    CHECK(press(p, b, f, kB, 0).leave);
}

void loaded() {  // whatever a savestate holds
    const Book b = book();
    const Facts f = facts(b);
    Page p;
    p.mode = 200, p.tab = 77, p.group = -5, p.line = 9999, p.scroll = -3, p.group_scroll = 99;
    keep_in_range(p, b, f);
    CHECK(p.mode == 0 && p.tab == 0 && p.line == 29 && p.scroll == 0 && p.group == 2 && p.group_scroll == 0);
    p.tab = kIndexPlaces;
    keep_in_range(p, b, f);
    CHECK(p.tab == 0);
    const Book none;
    Facts nothing;
    Page q;
    keep_in_range(q, none, nothing);
    CHECK(press(q, none, nothing, kDown, 0).sound == 0 && chosen(q, list_of(q, none, nothing)) == -1);
}

}  // namespace

int main() {
    lists();
    cursor();
    opening();
    teams();
    many_groups();
    new_only();
    search();
    loaded();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
