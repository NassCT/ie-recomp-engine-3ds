// The game's own functions, called from a hook.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "kernel/kernel.h"
#include "memory.h"

namespace game {

// A function of the game, called from inside one of its own: the registers come back as they were.
inline uint32_t call_game(Ctx *ctx, uint32_t address, const uint32_t *args, size_t count) {
    const RecompFn fn = kernel::lookup(address);
    if (!fn) return 0;
    uint32_t r[16], s[32];
    std::memcpy(r, ctx->r, sizeof r);
    std::memcpy(s, ctx->s, sizeof s);
    const uint32_t flags[6] = {ctx->n, ctx->z, ctx->c, ctx->v, ctx->q, ctx->ge}, fpscr = ctx->fpscr;
    const uint32_t rest = count > 4 ? uint32_t(count - 4) : 0; // the ones of the stack, which stays a multiple of 8
    ctx->r[13] -= (rest * 4 + 7) & ~7u;
    for (uint32_t i = 0; i < rest; i++) mem::write32(ctx->r[13] + 4 * i, args[4 + i]);
    for (size_t i = 0; i < std::min<size_t>(count, 4); i++) ctx->r[i] = args[i];
    fn(ctx);
    const uint32_t result = ctx->r[0];
    std::memcpy(ctx->r, r, sizeof r);
    std::memcpy(ctx->s, s, sizeof s);
    ctx->n = flags[0], ctx->z = flags[1], ctx->c = flags[2], ctx->v = flags[3], ctx->q = flags[4], ctx->ge = flags[5];
    ctx->fpscr = fpscr;
    return result;
}

inline uint32_t call_game(Ctx *ctx, uint32_t address, std::initializer_list<uint32_t> args) {
    return call_game(ctx, address, args.begin(), args.size());
}

} // namespace game
