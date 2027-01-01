#pragma once
// The time of a fade between two pictures of the window: the 3DS's and ours, back and forth (F10, PictureFade in sdl.cpp).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cstdint>

// How much of the kept picture is left: whole while the new one is on its way (the renderer is a frame or two behind), then
// gone in a third of a second.
class FadeClock {
public:
    static constexpr uint64_t kFadeNs = 333'000'000, kLongestWaitNs = 300'000'000;
    static constexpr uint64_t kPictures = 4;

    void start(uint64_t now_ns, uint64_t serial) { asked_ = now_ns, since_ = 0, serial_ = serial; }
    // `serial`: of the pictures the game has given. 1: whole, 0: gone
    float left(uint64_t now_ns, uint64_t serial) {
        if (!since_ && serial - serial_ < kPictures && now_ns - asked_ < kLongestWaitNs) return 1.0f;
        if (!since_) since_ = std::max<uint64_t>(now_ns, 1);
        return std::max(0.0f, 1.0f - float(now_ns - since_) / float(kFadeNs));
    }

private:
    uint64_t asked_ = 0, since_ = 0, serial_ = 0;
};
