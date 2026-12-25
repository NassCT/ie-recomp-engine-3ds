// One picture a frame on the top screen instead of two (one_eye.h).
//
// The main loop of the game's main module draws, in this order, the left eye's picture, the right eye's and the bottom
// screen. It asks a function of the game's before each whether to leave it out, and only that place's answer is changed.
// (The title's screens and the films have another loop, which is left alone: they have next to nothing to draw.)
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "one_eye.h"

#include <cstdlib>
#include <iterator>

#include "log.h"
#include "native_page.h"

namespace game::one_eye {
namespace {

using native::memory;

constexpr uint32_t kBeforeRightEye = native::kModule + 0x2A0508u; // where the question before the right eye's returns to
// The question's address is not the same in every edition, but the routine that starts the bottom screen's picture is in
// one place and asks it too: bl <question>.
constexpr uint32_t kAsks = 0x0015C25Cu;
constexpr uint32_t kQuestion[] = {0xE59F0004u, 0xE1D000D0u, 0xE12FFF1Eu}; // ldr r0, [pc, #4]; ldrsb r0, [r0]; bx lr

bool on_question(Ctx *ctx, uint32_t, RecompFn) {
    if (ctx->r[14] != kBeforeRightEye) return false;
    ctx->r[0] = 1;
    return true;
}

uint32_t question() { // 0: not found
    if (!memory.readable(kAsks, 4)) return 0;
    const uint32_t call = memory.u32(kAsks);
    if (call >> 24 != 0xEB) return 0;
    const uint32_t at = kAsks + 8 + uint32_t(int32_t(call << 8) >> 6);
    if (!memory.readable(at, sizeof kQuestion)) return 0;
    for (uint32_t i = 0; i < std::size(kQuestion); i++)
        if (memory.u32(at + 4 * i) != kQuestion[i]) return 0;
    return at;
}

} // namespace

void install() {
    if (std::getenv("YW2_BOTH_EYES")) return; // both, as the game does, to compare
    if (const uint32_t at = question()) kernel::add_call_hook({at}, on_question);
    else LOG("one eye: not found in this edition; the game draws both pictures");
}

} // namespace game::one_eye
