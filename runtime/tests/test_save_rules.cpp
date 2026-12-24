// The rules of the Save page (game/save_rules.h): the steps, the second question, what the game's routines answer.
#include <cstdio>

#include "game/save_rules.h"

using namespace game;
using namespace game::save;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

void straight() {
    Page p;
    CHECK(press(p, 0, false).sound == 0 && press(p, kUp, false).sound == 0 && p.step == SaveStep::Ready);
    CHECK(press(p, kA, false).sound == kSoundOk && p.step == SaveStep::Writing && !p.started);
    CHECK(!press(p, kA, false).leave && !press(p, kB, false).leave && p.step == SaveStep::Writing); // never cut
    answered(p, 0, true);
    CHECK(p.started && p.step == SaveStep::Writing);
    answered(p, 1, false);
    CHECK(p.started && p.step == SaveStep::Writing);
    answered(p, 0, false);
    CHECK(p.step == SaveStep::Saved && !p.started);
    CHECK(!click(p, kSaveDo, false).leave && p.step == SaveStep::Saved); // a double click does not leave
    CHECK(press(p, kA, false).leave && press(p, kB, false).leave && click(p, kSaveBack, false).leave);
}

void replaced() {
    Page p;
    CHECK(press(p, kA, true).sound == kSoundOk && p.step == SaveStep::Asking);
    CHECK(!press(p, kB, true).leave && p.step == SaveStep::Ready);
    click(p, kSaveDo, true), click(p, kSaveBack, true);
    CHECK(p.step == SaveStep::Ready);
    click(p, kSaveDo, true), click(p, kSaveDo, true);
    CHECK(p.step == SaveStep::Asking); // a double click is no answer
    p.waited = kReadFrames, click(p, kSaveDo, true);
    CHECK(p.step == SaveStep::Writing);
    CHECK(press(p, kA | kB, true).sound == 0);
}

void refused() {
    Page p;
    press(p, kA, false);
    answered(p, -125, true);
    CHECK(p.step == SaveStep::Failed && !p.started);
    press(p, kA, true); // the yes was given
    CHECK(p.step == SaveStep::Writing);
    answered(p, 1, true); // busy: nothing was started
    CHECK(p.step == SaveStep::Failed);
    press(p, kA, false), answered(p, 0, true), answered(p, -124, false);
    CHECK(p.step == SaveStep::Failed && !p.started);
    press(p, kA, false), answered(p, 0, true), answered(p, 1, false, true);
    CHECK(p.step == SaveStep::Writing); // the game ends first
    answered(p, 0, false, true);
    CHECK(p.step == SaveStep::Failed); // the disk is full
    CHECK(press(p, kB, false).leave);
}

int main() {
    straight();
    replaced();
    refused();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
