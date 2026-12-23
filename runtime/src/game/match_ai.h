// Match difficulty ([game] match_difficulty, as in the DS games): the rival team plays smarter in "hard" and
// "expert", the original game in "normal" (docs/IE3-MATCH.md, "The match difficulty").
//
// Two layers, both off in normal:
//  - orders: on every frame of open play, some rivals get a new place to run to in their order (the game's own
//    movement, at their own speed). Our ball holder is pressed, our forwards are marked goal-side, a loose ball is
//    chased, and when the rivals have the ball their forwards run into the space ahead. The game's AI keeps every
//    decision it makes; only where its players stand changes.
//  - stats: the seven stats a match uses are at least 110 or 120 % of the player's own.
//
// Nothing is kept between two frames: savestates, rewind and replays see the same thing every time.
// This part is the logic alone, for the unit tests; button_play_hook.cpp runs it once a frame.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "button_play.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace game::match_ai {

enum Level { kNormal = 0, kHard = 1, kExpert = 2 };

int level_from_text(const std::string &text); // "hard" 1, "expert" 2, anything else 0
inline std::atomic<int> level{kNormal};       // the one chosen in the menu

struct Tuning {
    int pressers;     // rivals sent onto our ball holder
    int markers;      // our forwards marked goal-side when we have the ball
    double mark_gap;  // how far goal-side of the forward a marker stands (field units)
    int chasers;      // rivals sent to a loose ball
    int runners;      // rival forwards running into space when they have the ball
    int stat_percent; // the rivals' stats, in percent of their own
};
const Tuning &tuning(int level);

// An ordinary run (to his place, to the ball, back): the only orders ever changed. A duel, a technique, a kick or a
// set piece is another code.
bool ordinary_run(uint8_t code);

struct Write {
    uint32_t address, value;
    int size; // bytes: 1 or 4
};

// What changes on this frame. `manager`: the play manager.
std::vector<Write> frame(const button_play::Memory &m, uint32_t manager, int level);

} // namespace game::match_ai
