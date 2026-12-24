// The game's save as the runtime's file service sees it: hle/fs.cpp hands this the save file's reads
// and its writes, and it keeps them with the project's own file (save_vault.h).
//
// NTR_SAVE_FORMAT=console: the console's file alone, written in place as before.
// NTR_SAVE_HISTORY=n: how many complete saves the history keeps (3).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

namespace game {

// Takes the save file over, before the game starts. `engine` is the version written in the files.
void install_save_store(const std::string &engine);

// How many times since the start the save could not be written, which the game is not told. From any thread.
uint64_t save_failures();

} // namespace game
