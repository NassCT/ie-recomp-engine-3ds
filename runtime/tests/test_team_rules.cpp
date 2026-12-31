// The rules of the Players page (game/team_rules.h): places, swaps, the shirts' numbers, the reserve sorted and filtered,
// buttons and mouse, on a made-up team; then the two packings the page reads its pictures from (game/cartridge_files.h).
#include <cstdio>
#include <cstring>
#include <string>

#include <vector>

#include "game/cartridge_files.h"
#include "game/formations.h"
#include "game/team_rules.h"

using namespace game;
using namespace game::team;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Info info(uint32_t uid) {  // 17 "Zoé", 18 "amy", 19 "Bob"...; the positions and the elements go round
    static const char* const kNames[] = {"Zo\xC3\xA9", "amy", "Bob", "J. Doe"};
    const std::string name = uid >= 17 && uid < 21 ? kNames[uid - 17] : "x" + std::to_string(uid);
    return {uint8_t(1 + uid % 4), uint8_t(1 + uid / 4 % 4), int(uid), int(200 - uid), plain(name), plain("Full " + name)};
}

Formation four_four_two() {
    return {"4-4-2", {1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4}, {80, 32, 64, 96, 128, 32, 64, 128, 96, 96, 64}, {160, 120, 136, 136, 120, 80, 96, 80, 96, 64, 64}};
}

Page team_of(int players, int reserve) {
    uint16_t uids[kPlaces] = {};
    for (int i = 0; i < players + reserve; i++) uids[i] = uint16_t(i + 1);
    const uint16_t walkers[4] = {1, 3, 0, 0};
    Page p;
    lay_out(p, uids, players, players + reserve, walkers, 2);
    for (int i = 0; i < kTeamSize; i++) p.at[i].spot = p.at[i].uid && i < 11 ? uint8_t(i + 1) : uint8_t(0);
    p.at[0].walking = p.at[1].walking = 1, p.at[0].walk = 1, p.at[1].walk = 2;
    const auto spots = lay_pitch(four_four_two(), kArrowBox);
    for (size_t i = 0; i < spots.size(); i++) p.role[i] = spots[i].role, p.spot_x[i] = int16_t(spots[i].x), p.spot_y[i] = int16_t(spots[i].y);
    for (Player& who : p.at) who.stats[0] = int16_t(who.uid % 3), who.stats[1] = int16_t(who.uid);
    arrange(p, info);
    return p;
}

int first(const Page& p, int i = 0) { return p.at[p.order[i]].uid; }

int main() {
    {  // the walkers first, the reserve after the 16 places
        const Page p = team_of(5, 3);
        CHECK(p.at[0].uid == 1 && p.at[1].uid == 3 && p.at[2].uid == 2 && p.at[4].uid == 5 && !p.at[5].uid);
        CHECK(p.at[16].uid == 6 && p.at[18].uid == 8 && !p.at[19].uid && p.gaps == 11 && p.count == 8 && p.shown == 3);
        const Page full = team_of(16, 4);
        CHECK(full.at[15].uid == 16 && full.at[16].uid == 17 && full.gaps == 0);
    }
    {  // the swap: what goes with the player, what stays with the place
        Page p = team_of(16, 4);
        swap(p.at[2], p.at[3]);  // two of the match's team
        CHECK(p.at[2].uid == 4 && p.at[2].spot == 4 && p.at[3].uid == 2 && p.at[3].spot == 3);
        swap(p.at[4], p.at[16]);  // one from the reserve takes the spot
        CHECK(p.at[4].uid == 17 && p.at[4].spot == 5 && p.at[16].uid == 5 && !p.at[16].spot);
        swap(p.at[0], p.at[5]);  // one who walks and one who does not
        CHECK(p.at[0].uid == 6 && p.at[0].walking && p.at[0].walk == 1 && p.at[0].spot == 6);
        CHECK(p.at[5].uid == 1 && !p.at[5].walking && !p.at[5].walk && p.at[5].spot == 1);
        swap(p.at[1], p.at[17]);
        CHECK(p.at[1].uid == 18 && p.at[1].walking && p.at[1].spot == 2 && !p.at[17].spot && !p.at[17].walking);
        swap(p.at[0], p.at[1]);  // two who walk
        CHECK(p.at[0].uid == 18 && p.at[0].walk == 2 && p.at[0].spot == 2);
    }
    {  // two of the team change their spots, whoever they are, and stay where they are in the list
        Page p = team_of(16, 4);
        p.at[0].flags = kNoMoveTeam | kStory, p.at[9].flags = kNoPick;
        CHECK(can_carry(p, 0) && can_swap(p, 0, 9) && !can_swap(p, 0, 0));
        p.place = 0;
        press(p, kA, 0, info);
        p.place = 9;
        CHECK(press(p, kA, 0, info).swapped && p.at[0].uid == 1 && p.at[0].spot == 10 && p.at[9].uid == 10 && p.at[9].spot == 1);
        CHECK(p.place == 0 && p.at[0].walk == 1 && slots(p)[0] == 9 && slots(p)[9] == 0);
        // one of the bench had no spot yet: the first free one, as the game does when it puts the team back
        CHECK(slots(p)[11] == 11 && slots(p)[15] == 15 && p.at[12].spot == 13);
        p.place = 12, confirm(p, info), p.place = 3;
        CHECK(confirm(p, info).swapped && p.at[12].spot == 4 && p.at[3].spot == 13 && p.at[11].spot == 12 && p.at[15].spot == 16);
        Page few = team_of(12, 2);
        CHECK(slots(few)[11] == 11 && slots(few)[12] == 12 && slots(few)[15] == 15 && !can_swap(few, 3, 12) && can_swap(few, 16, 12));
    }
    {  // the list's order, as on the DS screen, and who walks with the hero
        Page p = team_of(16, 4);
        p.at[5].flags = kNoMoveTeam;
        p.place = 2, confirm(p, info);
        CHECK(click(p, kTeamOrder + 3, info).swapped && p.at[2].uid == 4 && p.at[2].spot == 4 && p.at[3].uid == 2 && p.at[3].spot == 3);
        confirm(p, info);
        CHECK(click(p, kTeamOrder + 5, info).sound == Sound::No && mode_of(p) == TeamMode::CannotMove && p.at[5].uid == 6);
        confirm(p, info);
        p.place = 0;
        CHECK(!can_walk(p));  // does already
        p.place = 5;
        CHECK(!can_walk(p));
        p.place = 17;
        CHECK(!can_walk(p));
        p.at[0].flags = kNoMoveTeam;
        p.place = 7;
        CHECK(can_walk(p) && !can_replace(p, 0) && can_replace(p, 1) && !can_replace(p, 2));
        press(p, kY, 0, info);
        p.option = kTeamWalk;
        press(p, kA, 0, info);
        CHECK(mode_of(p) == TeamMode::Walk && p.line == 1);
        press(p, 0, kDown, info);
        CHECK(p.line == 1);
        CHECK(click(p, kTeamWalker + 0, info).sound == Sound::No && click(p, kTeamWalker + 9, info).sound == Sound::None);
        press(p, kB, 0, info);
        CHECK(mode_of(p) == TeamMode::Options);
        press(p, kA, 0, info);
        CHECK(press(p, kA, 0, info).swapped && p.at[1].uid == 8 && p.at[1].walking && p.at[1].spot == 8 && p.at[7].uid == 3 && p.at[7].spot == 2);
        CHECK(mode_of(p) == TeamMode::List && p.place == 1);
    }
    {  // what is refused
        Page p = team_of(16, 4);
        p.at[2].flags = kNoMoveTeam, p.at[3].flags = kNoTeam, p.at[17].flags = kNoMoveReserve, p.at[4].flags = kStory;
        p.place = 2;
        CHECK(!can_leave(p, 2) && can_carry(p, 2) && can_carry(p, 3) && !can_carry(p, 17) && !can_carry(p, 60));
        CHECK(!can_swap(p, 3, 3));    // their own place
        CHECK(!can_swap(p, 3, 16));   // cannot leave the team
        CHECK(!can_swap(p, 16, 3) && !can_swap(p, 16, 2) && !can_swap(p, 5, 17));
        CHECK(!can_swap(p, 5, 60));   // a free place of the reserve
        CHECK(can_swap(p, 5, 16) && can_swap(p, 16, 5) && can_swap(p, 16, 18));
        Page r = team_of(12, 3);
        CHECK(!can_swap(r, 2, 13) && slots(r)[13] == 13 && can_swap(r, 17, 13));  // a free place of the team: only from the reserve
        r.place = 17;
        confirm(r, info);
        r.place = 13;
        CHECK(confirm(r, info).swapped && r.at[13].uid == 14 && !r.at[17].uid && r.shown == 2);
        p.place = 4;
        CHECK(!can_exclude(p));
        p.place = 5;
        CHECK(can_exclude(p));
        Page few = team_of(11, 0);
        few.mode = uint8_t(TeamMode::Options), few.option = kTeamExclude;
        confirm(few, info);
        CHECK(mode_of(few) == TeamMode::TooFew && back(few).leave == Leave::No && mode_of(few) == TeamMode::Options);
    }
    {  // the reserve sorted, filtered and searched: the places do not change
        Page p = team_of(16, 20);
        const Page before = p;
        choose_arrange(p, kTeamByName, info);
        CHECK(first(p) == 18 && first(p, 1) == 19 && first(p, 2) == 20 && first(p, 19) == 17 && p.shown == 20);
        choose_arrange(p, kTeamByName, info);  // again: the other way
        CHECK(p.reversed && first(p) == 17);
        choose_arrange(p, kTeamByLevel, info);  // equal ones keep the usual order, both ways
        CHECK(!p.reversed && first(p) == 17 && first(p, 1) == 20 && first(p, 19) == 36);
        choose_arrange(p, kTeamByLevel, info);
        CHECK(first(p) == 18 && first(p, 1) == 21);
        choose_arrange(p, kTeamByStat, info);
        CHECK(first(p) == 36);
        choose_arrange(p, kTeamByTp, info);
        CHECK(first(p) == 17);
        choose_arrange(p, kTeamArrangePosition + 1, info);
        CHECK(p.position == 2 && p.shown == 5 && first(p) == 17);
        choose_arrange(p, kTeamArrangeElement, info);
        CHECK(p.element == 1 && p.shown == 2);
        choose_arrange(p, kTeamArrangeElement, info);  // the same filter again: off
        CHECK(!p.element && p.shown == 5);
        choose_arrange(p, kTeamArrangeAll, info);
        CHECK(std::memcmp(p.order, before.order, sizeof p.order) == 0 && std::memcmp(p.at, before.at, sizeof p.at) == 0);
        CHECK(plain("\xC3\x89l\xC3\xA9onore d'Arc") == "eleonoredarc" && plain("O'Neil-X") == "oneilx" && plain("C\xC5\x93ur") == "coeur" && plain("\xE3\x82\xA2") == "\xE3\x82\xA2");
    }
    {  // the search: letters only while it is open, and a player carried stays carried
        Page p = team_of(16, 20);
        click(p, kTeamType + 'z', info);
        CHECK(!p.search[0]);
        confirm(p, info);
        CHECK(mode_of(p) == TeamMode::Carry);
        click(p, kTeamSearch, info);
        click(p, kTeamType + 'Z', info), click(p, kTeamType + 'o', info), click(p, kTeamType + 0xE9, info);
        CHECK(p.shown == 1 && first(p) == 17 && search_text(p) == "Zo\xC3\xA9" && carrying(p));
        click(p, kTeamErase, info), click(p, kTeamErase, info), click(p, kTeamErase, info), click(p, kTeamErase, info);
        CHECK(p.shown == 20 && !p.search[0]);
        for (int i = 0; i < 40; i++) click(p, kTeamType + 'x', info);
        CHECK(p.search[kTeamSearchMost - 1] == 'x' && !p.shown);
        click(p, kTeamSearchClear, info);
        click(p, kTeamType + 'b', info);
        press(p, kB, 0, info);
        CHECK(mode_of(p) == TeamMode::Carry && p.carried == 0 && p.place == 0);
        click(p, kTeamSearch, info);
        click(p, kTeamSearchEnd, info);  // to the first one found
        CHECK(p.place == 18 && confirm(p, info).swapped && p.at[0].uid == 19 && p.at[18].uid == 1 && p.at[0].spot == 1);
        CHECK(!p.shown);  // the one who left is not called so
        click(p, kTeamSearch, info);
        CHECK(click(p, kTeamPick + 3, info).sound == Sound::Move && mode_of(p) == TeamMode::List && p.place == 3);  // the mouse elsewhere
    }
    {  // sorted, a swap: who comes takes their place in the sort
        Page p = team_of(16, 20);
        choose_arrange(p, kTeamByStat, info);
        p.place = 2, confirm(p, info), p.place = p.order[0];
        CHECK(confirm(p, info).swapped && p.at[2].uid == 36 && first(p) == 35 && first(p, 19) == 2);
        CHECK(p.place == 35 && p.scroll == 0);  // still the chosen one
    }
    {  // the mouse: a click chooses, a drag moves
        Page p = team_of(16, 20);
        CHECK(click(p, kTeamPick + 20, info).sound == Sound::Move && p.place == 20 && mode_of(p) == TeamMode::List);
        CHECK(click(p, kTeamDrag + 20, info).sound == Sound::Ok && p.dragged && p.carried == 20);
        click(p, kTeamOver + 4, info);
        CHECK(p.place == 4 && !p.swapped[1]);
        CHECK(click(p, kTeamDrop + 5, info).swapped && p.at[5].uid == 21 && p.at[20].uid == 6 && p.place == 5);
        p.at[6].flags = kNoTeam;
        click(p, kTeamDrag + 21, info);
        CHECK(!click(p, kTeamDrop + 6, info).swapped && mode_of(p) == TeamMode::List && p.place == 21 && p.at[6].uid == 7);
        click(p, kTeamDrag + 21, info);
        CHECK(click(p, kTeamLetGo, info).sound == Sound::Back && p.place == 21);
        p.at[7].flags = kNoMoveTeam;
        click(p, kTeamDrag + 22, info);
        CHECK(!click(p, kTeamDrop + 7, info).swapped && mode_of(p) == TeamMode::CannotMove && !click(p, kTeamDrop + 8, info).swapped);
        click(p, kTeamOk, info);
        const Page same = p;
        for (const int area : {kTeamPick + 100, kTeamPick + 200, kTeamDrop + 3, kTeamOver + 3, int(kTeamYes), int(kTeamOption), int(kTeamLetGo), 0, 5})
            CHECK(click(p, area, info).leave == Leave::No && std::memcmp(&p, &same, sizeof p) == 0);
        click(p, kTeamMenu + 9, info);
        CHECK(mode_of(p) == TeamMode::Options && p.place == 9 && click(p, kTeamOption + int(kTeamTechniques), info).leave == Leave::Techniques);
        click(p, kTeamOption + int(kTeamExclude), info);
        CHECK(mode_of(p) == TeamMode::Confirm && click(p, kTeamNo, info).sound == Sound::Back);
        click(p, kTeamMenu + 9, info), click(p, kTeamOption + int(kTeamExclude), info);
        CHECK(click(p, kTeamYes, info).leave == Leave::Excluded);
    }
    {  // the buttons: over the pitch by where the players are, the bench, then the reserve, which scrolls
        Page p = team_of(16, 100);
        CHECK(p.place == 0);
        press(p, kLeft, 0, info);
        CHECK(p.place == 0);  // nobody behind the goalkeeper
        for (int i = 0; i < 3; i++) press(p, kRight, 0, info);
        CHECK(p.role[p.at[p.place].spot - 1] == 4);
        press(p, kRight, 0, info);
        CHECK(p.place >= 11 && p.place < 16);
        for (int i = 0; i < 6 && p.place < 16; i++) press(p, 0, kDown, info);
        CHECK(p.place == 16 + 15);  // the reserve's column under the bench
        press(p, kDown, 0, info), press(p, kDown, 0, info), press(p, kDown, 0, info);
        CHECK(p.place == 16 + 63 && p.scroll == 1);
        press(p, kRight, 0, info);
        CHECK(p.place == 16 + 64 && p.scroll == 2);
        for (int i = 0; i < 9; i++) press(p, kDown, 0, info);
        CHECK(p.place == 16 + 96 && p.scroll == 4);  // no further
        press(p, kLeft, 0, info), press(p, kDown, 0, info);
        CHECK(p.place == 16 + 99);
        for (int i = 0; i < 7; i++) press(p, kUp, 0, info);
        CHECK(p.place < 11 && p.scroll == 0);
        press(p, kR, 0, info), press(p, kR, 0, info);
        CHECK(p.place == 16 + 48 && p.scroll == 3);
        press(p, kL, 0, info), press(p, kL, 0, info);
        CHECK(p.place == 0 && p.scroll == 0);
        // Everybody can be reached from the goalkeeper with the arrows alone.
        bool seen[kPlaces] = {true};
        int found = 1;
        for (bool more = true; more;) {
            more = false;
            for (int from = 0; from < kPlaces; from++) {
                if (!seen[from]) continue;
                for (const uint16_t key : {kUp, kDown, kLeft, kRight}) {
                    p.place = uint8_t(from), p.scroll = 0;
                    show_place(p);
                    press(p, key, 0, info);
                    if (!seen[p.place]) seen[p.place] = more = true, found++;
                }
            }
        }
        CHECK(found == 116);
        p.place = 16 + 99, show_place(p);
        click(p, kTeamNext, info), click(p, kTeamPrevious, info), click(p, kTeamPrevious, info);
        CHECK(p.scroll == 2 && p.place == 16 + 99);  // the wheel leaves the chosen one alone
        click(p, kTeamScroll + 99, info);
        CHECK(p.scroll == 4);
        press(p, kX, 0, info);
        CHECK(mode_of(p) == TeamMode::Arrange && p.line == 0);
        for (int i = 0; i < 3; i++) press(p, kRight, 0, info);
        for (int i = 0; i < 3; i++) press(p, kDown, 0, info);
        CHECK(p.line == 13);  // the last line of the sorts is shorter
        press(p, kDown, 0, info);
        CHECK(p.line == kTeamArrangePosition + 1);
        press(p, kA, 0, info);
        CHECK(p.position == 2 && mode_of(p) == TeamMode::Arrange && p.scroll == 0);
        press(p, kUp | kB, 0, info);
        CHECK(mode_of(p) == TeamMode::List);
        CHECK(back(p).leave == Leave::Menu);
    }
    for (const uint8_t look : {1, 2}) {  // the page of the themes: the team in a list, the reserve beside it
        Page p = team_of(16, 100);
        p.look = look;
        arrange(p, info);
        CHECK(rows(p) == 100 && last_scroll(p) == 100 - grid(p).rows);
        p.place = p.scroll = 0;
        press(p, kLeft, 0, info), press(p, kUp, 0, info);
        CHECK(position_of(p, p.place) == 0);  // nobody that way
        for (int i = 0; i < grid(p).across; i++) press(p, kRight, 0, info);
        CHECK(p.place == 16);  // the reserve, at the same height
        for (int i = 0; i < grid(p).rows; i++) press(p, kDown, 0, info);
        CHECK(p.place == 16 + grid(p).rows && p.scroll == 1);
        press(p, kLeft, 0, info);
        CHECK(position_of(p, p.place) == kTeamSize - 1);  // the last of the team
        press(p, kR, 0, info), press(p, kR, 0, info);
        CHECK(p.place == 16 + 1 + grid(p).rows && p.scroll == 1 + grid(p).rows);
        bool seen[kPlaces] = {true};
        int found = 1;
        for (bool more = true; more;) {
            more = false;
            for (int from = 0; from < kPlaces; from++) {
                if (!seen[from]) continue;
                for (const uint16_t key : {kUp, kDown, kLeft, kRight}) {
                    p.place = uint8_t(from), p.scroll = 0;
                    show_place(p);
                    press(p, key, 0, info);
                    if (!seen[p.place]) seen[p.place] = more = true, found++;
                }
            }
        }
        CHECK(found == 116);
    }
    {  // the shirts' numbers: two players swap theirs, a free one is only taken
        Page p = team_of(16, 4);
        for (int i = 0; i < kTeamSize; i++) p.at[i].number = uint8_t(i + 1);
        p.place = 17;
        press(p, kY, 0, info);
        CHECK(click(p, kTeamOption + int(kTeamNumber), info).sound == Sound::No && mode_of(p) == TeamMode::Options);  // in the reserve: none
        press(p, kB, 0, info);
        p.place = 2;
        press(p, kY, 0, info), click(p, kTeamOption + int(kTeamNumber), info);
        CHECK(mode_of(p) == TeamMode::Number && p.line == 2);
        press(p, 0, kLeft, info), press(p, 0, kUp, info), press(p, 0, kUp, info);
        CHECK(p.line == 11);
        CHECK(press(p, kA, 0, info).sound == Sound::Ok && p.at[2].number == 12 && p.at[11].number == 3 && mode_of(p) == TeamMode::List);
        press(p, kY, 0, info), click(p, kTeamOption + int(kTeamNumber), info);
        click(p, kTeamWear + 19, info);
        CHECK(p.at[2].number == 20 && p.at[11].number == 3);
        CHECK(click(p, kTeamWear + 4, info).sound == Sound::None && p.at[2].number == 20);  // the list is closed
    }
    {  // who comes into the team: their number if nobody wears it, else the lowest free one
        Page p = team_of(16, 4);
        for (int i = 0; i < kTeamSize; i++) p.at[i].number = uint8_t(i + 1);
        p.at[5].number = 0;
        CHECK(number_for(p, 5) == 6);
        p.at[5].number = 19;
        CHECK(number_for(p, 5) == 19);
        p.at[5].number = 3, p.at[7].number = 20;
        CHECK(number_for(p, 5) == 6);
        p.at[7].number = 2, p.at[1].number = 6;
        CHECK(number_for(p, 5) == 8);
        p.at[5].number = 21;
        CHECK(number_for(p, 5) == 8);
    }
    {  // a spot of the pitch that nobody has, after an exclusion: from the bench, from the reserve
        Page p = team_of(16, 4);
        for (int i = kEleven; i < kTeamSize; i++) p.at[i].spot = uint8_t(i + 1);
        p.at[4] = {};
        for (int bench = 0; bench < 2; bench++) {
            Page q = p;
            const int empty = slots(q)[4];
            CHECK(empty == 4 && !q.at[empty].uid);
            q.place = bench ? 12 : 18;
            CHECK(confirm(q, info).sound == Sound::Ok);
            const uint16_t uid = q.at[q.carried].uid;
            q.place = uint8_t(empty);
            CHECK(confirm(q, info).swapped && lineup_of(q)[4] == uid && team_size(q) == (bench ? 15 : 16));
            Page r = p;  // the best team fills it, and "as it was" frees it again
            const Lineup hole = lineup_of(p);
            Lineup none[3] = {};
            use_lineup(r, kTeamBalanced, none, info);
            CHECK(lineup_of(r)[4] && !lineup_of(p)[4]);
            use_lineup(r, kTeamUndo, none, info);
            CHECK(!lineup_of(r)[4] && std::equal(hole.begin(), hole.begin() + kEleven, lineup_of(r).begin()));
            q.place = q.carried = 0;
            press(q, kA, 0, info);
            CHECK(press(q, kA, 0, info).sound == Sound::Back && mode_of(q) == TeamMode::List);  // put back where it was
        }
    }
    {  // the line-ups
        Page p = team_of(16, 20);
        for (int i = 0; i < kPlaces; i++)
            if (p.at[i].uid)
                for (int k = 1; k < 8; k++) p.at[i].stats[k] = int16_t(20 + (i * 7 + k * 5) % 40);
        p.at[3].captain = 1, p.at[6].flags = kNoMoveTeam;
        const Lineup before = lineup_of(p);
        const auto strength = [&](const Page& q, int kind) {
            float sum = 0;
            for (int i = 0; i < kEleven; i++) sum += fitness(q.at[slots(q)[size_t(i)]], info(q.at[slots(q)[size_t(i)]].uid).position, q.role[i], kind);
            return sum;
        };
        Lineup kept[3] = {};
        CHECK(press(p, kSelect, 0, info).sound == Sound::Ok && mode_of(p) == TeamMode::Lineups && p.line == 0);
        for (int kind = 0; kind < 3; kind++) {
            Page q = p;
            const Result r = click(q, kTeamLineup + kind, info);
            CHECK(r.use == kind && use_lineup(q, r.use, kept, info).all && mode_of(q) == TeamMode::List);
            CHECK(strength(q, kind) > strength(p, kind));
            const Lineup now = lineup_of(q);
            CHECK(std::find(now.begin(), now.begin() + kEleven, p.at[3].uid) != now.begin() + kEleven);  // the captain
            CHECK(std::find(now.begin(), now.end(), p.at[6].uid) != now.end());  // the story keeps this one in the team
            std::vector<uint16_t> a, b;
            for (const Player& who : p.at) a.push_back(who.uid);
            for (const Player& who : q.at) b.push_back(who.uid);
            std::sort(a.begin(), a.end()), std::sort(b.begin(), b.end());
            CHECK(a == b);  // nobody lost, nobody twice
            Page again = q;
            CHECK(!use_lineup(again, kind, kept, info).all);  // nothing left to win
            CHECK(use_lineup(q, kTeamUndo, kept, info).all && lineup_of(q) == before);
        }
        press(p, 0, kRight, info), press(p, 0, kDown, info);
        CHECK(p.line == kTeamKept + 1 && press(p, kX, 0, info).keep == 1);
        kept[1] = before, kept[2] = before, kept[2][5] = 999;
        press(p, 0, kLeft, info), press(p, 0, kDown, info), press(p, 0, kDown, info);
        CHECK(p.line == kTeamUndo && click(p, kTeamLineupOver + 5, info).sound == Sound::None && p.line == 5);
        Page q = p;
        best_team(q, kTeamAttacking, info);
        Page r = q;
        CHECK(try_lineup(q, kTeamKept + 1, kept, info) == 0 && lineup_of(q) == before);
        CHECK(try_lineup(r, kTeamKept + 2, kept, info) == 1);
        CHECK(press(p, kB, 0, info).sound == Sound::Back && mode_of(p) == TeamMode::List);
    }
    {  // the formations: read from a record made up here, laid out without a plate over another
        uint8_t record[kFormationRecord] = {}, drawing[kFormationDrawing] = {};
        const uint8_t name[] = {0x82, 0x54, 0x81, 0x7C, 0x82, 0x53, 0x81, 0x7C, 0x82, 0x50};
        std::memcpy(record + 5, name, sizeof name);
        const uint8_t roles[kEleven] = {1, 2, 2, 6, 5, 2, 8, 3, 8, 3, 4};
        for (int i = 0; i < kEleven; i++) record[0x40 + 136 * i] = roles[i], drawing[2 * i] = uint8_t(32 + 9 * i), drawing[2 * i + 1] = uint8_t(160 - 8 * i);
        const auto f = read_formation(record, sizeof record, drawing, sizeof drawing);
        CHECK(f && f->name == "5-4-1" && f->role[3] == 2 && f->role[4] == 2 && f->role[6] == 3 && f->x[2] == 50 && f->y[1] == 152);
        record[0x40 + 136 * 4] = 0;
        CHECK(!read_formation(record, sizeof record, drawing, sizeof drawing) && !read_formation(record, 100, drawing, sizeof drawing));
        for (const Formation& shape : {*f, four_four_two()}) {
            const auto spots = lay_pitch(shape, kArrowBox);
            for (int a = 0; a < kEleven; a++) {
                const PitchSpot& s = spots[size_t(a)];
                CHECK(s.x >= kArrowBox.left && s.x <= kArrowBox.right && s.y >= kArrowBox.top && s.y <= kArrowBox.bottom);
                for (int b = 0; b < a; b++)
                    CHECK(std::fabs(s.x - spots[size_t(b)].x) > kArrowBox.wide - 2 || std::fabs(s.y - spots[size_t(b)].y) > kArrowBox.high - 2);
            }
        }
        const int16_t kicker[7] = {90, 10, 10, 10, 10, 10, 10}, guard[7] = {10, 10, 10, 90, 10, 10, 10};
        CHECK(rating(kicker, 4) > rating(guard, 4) && rating(guard, 2) > rating(kicker, 2) && rating(guard, 0) == 0);
    }
    {  // a page out of a spoilt savestate
        Page p = team_of(16, 20);
        for (uint8_t* n = &p.mode; n < reinterpret_cast<uint8_t*>(p.start); n++) *n = 0xFF;
        std::memset(p.order, 0xFF, sizeof p.order);
        keep_in_range(p);
        CHECK(p.place < kPlaces && p.carried < kPlaces && p.shown <= kReserve && p.line < kTeamArranges && p.order[0] < kPlaces);
        for (int i = 0; i < 200; i++) press(p, uint16_t(1 << i % 12), 0, info);
    }
    {  // nothing in the reserve, nothing found
        Page p = team_of(5, 0);
        for (const uint16_t key : {kDown, kDown, kUp, kLeft, kRight, kR, kL, kY, kB, kX, kDown, kA, kB}) press(p, uint16_t(key), 0, info);
        CHECK(p.place < kTeamSize);
        p.place = 9;
        CHECK(confirm(p, info).sound == Sound::No && options(p).sound == Sound::No && mode_of(p) == TeamMode::List);
        Page q = team_of(16, 3);
        q.place = 17;
        choose_arrange(q, kTeamArrangeElement, info), choose_arrange(q, kTeamArrangePosition, info);
        CHECK(!q.shown && position_of(q, 17) < 0);
        press(q, kDown, 0, info);
        CHECK(q.place == 0);
    }
    {  // a pack of files: an offset and a size for each entry, or one size for all
        std::vector<uint8_t> head(0x30 + 24), data = {10, 11, 12, 13, 14, 15};
        const auto put = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; i++) head[at + size_t(i)] = uint8_t(v >> 8 * i); };
        head[0x16] = 2;
        put(0x30, 7), put(0x34, 0), put(0x38, 2), put(0x3C, 300), put(0x40, 2), put(0x44, 4);
        CHECK(packed_entry(head, data, 7) == std::vector<uint8_t>({10, 11}) && packed_entry(head, data, 300).size() == 4);
        CHECK(packed_entry(head, data, 8).empty() && packed_entry({}, data, 7).empty());
        put(0x44, 5);
        CHECK(packed_entry(head, data, 300).empty());  // past the end
        head[0x12] = 3, put(0x1C, 3), put(0x30, 1), put(0x34, 2);
        CHECK(packed_entry(head, data, 2) == std::vector<uint8_t>({13, 14, 15}));
        head[0x16] = 200;
        CHECK(packed_entry(head, data, 2).empty());  // more entries than the file has
    }
    {  // the DS's compression: three bytes, then nine again from three back; and damaged ones
        const std::vector<uint8_t> packed = {0x10, 12, 0, 0, 0x10, 'a', 'b', 'c', 0x60, 0x02};
        const std::vector<uint8_t> out = unpack_lz10(packed);
        CHECK(std::string(out.begin(), out.end()) == "abcabcabcabc");
        for (size_t n = 0; n < packed.size(); n++) CHECK(unpack_lz10({packed.begin(), packed.begin() + ptrdiff_t(n)}).empty());
        CHECK(unpack_lz10({0x10, 12, 0, 0, 0x80, 0x60, 0x02}).empty());  // from before the start
    }
    {  // the archive's: three bytes, nine again from the ring, then three it never had
        const std::vector<uint8_t> packed = {'S', 'S', 'Z', 'L', 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, 0x07, 'a', 'b', 'c', 0xEE, 0xF6, 0x00, 0x00};
        const std::vector<uint8_t> out = unpack_sszl(packed);
        CHECK(std::string(out.begin(), out.end()) == std::string("abcabcabcabc\0\0\0", 15));
        for (size_t n = 0; n < packed.size(); n++) CHECK(unpack_sszl({packed.begin(), packed.begin() + ptrdiff_t(n)}).empty());
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
