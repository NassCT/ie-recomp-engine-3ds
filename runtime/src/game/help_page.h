// The page in the place of the game's "Help" screen (help_view.h): what the story has explained, and the cartridge's pictures
// of it, with the player's own controls (control_words.h). The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "help_view.h"

namespace game::help_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(HelpView &out);
void press(int area);

} // namespace game::help_page
