// The rules of a shop's page (game/shop_rules.h): how many can be bought or sold, the buttons and the mouse, on a
// made-up shop, bag and team.
#include <cstdio>

#include "game/shop_rules.h"

using namespace game;
using namespace game::shop;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Facts buying() {
    Facts f;
    f.money = 250;
    f.lines = {{1, 1, 3, 3, 10}, {2, 22, 1, 97, 20}, {3, 22, 0, 0, 300}, {4, 24, 99, 99, 1}};
    f.players[0] = 10, f.players[1] = 11, f.players[2] = 12;
    return f;
}

Page open(const Facts& f) {
    Page p;
    keep_in_range(p, f);
    return p;
}

int main() {
    const Facts f = buying();
    {  // by the points, and at most 99 with what is worn
        CHECK(most(f.lines[0], f) == 25 && most(f.lines[1], f) == 2 && most(f.lines[2], f) == 0 && most(f.lines[3], f) == 0);
        CHECK(why(f.lines[0], f) == ShopWhy::Fine && why(f.lines[2], f) == ShopWhy::Money && why(f.lines[3], f) == ShopWhy::Full);
        Facts sell = f;
        sell.selling = true;
        sell.lines[0].count = 99, sell.lines[0].price = 20000;
        CHECK(most(sell.lines[0], sell) == 49 && most(sell.lines[3], sell) == 99);
    }
    {  // one by one it turns, by ten it stops
        Page p = open(f);
        CHECK(p.amount == 1 && press(p, f, kLeft, 0).sound == kSoundMove && p.amount == 25);
        press(p, f, kRight, 0);
        CHECK(p.amount == 1);
        press(p, f, kR, 0);
        CHECK(p.amount == 11);
        press(p, f, kR, 0), press(p, f, kR, 0);
        CHECK(p.amount == 25);
        press(p, f, kL, 0), press(p, f, kL, 0), press(p, f, kL, 0);
        CHECK(p.amount == 1);
        click(p, f, kShopMore);
        CHECK(p.amount == 2);
        press(p, f, kDown, 0);
        keep_in_range(p, f);
        CHECK(p.line == 1 && p.amount == 1);  // another thing: from one
        press(p, f, kDown, 0);
        keep_in_range(p, f);
        CHECK(press(p, f, kRight, 0).sound == kSoundNo && press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == ShopMode::List);
        press(p, f, kDown, 0), press(p, f, kDown, 0);
        CHECK(p.line == 0);  // around
        press(p, f, 0, kUp);
        CHECK(p.line == 0);  // held, it stops
    }
    {  // the question
        Page p = open(f);
        press(p, f, kRight, 0);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == ShopMode::Sure);
        CHECK(press(p, f, kRight, 0).sound == kSoundMove && !p.yes);
        Result r = press(p, f, kA, 0);
        CHECK(!r.deal && r.sound == kSoundBack && mode_of(p) == ShopMode::List);
        press(p, f, kA, 0);
        r = press(p, f, kA, 0);
        CHECK(r.deal == 2 && r.sound == kSoundDeal);
        press(p, f, kA, 0);
        CHECK(!press(p, f, kB, 0).leave && mode_of(p) == ShopMode::List && press(p, f, kB, 0).leave);
    }
    {  // the mouse: a line, the same again asks; nothing under the question
        Page p = open(f);
        CHECK(click(p, f, kShopPick + 1).sound == kSoundMove && p.line == 1);
        keep_in_range(p, f);
        click(p, f, kShopPick + 1);
        CHECK(mode_of(p) == ShopMode::Sure);
        CHECK(!click(p, f, kShopPick).sound && !click(p, f, kShopMore).sound && !click(p, f, kShopOk).deal && !click(p, f, kShopNext).sound);
        CHECK(click(p, f, kShopYes).deal == 1);
        CHECK(!click(p, f, kShopPick).sound);  // a hurried hand
        p.quiet = 0;
        CHECK(!click(p, f, kShopPick + 4).sound && p.line == 1);
        click(p, f, kShopNext), click(p, f, kShopNext), click(p, f, kShopNext);
        CHECK(p.line == 3);
    }
    {  // to put it on: only who can, from the bag
        Page p = open(f);
        CHECK(press(p, f, kY, 0).sound == kSoundNo);
        Facts g = f;
        g.can_wear[1] = g.can_wear[2] = true;
        CHECK(press(p, g, kY, 0).sound == kSoundOk && mode_of(p) == ShopMode::Who && p.player == 1);
        press(p, g, kLeft, 0);
        CHECK(p.player == 0 && press(p, g, kA, 0).sound == kSoundNo && mode_of(p) == ShopMode::Who);
        CHECK(!press(p, g, kLeft, 0).sound && press(p, g, kDown, 0).sound && p.player == 2 && !press(p, g, kRight, 0).sound && !press(p, g, kDown, 0).sound);
        const Result r = press(p, g, kA, 0);
        CHECK(r.wear == 12 && r.sound == kSoundWear && mode_of(p) == ShopMode::List);
        CHECK(!click(p, g, kShopPlayer + 1).wear);  // a double click on one
        p.quiet = 0;
        press(p, g, kA, 0), click(p, g, kShopNo);
        CHECK(!click(p, g, kShopPlayer + 1).wear);  // or on "No", which is over them
        p.quiet = 0;
        CHECK(click(p, g, kShopPlayer + 1).wear == 11 && !click(p, g, kShopPlayer).wear);
        press(p, g, kY, 0);
        keep_in_range(p, f);  // the last one is on somebody
        CHECK(mode_of(p) == ShopMode::List);
    }
    {  // what the page kept against another state of the game
        Page p = open(f);
        p.line = 40, p.scroll = 90, p.amount = 77, p.mode = 9, p.player = 200;
        keep_in_range(p, f);
        CHECK(p.line == 3 && p.scroll == 0 && p.amount == 1 && mode_of(p) == ShopMode::List && p.player < kShopPlayers);
        const Facts none;
        keep_in_range(p, none);
        CHECK(p.line == 0 && !chosen(p, none) && press(p, none, kA, 0).sound == kSoundNo && !press(p, none, kDown, 0).sound && press(p, none, kB, 0).leave);
    }
    if (g_failed) std::printf("%d failed\n", g_failed);
    return g_failed != 0;
}
