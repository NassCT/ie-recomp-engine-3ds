// The words the game drew inside its pictures ("Back" on a button, the title of a menu), written again in our font: same
// place, same colours, same outline or shadow, and the picture itself around them. Each picture is known by its hash; the
// table says where its words are.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace picture_labels {

// A word, its ink from `start` to `end` (pixels of the picture, as all that follows).
struct Word {
    uint16_t start, end;
    const char *text;
};
struct Line {
    uint16_t word, words;   // the first one, and how many
    uint16_t top, bottom;   // of all its ink, the accents too
    uint16_t foot;          // under the letters
    uint8_t capital;        // the height of one
    uint16_t ink, inks;     // its colours, 0xRRGGBB
    uint32_t edge;          // the colour around them
    uint8_t around;         // on which sides, clockwise from the top (bit 0) to the top left (bit 7)
    uint8_t stroke;         // how wide the strokes of its letters are, in quarters of a pixel; 0: the letters of the techniques (picture_words)
    bool smooth;            // drawn smoothed: the first colour is the one of the letters, the others their sides
    uint8_t reach = 4;      // how far the colour around them goes, in quarters of a pixel
    uint32_t drop = 0;      // the colour of its own shadow, a pixel down and right; 0: none
    bool soft = false;      // smoothed on what is behind (the help): its colours are those of its rows, from the top
    uint32_t ground = 0;    // of a smoothed one: about the colour behind it; of a logo: that colour (0: nothing is)
    // A title drawn as a logo, alone in its place: all of it is taken out, and its colours are those of its rows, from the top.
    bool logo = false;
    int8_t lean = 0;        // how much farther right the top of a capital is, in quarters of a pixel (its words are where they are at the foot)
    uint8_t rim_reach = 0;  // a second outline, that much wider than the first
    uint32_t rim = 0;       // its colour
};
struct Picture {
    uint64_t hash;
    uint16_t line, lines;
};

// The lines of the picture of that hash (gpu.cpp's, of the game's own data); none for most of them.
std::span<const Line> find(uint64_t hash);

// The whole table, by hash, and the words and the colours of a line.
std::span<const Picture> all();
std::span<const Word> words(const Line &line);
std::span<const uint32_t> colours(const Line &line);

// The picture `rgba` (its rows from the top) without the game's own letters: to be enlarged, then written on.
std::vector<uint8_t> without(std::span<const Line> lines, const std::vector<uint8_t> &rgba, int width, int height);
// Writes the lines, in the colours they have in `rgba`, over `large`, that picture `scale` times larger.
void write(std::span<const Line> lines, const uint8_t *rgba, uint8_t *large, int width, int height, int scale);

} // namespace picture_labels
