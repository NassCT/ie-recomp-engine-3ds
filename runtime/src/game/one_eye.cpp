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

bool has(uint32_t at, const uint32_t *words, uint32_t count) {
    if (!memory.readable(at, 4 * count)) return false;
    for (uint32_t i = 0; i < count; i++)
        if (memory.u32(at + 4 * i) != words[i]) return false;
    return true;
}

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
    return has(at, kQuestion, std::size(kQuestion)) ? at : 0;
}

// IE GO's loop goes through the pictures of a frame by number: 2, the left eye's, and 3, the right eye's (then the bottom
// screen). One function starts them all, and says no when the console has no such picture: it says so for the right one.
// With the console's 3D slider up, which this port never says, the game would wait for both before it shows either.
// The game calls it directly: tools/recomp/src/emit.rs has those calls come here.
constexpr uint32_t kGoStarts = 0x004F2B2Cu, kGoFromLoop = 0x004E4140u; // where the loop's call returns to
constexpr uint32_t kGoRightEye = 3;
constexpr uint32_t kGoStart[] = {0xE92D0030u, 0xE1A04001u, 0xE59010BCu, 0xE1D00CB4u}; // its first words
constexpr uint32_t kGoCall[] = {0xEB003A7Au, 0xE3500000u}; // bl kGoStarts; cmp r0, #0

bool on_go_start(Ctx *ctx, uint32_t, RecompFn) {
    if (ctx->r[14] != kGoFromLoop || ctx->r[1] != kGoRightEye) return false;
    ctx->r[0] = 0;
    return true;
}

} // namespace

void install_go() {
    if (std::getenv("YW2_BOTH_EYES")) return;
    if (has(kGoStarts, kGoStart, std::size(kGoStart)) && has(kGoFromLoop - 4, kGoCall, std::size(kGoCall))) kernel::add_call_hook({kGoStarts}, on_go_start);
    else LOG("one eye: unknown edition; the game draws both pictures");
}

void install() {
    if (std::getenv("YW2_BOTH_EYES")) return; // both, as the game does, to compare
    if (const uint32_t at = question()) kernel::add_call_hook({at}, on_question);
    else LOG("one eye: unknown edition; the game draws both pictures");
}

} // namespace game::one_eye
