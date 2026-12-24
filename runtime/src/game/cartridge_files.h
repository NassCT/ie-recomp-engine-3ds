// The files of the game's own archive, for what the port draws itself: read from the player's cartridge (or from a mod
// put over it) when they are first asked for, and kept.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace game {

// `path` under the game's data ("logic/fmt.pkb"); empty when there is none. From one thread, the game's.
const std::vector<uint8_t> &cartridge_file(const char *path);
// The same in the language of the game ("logic/item.STR").
const std::vector<uint8_t> &translated_file(const char *path);

// A text of such a file, in UTF-8.
std::string file_text(const std::vector<uint8_t> &file, size_t offset, size_t size);

// An entry of a pack of files (<name>.pkh the sorted numbers, <name>.pkb the data); empty when there is none.
std::vector<uint8_t> packed_file(const std::string &name, uint32_t id);
// The same out of the two files' bytes.
std::vector<uint8_t> packed_entry(const std::vector<uint8_t> &head, const std::vector<uint8_t> &data, uint32_t id);
// What the DS's own compression holds (0x10, the size on three bytes, then the data); empty when it is damaged.
std::vector<uint8_t> unpack_lz10(const std::vector<uint8_t> &in);

// What a file of the archive that starts with "SSZL" holds (docs/MODS.md); empty when it is damaged. The files above are
// already given that way.
std::vector<uint8_t> unpack_sszl(const std::vector<uint8_t> &in);

// The records of a few tables (the items, the players' stats) are hidden in the file and in the game's memory: each
// byte turned, then places exchanged. In clear.
void unhide(uint8_t *record, size_t size);

inline uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }
inline uint32_t le32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

} // namespace game
