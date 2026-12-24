// The rules of the Items page (game/items_rules.h): who can take what, the order of the players, the buttons and
// the mouse, on a made-up bag and team.
#include <cstdio>

#include "game/items_rules.h"

using namespace game;
using namespace game::items;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Facts bag() {
    Facts f;
    f.lines[0] = {1, kDrink, 2, 25, 1};
    f.lines[1] = {12, kFood, 1, 60, 1};
    f.lines[2] = {21, kMeal, 1, 999, 0};
    f.count = 3;
    f.team[0] = {10, 80, 80, 10, 50};  // FP full
    f.team[1] = {11, 40, 80, 50, 50};  // TP full
    f.team[2] = {12, 10, 80, 25, 50};
    f.team[3] = {13, 70, 80, 50, 50};
    return f;
}

Page open(const Facts& f) {
    Page p;
    keep_in_range(p, f);
    return p;
}

int first(const Page& p, const Facts& f, int i = 0) { return f.team[p.order[i]].uid; }

int main() {
    const Facts f = bag();
    {  // what is given: the gauges of the kind, never over them
        CHECK(gain_fp(f.lines[0], f.team[2]) == 25 && gain_fp(f.lines[0], f.team[3]) == 10 && !gain_tp(f.lines[0], f.team[2]));
        CHECK(gain_tp(f.lines[1], f.team[0]) == 40 && !gain_fp(f.lines[1], f.team[1]));
        CHECK(!can_give(f.lines[0], f.team[0]) && can_give(f.lines[1], f.team[0]) && !can_give(f.lines[1], f.team[1]));
        CHECK(can_give(f.lines[2], f.team[0]) && gain_fp(f.lines[2], f.team[2]) == 70 && gain_tp(f.lines[2], f.team[2]) == 25);
        CHECK(!can_give(f.lines[0], f.team[9]));  // nobody
        CHECK(can_discard(f.lines[0]) && !can_discard(f.lines[2]));
        CHECK(tab_of(kMeal) == kItemsToUse && tab_of(12) == kItemsKept && tab_of(kTicket) == kItemsKept && tab_of(22) == -1 && tab_of(0) == -1);
    }
    {  // the most tired first, those who cannot take it after them, the free places last
        Page p = open(f);
        CHECK(first(p, f, 0) == 12 && first(p, f, 1) == 11 && first(p, f, 2) == 13 && first(p, f, 3) == 10 && first(p, f, 4) == 0);
        CHECK(press(p, f, kDown, 0).sound == kSoundMove && p.line == 1);
        keep_in_range(p, f);
        CHECK(first(p, f, 0) == 10 && first(p, f, 1) == 12);  // for the food
        CHECK(people(f) == 4);
    }
    {  // A, then A: to the first of them. The order stays while the item does
        Page p = open(f);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == ItemsMode::Who);
        Result r = press(p, f, kA, 0);
        CHECK(r.give == 1 && r.to == 12 && r.sound == kSoundUse);
        Facts after = f;
        after.lines[0].count = 1, after.team[2].fp = 80;
        keep_in_range(p, after);
        CHECK(first(p, after, 0) == 12 && mode_of(p) == ItemsMode::Who && !press(p, after, kA, 0).give);
        CHECK(press(p, after, kRight, 0).sound == kSoundMove && press(p, after, kA, 0).to == 11);
        after.lines[0] = after.lines[1], after.lines[1] = after.lines[2], after.count = 2;  // the last one was given
        keep_in_range(p, after);
        CHECK(mode_of(p) == ItemsMode::List && p.line == 0 && p.item == 12);
        CHECK(press(p, after, kB, 0).leave == Leave::Back);
    }
    {  // the arrows among the players: two columns, back to the bag on the left
        Page p = open(f);
        press(p, f, kRight, 0);
        CHECK(mode_of(p) == ItemsMode::Who && !press(p, f, 0, kLeft).sound && mode_of(p) == ItemsMode::Who);  // held: stays
        press(p, f, kDown, 0);
        CHECK(p.player == 2 && !press(p, f, kDown, 0).sound && p.player == 2);
        press(p, f, kRight, 0);
        CHECK(p.player == 3 && !press(p, f, kRight, 0).sound);
        press(p, f, kLeft, 0), press(p, f, kLeft, 0);
        CHECK(mode_of(p) == ItemsMode::List);
    }
    {  // the list goes round when pressed, stops when held; it scrolls with the chosen line
        Page p = open(f);
        CHECK(press(p, f, kUp, 0).sound && p.line == 2);
        press(p, f, 0, kDown);
        CHECK(p.line == 2);
        Facts many;
        many.count = 30;
        for (int i = 0; i < 30; i++) many.lines[i] = {uint16_t(i + 1), kDrink, 1, 25, 1};
        for (int i = 0; i < 15; i++) press(p, many, 0, kDown);
        keep_in_range(p, many);
        CHECK(p.line == 17 && p.scroll == 17 - kItemsLines + 1);
        keep_in_range(p, f);
        CHECK(p.line == 2 && p.scroll == 0);
    }
    {  // throwing away: only what has a price, after a question that opens on No
        Page p = open(f);
        press(p, f, kY, 0);
        CHECK(mode_of(p) == ItemsMode::Options);
        press(p, f, kA, 0);
        CHECK(mode_of(p) == ItemsMode::Discard && !press(p, f, kA, 0).discard && mode_of(p) == ItemsMode::List);
        press(p, f, kY, 0), press(p, f, kA, 0), press(p, f, kLeft, 0);
        CHECK(press(p, f, kA, 0).discard == 1);
        CHECK(click(p, f, kItemsMenu + 2).sound == kSoundOk);
        keep_in_range(p, f);
        CHECK(press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == ItemsMode::Options);
        CHECK(click(p, f, kItemsOption + 3).leave == Leave::Formation);
        CHECK(!click(p, f, kItemsYes).discard);
    }
    {  // the mouse: a line, then a player; nothing on a free place, nor in the other tab
        Page p = open(f);
        CHECK(click(p, f, kItemsPick + 1).sound == kSoundMove && p.line == 1);
        keep_in_range(p, f);
        CHECK(click(p, f, kItemsGive + 1).to == 12);
        p.fresh = kGiftFrames;  // and the next of the same: at once; of the one that took its line: not in a hurry
        CHECK(click(p, f, kItemsGive + 1).to == 12);
        set(p, ItemsMode::List);
        CHECK(!click(p, f, kItemsGive + 1).give && mode_of(p) == ItemsMode::List);
        CHECK(click(p, f, kItemsPick + 1).sound == kSoundMove && click(p, f, kItemsGive + 1).to == 12);
        CHECK(!click(p, f, kItemsGive + 4).give && !click(p, f, kItemsPick + 3).sound);
        CHECK(press(p, f, kR, 0).sound == kSoundOk && p.tab == kItemsKept && p.line == 0);
        Facts kept;
        kept.lines[0] = {81, 12, 1, 0, 0};
        kept.count = 1;
        kept.team[0] = f.team[2];
        keep_in_range(p, kept);
        CHECK(press(p, kept, kA, 0).sound == kSoundNo && !click(p, kept, kItemsGive).give && !press(p, kept, kRight, 0).sound);
        kept.lines[0].kind = kTicket;  // a map: A, or the action of the last line
        CHECK(press(p, kept, kA, 0).use == 81 && click(p, kept, kItemsOk).use == 81 && mode_of(p) == ItemsMode::List);
        click(p, kept, kItemsTab + kItemsToUse);
        CHECK(p.tab == kItemsToUse && p.line == 1);  // where it was
    }
    {  // an empty bag, and what a savestate may hold
        Page p;
        p.mode = 200, p.tab = 9, p.line = -5, p.scroll = 300, p.player = 90, p.option = 77, p.sorted = 1;
        for (uint8_t& place : p.order) place = 255;
        const Facts none;
        keep_in_range(p, none);
        CHECK(p.line == 0 && p.scroll == 0 && p.player == 0 && p.option < kItemsOptions && mode_of(p) == ItemsMode::List);
        CHECK(press(p, none, kA, 0).sound == kSoundNo && !press(p, none, kDown, 0).sound && !press(p, none, kA, 0).give);
        press(p, none, kY, 0);
        keep_in_range(p, none);
        CHECK(press(p, none, kA, 0).sound == kSoundNo);
    }
    {  // the whole team at once: what fits first, the meals after, "all" when nothing smaller is left, never over what there is
        const auto count = [](const std::vector<Step>& plan, int item) { return std::count_if(plan.begin(), plan.end(), [&](const Step& s) { return s.item == item; }); };
        std::vector<Step> plan = heal_plan(f);
        CHECK(plan.size() == 4 && count(plan, 1) == 2 && count(plan, 12) == 1 && count(plan, 21) == 1);
        CHECK(plan[0].place == 2 && plan[0].item == 1);  // 10 FP out of 80: the most tired
        Facts g;
        g.lines[0] = {1, kDrink, 9, 25, 1}, g.lines[1] = {3, kDrink, 1, 999, 1}, g.count = 2;
        g.team[0] = {10, 20, 80, 50, 50}, g.team[1] = {11, 75, 80, 1, 50};  // nothing for the TP; 75 is enough
        plan = heal_plan(g);
        CHECK(plan.size() == 3 && count(plan, 1) == 3);  // 20, 45, 70, then 95: not the one that gives all
        g.lines[0].count = 1;
        plan = heal_plan(g);
        CHECK(plan.size() == 2 && count(plan, 3) == 1);
        Page p = open(f);
        CHECK(press(p, f, kX, 0).sound == kSoundOk && mode_of(p) == ItemsMode::Heal && p.yes);
        CHECK(!click(p, f, kItemsGive).give && !press(p, f, kY, 0).sound && !press(p, f, kL, 0).sound && mode_of(p) == ItemsMode::Heal);
        press(p, f, kRight, 0);
        CHECK(!press(p, f, kA, 0).heal && mode_of(p) == ItemsMode::List);
        press(p, f, kX, 0);
        CHECK(press(p, f, kA, 0).heal && mode_of(p) == ItemsMode::List);
        press(p, f, kX, 0);
        CHECK(click(p, f, kItemsYes).heal);
        Facts well = f;
        for (Player& who : well.team) who.fp = who.fp_max, who.tp = who.tp_max;
        CHECK(heal_plan(well).empty() && press(p, well, kX, 0).sound == kSoundNo && mode_of(p) == ItemsMode::List);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed ? 1 : 0;
}
