// What the rules of the pages with a list share (binder_rules.h and those after it): the cursor, the lines shown, the
// sounds. No memory of the game here. The same as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>

#include "team_rules.h"

namespace game::list {

enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9 };

struct Result {
    int sound = 0;  // the game's number
    bool leave = false;
};

struct Cursor {
    int16_t line = 0, scroll = 0;
};

inline void keep_in_range(Cursor& c, int count, int shown) {
    c.line = int16_t(std::clamp<int>(c.line, 0, std::max(count - 1, 0)));
    c.scroll = int16_t(std::clamp<int>(c.scroll, std::max(c.line - shown + 1, 0), c.line));
    c.scroll = int16_t(std::clamp<int>(c.scroll, 0, std::max(count - shown, 0)));
}

// A line as near as there is to `line`.
inline Result to(Cursor& c, int line, int count) {
    line = std::clamp(line, 0, std::max(count - 1, 0));
    if (line == c.line) return {};
    c.line = int16_t(line);
    return {kSoundMove};
}

// The arrows: up and down a line, left and right as many as are shown, and so do L and R when `shoulders`.
inline Result arrows(Cursor& c, uint16_t keys, int count, int shown, bool shoulders) {
    using enum team::Key;
    if (keys & (kUp | kDown)) return to(c, c.line + (keys & kDown ? 1 : -1), count);
    const uint16_t on = uint16_t(kRight | (shoulders ? kR : 0)), back = uint16_t(kLeft | (shoulders ? kL : 0));
    if (keys & (on | back)) return to(c, c.line + (keys & on ? shown : -shown), count);
    return {};
}

}  // namespace game::list
