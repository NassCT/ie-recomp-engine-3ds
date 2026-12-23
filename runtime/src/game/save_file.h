// The project's own save file (.iesave) for Inazuma Eleven 3: what the game saved, in named fields one
// can read, instead of the binary image a 3DS cartridge holds.
//
// JSON text (docs/SAVE-FILES.md), the same format as the DS games': "state" holds every field of
// layout/ie3.tsv; "unread" holds, byte for byte, what no field covers yet, so nothing is ever lost;
// "checksum" is the CRC32 of the 64 KiB image the file stands for, the proof that the two are the same
// thing. The console's file (ina3O_save.dat...) stays next to it as import and export:
//
//   decode(encode(image)) == image    for every image, whatever is in it
//
// Versions. "version" is the version of the file's structure. A field added to the layout needs no new
// version: a file written before still has those bytes under "unread", and reads the same. A field
// renamed or removed does: raise kFormatVersion and bring the older names to today's in decode(). A file
// from a newer version is refused, never rewritten.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace game {

inline constexpr int kFormatVersion = 1;
inline constexpr size_t kImageSize = 0x10000; // ina3*_save.dat

using Image = std::vector<uint8_t>; // kImageSize bytes

// what a file says beside the game's state
struct SaveInfo {
    std::string saved_at; // "2026-12-22T14:30:05Z", empty when not known
    std::string saved_by; // "game", "import", "repair"
    std::string engine;   // the engine's version
};

enum class DecodeStatus {
    Ok,
    Damaged, // not JSON, cut, a value out of its range, an unknown field, a wrong checksum
    Newer,   // written by a newer version of the engine
};

struct Decoded {
    DecodeStatus status = DecodeStatus::Damaged;
    std::string error; // what is wrong, for the log
    Image image;
    SaveInfo info;
};

// true for the image of a game that was saved, whose fields have names (else all of it goes under "unread")
bool has_layout(const Image &image);

std::string encode(const Image &image, const SaveInfo &info);
Decoded decode(const std::string &text);
// A file changed on purpose (tools, tests): the same content with the right checksums, of the file and
// of the game. Empty when the content itself is wrong; `error` says what.
std::string seal(const std::string &text, std::string &error);

// nothing was ever saved: the zeros the game fills its new file with, or a header alone
bool image_blank(const Image &image);
// true when the game would load it: every checksum it looks at is right (also true for a blank one)
bool image_usable(const Image &image);

uint32_t image_checksum(const Image &image);

} // namespace game
