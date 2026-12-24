// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "hidden_sprites.h"

#include <algorithm>

#include "game_memory.h"
#include "kernel/kernel.h"
#include "sprites.h"

namespace game::hidden_sprites {
namespace {

// Called from the game's module (its imports from the main program). Offsets found by reading them.
constexpr uint32_t kLayer = 0x0016F654u;   // (layer): draws the pictures of every sprite
constexpr uint32_t kLetters = 0x00163DFCu; // draws the letters of a part, 0 when it has none and its DS picture is drawn
constexpr uint32_t kShade = 0x0016330Cu;   // draws the colour under a part
// The layer: how many sprites, and for each a pointer to its {first, end} entries, one for each part.
constexpr uint32_t kLayerCount = 1920, kLayerSprites = 1924, kEntry = 164, kEntryShown = 5;

std::vector<Source> sources;
std::vector<Reader> readers;
std::vector<int> hidden;

const std::vector<int> &ask() {
    hidden.clear();
    for (Source source : sources) source(hidden);
    return hidden;
}

void draw_layer(Ctx *ctx, RecompFn fn, const std::vector<int> &out) {
    const GameMemory memory;
    std::vector<uint32_t> shown;
    const uint32_t layer = ctx->r[0];
    if (memory.readable(layer + kLayerCount, 8)) {
        const uint32_t count = memory.u32(layer + kLayerCount), sprites = memory.u32(layer + kLayerSprites);
        for (const int id : out) {
            if (id < 0 || uint32_t(id) >= count || !memory.readable(sprites + 8 * uint32_t(id), 8)) continue;
            const uint32_t entries = memory.u32(sprites + 8 * uint32_t(id));
            if (!entries || !memory.readable(entries, 8)) continue;
            const uint32_t first = memory.u32(entries), end = memory.u32(entries + 4);
            if (end < first || end - first > kEntry * 0x200 || !memory.readable(first, std::max(end - first, 1u))) continue;
            for (uint32_t at = first; at + kEntry <= end; at += kEntry) {
                uint8_t &on = *mem::ptr(at + kEntryShown);
                if (on == 1) on = 0, shown.push_back(at);
            }
        }
    }
    fn(ctx);
    for (const uint32_t at : shown) *mem::ptr(at + kEntryShown) = 1;
}

bool on_call(Ctx *ctx, uint32_t target, RecompFn fn) {
    if (target == kLayer)
        for (Reader read : readers) read(ctx);
    const std::vector<int> &out = ask();
    if (out.empty()) return false;
    if (target == kLayer) {
        draw_layer(ctx, fn, out);
        return true;
    }
    const GameMemory memory;
    const Sprites sprites(memory);
    const uint32_t part = ctx->r[4]; // the caller's: the part it draws
    for (const int id : out) {
        if (!sprites.owns(id, part)) continue;
        ctx->r[0] = 1; // drawn
        return true;
    }
    return false;
}

} // namespace

void add_source(Source source, Reader read) {
    if (sources.empty()) kernel::add_call_hook({kLayer, kLetters, kShade}, on_call);
    sources.push_back(source);
    if (read) readers.push_back(read);
}

} // namespace game::hidden_sprites
