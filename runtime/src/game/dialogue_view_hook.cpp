// The box is read when the game draws its sprites, so what the port draws and what is left out are always those of the
// same picture.
//
// NTR_DIALOGUE_BOX=0: the game's own box (to compare).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "dialogue_view_hook.h"

#include <algorithm>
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

constexpr uint32_t kLayer = 0x0016F654u; // draws the pictures of the sprites, once a screen
constexpr uint32_t kVideo = 0x002B24E0u; // a pointer to what stands for the DS's video memory: +0x18, the letters

constexpr int kStill = 12; // pictures without a move

const GameMemory memory;
std::atomic<bool> on{false};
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
    if (ours) { // in a match the game may leave the face half out of its screen: it is not sliding in, show it
        static float last = 1;
        static int still = 0;
        still = now.face_in > 0 && now.face_in < 1 && now.face_in == last ? std::min(still + 1, kStill) : 0;
        last = now.face_in;
        if (still == kStill) now.face_in = 1;
    }
    std::lock_guard lk(lock);
    view_open = ours;
    view_frame = frontend::game_frame_count();
    if (ours) std::swap(view, now);
}

bool on_call(Ctx *, uint32_t, RecompFn) {
    update();
    return false;
}

} // namespace

void install() {
    const char *off = std::getenv("NTR_DIALOGUE_BOX");
    if (off && std::strcmp(off, "0") == 0) return;
    kernel::add_call_hook({kLayer}, on_call); // before the hook that leaves the sprites out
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

} // namespace game::dialogue_view
