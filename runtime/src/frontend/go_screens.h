// Which screen of Inazuma Eleven GO holds what the player looks at, when neither shows 3D.
//
// GO moves its action from one screen to the other: the field is on the top one, a match on the bottom one, and films,
// lessons and chapter titles are on the top one again, over a bottom screen that has nothing on it but a background or
// a film's words. The port keeps the action large and in one place (screen_layout.h): the 3D says where it is, and here
// the bottom screen's picture does for the rest.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>

namespace frontend::go_screens {

// The picture is read at this many places only.
inline constexpr int kAcross = 64, kDown = 48;
// A film's words are between these rows of the 240 (screen_layout.h shows only them); « START >> Skip » is lower.
inline constexpr int kWordsFrom = 78, kWordsTo = 162;

struct Look {
    bool behind = false; // nothing to touch there: black with a film's words, or the game's dark blue background
    bool words = false;  // black, a film's words on it or about to be
    bool empty = false;  // not even words: the background alone
};

// `rgba`: kAcross x kDown places of the bottom screen.
inline Look look(const uint8_t *rgba) {
    constexpr int kAll = kAcross * kDown;
    int black = 0, navy = 0, said = 0;
    for (int i = 0; i < kAll; i++, rgba += 4) {
        const int r = rgba[0], g = rgba[1], b = rgba[2];
        if (std::max({r, g, b}) < 20) black++;
        else if (b < 110 && r < 40 && g < 60 && b >= r + 8 && b >= g) navy++;
        else if (const int row = (2 * (i / kAcross) + 1) * 240 / (2 * kDown); row >= kWordsFrom && row < kWordsTo) said++;
    }
    Look out;
    const int rest = kAll - black - navy;
    // the lightning bolt that says "go on" takes less than one place in a hundred; a film's words may take as little,
    // but on black only
    out.empty = navy * 100 >= kAll * 30 ? rest * 1000 <= kAll * 15 : rest == 0;
    out.words = black * 100 >= kAll * 85;
    if (out.words && !said) out.empty = true;
    out.behind = out.words || out.empty;
    return out;
}

// The same places of a whole picture, for the software renderer.
inline Look look(const uint8_t *rgba, int width, int height) {
    if (!rgba || width < kAcross || height < kDown) return {};
    uint8_t places[kAcross * kDown * 4];
    for (int y = 0; y < kDown; y++)
        for (int x = 0; x < kAcross; x++) {
            const int px = (2 * x + 1) * width / (2 * kAcross), py = (2 * y + 1) * height / (2 * kDown);
            std::copy_n(rgba + (size_t(py) * size_t(width) + size_t(px)) * 4, 4, places + (y * kAcross + x) * 4);
        }
    return look(places);
}

// A page of the game's menu (Status, Inventory, Save...): what the player touches is on the bottom screen, and the top one
// has its figures over a background, which alone is 3D (two draws; a place has thirty or so).
inline bool page(int top_3d_draws, int bottom_3d_draws, bool behind) {
    return top_3d_draws > 0 && top_3d_draws <= 4 && bottom_3d_draws == 0 && !behind;
}

// How many frames the top screen has to show something alone to become the large one. A film and a scene are so at once. A
// score or a player's sheet (several flat draws) also stays alone for the time of a fade, when a page opens over a match.
inline int alone_for(int top_3d_draws, int top_draws) { return top_3d_draws == 0 && top_draws > 3 ? 20 : 2; }

} // namespace frontend::go_screens
