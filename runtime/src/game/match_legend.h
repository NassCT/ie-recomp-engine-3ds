// The "legend" level of the match difficulty, a trial that is not in the menu: where the rivals run, thought out for
// the whole team (the DS engine's match_brain.cpp; docs/IE3-MATCH.md, "Legend, a trial"). Expert's stats and duels.
//
// What the rival with the ball does (decide) is asked for with NTR_MATCH_HOLDER=1 only: it was no better.
//
// Everything is worked out again from what is on the field at each frame: nothing is kept.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace game::match_legend {

struct Man {
    int id = -1; // in the roster
    bool rival = false, keeper = false;
    bool free = false;         // in an ordinary run: he may be sent somewhere
    double x = 0, z = 0;
    double to_x = 0, to_z = 0; // where his order sends him
    std::array<uint8_t, 7> stat{}; // kick, body, control, guard, speed, stamina, guts
};

struct Field {
    double left = 0, near = 0, right = 0, far = 0, goal_x = 0;
    double our_goal = 0, their_goal = 0; // the goal lines; "they" are the rivals, the team this level plays
    std::vector<Man> men;
    int holder = -1, last = -1; // roster ids: who has the ball, who touched it last while nobody has it
    double ball_x = 0, ball_z = 0, ball_vx = 0, ball_vz = 0; // units a frame
    double push = 0; // 1: they must attack (behind, little time left), -1: they keep what they have
};

struct Send {
    int id = -1;
    double x = 0, z = 0;
};
std::vector<Send> frame(const Field &f);

// What the rival with the ball does now. `range`: how far from the goal line he may shoot; `chance`: what the game's
// formulas give his shot against the keeper, 0 to 1.
struct Move {
    enum Kind { Leave, Keep, Pass, Shoot } kind = Leave; // Leave: to the game's AI
    int to = -1;                                         // who the pass is for
    double x = 0, z = 0;                                 // where it goes, or where he runs
};
bool in_range(const Field &f, double range);
Move decide(const Field &f, double chance, double best); // `best`: the chance of the best of his team

// How much a team has to attack. `ahead`: its goals less the other's; `played`: the part of the match gone, 0 to 1.
double push(int ahead, double played);

} // namespace game::match_legend
