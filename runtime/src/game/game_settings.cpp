// The game's own settings (game_settings.h): two bytes and two words of its save data, and the routines its screen calls,
// which it also calls after a save is loaded.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game_settings.h"

#include <algorithm>
#include <iterator>
#include <mutex>
#include <optional>
#include <utility>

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

std::mutex g_lock;
std::optional<GameSettings> g_wanted;

int step(uint32_t at) {
    const uint16_t loud = memory.u16(at);
    return int(std::min(std::ranges::lower_bound(kLoud, loud), std::end(kLoud) - 1) - std::begin(kLoud));
}

GameSettings read() {
    if (roster::entries(memory).empty()) return {}; // no team: the title's screens
    return {true, (memory.u8(kHeadphones) & 1) != 0, (memory.u8(kWalk) & 1) != 0, step(kMusic), step(kEffects)};
}

bool frame(Ctx *ctx, uint32_t, RecompFn) {
    std::optional<GameSettings> wanted;
    {
        std::lock_guard lk(g_lock);
        wanted = std::exchange(g_wanted, std::nullopt);
    }
    if (!wanted) return false;
    const GameSettings was = read();
    if (!was.known) return false;
    const native::Game game{ctx};
    if (wanted->headphones != was.headphones) game(kSoundFor, {wanted->headphones ? 7u : 2u});
    native::write8(kHeadphones, wanted->headphones);
    native::write8(kWalk, wanted->b_walks);
    const auto volume = [&](uint32_t at, int before, int now, uint32_t set) {
        if (now == before) return;
        native::write16(at, kLoud[now]);
        game(set, {kSoundPlayer, kLoud[now]});
    };
    volume(kMusic, was.music, wanted->music, kSetMusic);
    volume(kEffects, was.effects, wanted->effects, kSetEffects);
    return false;
}

} // namespace

void install() { kernel::add_call_hook({kFrame}, frame); }

GameSettings now() {
    std::lock_guard lk(g_lock);
    return g_wanted ? *g_wanted : read();
}

void change(const GameSettings &wanted) {
    GameSettings asked = wanted;
    asked.music = std::clamp(asked.music, 0, GameSettings::kMostVolume);
    asked.effects = std::clamp(asked.effects, 0, GameSettings::kMostVolume);
    std::lock_guard lk(g_lock);
    g_wanted = asked;
}

void state_loaded() {
    std::lock_guard lk(g_lock);
    g_wanted.reset();
}

} // namespace game::game_settings
