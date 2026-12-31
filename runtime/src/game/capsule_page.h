// The page in front of the game's capsule machines (capsule_view.h), in the themes only. The game's own screen runs the
// machine behind it: its draw, its coins, its sounds and how long each step lasts (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "capsule_view.h"

namespace game::capsule_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(CapsuleView &out);
void press(int area);

} // namespace game::capsule_page
