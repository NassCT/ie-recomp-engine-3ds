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
#include <cstdlib>

namespace frontend::go_screens {

// The picture is read at this many places only.
inline constexpr int kAcross = 64, kDown = 48;
// A film's words are between these rows of the 240 (screen_layout.h shows only them); « START >> Skip » is lower.
inline constexpr int kWordsFrom = 78, kWordsTo = 162;

struct Look {
    bool behind = false; // nothing to touch there: black with a film's words, or the game's dark blue background
    bool words = false;  // black, a film's words on it or about to be
    bool empty = false;  // not even words: the background alone
    bool silent = false; // black, with nothing where a film's words are
    bool anywhere = false; // the game waits for the stylus, wherever it lands, and no button does it
};

// « Get your stylus ready! », before a match: some of its places, clear of the words.
inline bool stylus_page(const uint8_t *rgba) {
    constexpr struct { uint8_t x, y, r, g, b; } kAt[] = {{4, 10, 18, 122, 162}, {4, 18, 18, 122, 162}, {12, 6, 26, 188, 228},
                                                        {12, 14, 26, 188, 228}, {12, 22, 26, 188, 228}, {28, 10, 210, 158, 146},
                                                        {36, 2, 0, 128, 220},   {60, 10, 0, 116, 202}};
    for (const auto &at : kAt) {
        const uint8_t *px = rgba + (at.y * kAcross + at.x) * 4;
        if (std::abs(px[0] - at.r) > 24 || std::abs(px[1] - at.g) > 24 || std::abs(px[2] - at.b) > 24) return false;
    }
    return true;
}

// `rgba`: kAcross x kDown places of the bottom screen.
inline Look look(const uint8_t *rgba) {
    constexpr int kAll = kAcross * kDown;
    int black = 0, navy = 0, said = 0, blue = 0, bright = 0;
    const uint8_t *const places = rgba;
    for (int i = 0; i < kAll; i++, rgba += 4) {
        const int r = rgba[0], g = rgba[1], b = rgba[2];
        if (r < 30 && b >= g + 25 && b < 180) blue++, bright += b >= 110;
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
    out.silent = out.words && !said;
    // blue bands and a ball: under the two teams' names, before a match
    if (blue * 200 >= kAll * 199 && bright * 20 >= kAll) out.empty = out.anywhere = true;
    else out.anywhere = stylus_page(places);
    out.behind = out.words || out.empty;
    return out;
}

// The same places of a whole picture, for the software renderer.
inline bool read(const uint8_t *rgba, int width, int height, uint8_t (&places)[kAcross * kDown * 4]) {
    if (!rgba || width < kAcross || height < kDown) return false;
    for (int y = 0; y < kDown; y++)
        for (int x = 0; x < kAcross; x++) {
            const int px = (2 * x + 1) * width / (2 * kAcross), py = (2 * y + 1) * height / (2 * kDown);
            std::copy_n(rgba + (size_t(py) * size_t(width) + size_t(px)) * 4, 4, places + (y * kAcross + x) * 4);
        }
    return true;
}
inline Look look(const uint8_t *rgba, int width, int height) {
    uint8_t places[kAcross * kDown * 4];
    return read(rgba, width, height, places) ? look(places) : Look{};
}

// A page of the game's menu (Status, Inventory, Save...): what the player touches is on the bottom screen, and the top one
// has its figures over a background, which alone is 3D (two draws; a place has thirty or so).
inline bool page(int top_3d_draws, int bottom_3d_draws, bool behind) {
    return top_3d_draws > 0 && top_3d_draws <= 4 && bottom_3d_draws == 0 && !behind;
}

// A page drawn over the two screens as one picture (the players of a match, on their pitch): the last row of the top
// screen goes on in the first one of the bottom screen, and is no plain band. Both are kAcross x kDown places.
inline bool one_picture(const uint8_t *top, const uint8_t *bottom) {
    const uint8_t *const last = top + (kDown - 1) * kAcross * 4;
    const auto apart = [](const uint8_t *a, const uint8_t *b) {
        return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
    };
    int same = 0, other = 0;
    for (int i = 0; i < kAcross; i++) {
        // the bottom screen is under the 320 columns in the middle of the 400
        const int over = ((2 * i + 1) * 320 / (2 * kAcross) + 40) * kAcross / 400;
        const uint8_t *const b = bottom + i * 4;
        same += apart(last + over * 4, b) < 30;
        other += apart(bottom + (kAcross / 2) * 4, b) >= 40;
    }
    return same * 4 >= kAcross * 3 && other >= 4;
}

} // namespace frontend::go_screens
