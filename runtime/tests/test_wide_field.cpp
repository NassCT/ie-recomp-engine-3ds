// The people and the bag of the towns beside the 4:3 picture in widescreen (game/wide_field.h).
#include <cstdio>

#include "game/wide_field.h"

using namespace game::wide_field;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

namespace {

constexpr int k169 = 54, k219 = 120; // the columns added on each side, of the 3DS

void people() {
    // without widescreen: the game's own limits, [-16, 272) x [-32, 224)
    CHECK(person_shown(-16, 100, 0, 1) && !person_shown(-17, 100, 0, 1));
    CHECK(person_shown(271, 100, 0, 1) && !person_shown(272, 100, 0, 1));
    CHECK(person_shown(100, -32, 0, 1) && !person_shown(100, -33, 0, 1));
    CHECK(person_shown(100, 223, 0, 1) && !person_shown(100, 224, 0, 1));
    // 16:9 and 21:9: as far beside the widened picture, the same rows
    CHECK(person_shown(-59, 100, k169, 1) && !person_shown(-60, 100, k169, 1));
    CHECK(person_shown(-112, 100, k219, 1) && person_shown(367, 100, k219, 1) && !person_shown(368, 100, k219, 1));
    CHECK(!person_shown(-80, 224, k219, 1));
    // the camera pulled back shows more on every side; brought closer, no less than before
    CHECK(person_shown(-200, 100, k219, 0.6f) && person_shown(100, 260, k219, 0.6f));
    CHECK(person_shown(-112, 100, k219, 1.2f));
    CHECK(!person_shown(0x40000000, 0x40000000, k219, 0.6f)); // behind the camera
}

void bag() {
    CHECK(!bag_beside(1) && !bag_beside(224) && bag_beside(0) && bag_beside(225));
    CHECK(bag_place(-40) == 1 && bag_place(300) == 224 && bag_place(100) == 100);
    CHECK(bag_clamp(400, 0) == 224 && bag_clamp(-400, 0) == 1);
    CHECK(bag_clamp(400, k169) == 224 + 43 && bag_clamp(-400, k169) == 1 - 43);
    CHECK(bag_clamp(400, k219) == 320 && bag_clamp(-400, k219) == -95);
    // the stylus past the bag stopped at an edge is still on it
    for (const int margin : {0, k169, k219}) {
        const int right = bag_clamp(999, margin), left = bag_clamp(-999, margin);
        CHECK(stylus_on_bag(999, margin) == right + kBagSize - 1);
        CHECK(stylus_on_bag(-999, margin) == left);
        CHECK(stylus_on_bag(128, margin) == 128);
    }
}

void pitch() {
    // without widescreen: the game's own answer (17D304)
    CHECK(box_shown(-32, 100, 32, 32, 0) && !box_shown(-33, 100, 32, 32, 0));
    CHECK(box_shown(255, 100, 32, 32, 0) && !box_shown(256, 100, 32, 32, 0));
    CHECK(box_shown(100, -32, 32, 32, 0) && !box_shown(100, -33, 32, 32, 0));
    CHECK(box_shown(100, 191, 32, 32, 0) && !box_shown(100, 192, 32, 32, 0));
    CHECK(box_shown(-75, 100, 32, 32, k169) && !box_shown(-76, 100, 32, 32, k169));
    CHECK(box_shown(351, 100, 32, 32, k219) && !box_shown(352, 100, 32, 32, k219));
}

void stylus() {
    Stylus s;
    CHECK(s.column(100, true, 0) == 100);
    CHECK(s.column(255, true, 0) == 255); // at the edge, not beside it
    CHECK(s.column(255, true, 1) == 256 && s.column(255, true, 120) == 351);
    CHECK(s.column(0, true, -1) == -1 && s.column(0, true, -120) == -96);
    // a short touch, read once the stylus is up again
    Stylus late;
    CHECK(late.column(0, false, 50) == 0);
    CHECK(late.column(255, true, 0) == 295);
    // the stylus back in the picture: its own column at once
    CHECK(late.column(200, true, 0) == 200);
    // and at its edge, once the game cannot be late any more
    Stylus back;
    back.column(255, true, 50);
    for (int i = 0; i < 5; i++) back.column(255, true, 0);
    CHECK(back.column(255, true, 0) == 255);
}

} // namespace

int main() {
    people();
    bag();
    pitch();
    stylus();
    return g_failed != 0;
}
