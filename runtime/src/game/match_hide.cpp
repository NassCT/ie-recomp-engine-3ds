// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_hide.h"

#include "game_memory.h"
#include "hidden_sprites.h"
#include "kernel/kernel.h"
#include "sprites.h"

namespace game::match_hide {
namespace {

// The second scene of a match draws a choice in two steps (its class's functions 7 and 8), called through its table;
// duels, shots and techniques have the same two.
constexpr uint32_t kDraw = 0x00D46FD8u, kDrawButtons = 0x00D46D8Cu;
constexpr uint32_t kManager = 0x08B48980u, kPlayClass = 0x00F3CCA4u, kFieldClass = 0x00F3DEF8u;
constexpr uint32_t kState = 0x0C;
constexpr uint8_t kStateShown = 3; // before it, the scene still loads its pictures

const GameMemory memory;
uint32_t choice = 0;  // the second scene whose choice is ours
bool asked = false;   // our display has it now

uint32_t scene(uint32_t at) { // the main scene (0x2C) and the second one (0x30) of a match
    const uint32_t manager = memory.readable(kManager, 4) ? memory.u32(kManager) : 0;
    if (!manager || !memory.readable(manager, 0x34) || memory.u32(manager) != kPlayClass) return 0;
    const uint32_t found = memory.u32(manager + at);
    return found && memory.readable(found, 0x10) ? found : 0;
}

// The band is one sprite: a plate over the whole width, then the two crests at its ends. Its number changes with the match.
void band(std::vector<int> &out) {
    if (!on.load(std::memory_order_relaxed)) return;
    const uint32_t main = scene(0x2C);
    if (!main || memory.u32(main) != kFieldClass) return;
    const Sprites sprites(memory);
    for (int id = 1; id < 64; id++) {
        Sprites::Part plate, left, right;
        if (!sprites.visible(id) || !sprites.part(id, 1, plate) || plate.w != 256 || plate.h != 32) continue;
        if (!sprites.part(id, 2, left) || !sprites.part(id, 3, right) || left.w != 40 || right.w != 40 || right.x - left.x != 200) continue;
        out.push_back(id);
    }
}

bool on_draw(Ctx *ctx, uint32_t, RecompFn) {
    const uint32_t self = ctx->r[0];
    if (!on.load(std::memory_order_relaxed) || !memory.readable(self, 0x10) || memory.u8(self + kState) != kStateShown) return false;
    if (asked) choice = self;
    return self == choice; // the frames after a command was taken too: the game closes its menu
}

} // namespace

void waiting(bool now) {
    asked = now;
    if (!now && choice && choice != scene(0x30)) choice = 0;
}

void install() {
    hidden_sprites::add_source(band);
    kernel::add_call_hook({kDraw, kDrawButtons}, on_draw);
}

} // namespace game::match_hide
