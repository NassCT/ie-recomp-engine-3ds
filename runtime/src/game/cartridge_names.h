// The names of the special techniques, of the plain commands (Block, Shoot...) and of the teams, in the language the
// game runs in, read from the player's own cartridge: command.dat, command.STR and team.pkb of archive_op.fa
// (docs/IE3-DATA.md). Mods that change them are seen, as the game sees them.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace game::cartridge_names {

// UTF-8, from the files' bytes: by record number of command.dat; by team number.
std::vector<std::string> read_commands(const std::vector<uint8_t> &commands, const std::vector<uint8_t> &texts);
std::map<int, std::string> read_teams(const std::vector<uint8_t> &teams);

// The name of a command or of a team, empty until the files are read, or when there is none. The first call has them
// read on a thread of its own.
std::string command(int id);
std::string team(int number);

} // namespace game::cartridge_names
