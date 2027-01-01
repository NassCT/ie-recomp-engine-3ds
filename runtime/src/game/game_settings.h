// The game's own settings ("Paramètres"), in the pause menu (docs/NATIVE-PAGES.md): what its sound is set for and what
// holding B does in the field, in its save data: a save of the game keeps them, as after its own screen. How loud its
// music and its effects are is the port's setting, one for every save and every game: the game is told of it, and its
// own screen still changes it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

namespace game {

struct GameSettings {
    bool known = false;      // a save or a new game is loaded
    bool headphones = false; // else the console's speakers
    bool b_walks = false;    // else B runs
};

namespace game_settings {

void install(); // before the game starts

// From the window's thread, the pause menu open: the game is stopped. Its sound follows on its next frame.
GameSettings now(); // not known while the game's own screen of these settings is open: it would undo a change
void change(const GameSettings &wanted);
bool own_screen(); // it is open, with its own copy of these settings
void state_loaded();

// How loud the music and the effects are, in percent.
struct Levels {
    int music = 100, effects = 100;
    bool operator==(const Levels &) const = default;
};
void set_levels(const Levels &wanted, bool from_save); // from_save: what the first save loaded says goes before them, if it is not 100
// What the game changed since, for the settings' file: its own screen, or the first save. Once.
bool levels_changed(Levels &now);

} // namespace game_settings
} // namespace game
