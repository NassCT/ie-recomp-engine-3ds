// The page in the place of the game's "Records" screen (records_view.h), which counts everything itself; the page only shows.
// The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "records_view.h"

namespace game::records_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(RecordsView &out);
void press(int area);

} // namespace game::records_page
