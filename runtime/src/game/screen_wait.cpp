// The wait for the screen, without turning (screen_wait.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "screen_wait.h"

#include <cstdlib>
#include <iterator>

#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"

namespace game::screen_wait {
namespace {

// push {r4-r6, lr}; bl <>; ldr r5, <>; ldr r4, <>; again: mov r0, r5; bl <the counter>; ldr r1, [r4, <the last one>];
// cmp r1, r0; beq again. Only the addresses change from one edition to another.
struct Word {
    uint32_t mask, value;
};
constexpr Word kWait[] = {{0xFFFFFFFFu, 0xE92D4070u}, {0xFF000000u, 0xEB000000u}, {0xFFFFF000u, 0xE59F5000u},
                          {0xFFFFF000u, 0xE59F4000u}, {0xFFFFFFFFu, 0xE1A00005u}, {0xFF000000u, 0xEB000000u},
                          {0xFFFFF000u, 0xE5941000u}, {0xFFFFFFFFu, 0xE1510000u}, {0xFFFFFFFFu, 0x0AFFFFFAu}};
constexpr uint32_t kAfterCounter = 6 * 4; // where the question returns to, which r14 still holds at the branch back

bool on_wait(Ctx *ctx, uint32_t target, RecompFn) {
    kernel::expect_idle_loop(ctx, target + kAfterCounter);
    return false; // the game's own function runs
}

} // namespace

uint32_t find(const uint32_t *code, uint32_t words, uint32_t address) {
    uint32_t found = 0;
    for (uint32_t i = 0; i + std::size(kWait) <= words; i++) {
        uint32_t k = 0;
        while (k < std::size(kWait) && (code[i + k] & kWait[k].mask) == kWait[k].value) k++;
        if (k < std::size(kWait)) continue;
        if (found) return 0;
        found = address + i * 4;
    }
    return found;
}

void install() {
    if (std::getenv("YW2_BUSY_WAIT")) return; // turning, as the game does, to compare
    constexpr uint32_t kCode = 0x00100000u;
    uint32_t end = kCode;
    while (mem::is_committed(end)) end += mem::PAGE;
    const uint32_t at = find(reinterpret_cast<const uint32_t *>(mem::ptr(kCode)), (end - kCode) / 4, kCode);
    if (at) kernel::add_call_hook({at}, on_wait);
    else LOG("screen wait: unknown edition; the game waits for the screen by turning");
}

} // namespace game::screen_wait
