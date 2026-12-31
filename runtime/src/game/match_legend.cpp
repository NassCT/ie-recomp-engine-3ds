// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_legend.h"

#include <algorithm>
#include <cmath>

namespace game::match_legend {
namespace {

// Measured on IE2 (the DS engine's MATCH-AI.md), units a frame; IE3 keeps its field and its match clock.
constexpr double kRun = 0.70, kDribble = 0.57, kBall = 1.98;
constexpr double kReach = 11; // a player takes a ball that passes this near
constexpr double kDuel = 15;  // a duel starts there

double dist(double ax, double az, double bx, double bz) { return std::hypot(ax - bx, az - bz); }

// How many frames early he reaches the path of a ball that goes from a to b at `speed`, at its best point; negative: too late.
double lead(const Man &m, double ax, double az, double bx, double bz, double speed, double *px = nullptr, double *pz = nullptr) {
    const double d = dist(ax, az, bx, bz);
    const int steps = std::max(2, int(d / 8));
    double best = -1e9;
    for (int i = 1; i <= steps; i++) {
        const double t = double(i) / steps, x = ax + (bx - ax) * t, z = az + (bz - az) * t;
        const double v = d * t / speed - std::max(0.0, dist(m.x, m.z, x, z) - kReach) / kRun;
        if (v <= best) continue;
        best = v;
        if (px) *px = x, *pz = z;
    }
    return best;
}

// The weights of the games' own formulas (IE1 and IE2).
double tackle(const Man &m) { return 0.75 * m.stat[3] + 0.25 * m.stat[1]; }
double shot(const Man &m) { return 0.8 * m.stat[0] + 0.2 * m.stat[6]; }

class Team {
public:
    explicit Team(const Field &field) : f(field), used(field.men.size()) {}
    std::vector<Send> sent;

    void defend(const Man &h) {
        double mean = 0, skill = 0;
        int count = 0, others = 0;
        for (const Man &m : f.men) {
            if (m.keeper) continue;
            if (m.rival) mean += tackle(m), count++;
            else skill += shot(m), others++;
        }
        mean /= std::max(1, count), skill = std::max(1.0, skill / std::max(1, others));
        // Where the holder is when a man running to him meets him.
        const double hd = std::max(1.0, dist(h.x, h.z, h.to_x, h.to_z));
        const double hvx = hd > 4 ? (h.to_x - h.x) / hd * kDribble : 0, hvz = hd > 4 ? (h.to_z - h.z) / hd * kDribble : 0;
        const auto meet = [&](const Man &m, double &x, double &z) {
            double t = 0;
            for (int k = 0; k < 4; k++) {
                x = h.x + hvx * t, z = h.z + hvz * t;
                t = std::min(60.0, std::max(0.0, dist(m.x, m.z, x, z) - kDuel) / kRun);
            }
            return t;
        };
        for (int k = 0; k < (f.push > 0.5 ? 3 : 2); k++) {
            double x = 0, z = 0;
            const Man *m = pick([&](const Man &p) { return meet(p, x, z) - 0.6 * (tackle(p) - mean); }, 320);
            if (!m) break;
            meet(*m, x, z);
            // The first between him and the goal, the second behind him.
            const double gx = f.goal_x - x, gz = f.their_goal - z, g = std::max(1.0, std::hypot(gx, gz)), side = k == 0 ? 8 : -4;
            send(*m, x + gx / g * side, z + gz / g * side);
        }
        // Near the goal, one more on the way of the shot.
        const double gx = f.goal_x - h.x, gz = f.their_goal - h.z, g = std::hypot(gx, gz);
        if (g > 1 && g < 250) {
            const double d = std::max(26.0, g * 0.35), x = h.x + gx / g * d, z = h.z + gz / g * d;
            if (const Man *m = pick([&](const Man &p) { return dist(p.x, p.z, x, z); }, 150)) send(*m, x, z);
        }
        // The others in front of those he may pass to, the most dangerous first.
        struct Threat {
            const Man *man;
            double value;
        };
        std::vector<Threat> threats;
        for (const Man &o : f.men) {
            if (o.rival || o.keeper || &o == &h) continue;
            const double d = dist(h.x, h.z, o.x, o.z);
            const double near_goal = 1 - std::fabs(o.z - f.their_goal) / std::max(1.0, std::fabs(f.our_goal - f.their_goal));
            threats.push_back({&o, near_goal + (d < 170 ? 0.35 : d < 230 ? 0.15 : 0) +
                                       0.12 * std::clamp((shot(o) - skill) / (0.35 * skill), -1.0, 1.0)});
        }
        std::stable_sort(threats.begin(), threats.end(), [](const Threat &a, const Threat &b) { return a.value > b.value; });
        for (size_t k = 0; k < std::min<size_t>(threats.size(), 7); k++) {
            const Man &o = *threats[k].man;
            const double dx = h.x - o.x, dz = h.z - o.z, d = std::max(1.0, std::hypot(dx, dz));
            const double ox = f.goal_x - o.x, oz = f.their_goal - o.z, og = std::max(1.0, std::hypot(ox, oz));
            const double x = o.x + dx / d * 16 + ox / og * 8, z = o.z + dz / d * 16 + oz / og * 8;
            if (const Man *m = pick([&](const Man &p) { return dist(p.x, p.z, x, z); }, 170)) send(*m, x, z);
        }
    }

    // Nobody has it: run to where the ball can be caught, not after it.
    void chase(bool theirs) {
        const double speed = std::hypot(f.ball_vx, f.ball_vz);
        const bool flying = speed > 0.3;
        // Until it stops or leaves the field.
        double frames = 100;
        const auto until = [&](double at, double v, double low, double high) {
            if (v > 1e-6) frames = std::min(frames, std::max(0.0, (high - at) / v));
            else if (v < -1e-6) frames = std::min(frames, std::max(0.0, (low - at) / v));
        };
        until(f.ball_x, f.ball_vx, f.left, f.right), until(f.ball_z, f.ball_vz, f.near, f.far);
        const double end_x = f.ball_x + f.ball_vx * frames, end_z = f.ball_z + f.ball_vz * frames;
        for (int k = 0; k < (theirs ? 1 : 3); k++) {
            double x = f.ball_x, z = f.ball_z;
            const Man *m = pick([&](const Man &p) {
                return flying ? -lead(p, f.ball_x, f.ball_z, end_x, end_z, speed) : dist(p.x, p.z, f.ball_x, f.ball_z);
            }, flying ? 60 : 300);
            if (!m) break;
            if (flying) lead(*m, f.ball_x, f.ball_z, end_x, end_z, speed, &x, &z);
            send(*m, x, z);
        }
    }

    // They have it: open men for the holder.
    void support(const Man &h) {
        for (size_t i = 0; i < f.men.size(); i++) used[i] = &f.men[i] == &h;
        // The last ones keep the game's own place, behind the ball.
        const int field = int(std::count_if(f.men.begin(), f.men.end(), [](const Man &m) { return m.rival && !m.keeper; }));
        const int behind = std::min(f.push > 0.5 ? 1 : f.push < -0.5 ? 3 : 2, (field + 2) / 4); // one in a match of four
        for (int k = 0; k < behind; k++)
            pick([&](const Man &p) { return std::fabs(p.z - f.their_goal); }, 1e9);
        const double ahead = f.our_goal > f.their_goal ? 1 : -1, length = std::max(1.0, std::fabs(f.our_goal - f.their_goal));
        std::vector<std::pair<double, double>> taken;
        for (int k = 0; k < (f.push > 0.5 ? 5 : 4); k++) {
            double best = -1e9, bx = 0, bz = 0;
            size_t who = f.men.size();
            for (int a = -3; a <= 3; a++)
                for (int b = -1; b <= 3; b++) {
                    const double x = h.x + 45.0 * a, z = h.z + ahead * 45.0 * b, d = dist(h.x, h.z, x, z);
                    if (x < f.left + 10 || x > f.right - 10 || z < f.near + 24 || z > f.far - 24 || d < 50 || d > 165) continue;
                    if (std::any_of(taken.begin(), taken.end(), [&](const auto &t) { return dist(t.first, t.second, x, z) < 70; })) continue;
                    double open = 90, early = -1e9;
                    for (const Man &o : f.men) {
                        if (o.rival) continue;
                        open = std::min(open, dist(o.x, o.z, x, z));
                        early = std::max(early, lead(o, h.x, h.z, x, z, kBall));
                    }
                    const double place = 1 - std::fabs(f.our_goal - z) / length +
                                         std::max(0.0, 1 - dist(x, z, f.goal_x, f.our_goal) / 230) + 0.5 * open / 90 -
                                         (early > -4 ? 0.4 : 0); // cut on its way
                    for (size_t i = 0; i < f.men.size(); i++) {
                        const Man &m = f.men[i];
                        if (!ready(i)) continue;
                        const double v = place - dist(m.x, m.z, x, z) / 200;
                        if (v > best) best = v, bx = x, bz = z, who = i;
                    }
                }
            if (who == f.men.size()) break;
            used[who] = true;
            taken.emplace_back(bx, bz);
            send(f.men[who], bx, bz);
        }
    }

private:
    const Field &f;
    std::vector<bool> used;

    bool ready(size_t i) const { return f.men[i].rival && !f.men[i].keeper && f.men[i].free && !used[i]; }
    // The free man for a task: the least cost, under `limit`.
    template <class Cost> const Man *pick(Cost cost, double limit) {
        size_t best = f.men.size();
        for (size_t i = 0; i < f.men.size(); i++) {
            if (!ready(i)) continue;
            if (const double c = cost(f.men[i]); c < limit) limit = c, best = i;
        }
        if (best == f.men.size()) return nullptr;
        used[best] = true;
        return &f.men[best];
    }
    void send(const Man &m, double x, double z) { sent.push_back({m.id, x, z}); }
};

} // namespace

double push(int ahead, double played) {
    played = std::clamp(played, 0.0, 1.0);
    if (ahead < 0) return std::min(1.0, -ahead * (0.25 + 0.9 * played * played));
    if (ahead > 0) return -std::min(1.0, ahead * played * played);
    return played > 0.85 ? 0.4 : 0;
}

std::vector<Send> frame(const Field &f) {
    Team team(f);
    const Man *holder = nullptr;
    bool theirs = false;
    for (const Man &m : f.men) {
        if (m.id == f.holder) holder = &m;
        if (m.id == f.last) theirs = m.rival;
    }
    if (!holder) team.chase(theirs);
    else if (holder->rival) team.support(*holder);
    else team.defend(*holder);
    return team.sent;
}

} // namespace game::match_legend
