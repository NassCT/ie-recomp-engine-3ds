// The dialogue box of the story, kept up to date from the game's own drawing (dialogue_view.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "dialogue_view.h"

namespace game::dialogue_view {

// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

// The window draws the box: the game's own is then left out of its picture. Asked for at every picture of the window
// (off at the start, and where the port shows none: no window, a layout without the touch screen).
void set_on(bool on);

// What the box shows now; false when it is closed, or the game's own is there. From the window's thread.
bool shown(View &out);

// The player's click on an answer: the game takes it as chosen, then as with A.
void choose(int answer);

} // namespace game::dialogue_view
