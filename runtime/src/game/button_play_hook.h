// The buttons in the matches (button_play.h), run from the game's own input functions.
//
// NTR_BUTTON_PLAY=0: off, the buttons do what they did on the console (they move the view).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "button_play.h"

struct Ctx;

namespace game::button_play {

// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

// What to show over the bottom screen now; Screen::None outside a match, or while the mouse touches.
View shown();

// Something the player reads is in the lower part of the bottom screen: a dialogue, the field's menu with its
// totals, the commands of a match. For the small screen of the widescreen layout, which leaves it free.
bool reading();

} // namespace game::button_play
