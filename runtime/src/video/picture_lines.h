// The pictures the game made of whole sentences (the order over the buttons of a duel, "Yes" and "No"), written again in
// our font: same place, same colours, same outline or shadow. Each is known by its hash, with the text of its lines; the
// width and the colours are read in the picture itself.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace picture_lines {

struct Sheet {
    int pitch;                // rows from a line to the next
    int top, foot;            // of a capital, in the first line
    bool outlined;            // an outline all around, or a shadow one pixel right and down
    const char *const *lines; // nullptr ends them
};

// The sheet of that hash (gpu.cpp's, of the game's own data); nullptr: not one of them.
const Sheet *find(uint64_t hash);

// Writes its lines over `large`, the picture `rgba` (its rows from the top) `scale` times larger.
void write(const Sheet &sheet, const uint8_t *rgba, uint8_t *large, int width, int height, int scale);

} // namespace picture_lines
