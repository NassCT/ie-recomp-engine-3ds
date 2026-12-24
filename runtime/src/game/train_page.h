// The page in the place of the two screens of a training spot (train_view.h): the prices and the team read in the game's
// memory, its library asked how far each can go, its own screen left to pay and to train. The game's screens run behind it
// (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "train_view.h"

namespace game::train_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(TrainView &out);
void press(int area);

} // namespace game::train_page
