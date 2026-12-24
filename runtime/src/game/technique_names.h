// The names of the special techniques and of the plain commands (Block, Shoot...), in the language the game runs in,
// read from the player's own cartridge: command.dat and command.STR of archive_op.fa (docs/IE3-DATA.md). Mods that
// change them are seen, as the game sees them.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace game::technique_names {

// UTF-8, by record number of command.dat, from the two files' bytes.
std::vector<std::string> read(const std::vector<uint8_t> &commands, const std::vector<uint8_t> &texts);

// The name of command `id`, empty until the files are read. The first call has them read on a thread of its own.
std::string name(int id);

} // namespace game::technique_names
