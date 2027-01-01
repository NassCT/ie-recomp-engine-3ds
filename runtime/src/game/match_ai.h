// Match difficulty ([game] match_difficulty, as in the DS games): the rival team plays smarter in "hard" and
// "expert", the original game in "normal" (docs/IE3-MATCH.md, "The match difficulty").
//
// Two layers, both off in normal:
//  - orders: on every frame of open play, some rivals get a new place to run to in their order (the game's own
//    movement, at their own speed). Our ball holder is pressed, our forwards are marked goal-side, a loose ball is
//    chased, and when the rivals have the ball their forwards run into the space ahead. The game's AI keeps every
//    decision it makes; only where its players stand changes.
//  - stats: the seven stats a match uses are at least 110 or 180 % of the player's own, and enough for the mean of
//    his team to be 90 or 150 % of ours; in expert their shots also follow our keeper, and their keeper our best shot.
//
// Between two frames only the rivals' stats as they were are kept (Given), to put them back when the level is lowered
// during a match. They are trusted only while the bytes in memory are those written: savestates and rewind are safe.
// This part is the logic alone, for the unit tests; button_play_hook.cpp runs it once a frame.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "button_play.h"
#include "match_legend.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace game::match_ai {

enum Level { kNormal = 0, kHard = 1, kExpert = 2, kLegend = 3 }; // legend: a trial, not in the menu (match_legend.h)

int level_from_text(const std::string &text); // "hard" 1, "expert" 2, "legend" 3, anything else 0
inline std::atomic<int> level{kNormal};       // the one chosen in the menu

struct Tuning {
    int pressers;     // rivals sent onto our ball holder
    int markers;      // our forwards marked goal-side when we have the ball
    double mark_gap;  // how far goal-side of the forward a marker stands (field units)
    int chasers;      // rivals sent to a loose ball
    int runners;      // rival forwards running into space when they have the ball
    int stat_percent; // the rivals' stats, in percent of their own
    int share;        // and what their team's mean is worth at least, in percent of ours (0: no matter ours)
    int goal;         // the same for their best shot against our keeper, and their keeper against our best shot
};
const Tuning &tuning(int level);
// The stat a rival plays with, from his own and the means of the two teams: 20 % more is nothing for a team of
// level 9 against players of level 99. The differences between the rivals stay.
int rival_stat(int own, const Tuning &t, int ours, int theirs);

// An ordinary run (to his place, to the ball, back): the only orders ever changed. A duel, a technique, a kick or a
// set piece is another code.
bool ordinary_run(uint8_t code);

struct Write {
    uint32_t address, value;
    int size; // bytes: 1 or 4
};

// The stats given to each rival: those he had before (his gear included) and those written.
struct Given {
    struct One {
        uint32_t player = 0; // his address, 0: none
        std::array<uint8_t, 7> before{}, made{};
    } rival[16];
};

// What changes on this frame. `manager`: the play manager; `given`: the same from a frame to the next. `field`, filled in
// open play at the level legend: what match_duel::holder needs.
std::vector<Write> frame(const button_play::Memory &m, uint32_t manager, int level, Given &given, match_legend::Field *field = nullptr);

} // namespace game::match_ai
