// The page in front of the two screens of the game's transfers (transfer_view.h), in the themes only. The game's own
// screens go on behind it: their lists, what they say, the points taken and the player who comes (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "transfer_view.h"

namespace game::transfer_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(TransferView &out);
void press(int area);

} // namespace game::transfer_page
