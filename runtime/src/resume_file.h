#pragma once
// The game as it was when the phone put it away, kept in one file to go on after the system ended the
// program. It is not a savestate the player has (savestate.h): it serves once, and only while nothing
// changed. It is refused when the program, the game, its mods or any of its saves differ by one byte from
// when it was taken, so it can never bring back an older game over a newer save.
//
//   <file>          complete and on the disk, or not there at all
//   <file>.new      being written; never read
//   <file>.taken    being read; never read again
//
// Copyright (c) 2026 NassCT
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace resume_file {

// IE3_RESUME=1, or want() was called
bool wanted();
// The graphics card was lost: this program keeps the game for its next start, or is that start
void want();

using Print = std::array<uint8_t, 32>; // a SHA-256

class Sha256 {
public:
    void add(const void *data, size_t size);
    void add(const std::string &text); // its length first, so that two texts never run together
    Print done();

private:
    void block(const uint8_t *p);
    std::array<uint32_t, 8> h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<uint8_t, 64> rest_{};
    uint64_t size_ = 0;
};

// Every file of `folders`: names, sizes and bytes ("history" folders left out: copies the game never reads).
// False, with why, when something cannot be read or is not a plain file: then nothing is known.
constexpr uint64_t kMaxSaves = uint64_t(64) << 20;
bool print_folders(const std::vector<std::filesystem::path> &folders, Print &print, std::string &why);

// Puts the file there, whole and handed to the disk, or leaves none: whatever goes wrong, no older one stays.
bool write(const std::filesystem::path &file, const Print &made_by, const Print &saves, uint64_t size,
           const std::vector<uint8_t> &packed, std::string &why);

struct Taken {
    bool there = false; // there was a file
    bool good = false;  // and it is this program's, whole, with the same saves
    std::string why;    // it was refused
    uint64_t size = 0;  // of the state once unpacked
    std::vector<uint8_t> packed;
};
// Reads the file and uses it up, good or not: it is out of the way, on the disk too, before a byte is read.
Taken take(const std::filesystem::path &file, const Print &made_by, const Print &saves);

// Nothing to go on from any more. False when a file that could still serve stays there.
bool discard(const std::filesystem::path &file);

constexpr uint64_t kMaxSize = uint64_t(1) << 30;

// For the tests: called before each step on the disk; true makes that step fail.
extern bool (*fails)(const char *step);

} // namespace resume_file
