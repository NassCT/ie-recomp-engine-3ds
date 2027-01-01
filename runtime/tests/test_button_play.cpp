// The matches played with the buttons (game/button_play.h), over a made-up memory laid out as the
// game's: which player the buttons move, what each button asks the game for, which buttons the game
// must not see, the choice between the buttons of the picture. And where the window has room for the
// line of help (screen_layout.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "frontend/screen_layout.h"
#include "game/button_play.h"
#include "game/match_ai.h"
#include "game/match_legend.h"
#include "game/music_volume.h"
#include "game/text_speed.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

using namespace game::button_play;

namespace {

int failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++;                                      \
    } while (0)

constexpr uint32_t kManager = 0x15000000, kScene = 0x15001000, kLayout = 0x08B2A6D8, kBall = 0x08B442E0;
constexpr uint32_t kAction = 0x00F3DEF8, kPlacement = 0x00F3F250;

struct Fake : Memory {
    std::map<uint32_t, uint8_t> bytes;
    bool readable(uint32_t a, uint32_t) const override { return a >= 0x08000000; }
    uint8_t u8(uint32_t a) const override {
        const auto it = bytes.find(a);
        return it == bytes.end() ? 0 : it->second;
    }
    uint16_t u16(uint32_t a) const override { return uint16_t(u8(a) | u8(a + 1) << 8); }
    uint32_t u32(uint32_t a) const override { return u16(a) | uint32_t(u16(a + 2)) << 16; }
    void w8(uint32_t a, uint32_t v) { bytes[a] = uint8_t(v); }
    void w32(uint32_t a, uint32_t v) {
        for (int i = 0; i < 4; i++) w8(a + uint32_t(i), v >> (8 * i));
    }

    void scene(uint32_t type, int state, int step = 0) {
        w32(kManager + 0x2C, kScene);
        w32(kScene, type);
        w8(kScene + 0x0C, uint32_t(state));
        w8(kScene + 0x0D, uint32_t(step));
    }
    void player(int id, int x, int z, int place) {
        const uint32_t e = 0x15010000 + uint32_t(id) * 0x1000;
        w32(0x15002000 + 4 * uint32_t(id), e);
        w32(e + 0x68, e + 0x100);
        w32(e + 0x84, e + 0x200);
        w32(e + 0x88, e + 0x300);
        w8(e + 0x100 + 0x57, uint32_t(place));
        w32(e + 0x200, uint32_t(x) << 12);
        w32(e + 0x204, uint32_t(z) << 12);
    }
    void ball(int x, int z, int holder, int receiver = -1) {
        w32(kBall, uint32_t(x) << 12);
        w32(kBall + 4, uint32_t(z) << 12);
        w32(kBall + 0x48, uint32_t(holder));
        w32(kBall + 0x4C, uint32_t(receiver));
    }
    // entry n of the bottom screen: at (tx, ty) tiles, w x h pixels
    void area(int n, int id, int tx, int ty, int w, int h, int layer = 2, int hidden = 0) {
        const uint32_t e = kLayout + 0x24 + 0x4C * uint32_t(n);
        w8(e + 1, uint32_t(id));
        w8(e + 3, uint32_t(layer));
        w32(e + 0x0C, uint32_t(tx));
        w32(e + 0x10, uint32_t(ty));
        w32(e + 0x2C, uint32_t(w - 1));
        w32(e + 0x30, uint32_t(h - 1));
        w32(e + 0x34, uint32_t(hidden));
    }
    void no_areas() {
        for (int n = 0; n < 48; n++) w8(kLayout + 0x25 + 0x4C * uint32_t(n), 0);
    }

    // a 4v4: ours at the bottom of the field, theirs at the top, the camera at (100, 100)
    Fake() {
        w32(0x08B1E390, 0x15003000);
        w32(0x15003000 + 8, 0x15002000);
        w8(0x15003000 + 0x18, 32);
        player(0, 256, 420, 1);
        player(1, 256, 240, 2);
        player(2, 180, 220, 3);
        player(3, 330, 220, 4);
        player(16, 256, 60, 1);
        player(17, 256, 200, 2);
        ball(256, 240, 1);
        w32(0x08B1E3E4, 100);
        w32(0x08B1E3E8, 100);
        scene(kAction, 4);
    }
};

Pad press(uint32_t down, uint32_t also_held = 0) {
    Pad p;
    p.down = down;
    p.held = down | also_held;
    return p;
}

// the ball rolls a little: the match is not waiting for a kick
Result live(Logic &l, Fake &m, const Pad &p) {
    m.w32(kBall + 4, m.u32(kBall + 4) + 16);
    return l.frame(m, kManager, p);
}

void test_play() {
    Fake m;
    Logic l;
    Result r = live(l, m, {});
    CHECK(r.view.screen == Screen::Play && !r.view.marker && r.action.kind == Action::None); // the game points at the player with the ball itself
    CHECK(r.view.marker_x == int((256 - 100) * 1.25) && r.view.marker_y == int((240 - 100) * 1.25));
    CHECK((r.taken & (kA | kB | kX | kY | kUp)) == (kA | kB | kX | kY | kUp));
    CHECK(!(r.taken & (kStart | kSelect | kL | kR))); // the game's own; Select only when it offers the time-out

    // the run: a point ahead of the holder, on every frame; the circle pad at any angle
    for (int i = 0; i < 6; i++) r = live(l, m, press(0, kLeft));
    CHECK(r.action.kind == Action::Run && r.action.player == 1);
    CHECK(r.action.world_x == (256 - 48) << 12 && r.action.world_z == 240 << 12);
    Pad stick;
    stick.x = 0.6f, stick.y = -0.8f;
    r = live(l, m, stick);
    CHECK(r.action.kind == Action::Run && std::abs(r.action.world_x - (256 * 4096 + int(48 * 0.6 * 4096))) < 8);
    CHECK(std::abs(r.action.world_z - (240 * 4096 - int(48 * 0.8 * 4096))) < 8);
    CHECK(live(l, m, {}).action.kind == Action::None);

    // Y held: the directions stay the game's, which moves the view
    r = live(l, m, press(0, kY | kLeft));
    CHECK(r.action.kind == Action::None && !(r.taken & kLeft) && (r.taken & kY));

    // the pass, to the side held; the shot, at the goal behind their keeper
    r = live(l, m, press(kA, kRight));
    CHECK(r.action.kind == Action::Kick && r.action.world_x == 330 << 12 && r.action.world_z == 220 << 12);
    r = live(l, m, press(kA, kLeft));
    CHECK(r.action.kind == Action::Kick && r.action.world_x == 180 << 12);
    r = live(l, m, press(kB));
    CHECK(r.action.kind == Action::Kick && r.action.world_x == 256 << 12 && r.action.world_z == (60 - 14) << 12);
    CHECK(live(l, m, press(0, kA)).action.kind == Action::None); // held, not pressed

    // with the game's goals: between the posts even when their keeper has come out, and "Shoot" only in range
    const int goals[8] = {212, -6, 299, 25, 212, 375, 299, 448};
    for (uint32_t i = 0; i < 8; i++) m.w32(0x08B44340 + 0xEC + 4 * i, uint32_t(goals[i]) << 12);
    m.w8(0x08B44340 + 0xC8, 128);
    const auto shoot_shown = [&] {
        const Result at = live(l, m, press(0));
        return std::any_of(at.view.hints.begin(), at.view.hints.end(), [](const auto &h) { return std::string(h.text) == "Shoot"; });
    };
    m.ball(170, 80, 1);
    r = live(l, m, press(kB));
    CHECK(r.action.kind == Action::Kick && r.action.world_x == int(255.5 * 4096) && r.action.world_z == 17 << 12);
    CHECK(shoot_shown());
    m.ball(170, 200, 1);
    CHECK(!shoot_shown());
    m.ball(256, 145, 1); // 120 from the line: too far for a player whose kicks are short
    CHECK(shoot_shown());
    m.w8(0x15010000 + 1 * 0x1000 + 0x8E, 0x40);
    CHECK(!shoot_shown());
    m.w8(0x15010000 + 1 * 0x1000 + 0x8E, 0);
    m.ball(256, 240, 1);

    // the game's own shoot button when it shows it, and its time-out
    m.area(0, 0x15, 10, 5, 30, 30);
    m.area(1, 0x14, 29, 0, 30, 30);
    r = live(l, m, press(kB));
    CHECK(r.action.kind == Action::Press && r.action.x == 114 && r.action.y == 64);
    r = live(l, m, press(kSelect));
    CHECK(r.action.kind == Action::Press && r.action.x == 304 && (r.taken & kSelect));
    m.area(2, 0x16, 9, 0, 30, 30); // the tactics of a match of 11
    r = live(l, m, press(kX));
    CHECK(r.action.kind == Action::Press && r.action.x == 104 && r.action.y == 14);
}

void test_defence() {
    Fake m;
    Logic l;
    m.ball(256, 200, 17);
    Result r = live(l, m, {});
    CHECK(r.view.marker && r.view.marker_y == int((240 - 100) * 1.25)); // our player nearest to the ball
    CHECK(r.view.hints.size() == 2 && std::string(r.view.hints[0].text) == "Go for the ball");
    r = live(l, m, press(kX));
    CHECK(r.action.kind == Action::None);
    r = live(l, m, {});
    CHECK(r.view.marker_y == int((220 - 100) * 1.25)); // another one
    r = live(l, m, press(kA));
    CHECK(r.action.kind == Action::Run && r.action.player != 1 && r.action.world_x == 256 << 12);
    int frames = 1;
    while (frames < 100 && live(l, m, {}).action.kind == Action::Run) frames++;
    CHECK(frames == 45);
    // a pass on its way to one of ours: the kick is taken before the ball is there
    m.ball(200, 230, -1, 2);
    r = live(l, m, press(kA));
    CHECK(r.action.kind == Action::Kick);
}

void test_set_piece() {
    Fake m;
    Logic l;
    Result r;
    for (int i = 0; i < 8; i++) r = l.frame(m, kManager, press(0, kUp));
    CHECK(r.action.kind == Action::None); // nobody moves until the kick: the direction only aims
    r = l.frame(m, kManager, press(kA, kRight));
    CHECK(r.action.kind == Action::Kick && r.action.world_x == 330 << 12);

    // a penalty, its kicker still on his way: A does not send him anywhere, then it kicks
    m.w32(0x08B1E0C0, 0x15005000), m.w8(0x15005000 + 0x1A8, 4);
    m.ball(256, 240, -1);
    Logic other;
    r = live(other, m, press(kA));
    CHECK(r.action.kind == Action::None && r.taken & kA);
    CHECK(live(other, m, press(0)).action.kind == Action::None && live(other, m, press(0, kUp)).action.kind == Action::None);
    m.ball(256, 240, 1);
    CHECK(live(other, m, press(kA)).action.kind == Action::Kick);
    m.w8(0x15005000 + 0x1A8, 0), m.ball(300, 240, -1);
    CHECK(live(other, m, press(kA)).action.kind != Action::None);

    // where to shoot: the button of the shoot-outs counts only when the game draws it
    m.scene(kAction, 15);
    m.area(0, 0x23, 8, 18, 48, 45), m.area(1, 0x24, 14, 18, 48, 45), m.area(2, 0x26, 26, 0, 60, 40), m.area(3, 0x27, 26, 0, 60, 40);
    r = other.frame(m, kManager, press(0));
    CHECK(r.view.choice && r.view.area.id == 0x23 && r.view.hints.size() == 1);
    m.w8(kLayout + 0x24 + 0x4C * 2 + 5, 1);
    r = other.frame(m, kManager, press(0));
    CHECK(r.view.choice && r.view.area.id == 0x23 && r.view.hints.size() == 2);
}

// While a penalty is set up nobody runs, even with its kicker on the ball: the game waits for him to stand still.
void test_penalty() {
    for (const uint32_t piece : {4u, 8u}) {
        Fake m;
        Logic l;
        m.w32(0x08B1E0C0, 0x15004000);
        CHECK(live(l, m, press(0, kUp)).action.kind == Action::Run);
        m.w8(0x15004000 + 0x1A8, piece);
        const Result r = live(l, m, press(0, kUp));
        CHECK(r.action.kind == Action::None && (r.taken & (kA | kB)) == (kA | kB));
        m.w8(0x15004000 + 0x1A8, 0);
        CHECK(live(l, m, press(0, kUp)).action.kind == Action::Run);
    }
}

void test_choice() {
    Fake m;
    Logic l;
    m.scene(kAction, 0x0B, 0x0C); // a duel: two commands, the techniques between them
    m.area(0, 0x2D, 0, 20, 140, 40);
    m.area(1, 0x2E, 18, 20, 140, 40);
    m.area(2, 0x04, 14, 20, 40, 40);
    m.area(3, 0x31, 0, 5, 40, 40, 2, 1); // hidden
    m.area(4, 0x32, 0, 5, 40, 40, 7);    // a picture, not a button
    CHECK(read_areas(m).size() == 3);
    Result r = l.frame(m, kManager, {});
    CHECK(r.view.choice && r.view.area.id == 0x2D && !r.view.marker);
    r = l.frame(m, kManager, press(kRight));
    CHECK(r.view.area.id == 0x04);
    r = l.frame(m, kManager, press(0, kRight)); // still held: one step a press
    CHECK(r.view.area.id == 0x04);
    l.frame(m, kManager, {});
    r = l.frame(m, kManager, press(kRight));
    CHECK(r.view.area.id == 0x2E);
    r = l.frame(m, kManager, press(kA));
    CHECK(r.action.kind == Action::Press && r.action.x == 249 && r.action.y == 219);
    r = l.frame(m, kManager, press(kB));
    CHECK(r.action.kind == Action::None);
    r = l.frame(m, kManager, press(kX));
    CHECK(r.action.kind == Action::Press && r.action.x == 159);
    m.no_areas(); // the techniques: B goes back
    m.area(0, 0x2F, 0, 20, 140, 40);
    m.area(1, 0x04, 14, 20, 40, 40);
    r = l.frame(m, kManager, press(kB));
    CHECK(r.view.area.id == 0x2F && r.action.kind == Action::Press && r.action.x == 159);

    // before a match: Start, Menu and the small button of the corner, never chosen first
    m.no_areas();
    m.scene(kPlacement, 0x0E);
    m.area(0, 0x0E, 29, 0, 30, 30);
    m.area(1, 0x01, 5, 20, 80, 40);
    m.area(2, 0x02, 19, 20, 80, 40);
    r = l.frame(m, kManager, press(kA));
    CHECK(r.view.area.id == 0x01 && r.action.kind == Action::Press);
    m.area(3, 0x0F, 29, 3, 30, 30); // the same screen in a match of 11
    m.area(4, 0x10, 9, 0, 30, 30);
    CHECK(l.frame(m, kManager, {}).view.area.id == 0x01);
    r = l.frame(m, kManager, press(0, kL | kUp));
    CHECK(!(r.taken & kUp) && (r.taken & kA)); // L held: the view

    // nothing to choose: the game keeps its buttons
    m.no_areas();
    r = l.frame(m, kManager, press(kA));
    CHECK(r.taken == 0 && r.action.kind == Action::None && r.view.screen == Screen::None);
    m.scene(kPlacement, 8); // the rival's substitutions: a tap goes on
    r = l.frame(m, kManager, press(kA));
    CHECK(r.taken == kA && r.action.kind == Action::Press && r.action.x == 160 && r.action.y == 120);
    m.scene(kAction, 0x17); // a place of the field: a team-mate, as a point of the picture
    r = l.frame(m, kManager, press(kA, kRight));
    CHECK(r.action.kind == Action::Press && r.action.x == int((330 - 100) * 1.25) && r.action.y == int((220 - 100) * 1.25));
}

void test_placement() {
    Fake m;
    Logic l;
    m.scene(kPlacement, 0x0E);
    m.area(0, 0x01, 5, 20, 80, 40);
    m.area(1, 0x02, 19, 20, 80, 40);
    m.ball(256, 200, -1);
    // R held: the direction moves the player nearest to the ball (1, at 256,240; the camera at 100,100), whose feet
    // are 12 under the stylus
    Result r = l.frame(m, kManager, press(0, kR));
    CHECK(r.action.kind == Action::None && r.view.marker && r.view.marker_x == 195 && r.view.marker_y == 175);
    CHECK((r.taken & (kA | kB | kX | kY | kR | kUp)) == (kA | kB | kX | kY | kR | kUp) && !r.view.choice && r.given == 0);
    r = l.frame(m, kManager, press(0, kR | kRight));
    CHECK(r.action.kind == Action::Move && r.action.player == 1 && r.action.x == 258 && r.action.y == 228);
    // X: from left to right, then down the field: 2 (180,220), 3 (330,220), 1 (256,240)
    r = l.frame(m, kManager, press(kX, kR));
    CHECK(r.view.marker_x == int((180 - 100) * 1.25));
    r = l.frame(m, kManager, press(kX, kR));
    CHECK(r.view.marker_x == int((330 - 100) * 1.25) && r.given == kRight); // near the edge: the view follows
    r = l.frame(m, kManager, press(kX, kR));
    CHECK(r.view.marker_x == 195 && r.given == 0);
    r = l.frame(m, kManager, {});
    CHECK(r.action.kind == Action::None && r.view.choice && r.view.area.id == 0x01 && !r.view.marker);
    // X: next to the ball, in 15 steps; Y: 56 away from it
    r = l.frame(m, kManager, press(kX));
    CHECK(r.action.kind == Action::Move && r.action.player == 1 && r.action.x == 256 && r.action.y == 226); // 240 to 204
    int steps = 1, feet = 0;
    for (; steps < 30; steps++) {
        r = l.frame(m, kManager, {});
        if (r.action.kind != Action::Move) break;
        feet = r.action.y + 12;
    }
    CHECK(steps == 15 && feet >= 200 && feet < 212); // the ball is at 200
    r = l.frame(m, kManager, press(kY));
    CHECK(r.action.kind == Action::Move && r.action.y == int(std::lround(240 + 56.0 / 15)) - 12);
    r = l.frame(m, kManager, press(kA)); // Start still answers
    CHECK(r.action.kind == Action::Press);
    m.w8(kScene + 0x31, 1); // the screen does not take the stylus yet
    r = l.frame(m, kManager, press(0, kR | kRight));
    CHECK(r.action.kind == Action::None && !r.view.marker);
}

void test_select() {
    StartSelect which;
    CHECK(!which.is_select(0) && which.is_select(kSelect) && which.is_select(0) && !which.is_select(kStart));
    CHECK(split_select(kStart | kA, true) == (kSelect | kA) && split_select(kStart, false) == kStart);
    Fake m;
    Logic l;
    m.scene(0x00F3EAE0, 7); // the time-out: Continue and Menu, as before a kick-off
    m.area(0, 0x01, 5, 20, 80, 40);
    m.area(1, 0x02, 19, 20, 80, 40);
    CHECK(l.frame(m, kManager, press(kA)).view.area.id == 0x01);
}

void test_replay() {
    Fake m;
    Logic l;
    m.scene(kAction, 0x3D, 0x25); // after a goal: Watch again, Return to the match
    m.area(0, 0x1A, 9, 6, 140, 40);
    m.area(1, 0x1B, 9, 14, 140, 40);
    CHECK(l.frame(m, kManager, press(kA)).view.area.id == 0x1B);
    l.frame(m, kManager, {});
    CHECK(l.frame(m, kManager, press(kUp)).view.area.id == 0x1A);
}

void test_shot_power() {
    Fake m;
    Logic l;
    m.scene(kAction, 0x30, 1); // the shot, four strengths, OK, and the arrow back
    m.area(0, 0x01, 0, 20, 139, 39);
    for (int i = 0; i < 4; i++) m.area(1 + i, uint8_t(0x28 + i), 15 + 2 * i, 20, 17, 39);
    m.area(5, 0x02, 25, 20, 59, 35);
    m.area(6, 0x03, 28, 17, 29, 29);
    CHECK(l.frame(m, kManager, press(kA)).view.area.id == 0x02); // A again shoots
    l.frame(m, kManager, {});
    CHECK(l.frame(m, kManager, press(kLeft)).view.area.id == 0x2B);
    l.frame(m, kManager, {});
    const Result r = l.frame(m, kManager, press(kB));
    CHECK(r.action.kind == Action::Press && r.action.x > 280 && r.action.y < 200);
}

void test_tactics() {
    Fake m;
    Logic l;
    m.scene(kAction, 0x1A, 0x4F); // the special tactics: two arrows, Cancel, and the one shown, « hidden » for the list
    const uint32_t sub = 0x15030000;
    m.w32(kManager + 0x30, sub);
    m.w32(sub, 0x00F3E298);
    m.area(0, 0x03, 28, 21, 29, 29);
    m.area(1, 0x2D, 3, 25, 199, 39, 1, 5);
    m.area(2, 0x10, 0, 20, 24, 39);
    m.area(3, 0x11, 23, 20, 24, 39);
    Result r = l.frame(m, kManager, press(kA));
    CHECK(r.action.kind == Action::Press && r.action.x == 129 && r.action.y == 219 && r.view.area.id == 0x2D);
    CHECK((r.taken & (kA | kB | kLeft)) == (kA | kB | kLeft));
    r = l.frame(m, kManager, press(kRight));
    CHECK(r.action.kind == Action::Press && r.action.x > 230 && r.view.area.id == 0x2D);
    CHECK(l.frame(m, kManager, press(0, kRight)).action.kind == Action::None); // held: once
    l.frame(m, kManager, {});
    CHECK(l.frame(m, kManager, press(kLeft)).action.x < 30);
    CHECK(l.frame(m, kManager, press(kB)).action.x > 280);
}

void test_teams() {
    Fake m;
    Logic l;
    m.scene(0x00F4014C, 4, 1); // the teams before a match: Info and Next
    m.area(0, 0x09, 0, 20, 66, 26);
    m.area(1, 0x0A, 25, 20, 66, 26);
    Result r = l.frame(m, kManager, press(kA));
    CHECK(r.view.area.id == 0x0A && r.action.kind == Action::Press && r.action.x == 282);
    l.frame(m, kManager, {});
    r = l.frame(m, kManager, press(kLeft));
    CHECK(r.view.area.id == 0x09 && r.action.kind == Action::None);
    m.scene(0x00F4014C, 4, 0); // the names still come in: the game's own A
    r = l.frame(m, kManager, press(kA));
    CHECK(r.taken == 0 && r.action.kind == Action::None);
}

void test_elsewhere() {
    Fake m;
    Logic l;
    m.scene(0x00F3E900, 4); // the map
    Result r = l.frame(m, kManager, press(kA, kUp));
    CHECK(r.taken == 0 && r.action.kind == Action::None && r.view.screen == Screen::None && r.view.hints.empty());
    r = l.frame(m, 0, press(kA));
    CHECK(r.taken == 0);
}

// The rivals' new places, by roster id: {x, z}; the other writes are bytes of their stats.
std::map<int, std::pair<int, int>> sent(const std::vector<game::match_ai::Write> &writes) {
    std::map<int, std::pair<int, int>> out;
    for (size_t i = 0; i < writes.size(); i++) {
        if (writes[i].size != 4) continue;
        CHECK(i + 1 < writes.size() && writes[i + 1].address == writes[i].address + 4);
        const int id = int((writes[i].address - 0x15010300) / 0x1000);
        out[id] = {int(writes[i].value >> 12), int(writes[i + 1].value >> 12)};
        i++;
    }
    return out;
}

void test_match_difficulty() {
    using namespace game::match_ai;
    CHECK(level_from_text("hard") == kHard && level_from_text("expert") == kExpert && level_from_text("") == kNormal);
    Given given;
    Fake m; // ours attack the goal at the top
    m.w32(kManager + 0x30, 0x15001800);
    m.w32(0x15001800, 0x00F3D9C8);
    m.player(0, 307, 720, 1);
    m.player(1, 300, 400, 2);
    m.player(2, 200, 300, 3);
    m.player(3, 420, 420, 4);
    m.player(16, 307, 45, 1);
    m.player(17, 300, 330, 2);
    m.player(18, 210, 250, 3);
    m.player(19, 430, 300, 4);
    for (int id = 16; id < 20; id++) m.w8(0x15010300 + uint32_t(id) * 0x1000 + 0x1C, 0x2D);
    m.ball(300, 400, 1);
    CHECK(frame(m, kManager, kNormal, given).empty()); // the original game: nothing is touched
    auto to = sent(frame(m, kManager, kHard, given));
    CHECK(to.size() == 3 && !to.count(16));
    CHECK(to[17] == std::make_pair(300, 394));       // onto the holder, goal-side
    CHECK(to[18].second < 300 && to[18].second > 270); // between our forward and their goal
    m.w8(0x15010300 + 17 * 0x1000 + 0x1C, 0x18);     // a dribble: not an ordinary run
    CHECK(!sent(frame(m, kManager, kHard, given)).count(17));
    m.w8(0x15010300 + 17 * 0x1000 + 0x1C, 0x2D);
    m.ball(300, 380, -1); // a loose ball: one goes for it, two in expert
    to = sent(frame(m, kManager, kHard, given));
    CHECK(to.size() == 1 && to[17] == std::make_pair(300, 380));
    CHECK(sent(frame(m, kManager, kExpert, given)).size() == 2);
    m.ball(210, 250, 18); // theirs: the most advanced runs ahead of the ball
    to = sent(frame(m, kManager, kHard, given));
    CHECK(to.size() == 1 && to.count(17) && to[17].second > 250);
    m.scene(kAction, 0x0B); // a duel's menu: nobody is moved
    CHECK(sent(frame(m, kManager, kExpert, given)).empty());
    // a match of four, on its small field: they mark towards its goal, and stay inside
    m.scene(kAction, 4);
    m.w32(0x15001800, 0x00F3F4F0);
    const int field[4] = {64, 25, 448, 375};
    for (uint32_t k = 0; k < 4; k++) m.w32(0x08B4441C + 4 * k, uint32_t(field[k] * 4096));
    m.player(0, 212, 365, 1);
    m.player(1, 300, 250, 2);
    m.player(2, 60, 200, 3); // near the side
    m.player(3, 420, 340, 4);
    m.ball(300, 250, 1);
    to = sent(frame(m, kManager, kHard, given));
    CHECK(to.size() >= 2 && !to.count(16));
    for (const auto &[id, at] : to) CHECK(at.first >= 74 && at.first <= 438 && at.second >= 43 && at.second <= 357);
    m.ball(20, 200, -1); // out of its left side
    to = sent(frame(m, kManager, kHard, given));
    CHECK(to.size() == 1 && to.begin()->second == std::make_pair(74, 200));
    m.w32(0x15001800, 0x00F3D9C8);
    m.scene(kAction, 0x0B);

    // the stats, 0x74 to 0x7A, from the player's own, 0x7B to 0x81: the rivals' only, once and for all
    const uint32_t rival = 0x15010000 + 17 * 0x1000, mine = 0x15010000 + 1 * 0x1000;
    for (uint32_t k = 0; k < 7; k++) m.w8(rival + 0x74 + k, 40), m.w8(rival + 0x7B + k, 40), m.w8(mine + 0x7B + k, 40);
    m.w8(rival + 0x76, 60); // a bonus of his gear, above
    for (int twice = 0; twice < 2; twice++) {
        const auto writes = frame(m, kManager, kExpert, given);
        CHECK(writes.size() == (twice ? 0u : 7u));
        for (const Write &w : writes) m.w8(w.address, w.value);
    }
    CHECK(m.u8(rival + 0x74) == 72 && m.u8(rival + 0x76) == 72 && m.u8(rival + 0x7B) == 40 && m.u8(mine + 0x74) == 0);

    // our team is much stronger: the rivals are brought to a share of it
    const auto play = [&](int level) {
        for (const Write &w : frame(m, kManager, level, given)) m.w8(w.address, w.value);
    };
    for (uint32_t k = 0; k < 7; k++) m.w8(mine + 0x7B + k, 120);
    play(kHard);
    CHECK(m.u8(rival + 0x74) == 108 && m.u8(rival + 0x76) == 108);
    play(kExpert);
    CHECK(m.u8(rival + 0x74) == 180);
    play(kHard); // a lower level chosen during the match
    CHECK(m.u8(rival + 0x74) == 108 && m.u8(rival + 0x7A) == 108);
    play(kNormal);
    CHECK(m.u8(rival + 0x74) == 40 && m.u8(rival + 0x76) == 60 && m.u8(rival + 0x7A) == 40); // his gear's bonus too
    // our strongest goes out during the match: the stats he had come back all the same
    play(kExpert);
    for (uint32_t k = 0; k < 7; k++) m.w8(mine + 0x7B + k, 90);
    play(kNormal);
    CHECK(m.u8(rival + 0x74) == 40 && m.u8(rival + 0x76) == 60);
    // a savestate of expert, opened at normal in another run: his own
    play(kExpert);
    given = {};
    play(kNormal);
    CHECK(m.u8(rival + 0x74) == 40 && m.u8(rival + 0x7A) == 40);
    m.w8(rival + 0x76, 60);
    CHECK(frame(m, kManager, kNormal, given).empty());
    // a keeper far above our team: expert's kicks follow him, not their guard; hard's do not
    const uint32_t keeper = 0x15010000;
    for (uint32_t k = 0; k < 7; k++) m.w8(keeper + 0x7B + k, 40), m.w8(mine + 0x7B + k, 40);
    m.w8(keeper + 0x7B + 3, 200);
    m.w8(rival + 0x76, 40);
    play(kExpert);
    CHECK(m.u8(rival + 0x74) == 218 && m.u8(rival + 0x77) < 218);
    play(kHard);
    CHECK(m.u8(rival + 0x74) == 44);
    CHECK(rival_stat(64, tuning(kExpert), 35, 64) == 115); // stronger than us: their percentage alone
}

void test_text_speed() {
    using namespace game::text_speed;
    set("fast");
    CHECK(speed == kFast);
    set("instant");
    CHECK(speed == kInstant);
    set("game");
    CHECK(speed == kGame);
    CHECK(count(kGame, 40, 20) == 40);
    CHECK(count(kFast, 40, 20) == 240 && count(kFast, 240, 20) == 240 && count(kFast, -1, 20) == -1);
    CHECK(count(kInstant, 0, 20) + 1000 < 0);
    // the game's printer (ina_main3ogre + 0x3DE6C, step 3): every page ends, one of a single letter too
    for (int s : {int(kGame), int(kFast), int(kInstant)}) {
        for (int letters : {0, 1, 2, 3, 60}) {
            int16_t n = 0;
            int shown = 0, frames = 0;
            for (bool full = false; !full && frames < 200; frames++) {
                n = int16_t(count(s, n, letters) + 50);
                if (n < 0) n = int16_t(letters * 100);
                if (n > 100) {
                    do shown++, n = int16_t(n - 100);
                    while (shown < letters && n > 100);
                }
                full = shown >= letters;
            }
            CHECK(shown >= letters && (s != kInstant || frames <= 3));
        }
    }
    CHECK(writing(0x02, 3) && !writing(0x02, 4) && !writing(0x12, 3) && !writing(0x42, 3) && !writing(0, 3));
}

void test_free_band() {
    using frontend::Rect;
    frontend::ScreenLayoutResult l;
    l.src[0] = {0, 0, 400, 240};
    l.src[1] = {0, 0, 320, 240};
    // the two screens one above the other in the middle of the window: a side
    const Rect stacked[2] = {{400, 0, 400, 240}, {440, 240, 320, 240}};
    Rect b = frontend::free_band({0, 0, 1200, 480}, l, stacked);
    CHECK(b.w == 400 && b.h == 480 && (b.x == 0 || b.x == 800));
    // the window full of screens: no place
    const Rect full[2] = {{0, 0, 400, 240}, {400, 0, 320, 240}};
    CHECK(frontend::free_band({0, 0, 720, 240}, l, full).w == 0);
    // a touch screen drawn wider: beside its own 320 columns, but not under the small screen over it
    l.src[1] = {0, 0, 420, 240};
    l.framed = true;
    const Rect wide[2] = {{0, 10, 100, 60}, {0, 0, 840, 480}};
    b = frontend::free_band({0, 0, 840, 480}, l, wide);
    CHECK(b.x == 740 && b.w == 100 && b.h == 480);
}

// A volume set between the opening of a music and its first sound, which stops the console's own code.
void test_music_volume() {
    using game::music_volume::waiting;
    constexpr uint32_t kList = 0x002CB5A0, kOther = 0x14BEF000, kMusic = 0x14BEF450, kRequest = 0x0FFFFE60;
    struct Sound : Fake {
        bool readable(uint32_t a, uint32_t) const override { return a >= 0x00100000; }
        void w16(uint32_t a, uint32_t v) { w8(a, v), w8(a + 1, v >> 8); }
    } m;
    m.w32(kList, kOther);
    m.w32(kOther, 0x01000001);
    m.w32(kOther + 904, kMusic);
    m.w32(kMusic, 0x02000007);
    m.w8(kMusic + 478, 2); // two voices counted, none there
    m.w32(kMusic + 48, 127u << 16);
    m.w16(kRequest + 12, 80);
    const auto apply = [&](const std::vector<game::match_ai::Write> &writes) {
        for (const auto &w : writes) w.size == 1 ? m.w8(w.address, w.value) : m.w32(w.address, w.value);
        return !writes.empty();
    };
    m.w16(kMusic + 60, 0x1234);
    CHECK(!apply(waiting(m, 0, kRequest)));          // no music
    CHECK(!apply(waiting(m, 0x02000008, kRequest))); // closed since
    CHECK(!apply(waiting(m, 0x01000001, kRequest))); // no voice counted: the game does nothing wrong
    m.w16(kRequest + 14, 2);
    CHECK(!apply(waiting(m, 0x02000007, kRequest))); // a fade to another volume
    m.w16(kRequest + 14, 0);
    CHECK(apply(waiting(m, 0x02000007, kRequest)));
    CHECK(m.u32(kMusic + 48) == 80u << 16 && m.u32(kMusic + 56) == 80u << 16);
    CHECK(m.u16(kMusic + 60) == 0 && m.u8(kMusic + 44) == 80);
    m.w16(kRequest + 14, 2);
    CHECK(apply(waiting(m, 0x02000007, kRequest))); // a fade to the volume it has: the voices are written at once
    m.w8(kMusic + 17, 1);
    CHECK(!apply(waiting(m, 0x02000007, kRequest))); // it plays
    m.w8(kMusic + 17, 0);
    m.w8(kMusic + 18, 1);
    CHECK(!apply(waiting(m, 0x02000007, kRequest))); // the library is stopped: the game leaves at once
    m.w8(kMusic + 18, 0);
    m.w32(kMusic + 524, 0x002C8BD0);
    CHECK(apply(waiting(m, 0x02000007, kRequest))); // one voice of the two
    m.w32(kMusic + 528, 0x002C8D5C);
    CHECK(!apply(waiting(m, 0x02000007, kRequest))); // both are there
}

// The second way ([game] button_style = second): he stops with the direction, the pass is shown, L stops the match.
void test_second_way() {
    Fake m;
    Logic l;
    l.second_way = true;
    Result r = live(l, m, {});
    CHECK(!r.view.marker && r.view.player == 1 && r.view.target && r.taken & kL && !(r.taken & kR));
    r = live(l, m, press(0, kRight));
    CHECK(r.action.kind == Action::Run && r.action.player == 1 && r.action.world_x == (256 + 48) << 12);
    CHECK(r.view.target_x == int((330 - 100) * 1.25)); // the one on that side
    r = live(l, m, {});
    CHECK(r.action.kind == Action::Run && r.action.world_x == 256 << 12 && r.action.world_z == 240 << 12); // he stops
    CHECK(live(l, m, {}).action.kind == Action::None);
    r = live(l, m, press(kA, kLeft));
    CHECK(r.action.kind == Action::Kick && r.action.world_x == 180 << 12);

    // their ball: the best placed is picked by himself; X gives another, who stays; A goes for the ball while held
    m.ball(190, 200, 17);
    r = live(l, m, {});
    CHECK(r.view.player == 2 && !r.view.target);
    live(l, m, press(kX));
    r = live(l, m, {});
    CHECK(r.view.player == 1);
    r = live(l, m, press(0, kA));
    CHECK(r.action.kind == Action::Run && r.action.player == 1 && r.action.world_x == 190 << 12);
    CHECK(live(l, m, {}).action.kind == Action::Run && live(l, m, {}).action.kind == Action::None);
    m.ball(320, 215, -1, 3); // a pass flies to 3: he is ours at once, and goes for it by himself
    r = live(l, m, press(0, kUp));
    CHECK(r.view.player == 3 && r.action.kind == Action::None);

    // L held: the orders, until it is let go
    m.ball(256, 240, 1);
    for (int i = 0; i < 20; i++) r = l.frame(m, kManager, press(0, kL));
    CHECK(l.stopped() && r.action.kind == Action::None && !r.view.target);
    CHECK((r.taken & (kA | kB | kUp | kL)) == (kA | kB | kUp | kL));
    r = l.frame(m, kManager, press(0, kL | kRight));
    CHECK(r.view.player == 3);
    r = l.frame(m, kManager, press(kA, kL));
    CHECK(r.action.kind == Action::Path && r.action.first && r.action.player == 3);
    int places = 0;
    for (int i = 0; i < 20; i++) {
        r = l.frame(m, kManager, press(0, kL | kA | kLeft));
        if (r.action.kind != Action::Path) continue;
        places++;
        CHECK(!r.action.first && r.action.player == 3);
    }
    CHECK(places == 2);
    r = l.frame(m, kManager, press(0, kL));
    CHECK(r.action.kind == Action::Path && r.action.world_x == (330 - 60) << 12); // the end of it
    r = l.frame(m, kManager, press(kB, kL));
    CHECK(r.action.kind == Action::Path && r.action.first);
    l.frame(m, kManager, {});
    CHECK(!l.stopped());

    // a tap begins, a tap ends; the play stopping ends them too; a restart's kicker keeps his order
    l.frame(m, kManager, press(kL)), l.frame(m, kManager, {});
    CHECK(l.stopped());
    m.w32(0x08B1E0C0, 0x15005000), m.w8(0x15005000 + 0x1A8, 4);
    CHECK(l.frame(m, kManager, press(kA)).action.kind == Action::None);
    m.w8(0x15005000 + 0x1A8, 0);
    l.frame(m, kManager, press(kL)), l.frame(m, kManager, {});
    CHECK(!l.stopped());
    l.frame(m, kManager, press(kL));
    m.scene(kAction, 0x0B, 0x0C);
    l.frame(m, kManager, {});
    CHECK(!l.stopped() && l.second_way);

    // L let go before A and the direction: the run is finished, and what is still held does not replace it
    m.scene(kAction, 4, 0);
    live(l, m, {});
    for (int i = 0; i < 20; i++) l.frame(m, kManager, press(0, kL));
    l.frame(m, kManager, press(kA, kL));
    for (int i = 0; i < 4; i++) l.frame(m, kManager, press(0, kL | kA | kLeft));
    r = l.frame(m, kManager, press(0, kA | kLeft));
    CHECK(!l.stopped() && r.action.kind == Action::Path && !r.action.first && r.action.player == 1);
    CHECK(live(l, m, press(0, kA | kLeft)).action.kind == Action::None);
    CHECK(live(l, m, press(0, kLeft)).action.kind == Action::None);
    live(l, m, {});
    CHECK(live(l, m, press(0, kLeft)).action.kind == Action::Run);

    // the older way chosen in the menu while the match waits: it goes on
    live(l, m, {});
    l.frame(m, kManager, press(kL)), l.frame(m, kManager, {});
    CHECK(l.stopped());
    l.second_way = false;
    l.frame(m, kManager, {});
    CHECK(!l.stopped());
}

// "legend": the whole rival team, thought out at each frame. The same players as above.
void test_legend() {
    using namespace game::match_ai;
    CHECK(level_from_text("legend") == kLegend);
    Given given;
    Fake m; // ours attack the goal at the top
    m.w32(kManager + 0x30, 0x15001800);
    m.w32(0x15001800, 0x00F3D9C8);
    m.player(0, 307, 720, 1);
    m.player(1, 300, 400, 2);
    m.player(2, 200, 300, 3);
    m.player(3, 420, 420, 4);
    m.player(16, 307, 45, 1);
    m.player(17, 300, 330, 2);
    m.player(18, 210, 250, 3);
    m.player(19, 430, 300, 4);
    m.player(20, 300, 460, 5);
    for (int id = 16; id < 21; id++) m.w8(0x15010300 + uint32_t(id) * 0x1000 + 0x1C, 0x2D);
    m.w32(0x15010300 + 0x1000, 300 << 12), m.w32(0x15010304 + 0x1000, 400 << 12); // the holder stands still
    m.ball(300, 400, 1);
    auto to = sent(frame(m, kManager, kLegend, given));
    CHECK(!to.count(16)); // the keeper is the game's
    int near = 0;
    for (const auto &[id, place] : to) {
        CHECK(id >= 17 && id <= 20); // only rivals
        near += std::hypot(place.first - 300, place.second - 400) < 25;
    }
    CHECK(near >= 2);                                      // two onto the holder
    CHECK(to.count(19) && std::hypot(to[19].first - 420, to[19].second - 420) < 30); // and the next one marks a man of ours
    m.w8(0x15010300 + 18 * 0x1000 + 0x1C, 0x18);           // a dribble: not an ordinary run
    CHECK(!sent(frame(m, kManager, kLegend, given)).count(18));
    m.w8(0x15010300 + 18 * 0x1000 + 0x1C, 0x2D);
    m.ball(210, 250, 18); // theirs: open men within a pass of the holder, never the holder himself
    to = sent(frame(m, kManager, kLegend, given));
    CHECK(!to.empty() && !to.count(18));
    for (const auto &[id, place] : to) {
        const double d = std::hypot(place.first - 210, place.second - 250);
        CHECK(id > 16 && d > 48 && d < 167);
    }
    m.ball(300, 380, -1); // a loose ball
    to = sent(frame(m, kManager, kLegend, given));
    CHECK(!to.empty() && to.count(17));
    CHECK(sent(frame(m, kManager, kNormal, given)).empty());
    m.scene(kAction, 0x0B); // a duel's menu: nobody is moved
    CHECK(sent(frame(m, kManager, kLegend, given)).empty());

    // A pass: he goes to where it can be caught, ahead of the ball.
    game::match_legend::Field f;
    f.left = 76, f.near = 30, f.right = 538, f.far = 738, f.goal_x = 307, f.our_goal = 738, f.their_goal = 30;
    f.ball_x = 200, f.ball_z = 300, f.ball_vx = 2;
    game::match_legend::Man r;
    r.id = 17, r.rival = r.free = true, r.x = 320, r.z = 330;
    f.men = {r};
    const auto run = game::match_legend::frame(f);
    CHECK(run.size() == 1 && run[0].x > 260 && std::abs(run[0].z - 300) < 1);

    // A match of four, theirs: one stays behind, one gets free.
    f.men.clear();
    for (int i = 0; i < 4; i++) {
        r.id = 16 + i, r.keeper = i == 0, r.x = 200 + 60 * i, r.z = i == 0 ? 40 : 200 + 50 * i;
        f.men.push_back(r);
    }
    f.holder = 17, f.ball_vx = 0;
    CHECK(game::match_legend::frame(f).size() == 1);
    using game::match_legend::push;
    CHECK(push(-1, 1) == 1 && push(-1, 0) < 0.5 && push(2, 1) == -1 && push(0, 0) == 0 && push(1, 0) == 0);
}

} // namespace

int main() {
    test_play();
    test_second_way();
    test_defence();
    test_set_piece();
    test_penalty();
    test_choice();
    test_placement();
    test_select();
    test_replay();
    test_shot_power();
    test_tactics();
    test_teams();
    test_elsewhere();
    test_text_speed();
    test_match_difficulty();
    test_legend();
    test_free_band();
    test_music_volume();
    if (!failures) std::printf("test_button_play: ok\n");
    return failures ? 1 : 0;
}
