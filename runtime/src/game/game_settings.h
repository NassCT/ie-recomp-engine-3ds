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

// From the window's thread, the pause menu open: the game is stopped. Its sound follows on its next frame.
GameSettings now(); // not known while the game's own screen of these settings is open: it would undo a change
void change(const GameSettings &wanted);
void state_loaded();

} // namespace game_settings
} // namespace game
