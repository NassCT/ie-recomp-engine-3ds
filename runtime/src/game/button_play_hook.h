// The buttons in the matches (button_play.h), run from the game's own input functions.
//
// [game] button_play = false (the menu's « Play with the buttons »), or NTR_BUTTON_PLAY=0: off, the buttons do what they
// did on the console (they move the view), and a match is played with the stylus.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "button_play.h"
#include "frontend/rumble.h"
#include "match_view.h"

#include <atomic>

struct Ctx;

namespace game::button_play {

// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

// The setting, from the window; playing() adds NTR_BUTTON_PLAY, which wins.
inline std::atomic<bool> wanted{true};
bool playing();
// Which way a match is played ([game] button_style): the second one, or the first (button_play.h).
inline std::atomic<bool> second_way{true};

// What to show over the bottom screen now; Screen::None outside a match, or while the mouse touches.
View shown();

// Our own display of the matches (match_view.h) is on: the match is read once a frame, and the commands are chosen on
// our lines instead of the game's buttons.
inline std::atomic<bool> native_match{false};
// The field is in another window than our display: the game's own buttons are shown, and used.
inline std::atomic<bool> field_elsewhere{false};
// What a match shows, for the offer to see a goal again: a film, and in it the word that announces a goal.
inline std::atomic<bool> film_running{false}, goal_announced{false};
// The score to tell in a match (goal_hold.h): without a goal the game has counted and its film has not shown yet
// (`goal_held`). False outside a match.
inline std::atomic<bool> goal_held{false};
inline std::atomic<int> score_told{0}; // 1 + 256 * ours + theirs, 0 outside a match
inline bool score_to_tell(int &home, int &away) {
    const int told = score_told.load(std::memory_order_relaxed);
    if (told) home = (told - 1) / 256, away = (told - 1) % 256;
    return told != 0;
}
// The vibration asked by the match since the last time (rumble.h), from the window's thread; nothing outside a match nor in
// a goal's replay.
inline std::atomic<bool> rumble_wanted{false};
frontend::RumblePulse take_rumble();
// The match read last, `line` the command chosen; not `on` outside a match or while the game does not run.
match_view::Match match_shown(int &line);

// Something the player reads is in the lower part of the bottom screen: a dialogue, the field's menu with its
// totals, the commands of a match. For the small screen of the widescreen layout, which leaves it free.
bool reading();

// The play manager runs: a match, its scenes and what is said in it. From the window's thread.
bool in_match();

} // namespace game::button_play
