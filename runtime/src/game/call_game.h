// The game's own functions, called from a hook.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "kernel/kernel.h"
#include "memory.h"

namespace game {

// A function of the game, called from inside one of its own: the registers come back as they were.
inline uint32_t call_game(Ctx *ctx, uint32_t address, std::initializer_list<uint32_t> args) {
    const RecompFn fn = kernel::lookup(address);
    if (!fn) return 0;
    uint32_t r[16], s[32];
    std::memcpy(r, ctx->r, sizeof r);
    std::memcpy(s, ctx->s, sizeof s);
    const uint32_t flags[6] = {ctx->n, ctx->z, ctx->c, ctx->v, ctx->q, ctx->ge}, fpscr = ctx->fpscr;
    ctx->r[13] -= 16; // the first four in registers, up to four more on the stack
    uint32_t n = 0;
    for (const uint32_t arg : args) {
        if (n < 4) ctx->r[n] = arg;
        else if (n < 8) mem::write32(ctx->r[13] + 4 * (n - 4), arg);
        n++;
    }
    fn(ctx);
    const uint32_t result = ctx->r[0];
    std::memcpy(ctx->r, r, sizeof r);
    std::memcpy(ctx->s, s, sizeof s);
    ctx->n = flags[0], ctx->z = flags[1], ctx->c = flags[2], ctx->v = flags[3], ctx->q = flags[4], ctx->ge = flags[5];
    ctx->fpscr = fpscr;
    return result;
}

} // namespace game
