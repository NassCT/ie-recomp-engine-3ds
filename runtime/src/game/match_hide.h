// What our own display of a match (match_view.h) takes the place of, left out of the game's picture: the band with the
// two crests and the totals, the buttons, the icons and the text of a choice or of a placement, the words written
// across the screen, and the totals and the score over a film.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <atomic>

namespace game::match_hide {

// Our display is drawn over the field this frame (the window says so): nothing is left out otherwise.
inline std::atomic<bool> on{false};
// The game waits for a command our display shows. The game's thread, once a frame.
void waiting(bool now);
// The same for the buttons and the words of a placement, a time-out or the rival's substitutions.
void placing(bool now, bool after_goal); // `after_goal`: its two buttons are ours
// The same for the words across the screen; `mini`: in a match of four they are a sprite, not a window.
void announcing(bool now, bool mini);
// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

} // namespace game::match_hide
