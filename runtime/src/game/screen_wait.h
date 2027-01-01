// Once a picture, the game waits for the screen by reading a counter again and again until the screen's interrupt has
// changed it: a whole core of the PC or of the phone busy doing nothing for the rest of the picture, in every place and
// menu. The host sleeps there instead (kernel::expect_idle_loop). What the game does and when stays the same.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace game::screen_wait {

void install(); // once the game is loaded, before it starts

// Where the function that waits starts, in the code between two addresses; 0: not found, or more than one.
uint32_t find(const uint32_t *code, uint32_t words, uint32_t address);

} // namespace game::screen_wait
