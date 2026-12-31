// The page in the place of the entry of a name (name_view.h). The game's screen runs behind it
// (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "name_view.h"

namespace game::name_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(NameView &out);
void press(int area);

} // namespace game::name_page
