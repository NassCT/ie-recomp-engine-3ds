// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_hide.h"

#include <algorithm>

#include "game_memory.h"
#include "hidden_sprites.h"
#include "kernel/kernel.h"
#include "match_view.h"
#include "sprites.h"

namespace game::match_hide {
namespace {

// The game's windows (buttons, plates, gauges, text over the field) are pictures of the main program, drawn one by one by
// this function: (all of them, screen, table, number), called from the game's module for each one shown.
constexpr uint32_t kDrawWindow = 0x0016B864u;
// The letters written over them, layer by layer: (all of them, screen, layer).
constexpr uint32_t kDrawLetters = 0x00164604u;
// A window's own picture, if it has one (the portraits of a challenge), goes over it right after it, with this one. The
// loop over the windows comes back at one of these two places, kept that far up the stack.
constexpr uint32_t kDrawPicture = 0x001A1624u;
constexpr uint32_t kPictureCaller = 0x00DAB028u, kWindowPicture[2] = {0x00DDC6DCu, 0x00DDC7A8u}, kCallerAt = 0xE4;
// The names of the teams under the totals of a duel come through it too, from there.
constexpr uint32_t kTeamPicture[2] = {0x00D46E60u, 0x00D46E80u};
// The layers of the background: (screen, which of the four depths, depths, begun). The words of a match of four are the third.
constexpr uint32_t kDrawLayer = 0x001793F0u, kWordsDepth = 2;
constexpr uint32_t kField = 0; // the screen a match is played on
constexpr uint32_t kManager = 0x08B48980u, kPlayClass = 0x00F3CCA4u, kFieldClass = 0x00F3DEF8u;
constexpr uint32_t kPlacementClass = 0x00F3F250u, kTimeOutClass = 0x00F3EAE0u;

const GameMemory memory;
uint32_t choice = 0, choice_class = 0; // the second scene whose choice is ours
bool placed = false; // a placement is ours
bool dropped = false; // the last window was left out
bool asked = false; // our display has it now
bool words = false, words_mini = false; // across the screen, ours
bool totals = false; // those of a duel, ours, in the picture being drawn
int left = 0;       // frames still without its windows once a command was taken: the game closes its menu
constexpr int kClosing = 30; // then they are back, as the scene may ask something else

uint32_t scene(uint32_t at) { // the main scene (0x2C) and the second one (0x30) of a match
    const uint32_t manager = memory.readable(kManager, 4) ? memory.u32(kManager) : 0;
    if (!manager || !memory.readable(manager, 0x34) || memory.u32(manager) != kPlayClass) return 0;
    const uint32_t found = memory.u32(manager + at);
    return found && memory.readable(found, 0x10) ? found : 0;
}

bool on_placement() {
    const uint32_t main = scene(0x2C), type = main ? memory.u32(main) : 0;
    return type == kPlacementClass || type == kTimeOutClass;
}
bool on_field() {
    const uint32_t main = scene(0x2C);
    return main && (memory.u32(main) == kFieldClass || (placed && on_placement()));
}

// The word and the score of a goal, the totals of a duel.
void film(std::vector<int> &out) {
    const match_view::FilmSprites found = match_view::film_sprites(memory, memory.readable(kManager, 4) ? memory.u32(kManager) : 0);
    totals = found.totals[0] && found.totals[1] && !found.goal();
    for (const int id : {found.word, found.score, totals ? found.totals[0] : 0, totals ? found.totals[1] : 0})
        if (id) out.push_back(id);
}

// The band is one sprite: a plate over the whole width, then the two crests at its ends. Its number changes with the match.
void band(std::vector<int> &out) {
    totals = false;
    if (!on.load(std::memory_order_relaxed)) return;
    if (!on_field()) return film(out);
    const Sprites sprites(memory);
    for (int id = 1; id < 64; id++) {
        Sprites::Part plate, left, right;
        if (!sprites.visible(id) || !sprites.part(id, 1, plate) || plate.w != 256 || plate.h != 32) continue;
        if (!sprites.part(id, 2, left) || !sprites.part(id, 3, right) || left.w != 40 || right.w != 40 || right.x - left.x != 200) continue;
        out.push_back(id);
    }
}

// This one draws much else: only what comes from the windows, and only of a window left out.
bool window_picture(Ctx *ctx) {
    if (ctx->r[14] != kPictureCaller || !memory.readable(ctx->r[13] + kCallerAt, 4)) return false;
    const uint32_t back = memory.u32(ctx->r[13] + kCallerAt);
    if (back == kTeamPicture[0] || back == kTeamPicture[1]) return totals && on.load(std::memory_order_relaxed);
    return (back == kWindowPicture[0] || back == kWindowPicture[1]) && dropped;
}

bool leave_out(Ctx *ctx, uint32_t target) {
    if (!on.load(std::memory_order_relaxed) || ctx->r[1] != kField || !on_field()) return false;
    if (placed && on_placement()) return true;
    if (words) return target == kDrawWindow;
    const uint32_t second = target == kDrawWindow ? scene(0x30) : 0;
    if (!second || (!asked && left <= 0)) return false;
    if (asked) choice = second, choice_class = memory.u32(second);
    return second == choice && memory.u32(second) == choice_class;
}

bool on_window(Ctx *ctx, uint32_t target, RecompFn) {
    if (target == kDrawPicture) {
        if (!window_picture(ctx)) return false;
    } else if (target == kDrawLayer) {
        if (!words || !words_mini || !on.load(std::memory_order_relaxed) || ctx->r[0] != kField || ctx->r[1] != kWordsDepth || !on_field())
            return false;
    } else {
        const bool out = leave_out(ctx, target);
        if (target == kDrawWindow) dropped = out;
        if (!out) return false;
    }
    ctx->r[0] = 0;
    return true;
}

} // namespace

void waiting(bool now) {
    asked = now;
    left = now ? kClosing : std::max(0, left - 1);
}

void placing(bool now) { placed = now; }

void announcing(bool now, bool mini) { words = now, words_mini = mini; }

void install() {
    hidden_sprites::add_source(band);
    kernel::add_call_hook({kDrawWindow, kDrawLetters, kDrawPicture, kDrawLayer}, on_window);
}

} // namespace game::match_hide
