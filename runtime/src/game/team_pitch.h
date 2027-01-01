// The match's team on the pitch of our own pages: where a formation puts its eleven players, seen from the side line, the
// goal on the left. No memory of the game here (formations.h reads the cartridge's formations).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace game::team {

constexpr int kEleven = 11, kFour = 4; // of a match, of a battle

struct Formation {
    std::string name;                   // "4-4-2"
    std::array<uint8_t, kEleven> role{};  // of each spot: 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
    std::array<uint8_t, kEleven> x{}, y{};  // the cartridge's drawing: x across the pitch, y the greater the nearer our goal
};

struct PitchSpot {
    float x = 0, y = 0;  // the middle of the player's plate
    uint8_t role = 0;
};

struct PitchBox {  // where the plates' middles may be, and the size kept free around each
    float left = 0, right = 0, top = 0, bottom = 0, wide = 0, high = 0;
};

// Where the parts of the page are for the arrows, on a page 1280 wide and 720 high (what is drawn follows the window's
// shape, in the same order).
constexpr PitchBox kArrowBox = {180, 930, 172, 392, 166, 55};

// The four of a battle, where the cartridge draws them.
inline std::array<PitchSpot, kEleven> lay_four(const Formation& f, const PitchBox& box) {
    std::array<PitchSpot, kEleven> out;
    constexpr float kGoal = 160, kAttack = 72, kLeft = 32, kRight = 128; // as they are drawn
    for (size_t i = 0; i < size_t(kFour); i++) {
        out[i].x = box.left + std::clamp((kGoal - float(f.y[i])) / (kGoal - kAttack), 0.0f, 1.0f) * (box.right - box.left);
        out[i].y = box.top + std::clamp((float(f.x[i]) - kLeft) / (kRight - kLeft), 0.0f, 1.0f) * (box.bottom - box.top);
        out[i].role = f.role[i];
    }
    return out;
}

// Each line of the formation keeps its order and its shape, spread so that no plate hides another.
inline std::array<PitchSpot, kEleven> lay_pitch(const Formation& f, const PitchBox& box) {
    if (f.role[0] && !f.role[size_t(kFour)]) return lay_four(f, box);
    std::array<PitchSpot, kEleven> out;
    constexpr float kLine[5] = {0, 0, 0.36f, 0.68f, 1};  // of the width, by role
    for (int role = 1; role <= 4; role++) {
        std::array<int, kEleven> line{};
        int n = 0;
        float mean = 0;
        for (int i = 0; i < kEleven; i++)
            if (f.role[size_t(i)] == role) line[size_t(n++)] = i, mean += f.y[size_t(i)];
        if (!n) continue;
        mean /= float(n);
        std::stable_sort(line.begin(), line.begin() + n, [&](int a, int b) { return f.x[size_t(a)] < f.x[size_t(b)]; });
        for (int k = 0; k < n; k++) {
            const size_t i = size_t(line[size_t(k)]);
            const float across = std::clamp((float(f.x[i]) - 24) / 112, 0.0f, 1.0f);
            const float even = n == 1 ? across : n == 2 ? 0.25f + float(k) * 0.5f : float(k) / float(n - 1);
            const float ahead = (mean - f.y[i]) / 96;  // one who plays before or behind the line
            const float high = even * 0.85f + across * 0.15f;
            // Seen in perspective: the near side of the pitch is a little further to the left.
            // A line too long for the pitch's height stands in two rows.
            const float row = float(n - 1) * box.high > box.bottom - box.top + 1 ? (k % 2 ? 0.52f : -0.52f) * box.wide : 0;
            out[i].x = box.left + (kLine[role] + ahead * 0.5f - (high - 0.5f) * 0.05f) * (box.right - box.left) + row;
            out[i].y = box.top + high * (box.bottom - box.top);
            out[i].role = uint8_t(role);
        }
    }
    for (int turn = 0; turn < 400; turn++) {
        bool moved = false;
        for (int a = 0; a < kEleven; a++) {
            for (int b = a + 1; b < kEleven; b++) {
                PitchSpot &p = out[size_t(a)], &q = out[size_t(b)];
                const float dx = q.x - p.x, dy = q.y - p.y;
                const float ox = box.wide - std::fabs(dx), oy = box.high - std::fabs(dy);
                if (ox <= 0.01f || oy <= 0.01f) continue;
                moved = true;
                if (ox * box.high < oy * box.wide) {
                    const float by = dx < 0 ? -ox / 2 : ox / 2;
                    p.x -= by, q.x += by;
                } else {
                    const float by = dy < 0 ? -oy / 2 : oy / 2;
                    p.y -= by, q.y += by;
                }
            }
        }
        for (PitchSpot& p : out) p.x = std::clamp(p.x, box.left, box.right), p.y = std::clamp(p.y, box.top, box.bottom);
        if (!moved) break;
    }
    return out;
}

// How strong a player is in a role, out of their stats: a weight of our own, the game has no such number.
// `stats`: kick, body, control, guard, speed, stamina, guts.
template <class Stat>
float rating(const Stat* stats, int role) {
    constexpr float kWeight[5][7] = {{},
                                     {0, 0.25f, 0.1f, 0.35f, 0, 0.1f, 0.2f},
                                     {0, 0.2f, 0, 0.45f, 0.15f, 0.05f, 0.15f},
                                     {0.1f, 0.15f, 0.3f, 0.1f, 0.2f, 0.15f, 0},
                                     {0.4f, 0.2f, 0.15f, 0, 0.15f, 0, 0.1f}};
    float sum = 0;
    for (int i = 0; i < 7; i++) sum += float(stats[i]) * kWeight[std::clamp(role, 0, 4)][i];
    return sum;
}

}  // namespace game::team
