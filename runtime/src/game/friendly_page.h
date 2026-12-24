// The page in the place of the two screens of the friendly matches (friendly_view.h). The game's screens run behind it
// (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "friendly_view.h"

namespace game::friendly_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(FriendlyView &out);
void press(int area);

} // namespace game::friendly_page
