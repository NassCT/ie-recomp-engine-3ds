// The game's letters written again with a real font ("Original HD"). The game draws its text from sheets of small
// letters (the BCFNT fonts of its cartridge, 14 x 17 pixels at most) that it keeps in memory with the table saying which
// letter is where. A sheet is known by that table, never by its picture, so nothing of the game is stored here; each
// letter found in our font (Inter Medium, close to the game's) takes the exact place of the game's one, so the text
// does not move. The others (Japanese, symbols) stay as they are.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace letters {

struct Sheet {
    int cell_w = 0, cell_h = 0, columns = 0, rows = 0; // a cell is preceded by one empty column and row
    bool outlined = false;                             // white letters with a black outline (RGBA4), else only their shape
    std::vector<uint32_t> codes;                       // the letter of each cell, 0 for none
};

constexpr size_t kHeaderSize = 0x80; // where the first sheet starts in a font of the game
constexpr int kMostSheets = 64;

// Whether a texture can be a sheet of a font: only then is it worth looking for the font around it.
bool may_be_sheet(uint32_t format, uint32_t width, uint32_t height);
// How much of the font there is to read, from its first `kHeaderSize` bytes; 0 when it is not a font.
size_t font_size(const uint8_t *header);
// The sheet `index` of the font in `font`; false when it is not one of w x h pixels.
bool read_sheet(const uint8_t *font, size_t size, int index, uint32_t width, uint32_t height, Sheet &out);

// Writes the letters again. `original`: width x height pixels of RGBA; `picture`: the same `scale` times larger, in which
// the cells of the letters found are replaced.
void write(const Sheet &sheet, const uint8_t *original, uint32_t width, uint32_t height, int scale, uint8_t *picture);

} // namespace letters
