// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_ai.h"

#include <algorithm>
#include <cmath>

namespace game::match_ai {
namespace {

using button_play::Memory;

// Team Ogre Attacks! (Europe), ina_main3ogre at 0x00C6B000 (docs/IE3-MATCH.md)
constexpr uint32_t kMatch = 0x08B1E0C0u, kRestart = 0x1A8u; // the kick waited for (docs/IE3-MATCH.md), 0 in play
constexpr uint32_t kRoster = 0x08B1E390u, kBall = 0x08B442E0u;
constexpr uint32_t kClassAction = 0x00F3DEF8u, kClassOpenPlay = 0x00F3D9C8u; // the matches of 11
constexpr uint32_t kClassOpenPlayMini = 0x00F3F4F0u; // the matches of four
constexpr uint32_t kRecord = 0x68u, kStats = 0x74u, kOwnStats = 0x7Bu, kPlace = 0x84u, kOrder = 0x88u; // of a player
constexpr uint32_t kOrderCode = 0x1Cu;
constexpr int kStatCount = 7, kPlayers = 32;
constexpr uint32_t kStatePlay = 4;
constexpr uint32_t kClock = 0x08B40A60u, kHalves = 0x08B40A68u, kGoals = 0x08B40AE8u, kPhase = 0x08B40AE0u;
constexpr uint32_t kPitch = 0x08B44340u + 0xDCu; // the field of this match: left, top, right, bottom

struct Player {
    bool on = false, rival = false, keeper = false, used = false;
    uint32_t order = 0;
    double x = 0, z = 0;
};

bool heap(const Memory &m, uint32_t p, uint32_t size) {
    return p >= 0x08000000u && p < 0x20000000u && m.readable(p, size);
}
double units(uint32_t v) { return double(int32_t(v)) / 4096.0; }

// The field: its sides, its goal lines, the middle of the goals. That of a match of four is half as long.
struct Pitch {
    double left = 76, near = 30, right = 538, far = 738, goal_x = 307;
};

Pitch pitch(const Memory &m) {
    Pitch f;
    if (!m.readable(kPitch, 16)) return f;
    const double left = units(m.u32(kPitch)), top = units(m.u32(kPitch + 4)), right = units(m.u32(kPitch + 8)),
                 bottom = units(m.u32(kPitch + 12));
    if (right - left < 100 || right - left > 1000 || bottom - top < 100 || bottom - top > 2000) return f;
    return {left, top, right, bottom, (left + right) / 2};
}

} // namespace

int level_from_text(const std::string &text) { return text == "hard" ? kHard : text == "expert" ? kExpert : text == "legend" ? kLegend : kNormal; }

const Tuning &tuning(int level) { // the DS engine's, measured there (MATCH-AI.md); legend: expert's stats
    static const Tuning kTuning[3] = {{0, 0, 0, 0, 0, 100, 0, 0}, {1, 3, 26, 1, 1, 110, 90, 0}, {2, 4, 18, 2, 2, 180, 150, 130}};
    return kTuning[std::clamp(level, 0, 2)];
}

int rival_stat(int own, const Tuning &t, int ours, int theirs) {
    int v = (own * t.stat_percent + 50) / 100;
    if (t.share > 0 && ours > 0 && theirs > 0) v = std::max(v, (own * ours * t.share + 50 * theirs) / (100 * theirs));
    return std::min(v, 255);
}

namespace {
// The part of the match gone, 0 to 1. Phase: 0 before the first half, 1 in it, 2 after it, 3 to 5 the second half, then the extra time.
double played(const Memory &m) {
    if (!m.readable(kClock, 0x10) || !m.readable(kPhase, 1)) return 0;
    const uint32_t phase = m.u8(kPhase);
    if (phase >= 6) return 1;
    const uint32_t half = m.u32(phase >= 3 ? kHalves + 4 : kHalves);
    return (phase >= 3 ? 0.5 : 0) + (half ? 0.5 * std::min(1.0, double(m.u32(kClock)) / half) : 0);
}

bool open_play(uint32_t c) { return c == kClassOpenPlay || c == kClassOpenPlayMini; }
} // namespace

bool ordinary_run(uint8_t code) { return code == 0x0B || code == 0x0E || code == 0x2D || code == 0x2F || code == 0x02; }

std::vector<Write> frame(const Memory &m, uint32_t manager, int level, Given &given, match_legend::Field *field) {
    std::vector<Write> out;
    if (!heap(m, manager, 0x38) || !m.readable(kRoster, 4) || !m.readable(kBall, 0x50)) return out;
    const Tuning &t = tuning(level);
    const uint32_t main = m.u32(manager + 0x2C), sub = m.u32(manager + 0x30);
    const uint32_t roster = m.u32(kRoster);
    if (!heap(m, main, 0x50) || !heap(m, sub, 4) || !heap(m, roster, 0x24) || m.u16(roster + 0x18) != kPlayers) return out;
    const uint32_t list = m.u32(roster + 0x08);
    if (!heap(m, list, kPlayers * 4)) return out;

    // The means of the own stats of the eleven who start, ours and theirs.
    int mean[2][kStatCount] = {};
    int shot[2] = {}, save[2] = {}; // the best shot (kick, guts) of the field players, the keeper's save (guard, body)
    for (int side = 0; side < 2; side++) {
        int n = 0;
        for (int i = 0; i < 11; i++) {
            const uint32_t e = m.u32(list + 4 * uint32_t(side * kPlayers / 2 + i));
            if (!heap(m, e, 0x98) || !m.u8(e + kOwnStats)) continue;
            for (uint32_t k = 0; k < kStatCount; k++) mean[side][k] += m.u8(e + kOwnStats + k);
            n++;
            const auto own = [&](uint32_t k) { return int(m.u8(e + kOwnStats + k)); };
            const uint32_t record = m.u32(e + kRecord);
            if (heap(m, record, 0x6C) && m.u8(record + 0x57) == 1) save[side] = (8 * own(3) + 2 * own(1)) / 10;
            else shot[side] = std::max(shot[side], (8 * own(0) + 2 * own(6)) / 10);
        }
        for (int &sum : mean[side]) sum = n ? sum / n : 0;
    }

    // The means say nothing of a keeper or a striker far above his team: in expert the shots are measured against them.
    const auto least_stat = [&](int own, const Tuning &at, uint32_t k, bool keeper) {
        const Tuning goal{0, 0, 0, 0, 0, 100, at.goal, 0};
        const int v = rival_stat(own, at, mean[0][k], mean[1][k]);
        if (at.goal > 0 && k == 0 && !keeper) return std::max(v, rival_stat(own, goal, save[0], shot[1]));
        if (at.goal > 0 && k == 3 && keeper) return std::max(v, rival_stat(own, goal, shot[0], save[1]));
        return v;
    };

    Player p[kPlayers];
    int keepers[2] = {-1, -1}; // ours, theirs
    for (int i = 0; i < kPlayers; i++) {
        const uint32_t e = m.u32(list + 4 * uint32_t(i));
        if (!heap(m, e, 0x98)) continue;
        const uint32_t record = m.u32(e + kRecord), place = m.u32(e + kPlace), order = m.u32(e + kOrder);
        if (!heap(m, record, 0x6C) || !heap(m, place, 0x20) || !heap(m, order, 0x90)) continue;
        p[i].rival = i >= kPlayers / 2;
        p[i].order = order;
        p[i].x = units(m.u32(place));
        p[i].z = units(m.u32(place + 4));
        p[i].on = p[i].x != 0 || p[i].z != 0;
        p[i].keeper = m.u8(record + 0x57) == 1;
        if (p[i].on && p[i].keeper) keepers[p[i].rival] = i;
        // The game copies a player's own stats over the ones the match uses, then adds the bonuses of his gear: he
        // plays with the largest of the two, always from the ones he had, whatever the levels chosen since.
        if (!p[i].rival) continue;
        Given::One &g = given.rival[i - kPlayers / 2];
        std::array<uint8_t, kStatCount> used{}, before{}, made{};
        for (uint32_t k = 0; k < kStatCount; k++) used[k] = m.u8(e + kStats + k);
        before = used;
        if (g.player == e && g.made == used) before = g.before;
        else
            // A savestate made at a higher level, in another run of the port: what he had is not known, his own do.
            for (int higher = std::max(level, 0) + 1; higher <= kExpert; higher++) {
                int same = 0;
                std::array<uint8_t, kStatCount> back = used;
                for (uint32_t k = 0; k < kStatCount; k++) {
                    const int own = m.u8(e + kOwnStats + k), least = least_stat(own, tuning(higher), k, p[i].keeper);
                    if (least > own && used[k] == least) back[k] = uint8_t(own), same++;
                }
                if (same < 5) continue;
                before = back;
                break;
            }
        for (uint32_t k = 0; k < kStatCount; k++) {
            const int own = m.u8(e + kOwnStats + k);
            made[k] = level > kNormal && own ? uint8_t(std::max<int>(before[k], least_stat(own, t, k, p[i].keeper))) : before[k];
            if (made[k] != used[k]) out.push_back({e + kStats + k, made[k], 1});
        }
        g = level > kNormal ? Given::One{e, before, made} : Given::One{};
    }
    if (level <= kNormal || m.u8(manager + 0x34) || m.u32(main) != kClassAction || !open_play(m.u32(sub)) ||
        m.u8(main + 0x0C) != kStatePlay || keepers[0] < 0 || keepers[1] < 0)
        return out;
    // A kick-off, a throw-in or a free kick is waited for: nobody runs onto it.
    if (const uint32_t match = m.readable(kMatch, 4) ? m.u32(kMatch) : 0; heap(m, match, 0x1AC) && m.u8(match + kRestart)) return out;

    // The goal each team defends: the one its keeper stands nearer to.
    const Pitch f = pitch(m);
    const bool low = p[keepers[1]].z < (f.near + f.far) / 2;
    const double their_goal = low ? f.near : f.far, our_goal = low ? f.far : f.near;
    const double bx = units(m.u32(kBall)), bz = units(m.u32(kBall + 4));
    const int id = int(int32_t(m.u32(kBall + 0x48)));
    const Player *holder = id >= 0 && id < kPlayers && p[id].on ? &p[id] : nullptr;

    if (level == kLegend) {
        match_legend::Field now;
        now.left = f.left, now.near = f.near, now.right = f.right, now.far = f.far, now.goal_x = f.goal_x;
        now.our_goal = our_goal, now.their_goal = their_goal;
        now.holder = holder ? id : -1, now.last = int(int32_t(m.u32(kBall + 0x4C)));
        now.ball_x = bx, now.ball_z = bz;
        now.ball_vx = bx - units(m.u32(kBall + 0x0C)), now.ball_vz = bz - units(m.u32(kBall + 0x10));
        if (std::hypot(now.ball_vx, now.ball_vz) > 20) now.ball_vx = now.ball_vz = 0; // it was put somewhere else
        if (m.readable(kGoals, 2)) now.push = match_legend::push(int(m.u8(kGoals + 1)) - int(m.u8(kGoals)), played(m));
        for (int i = 0; i < kPlayers; i++) {
            if (!p[i].on) continue;
            match_legend::Man man;
            man.id = i, man.rival = p[i].rival, man.keeper = p[i].keeper;
            man.free = ordinary_run(m.u8(p[i].order + kOrderCode));
            man.x = p[i].x, man.z = p[i].z;
            man.to_x = units(m.u32(p[i].order)), man.to_z = units(m.u32(p[i].order + 4));
            const uint32_t e = m.u32(list + 4 * uint32_t(i));
            for (uint32_t k = 0; k < kStatCount; k++) man.stat[k] = m.u8(e + kStats + k);
            now.men.push_back(man);
        }
        for (const match_legend::Send &s : match_legend::frame(now)) {
            const uint32_t order = p[s.id].order;
            out.push_back({order, uint32_t(int32_t(std::clamp(s.x, f.left + 10, f.right - 10) * 4096.0)), 4});
            out.push_back({order + 4, uint32_t(int32_t(std::clamp(s.z, f.near + 18, f.far - 18) * 4096.0)), 4});
        }
        if (field) *field = std::move(now);
        return out;
    }

    const auto dist = [](double ax, double az, double x, double z) { return std::hypot(ax - x, az - z); };
    const auto free = [&](const Player &r) {
        return r.on && r.rival && !r.keeper && !r.used && ordinary_run(m.u8(r.order + kOrderCode));
    };
    const auto send = [&](const Player &r, double x, double z) {
        x = std::clamp(x, f.left + 10, f.right - 10); // inside the field
        z = std::clamp(z, f.near + 18, f.far - 18);
        out.push_back({r.order, uint32_t(int32_t(x * 4096.0)), 4});
        out.push_back({r.order + 4, uint32_t(int32_t(z * 4096.0)), 4});
    };
    const auto nearest = [&](double x, double z, double within) -> Player * {
        Player *best = nullptr;
        for (Player &r : p)
            if (free(r) && dist(r.x, r.z, x, z) < within) within = dist(r.x, r.z, x, z), best = &r;
        if (best) best->used = true;
        return best;
    };

    if (holder && !holder->rival) {
        // Pressing: onto the holder, a little goal-side so that he has to go round.
        for (int k = 0; k < t.pressers; k++)
            if (const Player *r = nearest(holder->x, holder->z, 220))
                send(*r, holder->x, holder->z + (their_goal > holder->z ? 6 : -6));
        // Marking: our forwards nearest to their goal, each by the rival nearest to him.
        std::vector<const Player *> forwards;
        for (const Player &o : p)
            if (o.on && !o.rival && !o.keeper && &o != holder) forwards.push_back(&o);
        std::stable_sort(forwards.begin(), forwards.end(), [&](const Player *a, const Player *b) {
            return std::fabs(a->z - their_goal) < std::fabs(b->z - their_goal);
        });
        for (int k = 0; k < std::min(int(forwards.size()), t.markers); k++) {
            const Player &o = *forwards[size_t(k)];
            const double dx = f.goal_x - o.x, dz = their_goal - o.z, d = std::max(1.0, std::hypot(dx, dz));
            if (const Player *r = nearest(o.x, o.z, 180)) send(*r, o.x + dx / d * t.mark_gap, o.z + dz / d * t.mark_gap);
        }
        return out;
    }
    if (!holder) { // a loose ball
        for (int k = 0; k < t.chasers; k++)
            if (const Player *r = nearest(bx, bz, 260)) send(*r, bx, bz);
        return out;
    }
    // The rivals have the ball: their forwards run into the space ahead of it, away from us.
    const double ahead = our_goal > holder->z ? 1 : -1;
    const auto open = [&](double x, double z) {
        double d = 1e9;
        for (const Player &o : p)
            if (o.on && !o.rival) d = std::min(d, dist(o.x, o.z, x, z));
        return d;
    };
    p[id].used = true;
    for (int k = 0; k < t.runners; k++) {
        Player *runner = nullptr;
        for (Player &r : p)
            if (free(r) && (!runner || (r.z - runner->z) * ahead > 0)) runner = &r;
        if (!runner) break;
        runner->used = true;
        double to_x = runner->x, to_z = runner->z, best = -1e9;
        for (int a = -2; a <= 2; a++)
            for (int b = 1; b <= 3; b++) {
                const double x = std::clamp(holder->x + 60.0 * a, f.left + 15, f.right - 15);
                const double z = std::clamp(holder->z + ahead * 50 * b, f.near + 28, f.far - 28);
                const double score = std::min(open(x, z), 90.0) + 20.0 * b - 0.2 * dist(runner->x, runner->z, x, z);
                if (score > best) best = score, to_x = x, to_z = z;
            }
        send(*runner, to_x, to_z);
    }
    return out;
}

} // namespace game::match_ai
