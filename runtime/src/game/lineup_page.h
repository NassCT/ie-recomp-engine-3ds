// The page of the line-up, Solo and Multi 1 to 3, over the game's screens, which keep their own menu: it gives them the
// buttons (native_page.h, `live`). In the themes only.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "lineup_view.h"

namespace game::lineup_page {

void install(); // before the game starts

bool shown(LineupView &out);
void press(int area);

} // namespace game::lineup_page
