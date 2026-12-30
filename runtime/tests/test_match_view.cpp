// The match our own display reads (game/match_view.h), over a made-up memory laid out as the game's, with the game's
// functions played by the test: who faces whom, the commands with their cost and why one is refused, the choice between
// them, where the display puts it in windows of every size. And the names of the commands out of the two files (cartridge_names.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game/match_view.h"
#include "frontend/match_hud.h"
#include "game/cartridge_names.h"

#include <cstdio>
#include <map>

namespace game::cartridge_names { // from the game's files, not needed here
std::string command(int) { return {}; }
std::string team(int) { return {}; }
} // namespace game::cartridge_names

using namespace game::match_view;
namespace bp = game::button_play;

namespace {

int failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++;                                      \
    } while (0)

constexpr uint32_t kManager = 0x15000000, kScene = 0x15001000, kMatch = 0x15002000, kList = 0x15003000, kTable = 0x15100000,
                   kScratch = 0x15200000, kDuels = 0x15004000, kShots = 0x15005000, kBlocks = 0x15006000;

struct Fake final : bp::Memory, Calls {
    std::map<uint32_t, uint8_t> bytes;
    bool readable(uint32_t a, uint32_t) const override { return a >= 0x08000000; }
    uint8_t u8(uint32_t a) const override {
        const auto it = bytes.find(a);
        return it == bytes.end() ? 0 : it->second;
    }
    uint16_t u16(uint32_t a) const override { return uint16_t(u8(a) | u8(a + 1) << 8); }
    uint32_t u32(uint32_t a) const override { return u16(a) | uint32_t(u16(a + 2)) << 16; }
    void w8(uint32_t a, uint32_t v) { bytes[a] = uint8_t(v); }
    void w16(uint32_t a, uint32_t v) { w8(a, v), w8(a + 1, v >> 8); }
    void w32(uint32_t a, uint32_t v) { w16(a, v), w16(a + 2, v >> 16); }
    void text(uint32_t a, const char *s) {
        while (*s) w8(a++, uint8_t(*s++));
        w8(a, 0);
    }
    static uint32_t player_at(int id) { return 0x15010000 + uint32_t(id) * 0x1000; }

    Fake() {
        w32(0x08B1E390, 0x15000100); // the roster
        w32(0x15000108, kList);
        w16(0x15000118, 32);
        w32(kManager, 0x00F3CCA4);
        w32(kManager + 0x2C, kScene);
        w32(kScene, 0x00F3DEF8);
        w8(kScene + 0x0C, 4);
        w32(0x08B1E0C0, kMatch);
        w32(kMatch + 0x1FC, kShots), w32(kMatch + 0x200, kDuels), w32(kMatch + 0x204, kBlocks);
        w8(kMatch + 0x2D4, 1);
        w32(0x08B3D6C0 + 0x7D4, kTable);
        text(0x08B3D6E4, "Raimon"), text(0x08B3D730, "Made-up FC"), w16(0x08B3D730 + 0x20, 18);
        w8(0x08B40AE8, 2), w8(0x08B40AE9, 1);
        w32(0x08B40A60, 30 * 213 + 18);
        w32(0x08B442E0 + 0x48, 17);
        player(1, "Nate", 1, 2, 9), player(2, "Jack", 4, 3, 11), player(0, "Mark", 4, 1, 12);
        player(16, "Joe", 3, 1, 1), player(17, "Zed", 3, 2, 4);
        technique(1, 1, 0, 0, 0, 0), technique(11, 2, 0, 0, 0, 0), technique(12, 2, 0, 0, 0, 0);
        technique(200, 6, 25, 4, 0, 101), technique(201, 6, 40, 1, 1, 1), technique(20, 3, 0, 0, 0, 0), technique(30, 4, 0, 0, 0, 0);
    }
    void player(int id, const char *name, int element, int place, int shirt) {
        const uint32_t p = player_at(id);
        w32(kList + 4 * uint32_t(id), p);
        text(p + 0x1C, name);
        w8(p + 0x62, uint32_t(element));
        w16(p + 0x96, uint32_t(shirt));
        w32(p + 0x68, p + 0x100), w32(p + 0x84, p + 0x200);
        w16(p + 0x6C, 90), w16(p + 0x6E, 60);
        w16(p + 0x134, 80), w16(p + 0x136, 30);
        w8(p + 0x157, uint32_t(place));
        w32(p + 0x200, uint32_t(100 + id) << 12), w32(p + 0x204, 200u << 12);
    }
    void area(int entry, int id, int x, int y) { // a touch area of the game's picture, 40 by 20
        const uint32_t e = 0x08B2A6D8 + 0x24 + 0x4C * uint32_t(entry);
        w8(e + 1, uint32_t(id)), w32(e + 0x0C, uint32_t(x / 10)), w32(e + 0x10, uint32_t(y / 10)), w32(e + 0x2C, 40), w32(e + 0x30, 20);
    }
    void technique(int id, int kind, int tp, int element, int partners, int group) {
        const uint32_t r = kTable + 36 * uint32_t(id);
        w8(r, uint32_t(kind)), w16(r + 4, uint32_t(tp)), w8(r + 8, uint32_t(element)), w8(r + 0x0A, uint32_t(partners)), w8(r + 0x14, uint32_t(group));
    }

    // The game's functions.
    uint32_t list[8] = {}, asked_face = 99, asked_side = 99, asked_high = 99, asked_far = 99, asked_cheaper = 99, taken = 0, taken_at = 0;
    uint32_t us = 0, them = 0;
    bool challenge_won = false;
    std::map<uint32_t, uint32_t> why; // by command: the game's reason
    uint32_t scratch() override { return kScratch; }
    uint32_t call(uint32_t f, std::initializer_list<uint32_t> args) override {
        const uint32_t *a = args.begin();
        if (f == 0x00DB2C40) {
            us = a[1], asked_face = a[2], asked_side = a[3], asked_high = a[4];
            for (uint32_t i = 0; i < 8; i++) w32(a[5] + 4 * i, list[i]);
            return 8;
        }
        if (f == 0x00DB1BAC) {
            them = a[2], asked_cheaper = a[6], asked_far = a[8];
            CHECK(a[1] == us && a[4] == asked_face && a[5] == asked_side);
            const auto it = why.find(a[3]);
            w32(a[7], it == why.end() ? 0 : it->second);
            return it == why.end();
        }
        if (f == 0x00DD9738) return u16(a[0] + 4);
        if (f == 0x00DDF9F0) return 2;
        if (f == 0x00DFF758) return a[1] == 0 && challenge_won;
        taken_at = f, taken = a[1];
        CHECK(a[0] == kScene);
        return 0;
    }
    void duel(int with, int against) {
        w8(kScene + 0x0C, 11), w8(kScene + 0x0D, 12);
        w32(0x08B21204, uint32_t(with)), w32(0x08B21208, uint32_t(against));
        w8(kMatch + 0x19E, 1);
        const uint32_t r = kDuels + 24;
        for (uint32_t i = 4; i < 10; i++) w8(r + i, 0xFF);
        w8(r + 4, uint32_t(with)), w8(r + 7, uint32_t(against));
        w8(r + 0x12, 8), w8(r + 0x13, 15), w8(r + 0x14, 20);
    }
};

void test_play() {
    Fake f;
    const Match v = read(f, f, kManager);
    CHECK(v.on && v.play && v.score[0] == 2 && v.score[1] == 1 && v.seconds == 213);
    CHECK(v.team[0] == "Raimon" && v.team[1] == "Made-up FC" && v.team_number[1] == 18 && v.holder == 17);
    const Player &p = v.player[1];
    CHECK(p.on && p.name == "Nate" && p.element == 1 && p.shirt == 9 && !p.keeper && p.x == 101 && p.z == 200);
    CHECK(p.fp == 80 && p.fp_max == 90 && p.tp == 30 && p.tp_max == 60 && v.player[0].keeper && !v.player[5].on);
    CHECK(v.choice.face == Face::None && !v.choice.waiting && v.choice.commands.empty());
    CHECK(v.scene && !read(f, f, 0).on);
    f.w32(kScene, 0x00F3E58C); // the 3D scene of a shot
    CHECK(!read(f, f, kManager).on && read(f, f, kManager).scene);
    f.w32(kScene, 0x00F3DEF8);
    f.w32(kManager, 0x1234);
    CHECK(!read(f, f, kManager).on);
}

void test_duel() {
    Fake f;
    f.duel(17, 1); // the rival comes with the ball
    f.w8(kDuels + 24 + 8, 2);
    f.list[0] = 12, f.list[1] = 11, f.list[3] = 200, f.list[4] = 201;
    f.w8(kTable + 36 * 11 + 0x13, 2); // plain, no capability mark
    f.w8(kTable + 36 * 200 + 0x13, 2);
    f.w8(kTable + 36 * 201 + 0x13, 4);
    f.why[200] = 8, f.why[201] = 4, f.why[11] = 12;
    const Match v = read(f, f, kManager);
    const Choice &c = v.choice;
    CHECK(c.waiting && c.face == Face::Duel && c.defending && c.us == 1 && c.them == 17);
    CHECK((c.ours == std::vector<int>{1, 2}) && c.theirs == std::vector<int>{17});
    CHECK(c.form[0] == 20 && c.form[1] == 15);
    CHECK(f.us == Fake::player_at(1) && f.them == Fake::player_at(17) && f.asked_face == 0 && f.asked_side == 1 && f.asked_high == 0);
    CHECK(f.asked_cheaper == 1 && f.asked_far == 0);
    CHECK(c.commands.size() == 4);
    if (c.commands.size() == 4) {
        CHECK(c.commands[0].id == 12 && c.commands[0].place == 0 && c.commands[0].refusal == Refusal::None && !c.commands[0].technique());
        CHECK(c.commands[1].refusal == Refusal::NotNow && !c.commands[1].sign);
        const Command &t = c.commands[2];
        CHECK(t.place == 3 && t.technique() && t.cost == 25 && t.element == 4 && t.stage == 2 && t.series == '+' && t.sign == 'B' && t.refusal == Refusal::Partners);
        CHECK(c.commands[3].partners == 1 && c.commands[3].series == 'L' && c.commands[3].sign == 'B' && c.commands[3].refusal == Refusal::Energy);
    }
    CHECK(take_command(f, f, kManager, 3) && f.taken_at == 0x00D2FE28 && f.taken == 0x30);
    // the same with our ball, in the air
    Fake g;
    g.duel(1, 17);
    g.w8(kDuels + 24 + 0x12, 0);
    const Match w = read(g, g, kManager);
    CHECK(!w.choice.defending && w.choice.us == 1 && w.choice.them == 17 && w.choice.form[0] == 15 && w.choice.form[1] == 20);
    CHECK(g.asked_side == 0 && g.asked_high == 1);
    // chosen: the scene goes on, nothing waits any more
    g.w8(kScene + 0x0D, 13);
    CHECK(!read(g, g, kManager).choice.waiting && !take_command(g, g, kManager, 0));
}

void test_shot() {
    Fake f;
    f.w8(kScene + 0x0C, 13), f.w8(kScene + 0x0D, 33);
    f.w8(kMatch + 0x19F, 0);
    f.w8(kShots + 12, 17), f.w8(kShots + 13, 0), f.w8(kShots + 15, 0x20), f.w8(kShots + 21, 26), f.w8(kShots + 22, 20); // the rival shoots at our keeper
    f.list[0] = 30;
    const Match v = read(f, f, kManager);
    CHECK(v.choice.face == Face::Shot && v.choice.defending && v.choice.us == 0 && v.choice.them == 17 && v.choice.form[0] == 20 && v.choice.form[1] == 26);
    CHECK(f.asked_face == 1 && f.asked_side == 1 && f.asked_far == 1 && v.choice.commands.size() == 1);
    CHECK(take_command(f, f, kManager, 0) && f.taken_at == 0x00D2DA34 && f.taken == 0x2D);
    f.w8(kScene + 0x0D, 36); // chosen, or the other questions of a shot
    CHECK(read(f, f, kManager).choice.face == Face::None);
    f.w8(kScene + 0x0D, 33);
    // no record in use: nothing to ask
    f.w8(kMatch + 0x19F, 0xFF);
    CHECK(read(f, f, kManager).choice.face == Face::None);
    // Our long-shot command is the game's own listed one. Its badge does
    // not make a second unlisted technique appear or override a refusal.
    f.w8(kMatch + 0x19F, 0);
    f.w8(kShots + 12, 1), f.w8(kShots + 13, 16);
    f.technique(202, 7, 30, 2, 0, 0), f.technique(203, 7, 25, 4, 0, 0);
    f.w8(kTable + 36 * 202 + 0x13, 1), f.w8(kTable + 36 * 203 + 0x13, 8);
    f.list[0] = 202;
    f.why[202] = 4;
    const auto ours = read(f, f, kManager);
    CHECK(ours.choice.waiting && !ours.choice.defending && ours.choice.commands.size() == 1);
    if (ours.choice.commands.size() == 1)
        CHECK(ours.choice.commands[0].id == 202 && ours.choice.commands[0].sign == 'L' &&
              ours.choice.commands[0].refusal == Refusal::Energy);
}

void test_block() {
    Fake f;
    f.w8(kScene + 0x0C, 19), f.w8(kScene + 0x0D, 59);
    f.w8(kMatch + 0x1A3, 1);
    const uint32_t r = kBlocks + 48;
    f.w8(r + 0x20, 2), f.w8(r + 0x24, 17), f.w8(r + 0x28, 0xFF);
    f.list[2] = 200;
    CHECK(!read(f, f, kManager).choice.waiting); // its buttons are not there yet
    f.area(0, 0x2F, 10, 200), f.area(1, 0x03, 270, 150);
    f.w8(kMatch + 0x19F, 0), f.w8(kShots + 12, 17), f.w8(kShots + 21, 26), f.w8(kShots + 22, 20);
    Match v = read(f, f, kManager);
    CHECK(v.choice.waiting && v.choice.form[0] == 20 && v.choice.form[1] == 26);
    CHECK(v.choice.commands.size() == 2 && v.choice.commands[0].place == 0x2F && v.choice.commands[1].extra == Extra::LetGo);
    bp::Area button;
    CHECK(button_of(f, 0x2F, button) && button.cx() == 30 && button.cy() == 210 && !button_of(f, 0x2C, button));
    Chooser chooser;
    bp::Pad none, b;
    b.down = b.held = bp::kB;
    chooser.frame(v, none, -1);
    CHECK(chooser.frame(v, b, -1).take == 0x03);
    f.area(2, 0x2C, 100, 100);
    CHECK(read(f, f, kManager).choice.commands.back().extra == Extra::NextPlayer);
    CHECK(v.choice.face == Face::Block && v.choice.defending && v.choice.us == 2 && v.choice.them == 17 && f.asked_face == 2 && f.asked_side == 0);
    CHECK(!take_command(f, f, kManager, 2) && f.taken_at == 0);
    // "next player", then the same button again: nothing is taken while the game changes its menu, then the next one
    Match w = v = read(f, f, kManager);
    for (int i = 0; i < 20; i++) chooser.frame(v, none, -1);
    bp::Pad a;
    a.down = a.held = bp::kA;
    CHECK(chooser.frame(v, none, 2).take == 0x2C);
    w.choice.us = 3;
    CHECK(chooser.frame(w, a, -1).take == -1);
    for (int i = 0; i < 40; i++) chooser.frame({}, none, -1); // no menu for a while
    CHECK(chooser.frame(w, none, -1).take == -1 && chooser.line() == 2);
    for (int i = 0; i < 20; i++) chooser.frame(w, none, -1);
    CHECK(chooser.frame(w, a, -1).take == 0x2C);
    f.why[200] = 8; // refused: still where the choice starts, A never lets the shot go by itself
    Chooser other;
    v = read(f, f, kManager);
    CHECK(other.frame(v, none, -1).take == -1 && other.line() == 0 && v.choice.commands[0].refusal == Refusal::Partners);
    f.why.clear();
    f.technique(200, 7, 25, 4, 0, 101);
    f.w8(kTable + 36 * 200 + 0x13, 8);
    f.w8(r + 0x24, 1), f.w8(r + 0x28, 16); // our own shot, to send on: the keeper is the one faced
    v = read(f, f, kManager);
    CHECK(!v.choice.defending && v.choice.them == 16 && !v.choice.commands.empty());
    if (!v.choice.commands.empty())
        CHECK(v.choice.commands[0].sign == 'C' && !v.choice.commands.back().sign);
    f.w8(r + 0x28, 0xFF); // no rival: the game takes none too
    v = read(f, f, kManager);
    CHECK(v.choice.waiting && v.choice.them == -1 && !v.choice.commands.empty() && v.choice.theirs.empty());
    f.w8(r + 0x20, 17); // the rival's choice
    CHECK(read(f, f, kManager).choice.face == Face::None);
}

void test_chooser() {
    Match v;
    v.choice.waiting = true, v.choice.face = Face::Duel, v.choice.us = 1;
    const int places[] = {0, 1, 2, 3, 5};
    for (const int p : places) {
        Command c;
        c.id = 100 + p, c.place = p;
        v.choice.commands.push_back(c);
    }
    v.choice.commands[0].refusal = Refusal::Energy;
    Chooser c;
    bp::Pad none, a, down, right, left, up;
    a.down = a.held = bp::kA, down.held = bp::kDown, right.held = bp::kRight, left.held = bp::kLeft, up.held = bp::kUp;
    const auto press = [&](const bp::Pad &p) {
        const auto r = c.frame(v, p, -1);
        c.frame(v, none, -1);
        return r;
    };
    CHECK(c.frame(v, right, -1).taken != 0 && c.line() == 1); // the first one the game accepts; a direction already held waits
    c.frame(v, none, -1);
    press(right);
    CHECK(c.line() == 1);
    press(left);
    CHECK(c.line() == 0);
    press(right), press(down);
    CHECK(c.line() == 3);
    press(down); // the last row has one line
    CHECK(c.line() == 4);
    press(down), press(right);
    CHECK(c.line() == 4);
    press(up);
    CHECK(c.line() == 2);
    CHECK(press(a).take == 2 && c.frame(v, a, -1).take == -1); // once, while the game closes its menu
    for (int i = 0; i < 20; i++) c.frame(v, none, -1);
    CHECK(c.frame(v, none, 4).take == 5 && c.line() == 4); // the mouse
    for (int i = 0; i < 20; i++) c.frame(v, none, -1);
    CHECK(c.frame(v, none, 0).take == 0 && c.frame(v, none, 1).take == 1); // after a refusal the next one is not held back
    v.choice.waiting = false;
    CHECK(c.frame(v, a, -1).taken == 0 && c.frame(v, a, 2).take == -1);
}

void test_places() {
    using namespace frontend::match_hud;
    const float sizes[][2] = {{1280, 720}, {1920, 1080}, {3840, 2160}, {1280, 960}, {720, 1280}, {870, 487}, {640, 480}, {3440, 1440}, {400, 240}};
    for (const auto &size : sizes)
        for (const float scale : {0.75f, 1.0f, 1.25f, 1.5f, 2.0f})
            for (const size_t count : {size_t(1), size_t(2), size_t(5), size_t(8), size_t(kMostCommands)}) {
                const Plan p = plan(size[0], size[1], scale, count);
                CHECK(p.score.w == plan(size[0], size[1], scale, 0).score.w); // still, when a choice comes
                CHECK(p.commands.size() == count && p.fit > 0 && p.bar.y > p.score.y + p.score.h);
                CHECK(p.side[0].w > 280 * p.fit && p.side[1].x + p.side[1].w <= size[0] + 0.5f); // the names and the gauges need it
                for (size_t i = 0; i < count; i++) {
                    const Box &b = p.commands[i];
                    CHECK(b.x >= p.side[0].x + p.side[0].w && b.x + b.w <= p.side[1].x && b.y >= p.band.y && b.y + b.h <= size[1]);
                    CHECK(command_at(p, b.x + b.w / 2, b.y + b.h / 2) == int(i));
                }
                CHECK(command_at(p, p.side[0].x + 1, p.band.y + 1) == -1 && command_at(p, size[0] / 2, p.bar.y - 1) == -1);
            }
}

void test_names() {
    std::vector<uint8_t> commands(36 * 3), texts(32 * 2);
    commands[36 + 0x18] = 1;
    commands[72 + 0x18] = 9; // no such text
    const char name[] = "\xBA" "clair"; // é, in the game's letters
    for (size_t i = 0; i < sizeof name; i++) texts[32 + i] = uint8_t(name[i]);
    const auto names = game::cartridge_names::read_commands(commands, texts);
    CHECK(names.size() == 3 && names[0].empty() && names[1] == "\xC3\xA9" "clair" && names[2].empty());
    CHECK(game::cartridge_names::read_commands({}, {}).empty());
    std::vector<uint8_t> teams(352 * 2);
    teams[0] = 'A', teams[0x20] = 7, teams[352] = 'B', teams[352 + 0x20] = 0x66, teams[352 + 0x21] = 2;
    const auto numbers = game::cartridge_names::read_teams(teams);
    CHECK(numbers.size() == 2 && numbers.at(7) == "A" && numbers.at(0x266) == "B");
}

} // namespace

void test_stages() {
    Fake f;
    f.w32(kScene, 0x00F3F250), f.w8(kScene + 0x0C, 0x0E); // the placement
    f.area(0, 1, 50, 200), f.area(1, 2, 190, 200), f.area(2, 0x0F, 290, 30);
    f.w32(0x08B442E0, 310u << 12), f.w32(0x08B442E4, 383u << 12);
    Match v = read(f, f, kManager);
    CHECK(v.on && v.scene && !v.play && v.stage == Stage::Placement && v.kick_off && v.buttons.size() == 2 && v.choice.face == Face::None);
    f.area(2, 0x15, 290, 30); // a button we don't know: the game's own screen stays
    CHECK(!read(f, f, kManager).on);
    f.area(2, 0x0F, 290, 30);
    f.w32(kScene, 0x00F3EAE0), f.w32(0x08B442E4, 100u << 12);
    v = read(f, f, kManager);
    CHECK(v.on && v.stage == Stage::TimeOut && !v.kick_off);

    // the rival's substitution: Joe's place goes to Zed, who was on the bench
    LineUps ups;
    f.w32(kScene, 0x00F3DEF8), f.w8(kScene + 0x0C, 4);
    f.player(16, "Joe", 3, 5, 1), f.player(17, "Zed", 3, 13, 4);
    v = read(f, f, kManager), ups.frame(v);
    CHECK(v.play && v.changes.empty());
    f.w32(kScene, 0x00F3F250), f.w8(kScene + 0x0C, 5);
    f.player(16, "Joe", 3, 13, 1), f.player(17, "Zed", 3, 5, 4);
    v = read(f, f, kManager), ups.frame(v); // changed before its screen is there
    CHECK(v.on && v.changes.empty());
    f.w8(kScene + 0x0C, 8);
    v = read(f, f, kManager), ups.frame(v);
    CHECK(v.on && v.stage == Stage::Change && v.changes.size() == 1 && v.changes[0].out == 16 && v.changes[0].in == 17);
    LineUps late; // a state loaded there: nothing is known, the game's own screen stays
    v = read(f, f, kManager), late.frame(v);
    CHECK(!v.on && v.scene && v.changes.empty());
}

void test_figures() {
    Fake f;
    f.w32(kScene, 0x00F4066C), f.w8(kScene + 0x0C, 6), f.w8(kMatch + 0x19C, 8);
    constexpr uint32_t kFigures = 0x08B3D6C4, kGoals = 0x15300000;
    f.w32(kFigures, 200), f.w32(kFigures + 16, 100);
    f.w16(kFigures + 4, 2), f.w16(kFigures + 6, 3), f.w8(kFigures + 0x0B, 7), f.w8(kFigures + 16 + 0x0B, 120);
    f.w32(kMatch + 0x1C4, kGoals);
    f.w32(kMatch + 0x1C8, 31), f.w32(kMatch + 0x1D8, 1);           // ours: the records 31, 0 and 1
    f.w32(kMatch + 0x1CC, 0xFFFFFFFF), f.w32(kMatch + 0x1DC, 0xFFFFFFFF); // none
    const auto goal = [&](uint32_t i, uint32_t frames, uint32_t who, uint32_t kind) {
        f.w32(kGoals + 16 * i, frames), f.w16(kGoals + 16 * i + 4, who), f.w8(kGoals + 16 * i + 8, kind);
    };
    goal(31, 4968, 1, 1), goal(0, 600, 2, 12), goal(1, 900, 2, 4); // the middle one is not a goal
    f.area(0, 0x11, 0, 130), f.area(1, 0x12, 190, 130), f.area(2, 1, 120, 200); // the lists of goals, and Continue
    Match v = read(f, f, kManager);
    CHECK(v.buttons.size() == 1);
    const Figures &a = v.figures[0], &b = v.figures[1];
    CHECK(v.on && v.stage == Stage::Stats && !v.over && a.shots == 7 && b.shots == 99 && a.techniques == 5 && b.techniques == 0);
    CHECK(a.possession == 67 && b.possession == 33 && b.goals.empty() && a.goals.size() == 2);
    CHECK(a.goals.size() == 2 && a.goals[0].player == 1 && a.goals[0].half == 1 && a.goals[0].seconds == 165 && a.goals[1].half == 2);
    f.w8(kMatch + 0x19C, 12), f.w32(kFigures, 0), f.w32(kFigures + 16, 0);
    v = read(f, f, kManager);
    CHECK(v.over && v.figures[0].possession == 0 && v.figures[1].possession == 0);
    f.w8(kScene + 0x0C, 9);
    CHECK(!read(f, f, kManager).on);
}

void test_halves() {
    Fake f;
    const std::pair<uint32_t, int> phases[] = {{0, 1}, {1, 1}, {2, 1}, {3, 2}, {4, 2}, {5, 2}, {7, 3}, {10, 4}, {11, 4}, {12, 5}, {13, 5}};
    f.w8(kMatch + 0x1A9, 1); // the team that restarts, not the half
    for (const auto &[phase, half] : phases) {
        f.w8(0x08B40AE0, phase);
        CHECK(read(f, f, kManager).half == half);
    }
    // what follows the figures, by how the last half ended
    f.w32(kScene, 0x00F4066C), f.w8(kScene + 0x0C, 6);
    const auto after = [&](uint32_t period, uint32_t flags, Next next, bool over) {
        f.w8(kMatch + 0x19C, period), f.w16(0x08B3D9B2, flags);
        for (uint32_t phase = 0; phase < 14; phase++) { // it moves on while the page is still there
            f.w8(0x08B40AE0, phase);
            const Match v = read(f, f, kManager);
            CHECK(v.next == next && v.over == over);
        }
    };
    after(8, 0x3F, Next::Other, false), after(10, 0x3F, Next::Other, false);
    after(9, 0x3F, Next::ExtraTime, false), after(9, 0x12, Next::Penalties, false), after(9, 0x02, Next::Other, true);
    after(11, 0x3F, Next::Penalties, false), after(11, 0x0E, Next::Other, true), after(12, 0x3F, Next::Other, true);
}

void test_mini() {
    Fake f;
    f.w16(0x08B3D9B2, 0x4000), f.w16(0x08B3D6C0 + 0x2F4, 900);
    f.text(0x08B3D6C0 + 0x30C, "Score first!");
    Match v = read(f, f, kManager);
    CHECK(v.mini && v.seconds == 900 - 213 && v.aim == "Score first!");
    f.w32(0x08B40A60, 30 * 1000);
    CHECK(read(f, f, kManager).seconds == 0);

    f.w32(kScene, 0x00F3F250), f.w8(kScene + 0x0C, 0x0E);
    f.area(0, 1, 120, 200), f.area(1, 2, 230, 200), f.area(2, 3, 10, 200);
    v = read(f, f, kManager);
    CHECK(v.on && v.stage == Stage::Placement && v.kick_off && v.buttons.size() == 3);

    // who comes: Zed first, by the columns of the game's own windows
    f.w8(kScene + 0x0C, 7);
    f.w16(Fake::player_at(16) + 0x4E, 501), f.w16(Fake::player_at(17) + 0x4E, 502);
    f.w32(kScene + 0x40, 2), f.w16(kScene + 0x50, 501), f.w16(kScene + 0x52, 502);
    f.area(0, 0x25, 200, 40), f.area(1, 0x26, 100, 40), f.area(2, 0x32, 100, 40);
    for (uint32_t i = 0; i < 3; i++) f.w8(0x08B2A6D8 + 0x24 + 0x4C * i, 1); // of the other screen
    v = read(f, f, kManager);
    CHECK(v.on && v.stage == Stage::Challenge && v.rivals.size() == 2);
    CHECK(v.rivals.size() == 2 && v.rivals[0].player == 17 && v.rivals[0].fresh && v.rivals[1].player == 16 && !v.rivals[1].fresh);
}

void test_shoot_out() {
    using Kick = ShootOut::Kick;
    Fake f;
    constexpr uint32_t kSecond = 0x15400000;
    f.w32(kScene, 0x00F3CA20);
    CHECK(!read(f, f, kManager).on); // no second scene: the game's own screen
    f.w32(kManager + 0x30, kSecond), f.w32(kSecond, 0x00F3C89C);
    f.w32(kSecond + 0x10, 3), f.w32(kSecond + 0x14, 2);
    const uint8_t kicks[10] = {1, 1, 1, 2, 0, 1, 1, 2, 0, 0};
    for (uint32_t i = 0; i < 10; i++) f.w8(kSecond + 0x1C + i, kicks[i]);
    f.area(0, 0x23, 80, 180); // the corners stay the game's
    Match v = read(f, f, kManager);
    const ShootOut &o = v.shoot_out;
    CHECK(v.on && v.stage == Stage::Penalties && o.goals[0] == 3 && o.goals[1] == 2 && o.turn == 1);
    CHECK(o.kicks[0][3] == Kick::Miss && o.kicks[0][4] == Kick::None && o.kicks[1][1] == Kick::Goal && o.kicks[1][2] == Kick::Miss);
    f.w8(kSecond + 0x1C + 8, 1);
    CHECK(read(f, f, kManager).shoot_out.turn == 0);
    f.w8(kMatch + 0x1A9, 1);
    CHECK(read(f, f, kManager).shoot_out.turn == 1);
}

// One sprite of the game's list, over a film.
void sprite(Fake &f, int id, float x, float y) {
    const uint32_t list = 0x15500000, at = list + 0x1000 + 0x20 * uint32_t(id - 1);
    f.w32(0x08B1E220, list), f.w32(list + 0x20, list + 0x1000);
    f.w32(at, list + 0x10000 + 0x1000 * uint32_t(id)), f.w8(at + 4, 3), f.w16(at + 0x16, 5);
    f.w32(at + 8, uint32_t(int32_t(x * 4096))), f.w32(at + 0xC, uint32_t(int32_t(y * 4096)));
}
void part(Fake &f, int id, int number, bool shown, int w, int h, int v = 0) {
    const uint32_t p = 0x15510000 + 0x1000 * uint32_t(id) + 0xAC * uint32_t(number - 1);
    f.w16(p + 2, shown ? 2 : 0), f.w16(p + 8, uint32_t(w)), f.w16(p + 0xA, uint32_t(h)), f.w16(p + 0xE, uint32_t(v));
}

void test_notices() {
    Fake f;
    constexpr uint32_t kWords = 0x15600000, kWindow = 0x08B2A6FC + 0x4C * 3;
    f.w8(kScene + 0x0C, 41);
    f.w32(kScene + 0x4F8, kWords), f.w32(kWords + 0x0C, 0x40);
    CHECK(read(f, f, kManager).notice == Notice::None); // not written yet
    f.w8(kWindow + 1, 1), f.w32(kWindow + 0x1C, 32);
    const std::pair<uint32_t, Notice> words[] = {{0, Notice::HalfTime}, {1, Notice::FullTime}, {2, Notice::ExtraHalfTime},
                                                 {3, Notice::None}, {4, Notice::End}, {5, Notice::Penalties}};
    for (const auto &[at, notice] : words) {
        f.w32(kWindow + 0x40, kWords + 0x40 + 0x100 * at);
        CHECK(read(f, f, kManager).notice == notice);
    }
    f.w8(kScene + 0x0C, 4);
    CHECK(read(f, f, kManager).notice == Notice::None);
    f.w16(0x08B3D9B2, 0x4000), f.w8(kScene + 0x0C, 5); // a match of four: an event, and only once it is over
    CHECK(read(f, f, kManager).notice == Notice::None);
    f.w8(kMatch + 0x19C, 12);
    CHECK(read(f, f, kManager).notice == Notice::ChallengeLost);
    f.challenge_won = true;
    CHECK(read(f, f, kManager).notice == Notice::ChallengeWon && !read(f, f, kManager).film());
}

void test_replay() {
    Fake f;
    f.w32(kScene, 0x00F3DEF8), f.w8(kScene + 0x0C, 0x3D);
    Match v = read(f, f, kManager);
    CHECK(v.on && v.stage == Stage::Replay && !v.play && v.buttons.empty()); // on their way
    f.w8(kScene + 0x0C, 5);
    CHECK(read(f, f, kManager).stage == Stage::Other);
}

void test_goal() {
    Fake f;
    constexpr uint32_t kRing = 0x15700000;
    f.w32(kScene, 0x00F3E58C);
    CHECK(film_sprites(f, kManager).running && !film_sprites(f, kManager).goal());
    sprite(f, 8, 48, 96), part(f, 8, 3, true, 32, 64);
    f.w32(0x15518000 + 0xAC * 2 + 0x1C, 64 * 4096); // the dash of the score
    f.w32(kMatch + 0x1C4, kRing), f.w32(kMatch + 0x1D8, ~0u), f.w32(kMatch + 0x1DC, 0);
    f.w8(0x08B40AE0, 1), f.w8(kMatch + 0x1A9, 0); // ours kick off: theirs scored
    Match v = read(f, f, kManager);
    CHECK(v.on && v.film() && v.notice == Notice::Goal && v.celebration.team == 1 && !v.celebration.counted);
    f.w32(kRing + 16 * 32, 30 * 213 + 18), f.w16(kRing + 16 * 32 + 4, 17), f.w8(kRing + 16 * 32 + 8, 1);
    v = read(f, f, kManager);
    CHECK(v.celebration.counted && v.celebration.player == 17 && v.light == 1);
    f.w8(0x08B40AE0, 4); // the same time of the other half: an older goal
    CHECK(!read(f, f, kManager).celebration.counted);
    f.w8(0x08B40AE0, 13); // a shoot-out: the goal is nobody's, and the score stays
    CHECK(read(f, f, kManager).celebration.team == -1 && read(f, f, kManager).celebration.counted);
    f.w8(0x08B40AE0, 1);
    f.w16(0x08B48922, uint32_t(-128));
    CHECK(read(f, f, kManager).light == 0.5f);
}

void test_outcome() {
    Fake f;
    constexpr uint32_t kSecond = 0x15400000;
    f.duel(1, 17);
    f.w8(kDuels + 24 + 5, 2); // ours with one more
    f.w32(kScene, 0x00F3E58C), f.w32(kManager + 0x30, kSecond), f.w32(kSecond, 0x00F3E21C);
    sprite(f, 6, 32, 128), sprite(f, 7, 224, 128);
    for (const int id : {6, 7}) part(f, id, 1, true, 80, 64);
    part(f, 6, 2, true, 16, 24, 24 * 4), part(f, 6, 3, true, 16, 24, 24 * 1), part(f, 6, 4, false, 16, 24);
    part(f, 7, 2, true, 16, 24, 24 * 5), part(f, 7, 3, true, 16, 24, 24 * 1), part(f, 7, 4, true, 16, 24, 24 * 9);
    Match v = read(f, f, kManager);
    CHECK(v.on && v.film() && v.outcome.on && v.outcome.value[0] == 14 && v.outcome.value[1] == 915 && v.outcome.winner == -1);
    CHECK(v.choice.us == 1 && v.choice.them == 17 && v.choice.ours.size() == 2 && !v.choice.waiting && v.choice.face == Face::None);
    part(f, 7, 2, true, 16, 24, 24 * 15), part(f, 7, 3, true, 16, 24, 24 * 11), part(f, 7, 4, false, 16, 24, 240);
    v = read(f, f, kManager);
    CHECK(v.outcome.value[1] == 15 && v.outcome.winner == 1);
    f.w32(kSecond, 0x00F3D24C); // not a duel: the totals without names
    CHECK(read(f, f, kManager).outcome.on && read(f, f, kManager).choice.us == -1);
}

void test_reward() {
    constexpr uint32_t kSums = 0x15300000, kPageAt = 0x15310000, kGivenAt = 0x15320000, kRules = 0x08B3D6C0, kAll = 0x15400000;
    Fake f;
    const auto shown = [&](Rewards &rewards) {
        Match v = read(f, f, kManager);
        rewards.frame(f, kManager, v);
        return v;
    };
    f.w32(kScene, 0x00F3F838), f.w32(kScene + 0x0C, kPageAt);
    f.w32(kManager + 0x30, kSums), f.w32(kSums, 0x00F3F568);
    Rewards rewards;
    CHECK(!shown(rewards).on); // the game has not worked it out yet
    f.w32(kSums + 0x3C, kGivenAt);
    f.w32(kGivenAt + 0x24, 50), f.w32(kGivenAt + 0x2C, 10), f.w32(kGivenAt + 0x30, 60), f.w32(kGivenAt + 0x34, 214), f.w32(kGivenAt + 0x38, 24);
    f.w16(kGivenAt + 0x3E, 961), f.w16(kGivenAt + 0x42, 494);
    f.w32(kGivenAt + 0x44, 3);
    const auto member = [&](int i, int uid, int xp) { f.w16(kGivenAt + 0x48 + 0x30 * uint32_t(i), uint32_t(uid)), f.w32(kGivenAt + 0x4C + 0x30 * uint32_t(i), uint32_t(xp)); };
    member(0, 7, 20), member(1, 8, 100), member(2, 99, 5); // the last one is nobody of ours
    f.w16(Fake::player_at(1) + 0x4E, 7), f.w16(Fake::player_at(2) + 0x4E, 8);
    f.w8(Fake::player_at(1) + 0x4C, 3), f.w8(Fake::player_at(2) + 0x4C, 200); // no such way of growing: the first one
    f.w32(kRules + 0x7F0, kAll);
    for (uint32_t way : {1u, 3u})
        for (uint32_t i = 0; i < 98; i++) f.w32(kAll + 0x188 * way + 4 * i, (i + 1) * (way == 1 ? 1000 : 40));
    f.w32(kGivenAt + 0x48 + 8, 0x75), f.w32(kGivenAt + 0x48 + 0x18, 1);

    Match v = shown(rewards);
    CHECK(v.on && v.stage == Stage::Reward && !v.reward.counted && v.reward.team.size() == 2);
    CHECK(v.reward.points == 50 && v.reward.fair_play == 10 && v.reward.total == 60 && v.reward.motivation == 214 && v.reward.friendship == 24);
    CHECK(v.reward.items.size() == 2 && v.reward.items[1].id == 494);
    CHECK(v.reward.team[0].player == 1 && v.reward.team[0].before == 1 && v.reward.team[0].level == 1 && v.reward.team[0].from == 0.5f && v.reward.team[0].learned.empty());
    for (int i = 0; i < 200; i++) v = shown(rewards);
    CHECK(v.reward.team[0].before == 1 && v.reward.team[0].level == 3 && v.reward.team[0].from == 0 && v.reward.team[0].to == 0); // 80: just there
    CHECK(v.reward.team[1].level == 1 && v.reward.team[1].from == 0.1f && v.reward.team[1].to == 0.16f);
    Rewards other;
    f.w8(kPageAt + 0x0D, 1); // the player went on: counted at once
    v = shown(other);
    CHECK(v.reward.counted && v.reward.team[0].level == 3 && v.reward.team[0].learned == std::vector<int>{0x75});
    f.w32(kGivenAt + 0x48 + 0x18, 0); // said by the game, and taken off its list
    CHECK(shown(other).reward.team[0].learned.size() == 1);
    f.w32(kGivenAt + 0x44, 4000000000u), f.w32(kGivenAt + 0x48 + 0x18, 4000000000u); // nonsense stays within bounds
    CHECK(shown(other).reward.team.size() <= 16);
}

int main() {
    test_replay();
    test_reward();
    test_notices();
    test_goal();
    test_outcome();
    test_halves();
    test_mini();
    test_shoot_out();
    test_stages();
    test_figures();
    test_play();
    test_duel();
    test_shot();
    test_block();
    test_chooser();
    test_places();
    test_names();
    if (!failures) std::printf("test_match_view: ok\n");
    return failures ? 1 : 0;
}
