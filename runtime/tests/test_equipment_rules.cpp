// The rules of the Equipment page (game/equipment_rules.h): what each place takes, what comes off, the buttons and the
// mouse, on a made-up bag and team.
#include <cstdio>

#include "game/equipment_rules.h"

using namespace game;
using namespace game::equipment;

constexpr uint16_t kPlainBoots = 971, kPlainGloves = 991;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Facts bag() {
    Facts f;
    f.plain_boots = kPlainBoots, f.plain_gloves = kPlainGloves;
    f.count = 3;
    f.players[0] = 10, f.players[1] = 11, f.players[2] = 12;
    f.keeper = true;
    f.worn[kBoots] = {kPlainBoots, kBootsKind, 1, {}};
    f.worn[kFirst] = {241, kBracelet, 1, {}};
    f.worn[kGloves] = {202, kGlovesKind, 1, {}};
    f.lines_count = 12;
    for (int i = 0; i < f.lines_count; i++) f.lines[i] = {uint16_t(160 + i), kBootsKind, 1, {}};
    return f;
}

int main() {
    const Facts f = bag();
    {  // each place its kind; two accessories are never of the same kind; what everyone wears never shows
        CHECK(fits(kBoots, 160, kBootsKind, f) && !fits(kBoots, 202, kGlovesKind, f) && !fits(kBoots, kPlainBoots, kBootsKind, f));
        CHECK(fits(kGloves, 202, kGlovesKind, f) && !fits(kGloves, kPlainGloves, kGlovesKind, f));
        CHECK(fits(kFirst, 242, kBracelet, f) && fits(kFirst, 265, kPendant, f));  // in place of the bracelet
        CHECK(!fits(kSecond, 242, kBracelet, f) && fits(kSecond, 265, kPendant, f));
    }
    {  // the page falls on somebody of the team and on a place they have
        Page p;
        p.uid = 99, p.slot = 9, p.mode = 9, p.line = 500, p.scroll = -3;
        CHECK(!keep_in_range(p, f) && p.uid == 10 && p.slot == kGloves && p.line == 11 && p.scroll == 12 - kEquipLines);
        CHECK(keep_in_range(p, f));
        Facts field = f;
        field.keeper = false;
        CHECK(!keep_in_range(p, field) && p.slot == kSecond);
        Facts nobody;
        CHECK(!keep_in_range(p, nobody) && p.uid == 0 && p.line == 0);
        CHECK(press(p, nobody, kA, 0).sound == kSoundNo && next_player(p, nobody, 1).sound == 0);
    }
    {  // A opens the list, A puts on, B goes back then leaves
        Page p;
        keep_in_range(p, f);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == EquipMode::List);
        CHECK(press(p, f, kUp, 0).sound == kSoundMove && p.line == 11);
        CHECK(press(p, f, 0, kDown).sound == kSoundMove && p.line == 11);  // held: it stops at the end
        const Result r = press(p, f, kA, 0);
        CHECK(r.wear == 171 && !r.take_off && mode_of(p) == EquipMode::Slots);
        press(p, f, kA, 0);
        CHECK(press(p, f, kB, 0).leave == Leave::No && press(p, f, kB, 0).leave == Leave::Back);
    }
    {  // the players go round, and a new one starts on the list's first line
        Page p;
        keep_in_range(p, f);
        p.line = 5;
        CHECK(press(p, f, kLeft, 0).sound == kSoundMove && p.uid == 12 && p.line == 0);
        CHECK(press(p, f, kR, 0).sound == kSoundMove && p.uid == 10);
    }
    {  // take off: never what everyone wears, nor nothing
        Page p;
        keep_in_range(p, f);
        press(p, f, kY, 0);
        CHECK(mode_of(p) == EquipMode::Options && press(p, f, kA, 0).sound == kSoundNo);
        press(p, f, kB, 0);
        press(p, f, kDown, 0);
        CHECK(p.slot == kFirst);
        press(p, f, kY, 0);
        CHECK(press(p, f, kA, 0).take_off && mode_of(p) == EquipMode::Slots);
        to_slot(p, f, kSecond);
        CHECK(!can_take_off(p, f));
        press(p, f, kY, 0), press(p, f, kDown, 0);
        CHECK(press(p, f, kA, 0).leave == Leave::Items);
    }
    {  // the mouse
        Page p;
        keep_in_range(p, f);
        CHECK(click(p, f, kEquipWear + 3).wear == 163 && !click(p, f, kEquipWear + 12).wear);
        p.fresh = kFreshFrames;
        CHECK(!click(p, f, kEquipWear + 3).wear);  // a double click puts one thing on
        CHECK(only_over(kEquipOver + 4) && !only_over(kEquipWear + 4) && !only_over(-1));
        CHECK(!click(p, f, kEquipOver + 4).sound && p.line == 4 && mode_of(p) == EquipMode::List);
        CHECK(click(p, f, kEquipSlot + kGloves).sound == kSoundMove && p.slot == kGloves);
        CHECK(click(p, f, kEquipPlayer + 2).sound == kSoundMove && p.uid == 12 && !click(p, f, kEquipPlayer + 3).sound);
        CHECK(!click(p, f, kEquipOption).take_off);  // the menu is closed
        click(p, f, kEquipOptionsOpen);
        CHECK(!click(p, f, kEquipWear).wear && !click(p, f, kEquipSlot).sound);  // it is open
        CHECK(click(p, f, kEquipOption + 3).leave == Leave::Formation);
        CHECK(!click(p, f, -1).sound && !click(p, f, 0x7FFFFFFF).sound);
    }
    {  // one of the reserve: nobody else, no other screen
        Facts g = f;
        g.alone = true, g.count = 1;
        Page p;
        p.uid = g.players[0];
        CHECK(press(p, g, kR, 0).sound == kSoundNo && p.uid == g.players[0]);
        for (int i = 1; i < kEquipOptions; i++) {
            set(p, EquipMode::Options), p.option = uint8_t(i);
            CHECK(press(p, g, kA, 0).leave == Leave::No);
        }
        set(p, EquipMode::Slots);
        CHECK(press(p, g, kB, 0).leave == Leave::Back);
    }
    {  // the best of the bag: against what is worn, the accessories each in the place of its kind
        Facts g = f;
        g.position = 4;  // a forward: the kick counts most, the guard nothing
        g.worn[kBoots].gives[0] = 2;
        offer(g, {170, kBootsKind, 1, {1}});
        CHECK(!better(g));
        offer(g, {171, kBootsKind, 1, {6}}), offer(g, {172, kBootsKind, 1, {5}}), offer(g, {173, kBootsKind, 1, {0, 0, 0, 30}});
        CHECK(better(g) && g.best[kBoots].item == 171);
        offer(g, {265, kPendant, 1, {1}}), offer(g, {242, kBracelet, 1, {-1}});
        CHECK(g.best[kSecond].item == 265 && !g.best[kFirst].item);
        offer(g, {243, kBracelet, 1, {1}}), offer(g, {203, kGlovesKind, 1, {0, 3}});
        CHECK(g.best[kFirst].item == 243 && g.best[kGloves].item == 203);
        Facts bare = f;
        bare.position = 1, bare.keeper = false, bare.worn[kFirst] = {}, bare.worn[kSecond] = {265, kPendant, 1, {0, 9}};
        offer(bare, {243, kBracelet, 1, {0, 1}}), offer(bare, {203, kGlovesKind, 1, {0, 3}}), offer(bare, {266, kPendant, 1, {0, 2}});
        CHECK(bare.best[kFirst].item == 243 && !bare.best[kSecond].item && !bare.best[kGloves].item);
        Page p;
        keep_in_range(p, g);
        CHECK(press(p, f, kX, 0).sound == kSoundNo && press(p, g, kX, 0).sound == kSoundOk && mode_of(p) == EquipMode::Best);
        CHECK(!press(p, g, kR, 0).sound && !press(p, g, kDown, 0).sound && !click(p, g, kEquipWear).wear && !click(p, g, kEquipOption).take_off && mode_of(p) == EquipMode::Best);
        press(p, g, kRight, 0);
        CHECK(!press(p, g, kA, 0).best && mode_of(p) == EquipMode::Slots);
        press(p, g, kX, 0);
        CHECK(press(p, g, kA, 0).best && mode_of(p) == EquipMode::Slots && !click(p, g, kEquipYes).best);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
