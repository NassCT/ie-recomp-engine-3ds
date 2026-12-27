#pragma once
// What the drawing test of the GPU renderer's start says (self_test in gpu.cpp): a few squares drawn the way the
// game's menus and models are, one for each kind of drawing, read back and compared with the colour asked for.
//
// A player's AMD Radeon on Windows showed nothing but black, with the sound playing and a log where all looked right
// (2026-12-27). A driver that loses what a kind of drawing gives now says which, and the game is drawn by the
// processor rather than not at all.
//
// Header-only and SDL-independent, for the unit test.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace pica::gpu {

enum SelfTestCell { kCellTexture, kCellOpaque, kCellWDepth, kCellClamped, kCellFade, kSelfTestCells };
inline constexpr const char *kSelfTestNames[kSelfTestCells] = {"texture", "opaque", "w-depth", "clamped depth", "fade"};
inline constexpr int kSelfTestSide = 16; // of a square, in pixels
inline constexpr uint8_t kSelfTestColor[3] = {200, 100, 50};

struct SelfTestResult {
    std::string off;     // the squares that are not the colour asked for, with the one they have
    bool black = false;  // one of them is black: what the game draws that way would not be seen
};

// `rgba`: the squares side by side, 4 bytes a pixel. The middle of each is looked at.
inline SelfTestResult judge_self_test(const uint8_t *rgba) {
    SelfTestResult r;
    if (!rgba) return r;
    const int row = kSelfTestSide * kSelfTestCells;
    for (int c = 0; c < kSelfTestCells; c++) {
        const uint8_t *p = rgba + size_t((kSelfTestSide / 2) * row + c * kSelfTestSide + kSelfTestSide / 2) * 4;
        bool same = true;
        for (int k = 0; k < 3; k++) same &= std::abs(int(p[k]) - int(kSelfTestColor[k])) <= 4;
        if (same) continue;
        if (!r.off.empty()) r.off += ", ";
        r.off += std::string(kSelfTestNames[c]) + " " + std::to_string(p[0]) + "/" + std::to_string(p[1]) + "/" + std::to_string(p[2]);
        r.black |= p[0] <= 4 && p[1] <= 4 && p[2] <= 4;
    }
    return r;
}

} // namespace pica::gpu
