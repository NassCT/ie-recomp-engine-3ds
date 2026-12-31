// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_view.h"
#include "technique_sign.h"

#include "sprites.h"

#include <algorithm>
#include <cmath>

namespace game::match_view {
namespace {

using button_play::Memory;

// Team Ogre Attacks! (Europe), ina_main3ogre at 0x00C6B000 (docs/IE3-MATCH.md)
constexpr uint32_t kRoster = 0x08B1E390u, kBall = 0x08B442E0u, kScore = 0x08B40AE8u, kFrames = 0x08B40A60u;
constexpr uint32_t kCameraX = 0x08B1E3E4u;
constexpr uint32_t kRules = 0x08B3D6C0u;       // teams, technique table
constexpr uint32_t kTeams = 0x24u, kTeamSize = 0x4Cu, kTeamName = 16, kTeamNumber = 0x20;
constexpr uint32_t kTechniques = 0x7D4u, kTechniqueSize = 36, kTechniqueCount = 512;
constexpr uint32_t kMatch = 0x08B1E0C0u;       // a pointer to the match
constexpr uint32_t kIndexDuel = 0x19Eu, kIndexShot = 0x19Fu, kIndexBlock = 0x1A3u; // signed: which record is in use
constexpr uint32_t kDuels = 0x200u, kShots = 0x1FCu, kBlocks = 0x204u;
constexpr uint32_t kCheaper = 0x2D4u;          // a byte a team, handed as it is to the check of a command
constexpr uint32_t kDuelIds = 0x08B21204u;     // who has the ball, who takes it: two roster ids

constexpr uint32_t kList = 0x00DB2C40u;        // (match, player, face, side, high, u32 out[8])
constexpr uint32_t kCheck = 0x00DB1BACu;       // (match, player, rival, command, face, side, cheaper, u32 *why, far)
constexpr uint32_t kCost = 0x00DD9738u;        // (technique record, player)
constexpr uint32_t kStage = 0x00DDF9F0u;       // (rules, player, command)
constexpr uint32_t kTakeDuel = 0x00D2FE28u, kTakeShot = 0x00D2DA34u; // (scene, button)
constexpr uint32_t kFirstButton = 0x2D;        // the touch area of the first command of the list

constexpr int kAreaLetGo = 0x03, kAreaNextPlayer = 0x2C; // of a shot on its way

constexpr uint32_t kClassManager = 0x00F3CCA4u, kClassAction = 0x00F3DEF8u, kClassScene3D = 0x00F3E58Cu;
constexpr uint32_t kClassPlacement = 0x00F3F250u, kClassTimeOut = 0x00F3EAE0u, kClassStats = 0x00F4066Cu;
constexpr int kIconFirst = 0x0E, kIconLast = 0x10; // the hand, T and TS, which stay the game's
constexpr uint32_t kStatsLast = 8;             // the steps after it show something else
constexpr uint32_t kFigures = 0x08B3D6C4u;     // 16 bytes a team: frames with the ball, +4 and +6 techniques, +0x0B shots
constexpr uint32_t kGoals = 0x1C4u, kGoalFirst = 0x1C8u, kGoalLast = 0x1D8u; // of the match: a ring of 32 records a team
constexpr uint32_t kPeriod = 0x19Cu;           // 8 at half-time, 9 a draw after two halves, 10 between those of the extra time, 11 a draw after it, 12 the end
constexpr uint32_t kPhase = 0x08B40AE0u;       // before, in and after each of the four halves, then 12 and 13: penalties
constexpr uint32_t kLength = 0x2F4u, kAim = 0x30Cu, kAimSize = 0x80u; // of the rules: seconds, a line of text
constexpr uint32_t kFlags = 0x08B3D9B2u, kMini = 0x4000u; // a u16
constexpr uint32_t kHasExtraTime = 0x0Cu, kHasPenalties = 0x10u; // of the same: what follows a draw
constexpr uint32_t kRestart = 0x1A8u;          // of the match
constexpr uint8_t kShootOutPhase = 12;
constexpr uint32_t kTurn = 0x1A9u;             // of the match: the team that restarts the play, or that kicks
// What the field announces: one window, a piece of the picture of all the words (+0x0C its first, 0x100 bytes each).
constexpr uint32_t kNoticePicture = 0x4F8u, kNoticeSize = 0x100u, kWindowW = 0x1Cu, kWindowPicture = 0x40u;
constexpr uint8_t kStateNotice = 41, kStateNoticeEnd = 43, kStateEvent = 5; // the last one: the word of a match of four
constexpr uint32_t kHasWon = 0x00DFF758u;      // (match, team, 1): the match ends so, every rule counted
constexpr uint32_t kOurSide = 0x08B40AE6u;     // a u8: our team is the second one
constexpr uint32_t kFilmLight = 0x08B48922u;   // an i16: how far the light is from its own, -256 all black, 256 all white
constexpr uint32_t kClassDuel = 0x00F3E21Cu;   // the second scene
// The second scene of a shoot-out: the goals of each team, then five kicks each, 1 scored and 2 missed.
constexpr uint32_t kClassPenalties = 0x00F3CA20u, kClassKicks = 0x00F3C89Cu;
constexpr uint32_t kSecond = 0x30u, kKickGoals = 0x10u, kKicksAt = 0x1Cu;
// The rivals of a match of four, shown one by one: who, how many, and the windows of the module, of which one a new face.
constexpr uint8_t kStateChallenge = 7;
constexpr uint32_t kShownCount = 0x40u, kShown = 0x50u;
constexpr uint32_t kWindows = 0x08B2A6FCu, kWindowCount = 0x30, kWindow = 0x4C;
constexpr uint32_t kPortraitWindow = 0x25, kNewWindow = 0x31, kWindowX = 0x0C;
// The page after a match won. Its second scene keeps what it gives, then our players; its main one has the page itself.
constexpr uint32_t kClassReward = 0x00F3F838u, kClassRewardSums = 0x00F3F568u;
constexpr uint32_t kPage = 0x0Cu, kPageStep = 0x0Du, kGiven = 0x3Cu; // pointers; the step of the page: 0 while it counts
constexpr uint32_t kGivenPoints = 0x24u, kGivenFairPlay = 0x2Cu, kGivenTotal = 0x30u, kGivenMotivation = 0x34u, kGivenFriendship = 0x38u;
constexpr uint32_t kGivenItems = 0x3Eu, kGivenItemCount = 3, kGivenCount = 0x44u, kGivenTeam = 0x48u, kGivenMember = 0x30u;
constexpr uint32_t kMemberXp = 4, kMemberLearned = 8, kMemberLearnedMost = 4, kMemberLearnedCount = 0x18;
constexpr int kCounting = 150; // frames
// The experience each level asks for, 98 numbers from the second one, for each way of growing (a byte of the player).
constexpr uint32_t kGrowth = 0x7F0u, kGrowthSize = 0x188u, kGrowthOf = 0x4Cu, kGrowthCount = 0x38u;
constexpr uint32_t kGrowthRead = 0x87Eu, kGrowthOne = 0x4ECu; // of the rules: the one read alone, and which it is
constexpr int kLastLevel = 99;
constexpr float kMiddleX = 310, kMiddleZ = 383;
constexpr uint32_t kSceneState = 0x0C, kSceneStep = 0x0D;
constexpr uint8_t kStatePlay = 4, kStateReplay = 0x3D;
// The state of the main scene and its step while it waits for a command (its touch handler, +0xD0E68).
struct Wait {
    Face face;
    uint8_t state, step;
    uint32_t take;
};
constexpr Wait kWaits[] = {{Face::Duel, 11, 12, kTakeDuel}, {Face::Shot, 13, 33, kTakeShot}, {Face::Shot, 23, 73, kTakeShot}, {Face::Block, 19, 59, 0}};
constexpr uint32_t kBlockBusy = 0x2AC; // the main scene of a block: not yet

bool heap(const Memory &m, uint32_t p, uint32_t size) {
    return p >= 0x08000000u && p < 0x20000000u && m.readable(p, size);
}
float units(uint32_t v) { return float(double(int32_t(v)) / 4096.0); }

std::string bytes(const Memory &m, uint32_t at, uint32_t room) {
    std::string s;
    for (uint32_t i = 0; i < room; i++) {
        const uint8_t c = m.u8(at + i);
        if (!c) break;
        s.push_back(char(c));
    }
    return s;
}

struct Roster {
    uint32_t list = 0;
    int count = 0;
};
Roster roster(const Memory &m) {
    Roster r;
    if (!m.readable(kRoster, 4)) return r;
    const uint32_t object = m.u32(kRoster);
    if (!heap(m, object, 0x24)) return r;
    const int count = std::min<int>(m.u16(object + 0x18), kPlayers);
    const uint32_t list = m.u32(object + 8);
    if (count > 0 && heap(m, list, uint32_t(count) * 4)) r.list = list, r.count = count;
    return r;
}
uint32_t player_at(const Memory &m, const Roster &r, int id) {
    if (id < 0 || id >= r.count) return 0;
    const uint32_t p = m.u32(r.list + 4 * uint32_t(id));
    return heap(m, p, 0x98) && heap(m, m.u32(p + 0x68), 0x6C) ? p : 0;
}

void read_players(const Memory &m, const Roster &r, Match &out) {
    for (int i = 0; i < r.count; i++) {
        const uint32_t p = player_at(m, r, i);
        if (!p) continue;
        const uint32_t record = m.u32(p + 0x68), place = m.u32(p + 0x84);
        Player &o = out.player[i];
        o.name = bytes(m, p + 0x1C, 16);
        o.element = m.u8(p + 0x62);
        o.shirt = m.u16(p + 0x96);
        o.place = m.u8(record + 0x57);
        o.keeper = o.place == 1;
        o.fp = m.u16(record + 0x34), o.fp_max = m.u16(p + 0x6C);
        o.tp = m.u16(record + 0x36), o.tp_max = m.u16(p + 0x6E);
        if (!heap(m, place, 0x20)) continue;
        o.x = units(m.u32(place)), o.z = units(m.u32(place + 4));
        o.on = o.x != 0 || o.z != 0;
    }
}

uint32_t record_of(const Memory &m, uint32_t match, uint32_t index_at, uint32_t table_at, uint32_t size) {
    const int index = int8_t(m.u8(match + index_at));
    const uint32_t table = m.u32(match + table_at);
    if (index < 0 || !heap(m, table, size * uint32_t(index + 1))) return 0;
    return table + size * uint32_t(index);
}

// What the game's functions are asked about: who chooses, against whom.
struct Asked {
    Face face = Face::None;
    int us = -1, them = -1;
    bool defending = false; // the ball is theirs
    uint32_t side = 0;  // 0 with the ball
    uint32_t high = 0;  // a duel for a ball in the air has other plain commands
    uint32_t far = 0;   // a long shot
    std::vector<int> ours, theirs;
    int form[2] = {-1, -1};
    uint32_t take = 0;
};

bool is_ours(int id) { return id >= 0 && id < kPlayers / 2; }

Asked asked(const Memory &m, uint32_t match, uint32_t scene) {
    Asked a;
    if (m.u32(scene) != kClassAction) return a;
    const uint8_t state = m.u8(scene + kSceneState), step = m.u8(scene + kSceneStep);
    const Wait *wait = nullptr;
    for (const Wait &w : kWaits)
        if (w.state == state && w.step == step) wait = &w;
    if (!wait || (wait->face == Face::Block && m.u8(scene + kBlockBusy))) return a;
    int with = -1, against = -1; // the ball's side, the other
    if (wait->face == Face::Duel) {
        if (!m.readable(kDuelIds, 8)) return a;
        with = int(int32_t(m.u32(kDuelIds))), against = int(int32_t(m.u32(kDuelIds + 4)));
        if (const uint32_t r = record_of(m, match, kIndexDuel, kDuels, 24)) {
            a.high = m.u8(r + 0x12) & 8 ? 0 : 1;
            const bool ball_ours = is_ours(with);
            for (uint32_t i = 0; i < 3; i++) {
                const int one = int8_t(m.u8(r + 4 + i)), other = int8_t(m.u8(r + 7 + i));
                if (one >= 0) (ball_ours ? a.ours : a.theirs).push_back(one);
                if (other >= 0) (ball_ours ? a.theirs : a.ours).push_back(other);
            }
            a.form[ball_ours ? 0 : 1] = m.u8(r + 0x13);
            a.form[ball_ours ? 1 : 0] = m.u8(r + 0x14);
        }
    } else if (wait->face == Face::Shot) {
        const uint32_t r = record_of(m, match, kIndexShot, kShots, 24);
        if (!r) return a;
        with = int8_t(m.u8(r + 0x0C)), against = int8_t(m.u8(r + 0x0D));
        a.far = m.u8(r + 0x0F) & 0x20 ? 1 : 0;
        a.form[is_ours(with) ? 0 : 1] = m.u8(r + 0x15);
        a.form[is_ours(with) ? 1 : 0] = m.u8(r + 0x16);
    } else {
        // Someone on the way of a shot: ours blocks theirs, or ours sends his team-mate's shot on.
        const uint32_t r = record_of(m, match, kIndexBlock, kBlocks, 48);
        if (!r) return a;
        a.us = int8_t(m.u8(r + 0x20)), a.them = int8_t(m.u8(r + 0x24));
        if (!is_ours(a.us)) return Asked{};
        a.defending = !is_ours(a.them);
        if (!a.defending) a.them = int8_t(m.u8(r + 0x28));
        if (const uint32_t shot = record_of(m, match, kIndexShot, kShots, 24)) { // still the totals of the shot
            const bool shot_ours = is_ours(int8_t(m.u8(shot + 0x0C)));
            a.form[shot_ours ? 0 : 1] = m.u8(shot + 0x15);
            a.form[shot_ours ? 1 : 0] = m.u8(shot + 0x16);
        }
        a.side = 0;
        a.face = Face::Block;
        return a;
    }
    a.side = is_ours(with) ? 0 : 1, a.defending = a.side != 0;
    a.us = a.side ? against : with, a.them = a.side ? with : against;
    if (!is_ours(a.us)) return Asked{};
    a.face = wait->face, a.take = wait->take;
    return a;
}

Refusal refusal(uint32_t why) {
    switch (why) {
        case 4: return Refusal::Energy;
        case 5: return Refusal::Keeper;
        case 8: return Refusal::Partners;
        default: return Refusal::NotNow;
    }
}

void read_commands(const Memory &m, Calls &game, uint32_t match, const Roster &r, const Asked &a, Choice &out) {
    const uint32_t us = player_at(m, r, a.us), them = player_at(m, r, a.them); // no rival: 0, as the game itself does
    const uint32_t table = m.readable(kRules + kTechniques, 4) ? m.u32(kRules + kTechniques) : 0;
    if (!us || !heap(m, table, kTechniqueSize * kTechniqueCount)) return;
    const uint32_t face = uint32_t(a.face) - 1, list = game.scratch(), why = list + 0x20;
    game.call(kList, {match, us, face, a.side, a.high, list});
    button_play::Area button;
    uint32_t ids[8];
    for (uint32_t i = 0; i < 8; i++) ids[i] = m.u32(list + 4 * i);
    for (int i = 0; i < 8; i++) {
        const uint32_t id = ids[i];
        if (!id || id >= kTechniqueCount) continue;
        const uint32_t record = table + kTechniqueSize * id;
        Command c;
        c.id = int(id), c.place = i;
        if (a.face == Face::Block && !button_of(m, c.place = int(kFirstButton) + i, button)) continue;
        c.kind = m.u8(record), c.element = m.u8(record + 8), c.partners = m.u8(record + 0x0A);
        c.sign = match_technique_sign(c.kind, m.u8(record + 0x13));
        c.cost = int(game.call(kCost, {record, us}));
        if (const uint8_t group = m.u8(record + 0x14)) {
            c.stage = int(game.call(kStage, {kRules, us, id}));
            c.series = group < 100 ? 'L' : group < 200 ? '+' : 'V';
        }
        const bool can = game.call(kCheck, {match, us, them, id, face, a.side, m.u8(match + kCheaper), why, a.far}) != 0;
        if (!can) c.refusal = refusal(m.u32(why));
        out.commands.push_back(c);
    }
    if (a.face != Face::Block || out.commands.empty()) return;
    for (const auto &[extra, area] : {std::pair{Extra::LetGo, kAreaLetGo}, std::pair{Extra::NextPlayer, kAreaNextPlayer}}) {
        if (!button_of(m, area, button)) continue;
        Command c;
        c.extra = extra, c.place = area;
        out.commands.push_back(c);
    }
}

uint32_t main_scene(const Memory &m, uint32_t manager) {
    if (!heap(m, manager, 0x38) || m.u32(manager) != kClassManager) return 0;
    const uint32_t scene = m.u32(manager + 0x2C);
    return heap(m, scene, 0x2B0) ? scene : 0;
}
uint32_t match_object(const Memory &m) {
    const uint32_t match = m.readable(kMatch, 4) ? m.u32(kMatch) : 0;
    return heap(m, match, 0x2D8) ? match : 0;
}

Stage stage_of(const Memory &m, uint32_t scene) {
    const uint32_t type = m.u32(scene), state = m.u8(scene + kSceneState);
    if (type == kClassTimeOut) return Stage::TimeOut;
    if (type == kClassStats) return state <= kStatsLast ? Stage::Stats : Stage::Other;
    if (type == kClassPenalties) return Stage::Penalties;
    if (type == kClassReward) return Stage::Reward;
    if (type == kClassAction && state == kStateReplay) return Stage::Replay;
    if (type != kClassPlacement) return Stage::Other;
    if (state == kStateChallenge && m.u32(scene + kShownCount) > 0) return Stage::Challenge;
    return button_play::shows_change(state) ? Stage::Change : Stage::Placement;
}

void read_rivals(const Memory &m, const Roster &r, uint32_t scene, Match &out) {
    const uint32_t count = std::min(m.u32(scene + kShownCount), 4u);
    std::vector<std::pair<int, Rival>> found; // by the column of its window
    for (uint32_t i = 0; i < count; i++) {
        Rival one;
        const uint16_t who = m.u16(scene + kShown + 2 * i);
        for (int id = kPlayers / 2; id < r.count && one.player < 0; id++)
            if (const uint32_t p = m.u32(r.list + 4 * uint32_t(id)); heap(m, p, 0x98) && m.u16(p + 0x4E) == who) one.player = id;
        int column = int(i);
        for (uint32_t w = 0; w < kWindowCount; w++) {
            const uint32_t at = kWindows + kWindow * w, id = m.u8(at + 1);
            if (id == kPortraitWindow + i) column = int(m.u32(at + kWindowX));
            else if (id == kNewWindow + i) one.fresh = true;
        }
        if (one.player >= 0) found.push_back({column, one});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (const auto &f : found) out.rivals.push_back(f.second);
}

void read_figures(const Memory &m, uint32_t match, Match &out) {
    const uint32_t table = m.u32(match + kGoals);
    uint32_t ball[2];
    for (uint32_t t = 0; t < 2; t++) {
        const uint32_t at = kFigures + 16 * t;
        Figures &f = out.figures[t];
        ball[t] = m.u32(at);
        f.shots = std::min<int>(m.u8(at + 0x0B), 99);
        f.techniques = std::min(m.u16(at + 4) + m.u16(at + 6), 99);
        const int32_t last = int32_t(m.u32(match + kGoalLast + 4 * t));
        if (last < 0 || last >= 32 || !heap(m, table, 16 * 64)) continue;
        int32_t i = int32_t(m.u32(match + kGoalFirst + 4 * t));
        if (i < 0 || i >= 32) i = 0;
        for (int n = 0; n < 32; n++, i = (i + 1) % 32) {
            const uint32_t goal = table + 16 * (32 * t + uint32_t(i));
            const uint8_t kind = m.u8(goal + 8); // 1, 4, 7, 10: a goal of the half 1 to 4
            if (kind % 3 == 1 && kind <= 10) f.goals.push_back({int(int16_t(m.u16(goal + 4))), kind / 3 + 1, int(m.u32(goal) / 30)});
            if (i == last) break;
        }
    }
    if (const uint64_t all = uint64_t(ball[0]) + ball[1]) {
        out.figures[0].possession = int((uint64_t(ball[0]) * 100 + all / 2) / all);
        out.figures[1].possession = 100 - out.figures[0].possession;
    }
    const int period = m.u8(match + kPeriod), flags = m.u16(kFlags);
    if (period == 9 && (flags & kHasExtraTime)) out.next = Next::ExtraTime;
    else if ((period == 9 || period == 11) && (flags & kHasPenalties)) out.next = Next::Penalties;
    out.over = out.next == Next::Other && (period == 9 || period >= 11);
}

uint32_t given(const Memory &m, uint32_t manager) {
    const uint32_t second = m.u32(manager + kSecond);
    if (!heap(m, second, kGiven + 4) || m.u32(second) != kClassRewardSums) return 0;
    const uint32_t at = m.u32(second + kGiven);
    return heap(m, at, kGivenTeam + kGivenMember * kPlayers / 2) ? at : 0;
}

uint32_t growth_table(const Memory &m, uint32_t player) {
    uint32_t way = m.u8(player + kGrowthOf);
    if (way == 0 || way >= kGrowthCount) way = 1; // as the game does
    if (m.u8(kRules + kGrowthRead) == way) return kRules + kGrowthOne;
    const uint32_t all = m.u32(kRules + kGrowth);
    return heap(m, all, kGrowthSize * kGrowthCount) ? all + kGrowthSize * way : 0;
}
int level_at(const Memory &m, uint32_t table, uint32_t xp) {
    int level = 1;
    while (level < kLastLevel && m.u32(table + 4 * uint32_t(level - 1)) <= xp) level++;
    return level;
}

bool read_shoot_out(const Memory &m, uint32_t manager, uint32_t match, ShootOut &out) {
    const uint32_t second = m.u32(manager + kSecond);
    if (!heap(m, second, 0x28) || m.u32(second) != kClassKicks) return false;
    int taken[2] = {0, 0};
    for (uint32_t t = 0; t < 2; t++) {
        out.goals[t] = int(std::min(m.u32(second + kKickGoals + 4 * t), 99u));
        for (uint32_t i = 0; i < ShootOut::kKicks; i++) {
            const uint8_t kick = m.u8(second + kKicksAt + ShootOut::kKicks * t + i);
            if (kick == 1 || kick == 2) out.kicks[t][i] = kick == 1 ? ShootOut::Kick::Goal : ShootOut::Kick::Miss, taken[t]++;
        }
    }
    out.turn = taken[0] != taken[1] ? taken[0] > taken[1] : m.u8(match + kTurn) == 1; // the match changes sides a moment later
    return true;
}

Notice read_notice(const Memory &m, Calls &game, uint32_t scene, uint32_t match, bool mini) {
    const uint8_t state = m.u8(scene + kSceneState);
    if (mini) { // written by an event once it is over
        if (state != kStateEvent || m.u8(match + kPeriod) != 12) return Notice::None;
        return game.call(kHasWon, {match, m.u8(kOurSide) ? 1u : 0u, 1}) ? Notice::ChallengeWon : Notice::ChallengeLost;
    }
    if ((state != kStateNotice && state != kStateNoticeEnd) || !m.readable(scene + kNoticePicture, 4)) return Notice::None;
    const uint32_t words = m.u32(scene + kNoticePicture);
    if (!heap(m, words, 0x10)) return Notice::None;
    const uint32_t first = words + m.u32(words + 0x0C);
    for (uint32_t w = 0; w < kWindowCount; w++) {
        const uint32_t at = kWindows + kWindow * w, picture = m.u32(at + kWindowPicture);
        if (m.u8(at) != 0 || m.u8(at + 1) != 1 || m.u32(at + kWindowW) != 32 || picture < first) continue;
        switch ((picture - first) / kNoticeSize) {
            case 0: return Notice::HalfTime;
            case 1: return Notice::FullTime;
            case 2: return Notice::ExtraHalfTime;
            case 4: return Notice::End;
            case 5: return Notice::Penalties;
            default: return Notice::None;
        }
    }
    return Notice::None;
}

// The record the film of a goal has just made of it: at the time on the clock, in the half being played.
void read_celebration(const Memory &m, uint32_t match, Celebration &out) {
    if (m.u8(kPhase) >= kShootOutPhase) { // no goal of the match, and the turn changes sides around here
        out.team = -1, out.counted = true;
        return;
    }
    out.team = m.u8(match + kTurn) == 0 ? 1 : 0; // the other one kicks off
    const uint32_t table = m.u32(match + kGoals), last = m.u32(match + kGoalLast + 4 * uint32_t(out.team));
    if (last >= 32 || !heap(m, table, 16 * 64)) return;
    const uint32_t goal = table + 16 * (32 * uint32_t(out.team) + last);
    if (m.u8(goal + 8) != m.u8(kPhase) || m.u32(goal) != m.u32(kFrames)) return;
    out.counted = true;
    out.player = int16_t(m.u16(goal + 4));
    if (out.player >= kPlayers) out.player = -1;
}

// The digits: a column of 24 pixels each, 0 to 9, then the same in the winner's colour. The last one comes first.
bool read_total(const Sprites &sprites, int sprite, int &value, bool &won) {
    value = 0, won = false;
    for (int i = 4; i >= 2; i--) {
        Sprites::Part digit;
        if (!sprites.part(sprite, i, digit)) return false;
        if (!digit.visible) continue;
        const int n = digit.v / 24;
        if (n < 0 || n >= 20) return false;
        value = value * 10 + n % 10;
        won |= n >= 10;
    }
    return true;
}

void read_outcome(const Memory &m, uint32_t manager, uint32_t match, const FilmSprites &film, Match &out) {
    const Sprites sprites(m);
    bool won[2] = {false, false};
    for (int t = 0; t < 2; t++)
        if (!film.totals[t] || !read_total(sprites, film.totals[t], out.outcome.value[t], won[t])) return;
    out.outcome.on = true;
    if (won[0] != won[1]) out.outcome.winner = won[1];
    const uint32_t second = m.u32(manager + kSecond), r = record_of(m, match, kIndexDuel, kDuels, 24);
    if (!r || !heap(m, second, 4) || m.u32(second) != kClassDuel) return;
    for (uint32_t i = 0; i < 6; i++) {
        const int id = int8_t(m.u8(r + 4 + i));
        if (id < 0 || id >= kPlayers) continue;
        const bool ours = is_ours(id);
        (ours ? out.choice.ours : out.choice.theirs).push_back(id);
        int &front = ours ? out.choice.us : out.choice.them;
        if (front < 0) front = id;
    }
}

} // namespace

FilmSprites film_sprites(const Memory &m, uint32_t manager) {
    FilmSprites out;
    const uint32_t scene = main_scene(m, manager);
    if (!scene || m.u32(scene) != kClassScene3D) return out;
    out.running = true;
    const Sprites sprites(m);
    const auto shows = [&](int id, int number, int w, int h) {
        Sprites::Part p;
        return sprites.part(id, number, p) && p.visible && p.w == w && p.h == h;
    };
    for (int id = 1; id < 64; id++) {
        if (!sprites.visible(id)) continue;
        Sprites::Part p;
        if (shows(id, 1, 128, 64) && sprites.part(id, 1, p) && int(p.y) == 32) out.word = id;
        else if (shows(id, 3, 32, 64) && sprites.part(id, 3, p) && int(p.x) == 112 && int(p.y) == 96) out.score = id;
        else if (shows(id, 1, 80, 64) && shows(id, 2, 16, 24) && sprites.part(id, 1, p) && int(p.y) == 128) out.totals[p.x < 128 ? 0 : 1] = id;
    }
    return out;
}

bool seen_from_above(const Memory &m, uint32_t manager) {
    const uint32_t scene = main_scene(m, manager);
    return scene && (m.u32(scene) == kClassAction || m.u32(scene) == kClassPlacement);
}

Match read(const Memory &m, Calls &game, uint32_t manager) {
    Match out;
    const uint32_t scene = main_scene(m, manager), match = match_object(m);
    if (!scene || !match || !m.readable(kBall, 0x50) || !m.readable(kFrames, 4) || !m.readable(kPhase, kScore + 2 - kPhase) || !m.readable(kCameraX, 8) ||
        !m.readable(kRules, kTeams + 2 * kTeamSize))
        return out;
    const Roster r = roster(m);
    if (!r.count) return out;
    read_players(m, r, out);
    out.stage = stage_of(m, scene);
    out.on = m.u32(scene) == kClassAction || out.stage != Stage::Other;
    out.scene = out.on || m.u32(scene) == kClassScene3D;
    out.play = out.on && m.u8(scene + kSceneState) == kStatePlay;
    for (uint32_t t = 0; t < 2; t++) {
        out.score[t] = m.u8(kScore + t);
        out.team[t] = bytes(m, kRules + kTeams + t * kTeamSize, kTeamName);
        out.team_number[t] = m.u16(kRules + kTeams + t * kTeamSize + kTeamNumber);
    }
    out.seconds = int(m.u32(kFrames) / 30);
    out.half = std::min(m.u8(kPhase) / 3, 4) + 1;
    out.mini = m.u16(kFlags) & kMini;
    out.aim = bytes(m, kRules + kAim, kAimSize);
    if (out.mini) out.seconds = std::max(0, m.u16(kRules + kLength) - out.seconds);
    out.holder = int(int32_t(m.u32(kBall + 0x48)));
    if (out.holder >= r.count) out.holder = -1;
    out.ball_x = units(m.u32(kBall)), out.ball_z = units(m.u32(kBall + 4));
    out.view_x = float(int32_t(m.u32(kCameraX))), out.view_z = float(int32_t(m.u32(kCameraX + 4)));

    out.kick_off = out.mini || (std::abs(out.ball_x - kMiddleX) < 8 && std::abs(out.ball_z - kMiddleZ) < 8);
    if (out.stage == Stage::Penalties) {
        out.on = read_shoot_out(m, manager, match, out.shoot_out);
        return out;
    }
    if (out.stage == Stage::Reward) { // the rest comes from Rewards
        out.on = given(m, manager) != 0;
        if (out.on) read_figures(m, match, out);
        return out;
    }
    if (out.stage == Stage::Placement)
        if (const uint8_t how = m.u8(match + kRestart); how <= uint8_t(Restart::Corner)) out.restart = Restart(how);
    if (out.stage != Stage::Other) {
        for (const button_play::Area &b : button_play::read_areas(m)) {
            if (out.stage == Stage::Replay ? b.id == kButtonAgain || b.id == kButtonBack : b.id == kButtonGo || b.id == kButtonMenu || b.id == kButtonRun)
                out.buttons.push_back(b);
            else if (out.stage != Stage::Stats && (b.id < kIconFirst || b.id > kIconLast)) out.on = false; // a button we don't know: the game's screen
        }
        if (out.stage == Stage::Stats) read_figures(m, match, out);
        if (out.stage == Stage::Challenge) read_rivals(m, r, scene, out);
        return out;
    }

    if (m.u32(scene) == kClassScene3D) {
        const FilmSprites film = film_sprites(m, manager);
        if (film.goal()) out.notice = Notice::Goal, read_celebration(m, match, out.celebration);
        else if (film.totals[0] && film.totals[1]) read_outcome(m, manager, match, film, out);
        out.on = out.notice != Notice::None || out.outcome.on;
        if (m.readable(kFilmLight, 2)) out.light = 1 - std::min(std::abs(float(int16_t(m.u16(kFilmLight)))) / 256, 1.0f);
        return out;
    }
    if ((out.notice = read_notice(m, game, scene, match, out.mini)) != Notice::None) return out;

    const Asked a = asked(m, match, scene);
    if (a.face == Face::None) return out;
    Choice &c = out.choice;
    c.face = a.face, c.defending = a.defending;
    c.us = a.us, c.them = a.them;
    c.form[0] = a.form[0], c.form[1] = a.form[1];
    const auto crew = [](int first, const std::vector<int> &rest) {
        std::vector<int> all;
        if (first >= 0) all.push_back(first);
        for (const int id : rest)
            if (std::find(all.begin(), all.end(), id) == all.end()) all.push_back(id);
        return all;
    };
    c.ours = crew(a.us, a.ours), c.theirs = crew(a.them, a.theirs);
    read_commands(m, game, match, r, a, c);
    c.waiting = a.face != Face::Block || !c.commands.empty(); // the buttons of a block come a moment later
    return out;
}

bool take_command(const Memory &m, Calls &game, uint32_t manager, int place) {
    const uint32_t scene = main_scene(m, manager), match = match_object(m);
    if (!scene || !match || place < 0 || place >= 8) return false;
    const Asked a = asked(m, match, scene);
    if (!a.take) return false;
    game.call(a.take, {scene, kFirstButton + uint32_t(place)});
    return true;
}

bool button_of(const Memory &m, int place, button_play::Area &out) {
    for (const button_play::Area &a : button_play::read_areas(m))
        if (a.id == place) return out = a, true;
    return false;
}

void LineUps::frame(Match &v) {
    if (v.stage != Stage::Change) {
        found_.clear();
        if (!v.on) return;
        if (!v.play && known_) return;
        for (int i = 0; i < kPlayers; i++) place_[i] = v.player[i].place;
        known_ = true;
        return;
    }
    if (known_) {
        found_.clear();
        for (int in = kPlayers / 2; in < kPlayers; in++) {
            const int place = v.player[in].place;
            if (place < 1 || place > 11 || (place_[in] >= 1 && place_[in] <= 11)) continue;
            for (int out = kPlayers / 2; out < kPlayers; out++)
                if (place_[out] == place && v.player[out].place > 11) found_.push_back({out, in});
        }
    }
    v.changes = found_;
    if (found_.empty()) v.on = false;
}

void Rewards::frame(const Memory &m, uint32_t manager, Match &v) {
    const uint32_t at = v.on && v.stage == Stage::Reward ? given(m, manager) : 0, scene = at ? main_scene(m, manager) : 0;
    const uint32_t page = scene ? m.u32(scene + kPage) : 0;
    if (!page || !heap(m, page, 0x10)) {
        *this = {};
        if (v.stage == Stage::Reward) v.on = false;
        return;
    }
    Reward &r = v.reward;
    r.counted = m.u8(page + kPageStep) != 0;
    frames_ = r.counted ? kCounting : std::min(frames_ + 1, kCounting);
    r.points = int(std::min(m.u32(at + kGivenPoints), 999999u)), r.fair_play = int(std::min(m.u32(at + kGivenFairPlay), 999999u));
    r.total = int(std::min(m.u32(at + kGivenTotal), 999999u));
    r.motivation = int(std::min(m.u32(at + kGivenMotivation), 999999u)), r.friendship = int(std::min(m.u32(at + kGivenFriendship), 999999u));
    for (uint32_t i = 0; i < kGivenItemCount; i++)
        if (const uint16_t id = m.u16(at + kGivenItems + 2 * i)) r.items.push_back({id, 0, {}});

    const Roster players = roster(m);
    const uint32_t count = std::min<uint32_t>(m.u32(at + kGivenCount), kPlayers / 2);
    learned_.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t e = at + kGivenTeam + kGivenMember * i;
        std::vector<int> &learned = learned_[i];
        if (const uint32_t some = std::min(m.u32(e + kMemberLearnedCount), kMemberLearnedMost); some > learned.size()) {
            learned.clear();
            for (uint32_t k = 0; k < some; k++) learned.push_back(int(m.u32(e + kMemberLearned + 4 * k)));
        }
        Reward::Member one;
        for (int id = 0; id < std::min(players.count, kPlayers / 2) && one.player < 0; id++)
            if (const uint32_t p = player_at(m, players, id); p && m.u16(p + 0x4E) == m.u16(e)) one.player = id;
        if (one.player < 0) continue;
        const uint32_t p = player_at(m, players, one.player), table = growth_table(m, p);
        const uint32_t before = m.u32(e + kMemberXp), now = before + uint32_t(int64_t(r.total) * frames_ / kCounting);
        one.before = one.level = m.u8(m.u32(p + 0x68) + 0x4A);
        if (table && m.readable(table, kGrowthSize)) {
            one.before = level_at(m, table, before), one.level = level_at(m, table, now);
            const uint32_t low = one.level > 1 ? m.u32(table + 4 * uint32_t(one.level - 2)) : 0;
            const uint32_t high = one.level < kLastLevel ? m.u32(table + 4 * uint32_t(one.level - 1)) : 0;
            const auto part = [&](uint32_t xp) { return high > low ? std::clamp(float(double(xp) - low) / float(high - low), 0.0f, 1.0f) : 1.0f; };
            one.from = one.level > one.before ? 0 : part(before), one.to = part(now);
        }
        if (r.counted) one.learned = learned;
        r.team.push_back(one);
    }
}

Chooser::Result Chooser::frame(const Match &v, const button_play::Pad &pad, int clicked) {
    using namespace button_play;
    Result out;
    const Choice &c = v.choice;
    const int n = int(c.commands.size());
    if (rest_ > 0) rest_--;
    if (switched_ > 0) switched_--;
    if (!c.waiting || n == 0) {
        *this = Chooser{rest_, v.play ? 0 : switched_};
        if (switched_ > 0) out.taken = kA | kB | kX | kY | kDirections; // the next player's menu is on its way
        return out;
    }
    uint32_t key = uint32_t(c.face) * 64 + uint32_t(c.us) + 1;
    for (const Command &one : c.commands) key = key * 1000003u + uint32_t(one.id + 512 * int(one.extra));
    if (key != shown_) {
        const bool switched = switched_ > 0; // the same button again goes on to the one after
        *this = Chooser{rest_, switched_};
        shown_ = key;
        steered_ = true; // the direction held on the field is not a choice yet
        for (int i = n; i-- > 0;)
            if (c.commands[size_t(i)].extra == Extra::None && c.commands[size_t(i)].refusal == Refusal::None) line_ = i;
        for (int i = 0; i < n && switched; i++)
            if (c.commands[size_t(i)].extra == Extra::NextPlayer) line_ = i;
    }
    out.taken = kA | kB | kX | kY | kDirections;
    const float x = (pad.held & kRight ? 1.0f : 0) - (pad.held & kLeft ? 1.0f : 0) + pad.x;
    const float y = (pad.held & kDown ? 1.0f : 0) - (pad.held & kUp ? 1.0f : 0) + pad.y;
    const bool wide = x > 0.5f || x < -0.5f, tall = y > 0.5f || y < -0.5f;
    if ((wide || tall) && !steered_) {
        const bool along = wide && (!tall || (x < 0 ? -x : x) >= (y < 0 ? -y : y));
        const int next = along ? (x > 0 ? (line_ % 2 == 0 ? line_ + 1 : line_) : line_ - line_ % 2) : line_ + (y > 0 ? 2 : -2);
        if (next >= 0 && next < n) line_ = next;
        else if (!along && y > 0 && line_ / 2 < (n - 1) / 2) line_ = n - 1; // the last row has one command
    }
    steered_ = wide || tall;
    if (clicked >= 0 && clicked < n) line_ = clicked;
    if (rest_ == 0 && ((pad.down & kA) || (clicked >= 0 && clicked < n))) {
        out.take = c.commands[size_t(line_)].place;
        if (c.commands[size_t(line_)].refusal == Refusal::None) rest_ = 15;
        switched_ = c.commands[size_t(line_)].extra == Extra::NextPlayer ? 90 : 0;
    }
    if (rest_ == 0 && out.take < 0 && (pad.down & kB))
        for (const Command &one : c.commands)
            if (one.extra == Extra::LetGo) out.take = one.place, rest_ = 15;
    return out;
}

} // namespace game::match_view
