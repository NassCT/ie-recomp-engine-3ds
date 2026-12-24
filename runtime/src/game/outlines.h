// The DS's flat pictures (the players' portraits), enlarged without squares.
//
// Where a step of a slanted or curved outline is found, the step is replaced by the line it stands for, whose exact
// cover of each enlarged pixel is worked out for any size. The straight lines and the flat colours stay as they are.
//
// How a step is found: the rule of the "xBR" family of enlargers (Hyllian): the colours along both diagonals of the 2x2
// pixels at a corner, with their neighbours, tell which way the outline goes; two more comparisons tell whether it is a
// 45 degree line, a flatter one or a steeper one. The same as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace game::outlines {

constexpr uint16_t kDrawn = 0x8000; // a drawn pixel: BGR555 with this bit; 0: nothing there

// The four corners of a pixel, 4 bits each: the line that cuts the corner (Cut) and, in bit 3, whose colour comes in
// (0: the pixel beside, left or right; 1: the one above or below). 0: a whole square.
using Corners = uint16_t;
enum Corner { kBottomRight = 0, kBottomLeft = 1, kTopRight = 2, kTopLeft = 3 };
enum Cut : uint32_t { kWhole = 0, kSlant = 1, kFlat = 2, kSteep = 3, kBoth = 4 };

inline uint32_t cut_of(Corners c, int corner) { return c >> (4 * corner) & 7u; }
inline bool from_row(Corners c, int corner) { return c >> (4 * corner + 3) & 1u; } // colour from above or below
inline int side_x(int corner) { return corner & 1 ? -1 : 1; }
inline int side_y(int corner) { return corner & 2 ? -1 : 1; }

// The cuts of one pixel: `p` points at it in a picture of `w` x `h` pixels, at (x, y).
Corners find_corners(const uint16_t *p, int x, int y, int w, int h);

constexpr int kMaxScale = 10;
// How much of each enlarged pixel a cut covers, 0 to 256: [(sy * scale) + sx], the pixel being scale x scale.
const uint16_t *cover(int scale, uint32_t cut, int corner);

} // namespace game::outlines
