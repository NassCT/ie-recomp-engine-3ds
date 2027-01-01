#pragma once
// A graphics card that stops answering (a driver reset, VK_ERROR_DEVICE_LOST): how it is recognised, and what the
// next start of the program does about it. The window's thread keeps the game as it is (savestate.h, resume_keep) and
// starts the program again, which goes on from there: no driver gives the card back to a process that lost it.
//
// Header-only and SDL-independent, for the unit test.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace pica::gpu {

// SDL's words for it: "vkQueueSubmit VK_ERROR_DEVICE_LOST"
inline bool device_lost_error(const char *sdl_error) {
    return sdl_error && std::strstr(sdl_error, "ERROR_DEVICE_LOST") != nullptr;
}

// Left in a small file for the next start: "<losses close to one another, this one included> <1: the pause menu was
// open> <when, in seconds since 1970> <1: no card was lost, its picture never came: empty_picture.h>". A file and not a variable: the launcher may be the one that starts the game again.
struct CardLoss {
    int times = 0; // 0: the program starts as any other
    bool menu = false;
    bool empty = false;
};
inline constexpr int64_t kCardLossFresh = 120; // seconds: an older one is of a start that never came
inline std::string card_loss_text(const CardLoss &loss, int64_t now) {
    return std::to_string(loss.times) + " " + (loss.menu ? "1 " : "0 ") + std::to_string(now) + (loss.empty ? " 1\n" : " 0\n");
}
inline CardLoss read_card_loss(const std::string &text, int64_t now) {
    int times = 0, menu = 0, empty = 0;
    long long when = 0;
    if (std::sscanf(text.c_str(), "%d %d %lld %d", &times, &menu, &when, &empty) < 3 || times < 1 || times > 99) return {};
    if (now < when || now - when > kCardLossFresh) return {};
    return {times, menu == 1, empty == 1};
}

// Lost again sooner than this, the card is not to be counted on: the game is drawn without it.
inline constexpr uint64_t kCardSteadyMs = 10 * 60 * 1000;
inline constexpr int kCardTries = 2;
inline int losses_in_a_row(int before, uint64_t ms_since_start) {
    return ms_since_start >= kCardSteadyMs || before < 0 ? 1 : before < 99 ? before + 1 : 99;
}
inline bool without_the_card(int losses) { return losses >= kCardTries; }

} // namespace pica::gpu
