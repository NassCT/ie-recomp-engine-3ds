// The hero of Inazuma Eleven GO goes faster on the field (go_walk.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "go_walk.h"

#include <atomic>
#include <iterator>

#include "game_memory.h"
#include "log.h"

namespace game::go_walk {
namespace {
std::atomic<bool> known{false};
}

void install() {
    const GameMemory memory;
    bool same = memory.readable(kSpeedAt, sizeof kFound);
    for (uint32_t i = 0; same && i < std::size(kFound); i++) same = memory.u32(kSpeedAt + 4 * i) == kFound[i];
    known = same;
    if (!same) LOG("GO: unknown edition; the hero keeps the game's speed");
}

void frame(uint32_t buttons) {
    if (!known.load(std::memory_order_relaxed)) return;
    // written again when it changed: a quick save brings back the one of its time
    if (const uint32_t wanted = speed(buttons); mem::read32(kSpeedAt) != wanted) mem::write32(kSpeedAt, wanted);
}

} // namespace game::go_walk
