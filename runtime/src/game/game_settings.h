// The game's own settings ("Paramètres"), in the pause menu (docs/NATIVE-PAGES.md): what its sound is set for, how loud
// its music and its effects are, what holding B does in the field. They are in its save data: a save of the game keeps
// them, as after its own screen.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

namespace game {

struct GameSettings {
    static constexpr int kMostVolume = 4;
    bool known = false;      // a save or a new game is loaded
    bool headphones = false; // else the console's speakers
    bool b_walks = false;    // else B runs
    int music = kMostVolume, effects = kMostVolume;
};

namespace game_settings {

void install(); // before the game starts

// From the window's thread, the pause menu open: as they are, or as they were just asked.
GameSettings now();
// For the game's next frame.
void change(const GameSettings &wanted);
void state_loaded(); // what was asked was for another state

} // namespace game_settings
} // namespace game
