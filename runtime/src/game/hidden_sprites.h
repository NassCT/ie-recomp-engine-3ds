// Pieces of the game's 2D left out of its picture, for a part of the display the port draws itself.
//
// The game keeps the sprites of its DS version (a list, each with its parts) and draws them in two ways: a layer of
// its own for the pictures of the 3DS version, and one part after the other for the letters and the DS's pictures.
// Both are called through a pointer, where the hooks here pass over the sprites that are given. The game's memory is
// as it was once the call is over: a savestate made with a piece left out has it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

#include "recomp.h"

namespace game::hidden_sprites {

// Adds the sprites (their number in the game's list, from 1) to leave out now. Asked several times a frame, on the
// game's thread.
using Source = void (*)(std::vector<int> &sprites);

// Before the game starts, when its cartridge is the one the addresses belong to. `read`: called first, once a picture of
// each screen, for what is drawn in their place to be read from the same picture.
using Reader = void (*)(Ctx *ctx);
void add_source(Source source, Reader read = nullptr);

// For the tests: told, once a picture of each screen, the sprites whose pictures the game is about to draw.
using Watcher = void (*)(const std::vector<int> &drawn);
void set_watcher(Watcher watcher);

} // namespace game::hidden_sprites
