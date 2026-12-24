// The names the game keeps as small pictures (its special techniques, on the buttons of a duel and in the menus; its teams,
// on the scoreboard and before a match), written again in our font: same place, same colours, same outline and shadow. The
// picture is read letter by letter; one that is not such a name, or has a letter we do not know, is left alone.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace picture_words {

// A word of the picture, in its pixels: where its ink starts and ends.
struct Word {
    std::string text;
    int start = 0, end = 0;
};
struct Name {
    std::vector<Word> words;
    uint8_t ink[4] = {}, shadow[4] = {}, outline[4] = {}; // no shadow: empty
    uint8_t drop[4] = {};    // the shadow of the outline itself; none: empty
    int reach = 2;           // of the outline, in pixels
    int top = 0, foot = 0;   // of a capital
    int left = 0, right = 0; // all that belongs to the name; what comes after (a badge) stays
};

// `rgba`: the rows from the top. False when it is not a name.
bool read(const uint8_t *rgba, int width, int height, Name &out);

// Writes it over `large`, the same picture `scale` times larger.
void write(const Name &name, uint8_t *large, int width, int height, int scale);

} // namespace picture_words
