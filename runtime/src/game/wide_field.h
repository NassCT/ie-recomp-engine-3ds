// The towns in widescreen: the game leaves out the people who stand beside its 4:3 picture, and keeps the bag inside it.
// Both reach the edges of the widened one here.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>

namespace game::wide_field {

// The game places its sprites in the pixels of the DS: 256 x 192 of them for the 320 x 240 of the touch screen.
constexpr int kWidth = 256, kHeight = 192;
constexpr int ds_columns(int margin) { return margin * 4 / 5; } // of the picture's, on each side

// A person whose feet are at (x, y): the game draws them from 16 columns beside its picture to 32 rows over and under it.
// `zoom`: the camera's (1: the game's own), which below 1 shows more of the place on every side.
inline bool person_shown(int x, int y, int margin, float zoom) {
    const float far = 1 / std::clamp(zoom, 0.5f, 1.0f);
    const float across = float(kWidth / 2 + ds_columns(margin)) * far + 16, down = float(kHeight / 2) * far + 32;
    const float from_middle = float(x - kWidth / 2), from_row = float(y - kHeight / 2);
    return from_middle >= -across && from_middle < across && from_row >= -down && from_row < down;
}

// A box of the pitch, touching the picture.
constexpr bool box_shown(int x, int y, int width, int height, int margin) {
    return x + width >= -ds_columns(margin) && x < kWidth + ds_columns(margin) && y + height >= 0 && y < kHeight;
}

// The bag's icon, of kBagSize columns, goes where the player drags it: from kBagLeft to kBagRight in the 4:3 picture, the
// same way up to the edges of the widened one. The game itself, and so the save, only ever has a 4:3 place.
constexpr int kBagLeft = 1, kBagRight = 224, kBagSize = 32;
constexpr int kBagHeld = 16; // the stylus takes it by its middle
constexpr int bag_place(int x) { return std::clamp(x, kBagLeft, kBagRight); }
constexpr bool bag_beside(int x) { return x != bag_place(x); }
constexpr int bag_clamp(int x, int margin) { return std::clamp(x, kBagLeft - ds_columns(margin), kBagRight + ds_columns(margin)); }

// The stylus on the bag it holds, which stops before it at the edges: once off it, the game would open nothing at the
// next touch.
constexpr int stylus_on_bag(int x, int margin) {
    return std::clamp(x, kBagLeft - ds_columns(margin), kBagRight + ds_columns(margin) + kBagSize - 1);
}

// The column of the stylus, beside the 4:3 picture too. The game reads it some frames after us, a short touch once the
// stylus is up: how far beside it was is kept that long.
class Stylus {
public:
    // `beside`: how far it is now in the touch screen's pixels (frontend::Input); `x`, `down`: what the game has.
    int column(int x, bool down, int beside) {
        if (beside) beside_ = beside, left_ = kLate;
        else if (!down || left_-- <= 0) beside_ = 0;
        if (!down) return x;
        if (beside_ > 0 && x >= kWidth - 2) return (319 + beside_) * 4 / 5;
        if (beside_ < 0 && x <= 1) return -((4 - beside_ * 4) / 5);
        return x;
    }

private:
    static constexpr int kLate = 4;
    int beside_ = 0, left_ = 0;
};

void install();      // once the game is loaded, before it starts
void state_loaded(); // a quick save, or a step back: the bag is where it was then

} // namespace game::wide_field
