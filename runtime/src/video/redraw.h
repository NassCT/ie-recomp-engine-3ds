// The game's own pictures drawn again up to eight times larger ("Original HD" interface): letters, icons, frames, portraits,
// characters and scenery. Nothing is stored or shipped: a texture is redrawn from the player's cartridge when the game
// uses it. Enlarged as they are, its pixels become squares; here the steps of a slanted or curved outline are found and
// replaced by the line they stand for. Straight lines, flat colours and square corners do not change.
//
// How a step is found: the rule of the "xBR" family of enlargers (Hyllian), written from its description. At each corner
// of a pixel, the colours along the two diagonals tell which way an outline goes, and whether it is at 45 degrees,
// flatter or steeper. Transparent counts as a colour, so the edge of a sprite is found whatever is behind it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

namespace redraw {

// How many times larger a texture of that size is drawn; 1: left as it is.
int scale_for(uint32_t width, uint32_t height);

// `rgba`: width x height pixels of 4 bytes, the rows in either order. Returns them `scale` (2 to 8) times larger.
std::vector<uint8_t> enlarge(const uint8_t *rgba, uint32_t width, uint32_t height, int scale);

} // namespace redraw
