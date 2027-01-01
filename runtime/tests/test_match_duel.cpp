// The rivals' commands (match_duel.h): the choice alone, then a whole choice over a made-up match.  Then the rival with the ball.
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game/match_duel.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

using namespace game::match_duel;

#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x);                                                        \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 0.02f; }

static void test_beats() {
    CHECK(beats({10, 0}, {9, 0}) == 1.0f && beats({9, 0}, {10, 0}) == 0.0f && beats({9, 0}, {9, 0}) == 0.5f);
    CHECK(near(beats({100, 40}, {100, 40}), 0.5f));
    CHECK(near(beats({120, 0}, {100, 40}), 0.5f));
    CHECK(near(beats({200, 10}, {100, 40}), 1.0f));
    CHECK(near(beats({100, 100}, {150, 0}), 0.5f));
}

static void test_choose() {
    // two plain commands, a technique
    Option o[3] = {{false, 0.40f, 0, 0}, {false, 0.60f, 0.05f, 0}, {true, 0.75f, 0, 0.5f}};
    CHECK(choose(0, o, 3, 0, false, false) == 0);  // the original game
    CHECK(choose(1, o, 2, 0, false, false) == 1);  // the stronger plain one
    CHECK(choose(1, o, 3, 0, false, false) == 1);  // hard: 0.75 against 0.57 is not worth the TP
    CHECK(choose(2, o, 3, 0, false, false) == 2);  // expert: it is
    CHECK(choose(1, o, 3, 0, true, false) == 2);   // for a shot too
    CHECK(choose(1, o, 3, 2, false, false) == 2);  // the game asked for one
    for (int level = 1; level <= 2; level++)       // choosing again changes nothing
        for (int picked = 0; picked < 3; picked++) {
            const int first = choose(level, o, 3, picked, false, false);
            CHECK(choose(level, o, 3, first, false, false) == first);
        }
    o[1].risk = 0.15f;
    CHECK(choose(1, o, 2, 0, false, false) == 1); // 0.51
    CHECK(choose(1, o, 2, 0, false, true) == 0);  // a penalty: 0.33
    const Option two[2] = {{true, 0.8f, 0, 0.9f}, {true, 0.79f, 0, 0.1f}};
    CHECK(choose(2, two, 2, 0, false, false) == 1); // as good, cheaper
    CHECK(choose(2, two, 0, 7, false, false) == 7);
}

// --- a match: our player 5 with the ball against the rival 20 -------------------------------------------------------
namespace {
constexpr uint32_t kManager = 0x08100000u, kScene = 0x08101000u, kMatch = 0x08102000u, kRosterObject = 0x08103000u, kPlayerList = 0x08103100u;
constexpr uint32_t kPlayersAt = 0x08104000u, kCommands = 0x08110000u, kPowers = 0x08118000u, kDuels = 0x08119000u, kShots = 0x08119100u;
constexpr uint32_t kChosen = 0x08B211F6u, kDice = 0x08B21F88u, kScratch = 0x0811A000u;

struct Fake final : game::button_play::Memory, Calls {
    mutable std::map<uint32_t, uint8_t> bytes;
    std::map<uint32_t, float> strength; // by command: the power without the dice
    std::vector<uint32_t> special[2];   // the techniques player 5, player 20 can take
    uint32_t aims = 1, who = 0, action = 0, kick_x = 0, kick_z = 0, pause = 0; // what holder() asks for
    bool asked_dice = false, wrong_dice = false, lucky = false;

    bool readable(uint32_t a, uint32_t) const override { return a >= 0x08000000u && a < 0x09000000u; }
    uint8_t u8(uint32_t a) const override {
        const auto it = bytes.find(a);
        return it == bytes.end() ? 0 : it->second;
    }
    uint16_t u16(uint32_t a) const override { return uint16_t(u8(a) | u8(a + 1) << 8); }
    uint32_t u32(uint32_t a) const override { return u16(a) | uint32_t(u16(a + 2)) << 16; }
    void put(uint32_t a, uint32_t v, int size) {
        for (int i = 0; i < size; i++) bytes[a + uint32_t(i)] = uint8_t(v >> (8 * i));
    }
    void write16(uint32_t a, uint16_t v) override { put(a, v, 2); }
    uint32_t scratch() override { return kScratch; }
    uint32_t call(uint32_t address, std::initializer_list<uint32_t> args) override {
        const std::vector<uint32_t> a(args);
        if (address == 0x00DB2C40u) { // the plain commands
            put(a[5], a[3] ? 10 : a[4] ? 1 : 3, 4), put(a[5] + 4, a[3] ? 11 : 2, 4);
        } else if (address == 0x00D78158u) {
            put(kDice, 0x1234, 4); // it rolls
            const auto &list = special[a[1] == player(20)];
            for (size_t i = 0; i < list.size(); i++) put(a[5] + 4 * uint32_t(i), list[i], 4);
            return uint32_t(list.size());
        } else if (address == 0x00DD9738u) {
            return u16(a[0] + 4);
        } else if (address == 0x00D7CF14u) {
            if (a[5] != 3) wrong_dice = true;
            asked_dice = true;
            lucky |= (u32(a[1] + 0x90) & 0x34000u) != 0; // three skills roll their own
            return uint32_t(int32_t(strength[(a[2] - kCommands) / 36]));
        } else if (address == 0x00E0072Cu) {
            return 120 * 4096;
        } else if (address == 0x00D7AADCu) {
            CHECK(a[2] == 0x200); // no roll, but the game's own range and angle
            put(a[3], 300 * 4096, 4), put(a[3] + 4, 740 * 4096, 4);
            return aims;
        } else if (address == 0x00DFF0F8u) {
            CHECK(a.size() == 7 && a[0] == kMatch && a[3] == ~0u && a[4] == 0 && a[6] == 0);
            who = a[1], action = a[2], kick_x = u32(a[5]) / 4096, kick_z = u32(a[5] + 4) / 4096;
        } else if (address == 0x00D77868u) {
            pause = a[1];
        } else {
            CHECK(!"another function of the game");
        }
        return 0;
    }
    static uint32_t player(int id) { return kPlayersAt + 0x400u * uint32_t(id); }

    Fake() {
        put(kManager, 0x00F3CCA4u, 4), put(kManager + 0x2C, kScene, 4);
        put(kScene, 0x00F3DEF8u, 4);
        put(0x08B1E0C0u, kMatch, 4), put(0x08B1E390u, kRosterObject, 4);
        put(kRosterObject + 8, kPlayerList, 4), put(kRosterObject + 0x18, 32, 2);
        for (int i = 0; i < 32; i++) {
            const uint32_t p = player(i);
            put(kPlayerList + 4 * uint32_t(i), p, 4);
            put(p + 0x68, p + 0x100, 4), put(p + 0x84, p + 0x200, 4), put(p + 0x88, p + 0x300, 4);
            put(p + 0x100 + 0x36, 50, 2);                       // TP
            put(p + 0x100 + 0x57, uint32_t(i % 16 + 1), 1);     // 1: the keeper
            put(p + 0x200, 307 * 4096, 4), put(p + 0x204, uint32_t(i < 16 ? 719 : 48) * 4096u, 4);
        }
        put(0x08B3D6C0u + 0x7D4u, kCommands, 4), put(0x08B3D6C0u + 0x7E0u, kPowers, 4);
        for (const int id : {1, 2, 3}) put(kCommands + 36 * uint32_t(id), 1, 1);
        for (const int id : {10, 11}) put(kCommands + 36 * uint32_t(id), 2, 1);
        put(kCommands + 36 * 11 + 1, 15, 1); // fouls
        put(kCommands + 36 * 200, 6, 1), put(kCommands + 36 * 200 + 4, 25, 2);
        for (uint32_t t = 0; t < 28; t++) put(kPowers + 32 * t + 4, 20, 2);
        put(kMatch + 0x19E, 0, 1), put(kMatch + 0x19F, 0, 1);
        put(kMatch + 0x200, kDuels, 4), put(kMatch + 0x1FC, kShots, 4);
        put(kDuels + 4, 5, 1), put(kDuels + 7, 20, 1), put(kDuels + 0x12, 8, 1);
        put(kDice, 0xAABBCCDDu, 4), put(kDice + 4, 0x11223344u, 4);
        strength = {{1, 100.f}, {2, 100.f}, {3, 100.f}, {10, 95.f}, {11, 110.f}, {200, 160.f},
                    {20, 100.f}, {21, 110.f}, {22, 100.f}, {23, 130.f}, {30, 100.f}, {31, 120.f}};
        put(player(20) + 0x204, 300 * 4096, 4); // the middle of the field
        state(11, 12);
        chose(10);
    }
    void state(uint32_t s, uint32_t step) { put(kScene + 0x0C, s, 1), put(kScene + 0x0D, step, 1); }
    void chose(uint32_t id) { put(kChosen + 2, id, 2); }
    Change run(int level) { return frame(*this, *this, kManager, level); }
};
} // namespace

static void test_duel() {
    Fake f;
    CHECK(!f.run(0).made && !f.asked_dice);
    Change c = f.run(1);
    CHECK(c.made && c.role == Role::Defend && c.player == 20 && c.opponent == 5 && c.from == 10 && c.to == 11);
    CHECK(f.u16(kChosen + 2) == 11 && f.u16(kChosen) == 0);
    CHECK(!f.wrong_dice);
    CHECK(f.u32(kDice) == 0xAABBCCDDu && f.u32(kDice + 4) == 0x11223344u); // the game's next rolls are untouched
    CHECK(!f.run(1).made); // and again: the same

    f.put(Fake::player(20) + 0x90, 0x000F4401u, 4), f.put(Fake::player(5) + 0x90, 0x00010000u, 4);
    f.chose(10);
    CHECK(f.run(1).to == 11 && !f.lucky);
    CHECK(f.u32(Fake::player(20) + 0x90) == 0x000F4401u && f.u32(Fake::player(5) + 0x90) == 0x00010000u); // put back

    f.chose(10);
    f.special[1] = {200};
    c = f.run(2);
    CHECK(c.made && c.to == 200);
    CHECK(!f.run(2).made);

    f.special[1].clear();
    f.chose(200); // a technique he can't take any more, or the game's own surprise: left alone
    CHECK(!f.run(2).made);

    f.chose(11);
    f.strength[10] = 105.f;
    CHECK(!f.run(2).made); // the stronger one, though it makes more fouls
    f.put(Fake::player(20) + 0x204, 60 * 4096, 4); // before his goal: a foul is a penalty
    f.put(0x08B3D9B2u, 0x4000, 2);                 // not on the small pitch of a 4v4 battle
    CHECK(!f.run(2).made);
    f.put(0x08B3D9B2u, 0, 2);
    c = f.run(2);
    CHECK(c.made && c.to == 10);

    Fake story;
    story.put(Fake::player(20) + 0x300 + 0x32, 200, 2);
    CHECK(!story.run(2).made);

    Fake moving;
    for (const uint32_t step : {11u, 13u}) {
        moving.state(11, step);
        CHECK(!moving.run(2).made);
    }
    Fake attacker; // the rival has the ball
    attacker.put(kDuels + 4, 20, 1), attacker.put(kDuels + 7, 5, 1);
    attacker.chose(3);
    attacker.strength[2] = 130.f;
    c = attacker.run(2);
    CHECK(c.made && c.role == Role::Attack && c.to == 2);
}

static void test_shot() {
    Fake f;
    f.state(13, 33);
    f.put(kShots + 0x0C, 5, 1), f.put(kShots + 0x0D, 16, 1);
    f.chose(30);
    Change c = f.run(2);
    CHECK(c.made && c.role == Role::Save && c.player == 16 && c.to == 31); // stronger, though the ball is let go
    f.put(kCommands + 36 * 31 + 0x12, 1, 1);
    CHECK(!f.run(2).made);
    f.strength[21] = 100.f, f.strength[31] = 101.f; // hardly stronger: not worth a ball let go
    c = f.run(2);
    CHECK(c.made && c.to == 30);
    Fake theirs;
    theirs.state(23, 73);
    theirs.put(kShots + 0x0C, 20, 1), theirs.put(kShots + 0x0D, 0, 1);
    theirs.chose(20);
    c = theirs.run(1);
    CHECK(c.made && c.role == Role::Shoot && c.player == 20 && c.opponent == 0 && c.to == 21);
    theirs.chose(22);
    theirs.put(0x08B442E0u + 0x5B, 0x80, 1); // a ball in the air
    c = theirs.run(1);
    CHECK(c.made && c.to == 23);
    theirs.chose(22);
    theirs.put(kMatch + 0x381, 1, 1); // the story's shot
    CHECK(!theirs.run(1).made);
}

// The rival 20 with the ball, at the level legend.
static void test_holder() {
    using namespace game::match_legend;
    Field f;
    f.left = 76, f.near = 30, f.right = 538, f.far = 738, f.goal_x = 307, f.our_goal = 738, f.their_goal = 30;
    const auto man = [&](int id, double x, double z) {
        Man m;
        m.id = id, m.rival = id >= 16, m.keeper = id % 16 == 0, m.x = m.to_x = x, m.z = m.to_z = z;
        m.stat.fill(50);
        f.men.push_back(m);
    };
    man(0, 307, 719), man(16, 307, 48), man(20, 300, 400), man(21, 400, 460), man(5, 300, 425);
    f.holder = 20;
    Fake g;
    float chance = 0;
    const uint32_t code = Fake::player(20) + 0x300 + 0x1C;
    CHECK(holder(g, g, f, chance).kind == Move::Leave && !g.action); // not dribbling: the game's
    g.put(code, 0x18, 1);
    Move m = holder(g, g, f, chance); // one of ours is on him, a team mate is free further on
    CHECK(m.kind == Move::Pass && m.to == 21 && g.action == 0x1A && g.who == Fake::player(20) && g.pause == 3);
    CHECK(g.kick_x == 400 && g.kick_z == 460 && chance == 0);
    CHECK(g.u32(kDice) == 0xAABBCCDDu); // the game's next rolls are untouched

    f.men[4].x = 100; // nobody near: the pass does not gain enough, the game's run goes on
    g.action = 0;
    CHECK(holder(g, g, f, chance).kind == Move::Leave && !g.action);
    f.men[4].x = 300, f.men[3].z = 200; // one of ours before him, his team mate is behind him: he goes round
    m = holder(g, g, f, chance);
    CHECK(m.kind == Move::Keep && !g.action && g.u32(Fake::player(20) + 0x304) == uint32_t(int32_t(m.z * 4096)));
    f.men[4].x = 100;

    f.men[2].z = 640; // in range: 110 and 20 % against a save of 100 or 120
    m = holder(g, g, f, chance);
    CHECK(m.kind == Move::Shoot && g.action == 0x1B && g.kick_z == 740 && chance > 0.4f);
    CHECK(g.u32(kDice) == 0xAABBCCDDu);
    g.action = g.aims = 0; // no angle
    CHECK(holder(g, g, f, chance).kind != Move::Shoot && g.action != 0x1B);
    g.aims = 1, g.strength[30] = 500;
    CHECK(holder(g, g, f, chance).kind != Move::Shoot && chance == 0); // no chance against him

    g.strength[30] = 100;
    g.put(Fake::player(20) + 0x332, 200, 2); // the story wants something of him
    CHECK(holder(g, g, f, chance).kind == Move::Leave);
    g.put(Fake::player(20) + 0x332, 0, 2), g.put(kMatch + 0x381, 1, 1);
    CHECK(holder(g, g, f, chance).kind == Move::Leave);
    f.holder = 5;
    CHECK(holder(g, g, f, chance).kind == Move::Leave); // ours

    // The score, and the team: a small chance is taken when goals are needed, or when nobody has a better one.
    f.holder = 20, f.push = 0;
    CHECK(decide(f, 0.2, 1).kind != Move::Shoot && decide(f, 0.2, 0.2).kind == Move::Shoot);
    f.push = 1;
    CHECK(decide(f, 0.3, 1).kind == Move::Shoot);
    f.push = -1;
    CHECK(decide(f, 0.3, 0.3).kind != Move::Shoot);
}

int main() {
    test_holder();
    test_beats();
    test_choose();
    test_duel();
    test_shot();
    std::printf("match duel: OK\n");
}
