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
#include <filesystem>
#include <string>

namespace game {

// Takes the save file over, before the game starts. `engine` is the version written in the files.
void install_save_store(const std::string &engine);

// `clockwork --check-save <file>`, for the launcher's Repair: what the start of a game does to the save, without a game. The
// process's exit code: 0, the save is whole now; 1, it is damaged and has no good copy; 2, this is not a save's name; 3, a good copy
// could not be written.
int check_save(const std::filesystem::path &path);

// What the save on the disk holds, since it was last opened or written: the game's own memory of it goes back in time with
// a savestate, and the game is not told when it could not be written. From any thread.
struct SaveOnDisk {
    bool known = false;  // this keeps the save, and has read it
    bool failed = false; // the last time it was written
    uint8_t summary[136] = {}; // from 0x40 of the file (docs/IE3-SAVE.md); zeros: there is no save
};
SaveOnDisk save_on_disk();

// What the player has to know of the save just read, once: it was damaged, and a good copy was taken back, or there was none
// (a new game; the damaged file is in the history folder).
enum class SaveNews { None, Repaired, Lost };
SaveNews take_save_news();

} // namespace game
