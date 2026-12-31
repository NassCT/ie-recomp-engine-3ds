// Inazuma Eleven GO: the hero of the field goes faster.
//
// GO has one speed on foot and no button to run, unlike the games before it: 3 units a frame drawn, 30 a second. The
// function that reads the pad for the hero takes that speed from a constant of its own, read by nothing else. The port
// writes a higher one there; B held gives the game's own back. Everybody else keeps their pace.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace game::go_walk {

constexpr uint32_t kSpeedAt = 0x0032BCC0u; // the same place in Light and Shadow (Europe)
// What stands there and after it: the speed, how fast he turns, 0, and what the pad asks for at least.
constexpr uint32_t kFound[] = {0x40400000u, 0x3F000000u, 0x00000000u, 0x3E99999Au, 0x41200000u, 0x42200000u};
constexpr uint32_t kGameSpeed = kFound[0]; // 3.0f
constexpr uint32_t kRunSpeed = 0x4099999Au; // 4.8f
constexpr uint32_t kSlowButton = 1u << 1;  // B, as the pad gives it

constexpr uint32_t speed(uint32_t buttons) { return buttons & kSlowButton ? kGameSpeed : kRunSpeed; }

void install();               // GO's code is in memory, not started yet
void frame(uint32_t buttons); // each reading of the pad; nothing in the other games

} // namespace game::go_walk
