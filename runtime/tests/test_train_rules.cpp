// The rules of the page of a training spot (game/train_rules.h): who can train, the question, the buttons and the mouse,
// on a made-up team.
#include <cstdio>

#include "game/train_rules.h"

using namespace game;
using namespace game::train;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    Facts f;
    f.money = 100;
    for (int i = 0; i < 5; i++) f.players[i] = uint16_t(10 + i), f.price[i] = 80, f.room[i] = 5;
    f.price[1] = 120, f.room[2] = 0;
    CHECK(is_spot(1) && is_spot(9) && !is_spot(0) && !is_spot(10));
    CHECK(people(f) == 5);
    CHECK(why(f, 0) == TrainWhy::Fine && why(f, 1) == TrainWhy::Money && why(f, 2) == TrainWhy::Full);
    { // two columns, and nobody after the last
        Page p;
        CHECK(!press(p, f, kLeft, 0).sound && !press(p, f, kUp, 0).sound);
        CHECK(press(p, f, kRight, 0).sound == kSoundMove && p.player == 1 && !press(p, f, kRight, 0).sound);
        CHECK(press(p, f, 0, kDown).sound == kSoundMove && p.player == 3 && !press(p, f, kDown, 0).sound && p.player == 3);
        press(p, f, kLeft, 0), press(p, f, kDown, 0);
        CHECK(p.player == 4 && !press(p, f, kRight, 0).sound);
    }
    { // yes: they train; no, or B: back to the list
        Page p;
        CHECK(press(p, f, kA, 0).sound == kSoundOk && p.sure && p.yes);
        CHECK(press(p, f, kRight, 0).sound == kSoundMove && !p.yes && !press(p, f, kRight, 0).sound);
        const Result no = press(p, f, kA, 0);
        CHECK(!no.leave && !no.train && !p.sure);
        press(p, f, kA, 0);
        CHECK(!press(p, f, kB, 0).leave && !p.sure);
        press(p, f, kA, 0);
        const Result yes = press(p, f, kA, 0);
        CHECK(yes.leave && yes.train && !p.sure);
        const Result out = press(p, f, kB, 0);
        CHECK(out.leave && !out.train);
    }
    { // too dear, or as far as they go
        Page p;
        p.player = 1;
        CHECK(press(p, f, kA, 0).sound == kSoundNo && !p.sure);
        p.player = 2;
        CHECK(press(p, f, kA, 0).sound == kSoundNo && !p.sure);
    }
    { // the mouse: a player, then the answer once it is no longer the same click
        Page p;
        CHECK(click(p, f, kTrainPick + 3).sound == kSoundOk && p.sure && p.player == 3);
        CHECK(!click(p, f, kTrainYes).train);
        p.quiet = 0;
        CHECK(!click(p, f, kTrainPick).sound && !click(p, f, kTrainOk).sound && p.player == 3);
        CHECK(click(p, f, kTrainYes).train);
        CHECK(!click(p, f, kTrainPick + 5).sound);
    }
    { // the points went meanwhile
        Page p;
        press(p, f, kA, 0);
        f.money = 0;
        keep_in_range(p, f);
        CHECK(!p.sure);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
