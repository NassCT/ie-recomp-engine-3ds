#pragma once
// The marks the techniques leave on the pitch (game/ground_marks.h), drawn on the match seen from above and in the
// film of the technique: coloured triangles given to the renderer in use between the game's pitch and what stands on it. Without a mark, nothing is
// done: the picture is the game's, to the byte.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game/ground_marks.h"

namespace pica::pitch_marks {

// From the game's thread, once a frame of the match. `film`: on the large screen, on the film's own
// pitch. The view: what the small screen's left and top show of the match.
void set(const game::ground::Marks &marks, bool film, float view_x, float view_z);

// Around the game's drawing (pica.cpp), on the thread that draws.
void before_draw();             // a draw of the game is about to begin
void frame_done(bool large);    // a screen's picture is finished

// The colour of a mark at a place, light added to what is under it: red, green, blue, and how much it hides.
struct Paint {
    float r = 0, g = 0, b = 0, a = 0;
};
Paint paint_at(const game::ground::Mark &mark, float x, float z, float time);

} // namespace pica::pitch_marks
