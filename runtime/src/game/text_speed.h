// The speed of the dialogues' text ([game] text_speed, as in the DS games). The game writes a page letter
// by letter from a count it raises on each frame: 100 is one letter, and a negative count is its own way
// to write the whole page at once (what A does while a page is being written). Before it does, the count
// is raised further; the game writes the letters itself, and a page still waits for A.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace game::text_speed {

enum Speed : int { kGame = 0, kFast = 1, kInstant = 2 };

inline std::atomic<int> speed{kGame};
// The setting: "fast", "instant", else the game's own speed.
inline void set(std::string_view s) {
    speed.store(s == "fast" ? kFast : s == "instant" ? kInstant : kGame, std::memory_order_relaxed);
}

// The talk window, in the manager of the events: its flags, the letters of the page, the step of its printer,
// the count.
constexpr uint32_t kWindow = 0x26B4u;
constexpr uint32_t kFlags = kWindow + 0x08u, kStep = kWindow + 0x370Du, kLetters = kWindow + 0x3712u,
                   kCount = kWindow + 0x371Au;

// Writing letters now: a page is shown, neither closed nor paused.
constexpr bool writing(uint32_t flags, uint8_t step) { return (flags & 0x02u) && !(flags & 0x50u) && step == 3; }

// The count to leave to the game, which first adds its own step (about 100): far below zero to stay
// negative after it. Fast is three letters a frame.
// The game turns a negative count into 100 for each letter of the page, and writes a letter only above 100: a
// page of one letter (a picture shown alone until A, as Team Ogre's in the prologue, has one blank) would start
// again on each frame, never be written and never take A. The game's own count writes that one.
constexpr int16_t count(int s, int16_t now, int letters) {
    if (now < 0 || s == kGame) return now;
    if (s == kInstant) return letters > 1 ? int16_t(-0x4000) : now;
    return now < 200 ? int16_t(now + 200) : now;
}

} // namespace game::text_speed
