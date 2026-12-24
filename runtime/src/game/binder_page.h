// The page in the place of the game's index of techniques (binder_view.h): the list the game's screen makes as it opens,
// and the players of the club. The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "binder_view.h"

namespace game::binder_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(BinderView &out);
void press(int area);

} // namespace game::binder_page
