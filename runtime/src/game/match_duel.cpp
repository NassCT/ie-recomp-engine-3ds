// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_duel.h"

#include <algorithm>
#include <cmath>

namespace game::match_duel {
namespace {

using button_play::Memory;

// Team Ogre Attacks! (Europe), ina_main3ogre at 0x00C6B000 (docs/IE3-MATCH.md)
constexpr uint32_t kRoster = 0x08B1E390u, kBall = 0x08B442E0u, kMatch = 0x08B1E0C0u, kRules = 0x08B3D6C0u;
constexpr uint32_t kChosen = 0x08B211F6u;          // two u16: the command each team takes, ours first
constexpr uint32_t kDice = 0x08B21F88u;            // the state of the random numbers its power formula may use
constexpr uint32_t kCommands = 0x7D4u, kCommandSize = 36, kCommandCount = 512; // of kRules
constexpr uint32_t kPowers = 0x7E0u, kPowerSize = 32;
constexpr uint32_t kDuelIndex = 0x19Eu, kShotIndex = 0x19Fu, kShots = 0x1FCu, kDuels = 0x200u, kRecordSize = 24;
constexpr uint32_t kStoryShot = 0x380u;            // a byte a team: its next shot is a technique the story wants
constexpr uint32_t kOrderCommand = 0x32u;          // of a player's order: a command the story wants, 0 none

constexpr uint32_t kList = 0x00DB2C40u;            // (match, player, face, side, high, u32 out[8])
constexpr uint32_t kTechniques = 0x00D78158u;      // (match, player, opponent, face, side, u32 *out, room): those he can take
constexpr uint32_t kCost = 0x00DD9738u;            // (command, player)
constexpr uint32_t kPower = 0x00D7CF14u;           // (match, player, command, formula, 0, dice, opponent, 0)
// The formula's dice: 0 and 2 roll them, 1 takes their mean but may also give TP back to a player with the skill for it,
// which is not ours to do; any other value leaves them out, except those of three skills (bits of the player's +0x90).
constexpr uint32_t kNoDice = 3, kFlags = 0x90u, kLucky = 0x4000u | 0x10000u | 0x20000u;
constexpr uint32_t kMatchFlags = 0x08B3D9B2u, kMini = 0x4000u; // a u16: a 4v4 battle

constexpr uint32_t kSetAction = 0x00DFF0F8u;       // (match, player, action, -1, u32 *run, u32 *kick, 0)
constexpr uint32_t kShotTarget = 0x00D7AADCu;      // (match, player, flags, u32 *out): where he aims, 0 when he can't
constexpr uint32_t kSureShot = 0x200u;             // of those flags: without the roll of his wish to shoot
constexpr uint32_t kShotRange = 0x00E0072Cu;       // (match, player): how far from the goal line he may shoot, 20.12
constexpr uint32_t kPassPause = 0x00D77868u;       // (match, frames)
constexpr uint32_t kPass = 0x1A, kShoot = 0x1B;    // actions
constexpr uint32_t kOrderCode = 0x1Cu;

constexpr uint32_t kClassManager = 0x00F3CCA4u, kClassAction = 0x00F3DEF8u;
constexpr int kPlayers = 32;
constexpr double kGoalNear = 30, kGoalFar = 738, kGoalX = 307, kAreaHalf = 110, kAreaDeep = 105;

bool heap(const Memory &m, uint32_t p, uint32_t size) {
    return p >= 0x08000000u && p < 0x20000000u && m.readable(p, size);
}
double units(uint32_t v) { return double(int32_t(v)) / 4096.0; }

struct Match {
    uint32_t match = 0, list = 0, commands = 0, powers = 0;
};

uint32_t player_at(const Memory &m, const Match &g, int id) {
    if (id < 0 || id >= kPlayers) return 0;
    const uint32_t p = m.u32(g.list + 4 * uint32_t(id));
    return heap(m, p, 0x98) && heap(m, m.u32(p + 0x68), 0x6C) && heap(m, m.u32(p + 0x84), 0x20) &&
                   heap(m, m.u32(p + 0x88), 0x90) ? p : 0;
}

uint32_t record(const Match &g, uint32_t id) { return g.commands + kCommandSize * id; }

bool technique(const Memory &m, const Match &g, uint32_t id) {
    const uint8_t kind = m.u8(record(g, id));
    return kind >= 5 && kind <= 8;
}

// Which formula the game takes for a command (the resolution of a duel, 0x00EF69A4; of a shot, 0x00EFA4A0).
uint32_t formula(const Memory &m, const Match &g, uint32_t id, Role role) {
    const bool t = technique(m, g, id);
    switch (role) {
        case Role::Attack: return t ? 25 : 1;
        case Role::Defend: return t ? 27 : 3;
        case Role::Save: return t ? 10 : 8;
        default: return t ? 9 : id == 21 ? 5 : id == 22 || id == 23 ? 6 : 4;
    }
}

Role other(Role r) {
    switch (r) {
        case Role::Attack: return Role::Defend;
        case Role::Defend: return Role::Attack;
        case Role::Shoot: return Role::Save;
        default: return Role::Shoot;
    }
}

struct Side {
    uint32_t player;
    Role role;
};

Power power(const Memory &m, Calls &game, const Match &g, const Side &me, uint32_t opponent, uint32_t id) {
    const uint32_t type = formula(m, g, id, me.role);
    // Those three are left out for the time of the question: rolled, they would say something else at each one.
    const uint32_t flags = m.u32(me.player + kFlags), plain = flags & ~kLucky;
    const auto set = [&](uint32_t v) {
        game.write16(me.player + kFlags, uint16_t(v)), game.write16(me.player + kFlags + 2, uint16_t(v >> 16));
    };
    if (plain != flags) set(plain);
    Power p;
    p.low = float(int32_t(game.call(kPower, {g.match, me.player, record(g, id), type, 0, kNoDice, opponent, 0})));
    if (plain != flags) set(flags);
    p.range = p.low * float(m.u16(g.powers + kPowerSize * type + 4)) / 100.0f; // the roll adds up to this part
    return p;
}

// The two plain commands. The second is the stronger one, with more fouls in a duel; a keeper who takes it lets the
// ball go.
void plain(const Memory &m, Calls &game, const Match &g, const Side &me, bool high, uint32_t out[2]) {
    if (me.role == Role::Save) {
        out[0] = 30, out[1] = 31;
    } else if (me.role == Role::Shoot) {
        out[0] = high ? 22 : 20, out[1] = high ? 23 : 21;
    } else {
        const uint32_t list = game.scratch();
        game.call(kList, {g.match, me.player, 0, me.role == Role::Defend ? 1u : 0u, high ? 1u : 0u, list});
        out[0] = m.u32(list), out[1] = m.u32(list + 4);
    }
}

int techniques(const Memory &m, Calls &game, const Match &g, const Side &me, uint32_t opponent, uint32_t out[4]) {
    const uint32_t list = game.scratch();
    const bool shot = me.role == Role::Shoot || me.role == Role::Save;
    const bool without = me.role == Role::Defend || me.role == Role::Save;
    const int n = int(int32_t(game.call(kTechniques, {g.match, me.player, opponent, shot ? 1u : 0u, without ? 1u : 0u, list, 4})));
    int count = 0;
    for (int i = 0; i < std::clamp(n, 0, 4); i++)
        if (const uint32_t id = m.u32(list + 4 * uint32_t(i)); id && id < kCommandCount) out[count++] = id;
    return count;
}

// In front of the goal his team defends, where a foul is a penalty (the pitch of the 11v11 matches).
bool in_own_area(const Memory &m, const Match &g, int id) {
    const uint32_t p = player_at(m, g, id);
    if (!p || (m.u16(kMatchFlags) & kMini)) return false;
    for (int i = id >= kPlayers / 2 ? kPlayers / 2 : 0, end = i + kPlayers / 2; i < end; i++) {
        const uint32_t k = player_at(m, g, i);
        if (!k || m.u8(m.u32(k + 0x68) + 0x57) != 1) continue;
        const uint32_t keeper = m.u32(k + 0x84), place = m.u32(p + 0x84);
        const double line = units(m.u32(keeper + 4)) < (kGoalNear + kGoalFar) / 2 ? kGoalNear : kGoalFar;
        return std::fabs(units(m.u32(place)) - kGoalX) < kAreaHalf && std::fabs(units(m.u32(place + 4)) - line) < kAreaDeep;
    }
    return false;
}

uint32_t best(const Memory &m, Calls &game, const Match &g, int level, const Side &me, uint32_t opponent, uint32_t picked,
              bool high, bool own_area) {
    // What the opponent may answer: one of his plain commands, or his strongest technique if he has one.
    const Side them{opponent, other(me.role)};
    uint32_t ids[2], list[4];
    plain(m, game, g, them, high, ids);
    if (!ids[0] || !ids[1] || ids[0] >= kCommandCount || ids[1] >= kCommandCount) return picked;
    Power answers[3] = {power(m, game, g, them, me.player, ids[0]), power(m, game, g, them, me.player, ids[1]), {}};
    float weights[3] = {0.5f, 0.5f, 0};
    for (int i = 0, n = techniques(m, game, g, them, me.player, list); i < n; i++) {
        const Power p = power(m, game, g, them, me.player, list[i]);
        if (weights[2] == 0 || p.low + p.range / 2 > answers[2].low + answers[2].range / 2) answers[2] = p;
        weights[0] = weights[1] = 0.3f, weights[2] = 0.4f;
    }

    Option options[6];
    uint32_t commands[6];
    int count = 0, index = -1;
    const float tp = std::max(1.0f, float(int16_t(m.u16(m.u32(me.player + 0x68) + 0x36))));
    const auto consider = [&](uint32_t id) {
        const uint32_t at = record(g, id);
        Option &o = options[count];
        o = {};
        o.technique = technique(m, g, id);
        if (me.role == Role::Attack || me.role == Role::Defend) o.risk = float(m.u8(at + 1)) / 100.0f;
        if (me.role == Role::Save && m.u8(at + 0x12)) o.risk = 0.1f; // the ball is not held
        if (o.technique) o.cost = std::min(1.0f, float(int32_t(game.call(kCost, {at, me.player}))) / tp);
        const Power mine = power(m, game, g, me, opponent, id);
        for (int i = 0; i < 3; i++)
            if (weights[i] > 0) o.win += weights[i] * beats(mine, answers[i]);
        if (id == picked) index = count;
        commands[count++] = id;
    };
    plain(m, game, g, me, high, ids);
    if (!ids[0] || !ids[1] || ids[0] >= kCommandCount || ids[1] >= kCommandCount) return picked;
    consider(ids[0]), consider(ids[1]);
    for (int i = 0, n = techniques(m, game, g, me, opponent, list); i < n; i++) consider(list[i]);
    if (index < 0) return picked; // not a command of this choice
    const int chosen = choose(level, options, count, index, me.role == Role::Shoot || me.role == Role::Save, own_area);
    return chosen < 0 ? picked : commands[chosen];
}

uint32_t record_in_use(const Memory &m, uint32_t match, uint32_t index_at, uint32_t table_at) {
    const int index = int8_t(m.u8(match + index_at));
    const uint32_t table = m.u32(match + table_at);
    if (index < 0 || !heap(m, table, kRecordSize * uint32_t(index + 1))) return 0;
    return table + kRecordSize * uint32_t(index);
}

// The chance that a shot of `shooter` beats `keeper`, each with his best command.
float goal_chance(const Memory &m, Calls &game, const Match &g, uint32_t shooter, uint32_t keeper) {
    const Side us{shooter, Role::Shoot}, them{keeper, Role::Save};
    uint32_t ids[2], list[4];
    plain(m, game, g, them, false, ids);
    Power save = power(m, game, g, them, shooter, ids[0]), special;
    float weight = 0; // of his techniques
    for (int i = 0, n = techniques(m, game, g, them, shooter, list); i < n; i++) {
        const Power p = power(m, game, g, them, shooter, list[i]);
        if (weight == 0 || p.low + p.range / 2 > special.low + special.range / 2) special = p;
        weight = 0.7f;
    }
    float best = 0;
    const auto consider = [&](uint32_t id) {
        const Power p = power(m, game, g, us, keeper, id);
        best = std::max(best, (1 - weight) * beats(p, save) + (weight > 0 ? weight * beats(p, special) : 0));
    };
    plain(m, game, g, us, false, ids);
    consider(ids[0]), consider(ids[1]);
    for (int i = 0, n = techniques(m, game, g, us, keeper, list); i < n; i++) consider(list[i]);
    return best;
}

// The dice as they are, put back after the questions: the game's next rolls are as if nothing had been asked.
struct Dice {
    Dice(const Memory &memory, Calls &calls) : m(memory), game(calls), was{m.u32(kDice), m.u32(kDice + 4)} {}
    void restore() {
        for (uint32_t i = 0; i < 2; i++)
            if (m.u32(kDice + 4 * i) != was[i]) game.write32(kDice + 4 * i, was[i]);
    }
    const Memory &m;
    Calls &game;
    uint32_t was[2];
};

} // namespace

float beats(const Power &a, const Power &b) {
    if (a.range <= 0 && b.range <= 0) return a.low > b.low ? 1.0f : a.low < b.low ? 0.0f : 0.5f;
    constexpr int kSteps = 64;
    float sum = 0;
    for (int i = 0; i < kSteps; i++) {
        const float v = a.low + a.range * (float(i) + 0.5f) / float(kSteps);
        sum += b.range > 0 ? std::clamp((v - b.low) / b.range, 0.0f, 1.0f) : v > b.low ? 1.0f : 0.0f;
    }
    return sum / float(kSteps);
}

int choose(int level, const Option *options, int count, int picked, bool decisive, bool own_area) {
    if (level <= 0 || count <= 0) return picked;
    const auto value = [&](const Option &o) { return o.win * (1.0f - std::min(1.0f, own_area ? 3.0f * o.risk : o.risk)); };
    int basic = -1, special = -1;
    float special_value = 0;
    for (int i = 0; i < count; i++) {
        const Option &o = options[i];
        if (!o.technique) {
            if (basic < 0 || value(o) > value(options[basic])) basic = i;
            continue;
        }
        const float v = value(o) - 0.1f * o.cost; // of two that win as often, the cheaper one
        if (special < 0 || v > special_value) special = i, special_value = v;
    }
    if (special < 0) return basic < 0 ? picked : basic;
    if (basic < 0) return special;
    // A technique has to be worth its TP; where the game's roll asked for one, any gain is enough.
    const bool asked = picked >= 0 && picked < count && options[picked].technique;
    const float worth = asked ? 0.02f : level >= 2 ? (decisive ? 0.05f : 0.10f) : (decisive ? 0.15f : 0.30f);
    return value(options[special]) - value(options[basic]) >= worth ? special : basic;
}

Change frame(const Memory &m, Calls &game, uint32_t manager, int level) {
    Change out;
    if (level <= 0 || !heap(m, manager, 0x38) || m.u32(manager) != kClassManager || !m.readable(kMatch, 4) ||
        !m.readable(kRoster, 4) || !m.readable(kBall, 0x5C) || !m.readable(kRules, kPowers + 4) || !m.readable(kChosen, 4) ||
        !m.readable(kDice, 8) || !m.readable(kMatchFlags, 2))
        return out;
    const uint32_t scene = m.u32(manager + 0x2C), roster = m.u32(kRoster);
    Match g;
    g.match = m.u32(kMatch), g.commands = m.u32(kRules + kCommands), g.powers = m.u32(kRules + kPowers);
    if (!heap(m, scene, 0x10) || m.u32(scene) != kClassAction || !heap(m, g.match, 0x384) || !heap(m, roster, 0x24) ||
        m.u16(roster + 0x18) != kPlayers || !heap(m, g.commands, kCommandSize * kCommandCount) || !heap(m, g.powers, kPowerSize * 28))
        return out;
    g.list = m.u32(roster + 8);
    if (!heap(m, g.list, kPlayers * 4)) return out;

    // The game chose the rival's command on its way to this state and reads it when it leaves it.
    const uint8_t state = m.u8(scene + 0x0C), step = m.u8(scene + 0x0D);
    int with = -1, without = -1; // the ball
    bool high = false, shot = false;
    if (state == 11 && step == 12) {
        const uint32_t r = record_in_use(m, g.match, kDuelIndex, kDuels);
        if (!r || (m.u8(r + 0x12) & 0x80)) return out;
        with = int8_t(m.u8(r + 4)), without = int8_t(m.u8(r + 7));
        high = !(m.u8(r + 0x12) & 8);
    } else if ((state == 13 && step == 33) || (state == 23 && step == 73)) {
        const uint32_t r = record_in_use(m, g.match, kShotIndex, kShots);
        if (!r) return out;
        with = int8_t(m.u8(r + 0x0C)), without = int8_t(m.u8(r + 0x0D));
        high = m.u8(kBall + 0x5B) & 0x80;
        shot = true;
    } else {
        return out;
    }
    const bool attacks = with >= kPlayers / 2;
    const int me = attacks ? with : without, them = attacks ? without : with;
    if (me < kPlayers / 2 || them < 0 || them >= kPlayers / 2) return out;
    const uint32_t player = player_at(m, g, me), opponent = player_at(m, g, them);
    if (!player || !opponent) return out;
    if (m.u16(m.u32(player + 0x88) + kOrderCommand) || (shot && attacks && m.u8(g.match + kStoryShot + 1))) return out; // the story's
    const uint32_t picked = m.u16(kChosen + 2);
    if (!picked || picked >= kCommandCount) return out;

    const Role role = shot ? (attacks ? Role::Shoot : Role::Save) : (attacks ? Role::Attack : Role::Defend);
    Dice dice(m, game);
    const uint32_t to = best(m, game, g, level, {player, role}, opponent, picked, high, role == Role::Defend && in_own_area(m, g, me));
    dice.restore();
    if (to == picked) return out;
    game.write16(kChosen + 2, uint16_t(to));
    out = {true, role, me, them, picked, to};
    return out;
}

match_legend::Move holder(const Memory &m, Calls &game, const match_legend::Field &field, float &chance) {
    using match_legend::Move;
    chance = 0;
    if (field.holder < kPlayers / 2 || field.holder >= kPlayers || !m.readable(kMatch, 4) || !m.readable(kRoster, 4) ||
        !m.readable(kRules, kPowers + 4) || !m.readable(kDice, 8))
        return {};
    Match g;
    g.match = m.u32(kMatch), g.commands = m.u32(kRules + kCommands), g.powers = m.u32(kRules + kPowers);
    const uint32_t roster = m.u32(kRoster);
    if (!heap(m, g.match, 0x384) || !heap(m, roster, 0x24) || !heap(m, g.commands, kCommandSize * kCommandCount) ||
        !heap(m, g.powers, kPowerSize * 28))
        return {};
    g.list = m.u32(roster + 8);
    if (!heap(m, g.list, kPlayers * 4)) return {};
    const uint32_t player = player_at(m, g, field.holder);
    if (!player) return {};
    // Only while he dribbles, and not when the story wants something of him.
    const uint32_t order = m.u32(player + 0x88);
    const uint8_t code = m.u8(order + kOrderCode);
    if ((code != 0x18 && code != 0x19) || m.u16(order + kOrderCommand) || m.u8(g.match + kStoryShot + 1)) return {};

    Dice dice(m, game);
    const double range = units(game.call(kShotRange, {g.match, player})); // from further the ball is only kicked at the keeper
    float best = 0; // of his team
    if (match_legend::in_range(field, range))
        for (const match_legend::Man &man : field.men) {
            const uint32_t keeper = man.keeper && !man.rival ? player_at(m, g, man.id) : 0;
            if (!keeper) continue;
            for (const match_legend::Man &mate : field.men) {
                const uint32_t p = mate.rival && !mate.keeper ? player_at(m, g, mate.id) : 0;
                if (!p) continue;
                const float c = goal_chance(m, game, g, p, keeper);
                best = std::max(best, c);
                if (p == player) chance = c;
            }
        }
    dice.restore();
    Move move = match_legend::decide(field, chance, best);
    const uint32_t at = game.scratch();
    if (move.kind == Move::Shoot) {
        if (game.call(kShotTarget, {g.match, player, kSureShot, at})) {
            game.call(kSetAction, {g.match, player, kShoot, ~0u, 0, at, 0});
            return move;
        }
        move = match_legend::decide(field, 0, 1); // no line to the goal
    }
    if (move.kind == Move::Pass) {
        game.write32(at, uint32_t(int32_t(move.x * 4096))), game.write32(at + 4, uint32_t(int32_t(move.z * 4096)));
        game.call(kSetAction, {g.match, player, kPass, ~0u, 0, at, 0});
        game.call(kPassPause, {g.match, 3});
    } else if (move.kind == Move::Keep) {
        game.write32(order, uint32_t(int32_t(move.x * 4096))), game.write32(order + 4, uint32_t(int32_t(move.z * 4096)));
    }
    return move;
}

} // namespace game::match_duel
