// The rules of the Formation page (game/formation_rules.h): who may change place with whom, where the arrows go on the
// pitch, the menu, the tactics, the buttons and the mouse, on a made-up team.
#include <cstdio>

#include "game/formation_rules.h"

using namespace game;
using namespace game::form;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

void stand(Facts& f, const int (&at)[kFormEleven][2]) {
    for (int i = 0; i < kFormEleven; i++) f.now[i] = spot_of(at[i][0], at[i][1]);
}

// A goalkeeper, two lines of four and two in front, as the cartridge writes places; 13 players.
Facts eleven() {
    Facts f;
    stand(f, {{80, 160}, {32, 120}, {64, 136}, {96, 136}, {128, 120}, {32, 80}, {64, 96}, {128, 80}, {96, 96}, {96, 64}, {64, 64}});
    for (int i = 0; i < 13; i++) f.players[i].uid = uint16_t(100 + i);
    f.count = 12;
    for (int i = 0; i < f.count; i++) f.shapes[i] = uint16_t(i + 1);
    f.current = 1;
    return f;
}

// Every place can be reached from every other one with the arrows.
bool all_reached(const Facts& f) {
    for (int start = 0; start < kFormPlaces; start++) {
        bool seen[kFormPlaces] = {};
        seen[start] = true;
        for (int round = 0; round < kFormPlaces; round++)
            for (int i = 0; i < kFormPlaces; i++) {
                if (!seen[i]) continue;
                seen[beside(f, i, 1, 0)] = seen[beside(f, i, -1, 0)] = seen[beside(f, i, 0, 1)] = seen[beside(f, i, 0, -1)] = true;
            }
        for (const bool reached : seen)
            if (!reached) return false;
    }
    return true;
}

int main() {
    const Facts f = eleven();
    {  // nobody leaves the pitch for a free place of the bench; the story's bans hold for both players, unless the game lifts them
        CHECK(can_swap(f, 0, 12) && !can_swap(f, 0, 13) && !can_swap(f, 13, 0) && !can_swap(f, 4, 4));
        Facts g = f;
        g.players[3].flags = kNoBench, g.players[12].flags = kNoEleven, g.players[5].flags = kNoSpot;
        CHECK(can_swap(g, 3, 4) && !can_swap(g, 3, 11) && !can_swap(g, 11, 3));
        CHECK(can_swap(g, 12, 11) && !can_swap(g, 12, 2));
        CHECK(!can_carry(g, 5) && !can_swap(g, 5, 6) && locked(g, 5) && !locked(g, 3) && !locked(g, 13));
        g.players[11].flags = kNoSpot;
        CHECK(can_carry(g, 12) && locked(g, 12));  // nobody left to change with
        g.free = true;
        CHECK(can_swap(g, 5, 12) && !locked(g, 12) && !can_swap(g, 5, 14));
    }
    {  // the arrows: to the attack on the right, then the bench; nothing is out of reach
        CHECK(beside(f, 0, 1, 0) == 2 || beside(f, 0, 1, 0) == 3);
        CHECK(beside(f, 9, 1, 0) >= kFormEleven && beside(f, 13, -1, 0) < kFormEleven && beside(f, 0, -1, 0) == 0);
        CHECK(beside(f, 11, 0, 1) == 12 && beside(f, 15, 0, 1) == 15);
        CHECK(all_reached(f));
        Facts g = f;  // three on one line, and two places very near
        stand(g, {{80, 160}, {64, 88}, {40, 128}, {120, 128}, {80, 128}, {32, 88}, {96, 88}, {128, 88}, {80, 64}, {120, 64}, {40, 64}});
        CHECK(all_reached(g));
        team::Formation shape;  // the pitch as it is drawn: 3-4-3
        const int at[kFormEleven][3] = {{1, 80, 160}, {2, 48, 128}, {2, 80, 132}, {2, 112, 128}, {3, 32, 96}, {3, 64, 104}, {3, 96, 104}, {3, 128, 96}, {4, 48, 64}, {4, 80, 64}, {4, 112, 64}};
        for (size_t i = 0; i < kFormEleven; i++) shape.role[i] = uint8_t(at[i][0]), shape.x[i] = uint8_t(at[i][1]), shape.y[i] = uint8_t(at[i][2]);
        lay(g, shape);
        CHECK(all_reached(g) && g.role[0] == 1 && g.role[10] == 4 && beside(g, 9, 1, 0) >= kFormEleven);
        // 4-4-2: from a defender at the side of the line, which bends, to the midfielder ahead, not to the next defender
        const int back[kFormEleven][3] = {{1, 80, 160}, {2, 32, 120}, {2, 64, 136}, {2, 96, 136}, {2, 128, 120}, {3, 32, 88}, {3, 64, 100}, {3, 96, 100}, {3, 128, 88}, {4, 64, 64}, {4, 96, 64}};
        for (size_t i = 0; i < kFormEleven; i++) shape.role[i] = uint8_t(back[i][0]), shape.x[i] = uint8_t(back[i][1]), shape.y[i] = uint8_t(back[i][2]);
        lay(g, shape);
        CHECK(all_reached(g));
        for (int i = 1; i <= 4; i++) CHECK(g.role[size_t(beside(g, i, 1, 0))] == 3);
    }
    {  // the four of a battle, in each of the cartridge's drawings: no bench, no empty place to go to
        const int drawn[][4][2] = {{{80, 160}, {80, 112}, {32, 72}, {128, 72}}, {{80, 160}, {80, 112}, {32, 112}, {128, 112}}, {{80, 160}, {80, 72}, {32, 96}, {128, 96}},
                                   {{80, 160}, {80, 96}, {32, 72}, {128, 120}}, {{80, 160}, {128, 136}, {56, 104}, {128, 72}}, {{80, 160}, {80, 128}, {80, 96}, {80, 72}},
                                   {{80, 160}, {80, 72}, {40, 128}, {120, 128}}};
        for (const auto& four : drawn) {
            team::Formation shape;
            for (size_t i = 0; i < 4; i++) shape.role[i] = uint8_t(i + 1), shape.x[i] = uint8_t(four[i][0]), shape.y[i] = uint8_t(four[i][1]);
            Facts g;
            g.eleven = g.places = team::kFour, g.free = true;
            for (int i = 0; i < 4; i++) g.players[i].uid = uint16_t(100 + i);
            lay(g, shape);
            for (int start = 0; start < 4; start++) {
                bool seen[4] = {};
                seen[start] = true;
                for (int round = 0; round < 4; round++)
                    for (int i = 0; i < 4; i++)
                        for (const auto [across, down] : {std::pair(1, 0), std::pair(-1, 0), std::pair(0, 1), std::pair(0, -1)})
                            if (seen[i]) seen[beside(g, i, across, down)] = true;
                CHECK(seen[0] && seen[1] && seen[2] && seen[3]);
            }
            CHECK(can_swap(g, 0, 3) && !can_swap(g, 0, 4) && !can_swap(g, 0, 12) && !locked(g, 2));
        }
    }
    {  // what a change is worth: how good each one is, by role
        Facts g = f;
        for (int i = 0; i < kFormEleven; i++) g.role[i] = uint8_t(!i ? 1 : i < 5 ? 2 : i < 9 ? 3 : 4);
        Page p;
        for (int i = 0; i < 13; i++) {
            p.rated[i] = g.players[i].uid;
            for (int role = 0; role < 4; role++) p.good[i][role] = int16_t(kGoodUnit * (10 + i * (role == 3)));
        }
        int now[3], then[3];
        strengths(p, g, g.role, -1, -1, now);
        CHECK(now[0] == 10 && now[1] == 10 && now[2] == 20);  // 19 and 20 in front
        strengths(p, g, g.role, 9, 12, then);
        CHECK(then[2] == 21 && then[0] == 10);
        CHECK(gain(p, g, 9, 12) == 3 && gain(p, g, 12, 9) == 3 && gain(p, g, 9, 1) == -8 && !gain(p, g, 11, 12) && !gain(p, g, 9, 9));
        g.players[12].uid = 999;  // someone new there, not looked at yet
        CHECK(gain(p, g, 9, 12) == -19);
    }
    {  // carry, put; the same place lets go
        Page p;
        keep_in_range(p, f);
        CHECK(press(p, f, kA, 0).sound == kSoundOk && mode_of(p) == FormMode::Carry);
        CHECK(press(p, f, kA, 0).sound == kSoundBack && mode_of(p) == FormMode::Team);
        press(p, f, kA, 0);
        press(p, f, kRight, 0);
        const int to = p.place;
        const Result r = press(p, f, kA, 0);
        CHECK(r.swap && p.swapped[0] == 0 && p.swapped[1] == to && to != 0 && mode_of(p) == FormMode::Team && p.moved);
        p.place = 14;
        CHECK(press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == FormMode::Team);
        p.place = 3;
        press(p, f, kA, 0), press(p, f, 0, kRight);
        CHECK(press(p, f, kB, 0).leave == Leave::No && p.place == 3 && press(p, f, kB, 0).leave == Leave::Back);
    }
    {  // the formations: opened on the team's, taken with A, left by the top
        Page p;
        keep_in_range(p, f);
        CHECK(press(p, f, kX, 0).sound == kSoundOk && p.line == 1);
        press(p, f, kRight, 0);
        const Result r = press(p, f, kA, 0);
        CHECK(r.shape == 3 && mode_of(p) == FormMode::Team);
        press(p, f, kX, 0);
        CHECK(!press(p, f, kA, 0).shape);  // the team has it already
        press(p, f, kX, 0), press(p, f, kDown, 0), press(p, f, kDown, 0);
        CHECK(p.line == 11);
        keep_in_range(p, f);
        CHECK(p.scroll == kFormColumns);
        CHECK(!press(p, f, 0, kDown).sound && press(p, f, 0, kUp).sound && press(p, f, 0, kUp).sound && !press(p, f, 0, kUp).sound);
        CHECK(press(p, f, kUp, 0).sound == kSoundMove && mode_of(p) == FormMode::Team);
        Facts none = f;
        none.count = 0, none.current = -1;
        CHECK(press(p, none, kX, 0).sound == kSoundNo);
    }
    {  // the menu, and the lines the game does not let through
        Page p;
        keep_in_range(p, f);
        press(p, f, kY, 0), press(p, f, kDown, 0);
        CHECK(press(p, f, kA, 0).sound == kSoundNo);  // no tactic yet
        press(p, f, kDown, 0);
        CHECK(press(p, f, kA, 0).key && mode_of(p) == FormMode::Team);
        press(p, f, kY, 0), press(p, f, kUp, 0);
        CHECK(press(p, f, kA, 0).leave == Leave::Items);
        Facts g = f;
        g.can[5] = false;
        CHECK(press(p, g, kA, 0).sound == kSoundNo && press(p, g, kB, 0).leave == Leave::No && mode_of(p) == FormMode::Team);
    }
    {  // the tactics are only read; back to the menu
        Facts g = f;
        g.tactics = 2;
        Page p;
        keep_in_range(p, g);
        press(p, g, kY, 0), press(p, g, kDown, 0);
        CHECK(press(p, g, kA, 0).sound == kSoundOk && mode_of(p) == FormMode::Tactics && p.tactic == 0);
        CHECK(!press(p, g, kUp, 0).sound && press(p, g, kDown, 0).sound && p.tactic == 1 && !press(p, g, kDown, 0).sound);
        CHECK(click(p, g, kFormTactic).sound && p.tactic == 0 && click(p, g, kFormNext).sound && p.tactic == 1 && !click(p, g, kFormTactic + 2).sound);
        CHECK(!press(p, g, kA, 0).sound && !press(p, g, kY, 0).sound && !click(p, g, kFormPick + 2).sound);
        CHECK(press(p, g, kB, 0).leave == Leave::No && mode_of(p) == FormMode::Options);
    }
    {  // a free place on the pitch is filled
        Facts g = f;
        g.players[0].uid = g.players[4].uid = 0;
        CHECK(can_swap(g, 11, 0) && can_swap(g, 3, 4) && !can_swap(g, 3, 13) && !can_swap(g, 0, 11) && !can_carry(g, 0));
        Page p;
        p.place = 11;
        CHECK(press(p, g, kA, 0).sound == kSoundOk && click(p, g, kFormPick).swap);
    }
    {  // some cannot keep the goal
        Facts g = f;
        g.players[4].flags = kNoGoal;
        CHECK(!can_swap(g, 0, 4) && !can_swap(g, 4, 0) && can_swap(g, 4, 5) && can_swap(g, 4, 11));
    }
    {  // the mouse: click then click, drag then drop, a card of the list, the wheel
        Page p;
        keep_in_range(p, f);
        CHECK(click(p, f, kFormPick + 4).sound == kSoundMove && p.place == 4);
        CHECK(click(p, f, kFormPick + 4).sound == kSoundOk && mode_of(p) == FormMode::Carry && !p.dragged);
        CHECK(click(p, f, kFormPick + 11).swap && p.swapped[0] == 4 && p.swapped[1] == 11);
        CHECK(click(p, f, kFormDrag + 2).sound == kSoundOk && p.dragged);
        click(p, f, kFormOver + 7);
        CHECK(p.place == 7 && click(p, f, kFormDrop + 7).swap && !p.dragged && mode_of(p) == FormMode::Team);
        click(p, f, kFormDrag + 2);
        CHECK(click(p, f, kFormDrop + 14).sound == kSoundNo && mode_of(p) == FormMode::Team && !p.dragged);
        click(p, f, kFormDrag + 2), click(p, f, kFormOver + 9);
        CHECK(click(p, f, kFormLetGo).sound == kSoundBack && p.place == 2 && mode_of(p) == FormMode::Team);
        CHECK(!click(p, f, kFormDrag + 14).sound && !click(p, f, kFormDrop + 3).swap);
        CHECK(!click(p, f, kFormLook + 4).sound && p.line == 4 && mode_of(p) == FormMode::Shapes);
        CHECK(click(p, f, kFormSet + 5).shape == 6 && !click(p, f, kFormSet + 12).shape);
        CHECK(click(p, f, kFormNext).sound && p.line == 6);  // from the team's formation
        CHECK(click(p, f, kFormMenu + 3).sound == kSoundOk && mode_of(p) == FormMode::Options && p.place == 3);
        CHECK(!click(p, f, kFormSet).shape && !click(p, f, kFormPick + 1).sound && click(p, f, kFormOption + 3).leave == Leave::Equipment);
        CHECK(!click(p, f, -1).sound && !click(p, f, 0x7FFFFFFF).sound && !click(p, f, kFormPick + 20).sound);
    }
    {  // a page read back from anything
        Page p;
        p.mode = 200, p.place = 99, p.carried = 77, p.line = -5, p.scroll = 300, p.option = 9, p.swapped[1] = 44;
        keep_in_range(p, f);
        CHECK(p.mode <= int(FormMode::Tactics) && p.place < kFormPlaces && p.carried < kFormPlaces && p.line == 0 && p.scroll == 0 && p.swapped[1] < kFormPlaces);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
