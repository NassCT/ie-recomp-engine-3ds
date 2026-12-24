// The box is read when the game draws its sprites, so what the port draws and what is left out are always those of the
// same picture.
//
// NTR_DIALOGUE_BOX=0: the game's own box (to compare).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "dialogue_view_hook.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "frontend/frontend.h"
#include "game_memory.h"
#include "hidden_sprites.h"
#include "hle/service.h"
#include "kernel/kernel.h"

namespace game::dialogue_view {
namespace {

constexpr uint32_t kLayer = 0x0016F654u;    // draws the pictures of the sprites, once a screen
constexpr uint32_t kEventPad = 0x00CE11BCu; // (the manager of the events, pressed, held)
constexpr uint32_t kVideo = 0x002B24E0u;    // a pointer to what stands for the DS's video memory: +0x18, the letters
constexpr uint32_t kPressA = 1;

const GameMemory memory;
std::atomic<bool> on{false};
std::atomic<int> clicked{-1};
bool ours = false; // the game's thread: the box was read, the game's own is left out

std::mutex lock;
View view;
bool view_open = false;
int view_frame = 0;

uint32_t letters() {
    const uint32_t video = memory.readable(kVideo, 4) ? memory.u32(kVideo) : 0;
    return video && memory.readable(video, 0x1C) ? memory.u32(video + 0x18) : 0;
}

void update() {
    static View now; // its room is kept from one picture to the next
    ours = on.load(std::memory_order_relaxed) && read(memory, letters(), int(hle::console_identity().language), now);
    std::lock_guard lk(lock);
    view_open = ours;
    view_frame = frontend::game_frame_count();
    if (ours) std::swap(view, now);
}

bool on_call(Ctx *ctx, uint32_t target, RecompFn) {
    if (target == kLayer) {
        update();
    } else if (const int answer = clicked.exchange(-1); answer >= 0 && ours) {
        View now;
        if (read(memory, letters(), int(hle::console_identity().language), now) && answer < int(now.answers.size())) {
            *mem::ptr(kAnswerChosen) = uint8_t(answer);
            ctx->r[1] |= kPressA;
        }
    }
    return false;
}

} // namespace

void install() {
    const char *off = std::getenv("NTR_DIALOGUE_BOX");
    if (off && std::strcmp(off, "0") == 0) return;
    kernel::add_call_hook({kLayer, kEventPad}, on_call); // before the hook that leaves the sprites out
    hidden_sprites::add_source([](std::vector<int> &out) {
        if (ours) sprites(memory, out);
    });
}

void set_on(bool value) { on.store(value, std::memory_order_relaxed); }

bool shown(View &out) {
    std::lock_guard lk(lock);
    // the game drew several pictures without its sprites (a film, another part of the game)
    if (!view_open || frontend::game_frame_count() - view_frame > 8) return false;
    out = view;
    return true;
}

void choose(int answer) { clicked.store(answer, std::memory_order_relaxed); }

} // namespace game::dialogue_view
