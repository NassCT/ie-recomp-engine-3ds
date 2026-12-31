// Reads the match for the marks the techniques leave on the pitch (ground_marks.h) and hands them to the renderer.
// The game's memory is only read: the match does not know.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "button_play.h"

#include <atomic>
#include <cstdint>

namespace game::ground {

inline std::atomic<bool> on{false}; // [video] ground_marks

// Once a frame of the game, on its thread. `manager`: that of the screen shown, a match or not.
void frame(const button_play::Memory &m, uint32_t manager);

} // namespace game::ground
