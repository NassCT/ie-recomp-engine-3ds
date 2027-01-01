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
#include "log.h"
#include "sprites.h"

namespace game::dialogue_view {
namespace {

constexpr uint32_t kVideo = 0x002B24E0u; // a pointer to what stands for the DS's video memory: +0x18, the letters

constexpr int kStill = 12; // pictures without a move
constexpr int kLate = 3;

const GameMemory memory;
std::atomic<bool> on{false}, jumped{false};
bool ours = false; // the game's thread: the game's own box is left out

std::mutex lock;
View view;
bool view_open = false;
int view_frame = 0;

uint32_t letters() {
    const uint32_t video = memory.readable(kVideo, 4) ? memory.u32(kVideo) : 0;
    return video && memory.readable(video, 0x1C) ? memory.u32(video + 0x18) : 0;
}

// NTR_INTERFACE_AUDIT=1: counts the pictures drawn with the game's own box while the port's takes its place, told by the
// sprites the box had in the last second and by what the game's function is about to draw, once the sprites to hide are.
bool wanted_now = false;
void audit(const std::vector<int> &drawn) {
    static std::vector<int> last, now;
    static int since = 0, pictures = 0, with_ours = 0;
    now.clear();
    sprites(memory, now);
    if (!now.empty()) last = now, since = 0;
    else if (++since > 30) last.clear();
    int left = 0;
    for (const int id : last) left += wanted_now && std::find(drawn.begin(), drawn.end(), id) != drawn.end();
    pictures++, with_ours += view_open;
    if (left) LOG("[interface] picture %d: %d sprites of the game's own box", frontend::game_frame_count(), left);
    if (pictures % 60 == 0) LOG("[interface] %d pictures, %d with our box", pictures, with_ours);
}

void update() {
    static View now; // its room is kept from one picture to the next
    static Turn turn;
    static int late = 0; // pictures before ours shows
    const bool wanted = on.load(std::memory_order_relaxed);
    // Over a dialogue already on the screen, ours waits until the picture that still has the game's is gone.
    if (jumped.exchange(false) || (wanted && !wanted_now)) turn = {}, late = kLate;
    else late = std::max(0, late - 1);
    wanted_now = wanted;
    const Turn::Draw draw = turn.next(wanted ? look(memory, letters(), int(hle::console_identity().language), now) : Box::Closed);
    ours = draw != Turn::Draw::Game;
    if (draw == Turn::Draw::Now) { // in a match the game may leave the face half out of its screen: it is not sliding in, show it
        static float last = 1;
        static int still = 0;
        still = now.face_in > 0 && now.face_in < 1 && now.face_in == last ? std::min(still + 1, kStill) : 0;
        last = now.face_in;
        if (still == kStill) now.face_in = 1;
    }
    std::lock_guard lk(lock);
    view_open = !late && (draw == Turn::Draw::Now || draw == Turn::Draw::Last);
    view_frame = frontend::game_frame_count();
    if (draw == Turn::Draw::Now) std::swap(view, now);
}

std::atomic<bool> installed{false};

} // namespace

Talk talk() { return installed.load(std::memory_order_acquire) ? talk(memory) : Talk::None; }

void install() {
    installed.store(true, std::memory_order_release);
    const char *off = std::getenv("NTR_DIALOGUE_BOX");
    if (off && std::strcmp(off, "0") == 0) return;
    hidden_sprites::add_source([](std::vector<int> &out) {
        if (ours) sprites(memory, out);
    }, [](Ctx *) { update(); });
    if (const char *asked = std::getenv("NTR_INTERFACE_AUDIT"); asked && std::strcmp(asked, "1") == 0) hidden_sprites::set_watcher(audit);
}

void state_loaded() { jumped.store(true); }

void set_on(bool value) { on.store(value, std::memory_order_relaxed); }

bool shown(View &out) {
    std::lock_guard lk(lock);
    // the game drew several pictures without its sprites (a film, another part of the game)
    if (!view_open || frontend::game_frame_count() - view_frame > 8) return false;
    out = view;
    return true;
}

} // namespace game::dialogue_view
