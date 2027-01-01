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
    bool next = false;     // « Next », at the bottom right of the players of a match
};

struct Place {
    uint8_t x, y, r, g, b;
};
// « Get your stylus ready! », before a match: some of its places, clear of the words.
inline constexpr Place kStylusPage[] = {{4, 10, 18, 122, 162}, {4, 18, 18, 122, 162}, {12, 6, 26, 188, 228}, {12, 14, 26, 188, 228},
                                        {12, 22, 26, 188, 228}, {28, 10, 210, 158, 146}, {36, 2, 0, 128, 220}, {60, 10, 0, 116, 202}};
inline constexpr Place kNextButton[] = {{52, 43, 0, 76, 255}, {62, 43, 0, 76, 255}, {52, 46, 0, 56, 232}, {62, 46, 0, 56, 232}};
inline constexpr int kNextX = 290, kNextY = 224; // where to touch it

template <size_t N> bool looks_like(const uint8_t *rgba, const Place (&places)[N]) {
    for (const Place &at : places) {
        const uint8_t *px = rgba + (at.y * kAcross + at.x) * 4;
        if (std::abs(px[0] - at.r) > 24 || std::abs(px[1] - at.g) > 24 || std::abs(px[2] - at.b) > 24) return false;
    }
    return true;
}

// `rgba`: kAcross x kDown places of the bottom screen.
inline Look look(const uint8_t *rgba) {
    constexpr int kAll = kAcross * kDown;
    int black = 0, navy = 0, said = 0, blue = 0, row_blue[kDown] = {};
    const uint8_t *const places = rgba;
    for (int i = 0; i < kAll; i++, rgba += 4) {
        const int r = rgba[0], g = rgba[1], b = rgba[2];
        if (r < 30 && b >= g + 25 && b < 180) blue++;
        row_blue[i / kAcross] += b;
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
    // blue bands, each lighter towards its lower edge, and a ball: under the two teams' names, before a match
    int bands = 0;
    for (int y = 1; y < kDown; y++) bands += row_blue[y] <= row_blue[y - 1] - 10 * kAcross;
    if (blue * 200 >= kAll * 199 && bands >= 4) out.empty = out.anywhere = true;
    else out.anywhere = looks_like(places, kStylusPage);
    out.next = looks_like(places, kNextButton);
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

// The players of a match on their pitch, before it: one picture over the two screens. The last row of the top screen goes
// on in the first one of the bottom screen, and that is the pitch: blue green, darker at its sides, between two black
// shadows, with a head over it here and there. Both are kAcross x kDown places.
inline bool one_picture(const uint8_t *top, const uint8_t *bottom) {
    const uint8_t *const last = top + (kDown - 1) * kAcross * 4;
    int same = 0, pitch = 0;
    for (int i = 0; i < kAcross; i++) {
        // the bottom screen is under the 320 columns in the middle of the 400
        const uint8_t *const t = last + (((2 * i + 1) * 320 / (2 * kAcross) + 40) * kAcross / 400) * 4, *const b = bottom + i * 4;
        same += std::max({std::abs(t[0] - b[0]), std::abs(t[1] - b[1]), std::abs(t[2] - b[2])}) < 30;
        pitch += b[0] < 24 && b[1] >= 76 && b[1] < 126 && b[2] >= 136 && b[2] < 168;
    }
    const auto shadow = [&](int i) { return std::max({bottom[i * 4], bottom[i * 4 + 1], bottom[i * 4 + 2]}) < 60; };
    return same * 4 >= kAcross * 3 && pitch * 2 >= kAcross && shadow(1) && shadow(kAcross - 2);
}
// The same page goes on: its players fly in over the edge between the screens, which hides what one_picture() reads. The
// two sides of the pitch stay, on a third of their height at least.
inline bool still_one_picture(const uint8_t *bottom) {
    int side = 0;
    for (int y = 0; y < kDown; y++)
        for (const int x : {3, kAcross - 4}) {
            const uint8_t *const p = bottom + (y * kAcross + x) * 4;
            side += p[0] < 12 && std::abs(p[1] - 88) < 12 && std::abs(p[2] - 150) < 12;
        }
    return side * 3 >= 2 * kDown;
}

} // namespace frontend::go_screens
