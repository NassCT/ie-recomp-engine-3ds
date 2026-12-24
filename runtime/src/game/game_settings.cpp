// The game's own settings (game_settings.h): two bytes and two words of its save data, and the routines its screen calls,
// which it also calls after a save is loaded.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game_settings.h"

#include <algorithm>
#include <atomic>
#include <iterator>

#include "native_page.h"
#include "roster.h"

namespace game::game_settings {
namespace {

using native::kModule;
using native::memory;

constexpr uint32_t kFrame = kModule + 0x2F0ECu; // (the screens' manager, pressed, held): once a frame, everywhere
constexpr uint32_t kHeadphones = 0x08B415EEu, kWalk = kHeadphones + 1, kMusic = kHeadphones + 2, kEffects = kHeadphones + 4;
constexpr uint32_t kSoundFor = 0x00152408u; // (2 the speakers, 7 headphones)
constexpr uint32_t kSoundPlayer = 0x08B269CCu, kSetMusic = kModule + 0x17F464u, kSetEffects = kModule + 0x177EDCu; // (it, how loud)
constexpr uint16_t kLoud[] = {0, 0x1F, 0x3F, 0x5F, 0x7F}; // the five steps of the game's screen
static_assert(std::size(kLoud) == GameSettings::kMostVolume + 1);

// The sound player's own levels, as it was last told.
constexpr uint32_t kPlayerMusic = kSoundPlayer + 0x3BA, kPlayerEffects = kSoundPlayer + 0x3BC;
// The screen shown, by its manager; the game's own of these settings has a copy of them, and writes it as it closes.
constexpr uint32_t kScreens = 0x08B48980u, kShown = 0x2C, kItsClass = 0x00F3FE04u;

// What was changed and the game was not told yet; the values are in its memory at once, for a quick save made next.
std::atomic<bool> g_levels{false}, g_stereo{false};

int step(uint32_t at) {
    const uint16_t loud = memory.u16(at);
    return int(std::min(std::ranges::lower_bound(kLoud, loud), std::end(kLoud) - 1) - std::begin(kLoud));
}

bool its_screen() {
    const uint32_t screens = memory.readable(kScreens, 4) ? memory.u32(kScreens) : 0;
    const uint32_t shown = screens && memory.readable(screens + kShown, 4) ? memory.u32(screens + kShown) : 0;
    return shown && memory.readable(shown, 4) && memory.u32(shown) == kItsClass;
}

bool frame(Ctx *ctx, uint32_t, RecompFn) {
    if (!g_levels.load(std::memory_order_relaxed) && !g_stereo.load(std::memory_order_relaxed)) return false;
    const native::Game game{ctx};
    if (g_stereo.exchange(false)) game(kSoundFor, {memory.u8(kHeadphones) & 1 ? 7u : 2u});
    if (g_levels.exchange(false)) {
        if (memory.u16(kPlayerMusic) != memory.u16(kMusic)) game(kSetMusic, {kSoundPlayer, memory.u16(kMusic)});
        if (memory.u16(kPlayerEffects) != memory.u16(kEffects)) game(kSetEffects, {kSoundPlayer, memory.u16(kEffects)});
    }
    return false;
}

} // namespace

void install() { kernel::add_call_hook({kFrame}, frame); }

GameSettings now() {
    if (roster::entries(memory).empty() || its_screen()) return {}; // no team: the title's screens
    return {true, (memory.u8(kHeadphones) & 1) != 0, (memory.u8(kWalk) & 1) != 0, step(kMusic), step(kEffects)};
}

void change(const GameSettings &wanted) {
    const GameSettings was = now();
    if (!was.known) return;
    const auto loud = [](int level) { return kLoud[std::clamp(level, 0, GameSettings::kMostVolume)]; };
    native::write8(kWalk, wanted.b_walks);
    native::write8(kHeadphones, wanted.headphones);
    if (wanted.music != was.music) native::write16(kMusic, loud(wanted.music));
    if (wanted.effects != was.effects) native::write16(kEffects, loud(wanted.effects));
    if (wanted.headphones != was.headphones) g_stereo = true;
    g_levels = true;
}

void state_loaded() { g_levels = g_stereo = true; } // one made between a change and the next frame

} // namespace game::game_settings
