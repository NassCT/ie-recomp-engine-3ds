// The rules of the techniques' page (game/techniques_rules.h): learning from a manual, the partners, the buttons
// and the mouse, on a made-up bag and team.
#include <cstdio>

#include "game/techniques_rules.h"

using namespace game;
using namespace game::techniques;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

Facts made_up() {
    Facts f;
    f.count = 5;
    for (int i = 0; i < f.count; i++) f.players[i] = uint16_t(10 + i);
    f.known[0] = {162, 0, false, false};
    f.known[1] = {169, 2, true, false};
    f.known[2] = {183, 1, true, true};
    f.lines_count = 12;
    for (int i = 0; i < f.lines_count; i++) f.lines[i] = {uint16_t(300 + i), uint16_t(100 + i), 1};
    return f;
}

// As the game answers: everything can be learnt but the lines 1 and 2, everybody can be a partner but themselves.
Page ready(const Facts &f) {
    Page p;
    keep_in_range(p, f);
    p.asked = p.mates_asked = 1;
    p.can[1] = uint8_t(TechCan::Known), p.can[2] = uint8_t(TechCan::No);
    for (int i = 0; i <= f.count; i++) p.can_mate[i] = i != 1;
    return p;
}

int main() {
    const Facts f = made_up();
    { // the page falls on somebody of the team
        Page p;
        p.uid = 99, p.slot = 9, p.mode = 99, p.line = 500, p.scroll = -3, p.asked = 1;
        CHECK(!keep_in_range(p, f) && p.uid == 10 && p.slot == 5 && p.line == 11 && p.scroll == 12 - kTechLines && !p.asked);
        CHECK(keep_in_range(p, f));
        Facts nobody;
        CHECK(!keep_in_range(p, nobody) && p.uid == 0 && mode_of(p) == TechMode::Slots);
        CHECK(press(p, nobody, kA, 0).sound == kSoundNo && next_player(p, nobody, 1).sound == 0);
    }
    { // Y, "Learn", a manual, yes: in the first of the two free places
        Page p = ready(f);
        press(p, f, kY, 0);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == TechMode::Manuals);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == TechMode::Sure && p.slot == 4 && p.yes);
        const Result r = press(p, f, kA, 0);
        CHECK(r.learn && r.sound == kSoundLearn && mode_of(p) == TechMode::Slots && !p.asked && chosen(p, f)->item == 300);
        CHECK(!press(p, f, kY, 0).learn && !press(p, f, kB, 0).learn && press(p, f, kB, 0).leave == Leave::Back);
    }
    { // against another player: nothing is learnt
        Facts battle = f;
        battle.no_learning = true;
        Page p = ready(battle);
        p.slot = 4;
        CHECK(press(p, battle, kA, 0).sound == kSoundNo && mode_of(p) == TechMode::Slots);
        press(p, battle, kY, 0);
        CHECK(press(p, battle, kA, 0).sound == kSoundNo && mode_of(p) == TechMode::Options);
        set(p, TechMode::Manuals);
        CHECK(press(p, battle, kA, 0).sound == kSoundNo && mode_of(p) == TechMode::Manuals);
    }
    { // known, or not for them: refused
        Page p = ready(f);
        set(p, TechMode::Manuals);
        for (int line : {1, 2}) p.line = int16_t(line), CHECK(press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == TechMode::Manuals);
        p.line = 3, p.asked = 0; // not known yet
        CHECK(press(p, f, kA, 0).sound == kSoundNo);
    }
    { // both places taken: one goes, and yes is not ready made
        Facts full = f;
        full.known[4] = {200, 0, false, false}, full.known[5] = {201, 0, false, false};
        Page p = ready(full);
        CHECK(click(p, full, kTechLearn).sound == kSoundOk && mode_of(p) == TechMode::Forget && p.slot == 4);
        CHECK(click(p, full, kTechSlot + 1).sound == 0 && mode_of(p) == TechMode::Forget); // not one of their own
        CHECK(click(p, full, kTechSlot + 5).sound == kSoundOk && mode_of(p) == TechMode::Sure && p.slot == 5 && !p.yes);
        CHECK(!press(p, full, kA, 0).learn && mode_of(p) == TechMode::Manuals);
        press(p, full, kA, 0), press(p, full, kDown, 0), press(p, full, kA, 0);
        CHECK(press(p, full, kLeft, 0).sound == kSoundMove && press(p, full, kA, 0).learn && p.slot == 5);
    }
    { // a free place opens the manuals, a technique done alone nothing
        Page p = ready(f);
        CHECK(press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == TechMode::Slots);
        p.slot = 4;
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == TechMode::Manuals);
        p.slot = 3, set(p, TechMode::Slots); // still to learn
        CHECK(press(p, f, kA, 0).sound == kSoundNo);
    }
    { // two partners: the place, then who; the first one chosen stays while the second is
        Page p = ready(f);
        p.slot = 1;
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == TechMode::Places);
        press(p, f, kA, 0);
        CHECK(mode_of(p) == TechMode::Mates && p.place == 0 && p.mate == 0 && !p.mates_asked);
        press(p, f, kDown, 0);
        CHECK(p.mate == 1 && press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == TechMode::Mates); // themselves
        press(p, f, kRight, 0);
        Result r = press(p, f, kA, 0);
        CHECK(r.mates && r.sound == kSoundMates && p.mates[1][0] == 11 && mode_of(p) == TechMode::Places && !p.mates_asked);
        p.mates_asked = 1;
        press(p, f, kDown, 0);
        CHECK(p.place == 1 && !p.mates_asked && click(p, f, kTechMate + 3).sound == 0); // the answers are of the other place
        p.mates_asked = 1;
        r = click(p, f, kTechMate + 3);
        CHECK(r.mates && p.mates[1][0] == 11 && p.mates[1][1] == 12 && p.asked);
        press(p, f, kA, 0);
        CHECK(p.mate == 3); // on who has the place
        press(p, f, kB, 0), press(p, f, kB, 0);
        CHECK(mode_of(p) == TechMode::Slots && !p.asked); // what the game did not keep is dropped
    }
    { // one partner: straight to who
        Page p = ready(f);
        CHECK(click(p, f, kTechSlot + 2).sound == kSoundOk && mode_of(p) == TechMode::Mates);
        p.mates_asked = 1;
        CHECK(click(p, f, kTechPlace + 1).sound == 0);
        CHECK(click(p, f, kTechMate).mates && p.mates[2][0] == 0 && mode_of(p) == TechMode::Slots);
        press(p, f, kA, 0);
        CHECK(press(p, f, kB, 0).sound == kSoundBack && mode_of(p) == TechMode::Slots);
    }
    { // the arrows among who could: nobody on a line, then two by two
        Page p = ready(f);
        auto go = [&](int from, int across, int down) { p.mate = uint8_t(from), move_mate(p, f, across, down); return int(p.mate); };
        CHECK(go(0, 0, 1) == 1 && go(1, 0, 1) == 3 && go(3, 0, 1) == 5 && go(5, 0, 1) == 0 && go(4, 0, 1) == 5);
        CHECK(go(0, 0, -1) == 5 && go(1, 0, -1) == 0 && go(2, 0, -1) == 0 && go(5, 0, -1) == 3);
        CHECK(go(1, 1, 0) == 2 && go(2, -1, 0) == 1 && go(5, 1, 0) == 5 && go(0, 1, 0) == 0);
    }
    { // the manuals stay open from player to player; the partners do not
        Page p = ready(f);
        set(p, TechMode::Manuals), p.line = 4;
        CHECK(press(p, f, kR, 0).sound == kSoundMove && p.uid == 11 && mode_of(p) == TechMode::Manuals && p.line == 4 && !p.asked);
        set(p, TechMode::Places), p.slot = 1;
        press(p, f, kL, 0);
        CHECK(p.uid == 10 && mode_of(p) == TechMode::Slots);
        press(p, f, kL, 0);
        CHECK(p.uid == 14);
    }
    { // one of the reserve: no other player, no other screen
        Facts alone = f;
        alone.alone = true, alone.players[alone.count] = 99;
        Page p;
        p.uid = 99;
        CHECK(keep_in_range(p, alone) && p.uid == 99 && player_line(p, alone) == alone.count); // not one of the team
        CHECK(click(p, alone, kTechPlayer).sound == 0 && p.uid == 99);
        p.slot = 2, p.asked = p.mates_asked = 1, p.can_mate[3] = 1; // whose members can be their partners
        press(p, alone, kA, 0), p.mates_asked = 1;
        CHECK(click(p, alone, kTechMate + 3).mates && p.mates[2][0] == 12);
        p.slot = 0;
        CHECK(press(p, alone, kR, 0).sound == kSoundNo);
        press(p, alone, kY, 0), press(p, alone, kDown, 0);
        CHECK(press(p, alone, kA, 0).leave == Leave::No);
        p.option = 0;
        CHECK(press(p, alone, kA, 0).sound == kSoundOk && mode_of(p) == TechMode::Manuals);
    }
    { // the other screens, in the menu's order; the mouse outside a question does nothing
        const Leave to[] = {Leave::No, Leave::Items, Leave::Equipment, Leave::Formation};
        for (int i = 1; i < kTechOptions; i++) {
            Page p = ready(f);
            press(p, f, kY, 0);
            CHECK(click(p, f, kTechOption + i).leave == to[i]);
        }
        Page p = ready(f);
        set(p, TechMode::Sure);
        CHECK(!click(p, f, kTechLearn).learn && !click(p, f, kTechPlayer + 1).sound && !click(p, f, kTechNo).learn);
        CHECK(mode_of(p) == TechMode::Manuals);
        CHECK(click(p, f, kTechOver + 7).sound == 0 && p.line == 7 && only_over(kTechOver + 7) && !only_over(kTechLearn));
        set(p, TechMode::Slots); // the mouse on its way to a button changes nothing
        CHECK(click(p, f, kTechOver + 3).sound == 0 && p.line == 7 && mode_of(p) == TechMode::Slots);
        p.fresh = 3;
        CHECK(click(p, f, kTechLearn + 8).sound == 0 && p.line == 7); // a second click on what moved up
    }
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed != 0;
}
