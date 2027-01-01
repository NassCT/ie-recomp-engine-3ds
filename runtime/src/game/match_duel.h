// The rivals' commands in a duel, for a shot and for a save ([game] match_difficulty, "hard" and "expert"; the DS
// engine's match_ai_hooks.cpp). The game picks a technique by a roll, else one of the two plain commands at even
// odds, though one of them is 15 or 20 points stronger. Here a rival takes the command that wins most often, by the
// game's own power formula (docs/IE3-MATCH.md, "The rivals' commands").
//
// Only what the screen shows is used: the two players, never the command the player is choosing. A command the story
// imposes is left alone. Nothing is kept between two frames, and choosing again gives the same command.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "button_play.h"
#include "match_legend.h"

#include <cstdint>
#include <initializer_list>

namespace game::match_duel {

enum class Role { Attack, Defend, Shoot, Save };

// A command's power is even over [low, low + range].
struct Power {
    float low = 0, range = 0;
};
float beats(const Power &a, const Power &b); // the chance that a is above b

struct Option {
    bool technique = false;
    float win = 0;  // the chance to win, over the opponent's answers
    float risk = 0; // of a foul, or of a ball not held
    float cost = 0; // the part of his TP it takes
};
// The best of `options`; `picked` is the game's own choice. `decisive`: a shot or a save, worth more TP.
// `own_area`: a foul there is a penalty.
int choose(int level, const Option *options, int count, int picked, bool decisive, bool own_area);

// The game's functions, asked on its thread.
struct Calls {
    virtual ~Calls() = default;
    virtual uint32_t call(uint32_t address, std::initializer_list<uint32_t> args) = 0; // up to 8
    virtual uint32_t scratch() = 0; // 64 bytes of the game's memory, free until the next call of scratch()
    virtual void write16(uint32_t address, uint16_t v) = 0;
    void write32(uint32_t address, uint32_t v) { write16(address, uint16_t(v)), write16(address + 2, uint16_t(v >> 16)); }
};

struct Change {
    bool made = false;
    Role role = Role::Attack;
    int player = -1, opponent = -1; // roster ids
    uint32_t from = 0, to = 0;      // commands
};
// Once a frame of a match, before the game reads its buttons. `manager`: the play manager.
Change frame(const button_play::Memory &m, Calls &game, uint32_t manager, int level);

// The level legend, once a frame of open play: the rival who dribbles shoots, passes or runs on as match_legend says, with
// the game's own functions. `field`: match_ai::frame's. `chance`: of his shot, for the log.
match_legend::Move holder(const button_play::Memory &m, Calls &game, const match_legend::Field &field, float &chance);

} // namespace game::match_duel
