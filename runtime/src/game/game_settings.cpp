// The game's own settings (game_settings.h): two bytes and two words of its save data, and the routines its screen calls,
// which it also calls after a save is loaded and, at their most, on its title.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game_settings.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>

#include "native_page.h"
#include "roster.h"
#include "sound_levels.h"

namespace game::game_settings {
namespace {

using native::kModule;
using native::memory;

constexpr uint32_t kFrame = kModule + 0x2F0ECu; // (the screens' manager, pressed, held): once a frame, everywhere
constexpr uint32_t kHeadphones = 0x08B415EEu, kWalk = kHeadphones + 1, kMusic = kHeadphones + 2, kEffects = kHeadphones + 4;
constexpr uint32_t kSoundFor = 0x00152408u; // (2 the speakers, 7 headphones)
constexpr uint32_t kSoundPlayer = 0x08B269CCu, kSetMusic = kModule + 0x17F464u, kSetEffects = kModule + 0x177EDCu; // (it, how loud)
// The sound player's own levels, as it was last told.
constexpr uint32_t kPlayerMusic = kSoundPlayer + 0x3BA, kPlayerEffects = kSoundPlayer + 0x3BC;
// Its one stream: the name of its file, whether it plays, its number, how long its start takes, and what is asked of it.
constexpr uint32_t kPlayerMaster = kSoundPlayer + 0x3B8, kPlayerFade = kSoundPlayer + 0x3BE, kTellAll = kModule + 0x17F474u; // (it, the fade)
constexpr uint32_t kStreamName = kSoundPlayer + 0x108, kStreamPlays = kSoundPlayer + 0x16E, kStream = kSoundPlayer + 0x170, kStreamStart = kStream + 4;
constexpr uint32_t kAsks = kSoundPlayer + 0x54, kAsksLoud = kAsks + 0xC, kAskStream = 0x001532F8u, kStartStream = 0x0014E624u; // (number, kAsks)
constexpr uint32_t kAskStreamAt = kModule + 0x1A34, kStartStreamAt = kModule + 0xF7C; // where the module has the two
// The screen shown, by its manager; the game's own of these settings has a copy of them, and writes it as it closes.
constexpr uint32_t kScreens = 0x08B48980u, kShown = 0x2C, kItsClass = 0x00F3FE04u;

// That screen opens (it). It reads the sound player's levels, and takes one that is not of the five steps for the lowest.
constexpr uint32_t kItsOpening = kModule + 0x1E46B8u;

// The stereo was changed and the game was not told yet; the value is in its memory at once, for a quick save made next.
std::atomic<bool> g_stereo{false};

// The levels: the window's thread sets them, the game's applies them and says what its own screen made of them.
std::mutex g_lock;
Levels g_levels;
bool g_from_save = false, g_changed = false;
int g_screen_left = 0; // frames since the game's own screen closed: what it wrote is the player's choice
constexpr int kScreenWrites = 30;

bool its_screen() {
    const uint32_t screens = memory.readable(kScreens, 4) ? memory.u32(kScreens) : 0;
    const uint32_t shown = screens && memory.readable(screens + kShown, 4) ? memory.u32(screens + kShown) : 0;
    return shown && memory.readable(shown, 4) && memory.u32(shown) == kItsClass;
}

bool in_game() { return !roster::entries(memory).empty(); } // else no team: the title's screens

// One level: the game is told of it whenever it holds another, after a save or a state is loaded too.
void apply(const native::Game &game, int percent, bool saved, uint32_t save, uint32_t player, uint32_t set) {
    if (saved && memory.u16(save) != sound_levels::kept(percent)) native::write16(save, sound_levels::kept(percent));
    const uint16_t loud = sound_levels::told(percent), now = memory.u16(player);
    // On its title the player may not be ready: it is once the game put it at its most.
    if (now != loud && (saved || now == sound_levels::kSteps[4])) game(set, {kSoundPlayer, loud});
}

bool is_voice() {
    return sound_levels::voice({reinterpret_cast<const char *>(mem::ptr(kStreamName)), 2});
}

// The game plays its voices at the music's level; the two DS games' are with the effects, and so are these.
bool stream_asked(Ctx *ctx, uint32_t at, RecompFn) {
    if (ctx->r[1] == kAsks && is_voice())
        mem::write32(kAsksLoud, sound_levels::asked(memory.u16(kPlayerEffects), memory.u16(kPlayerMaster), memory.u16(kPlayerFade),
                                                    at == memory.u32(kStartStreamAt) ? memory.u16(kStreamStart) : 1000));
    return false;
}

void levels_frame(const native::Game &game) {
    if (!memory.readable(kPlayerMusic, 4)) return;
    const bool saved = in_game(), trying = its_screen(); // it tries them by itself
    struct Kind {
        int Levels::*level;
        uint32_t save, player, set;
    };
    static constexpr Kind kKinds[] = {{&Levels::music, kMusic, kPlayerMusic, kSetMusic}, {&Levels::effects, kEffects, kPlayerEffects, kSetEffects}};
    Levels levels;
    bool waits = false;
    {
        const std::lock_guard lock(g_lock);
        if (trying) return void(g_screen_left = kScreenWrites);
        for (const Kind &k : kKinds) {
            if (!saved) break;
            int &ours = g_levels.*k.level;
            const uint16_t theirs = memory.u16(k.save);
            // A save just loaded is the one the game told its sound player of.
            const bool first = g_from_save && ours == 100, loaded = memory.u16(k.player) == theirs;
            waits |= first && !loaded;
            if ((g_screen_left > 0 || (first && loaded)) && sound_levels::kept(ours) != theirs) ours = sound_levels::percent(theirs), g_changed = true;
        }
        if (g_screen_left > 0) g_screen_left--;
        // Done once, for levels that are not the usual ones: a new game or a save at its most says nothing of them.
        if (saved && g_from_save && !waits && (g_levels.music != 100 || g_levels.effects != 100)) g_from_save = false, g_changed = true;
        levels = g_levels;
    }
    if (waits) return;
    const uint16_t effects = memory.u16(kPlayerEffects);
    for (const Kind &k : kKinds) apply(game, levels.*k.level, saved, k.save, k.player, k.set);
    // The game tells its sequences and its stream of the music's level alone: a voice being said follows too.
    if (memory.u16(kPlayerEffects) != effects && (memory.u16(kStreamPlays) & 2) && is_voice()) game(kTellAll, {kSoundPlayer, memory.u16(kPlayerFade)});
}

bool opening(Ctx *, uint32_t, RecompFn) {
    const std::lock_guard lock(g_lock);
    native::write16(kPlayerMusic, sound_levels::kept(g_levels.music));
    native::write16(kPlayerEffects, sound_levels::kept(g_levels.effects));
    return false; // it then tells the sound player of them by itself
}

bool frame(Ctx *ctx, uint32_t, RecompFn) {
    // The two are in one place in the English, French and German cartridges; the others may have them elsewhere.
    static const bool found = [] {
        for (auto [at, known] : {std::pair{kStartStreamAt, kStartStream}, {kAskStreamAt, kAskStream}})
            if (const uint32_t here = memory.u32(at); here != known) kernel::add_call_hook({here}, stream_asked);
        return true;
    }();
    (void)found;
    const native::Game game{ctx};
    if (g_stereo.exchange(false)) game(kSoundFor, {memory.u8(kHeadphones) & 1 ? 7u : 2u});
    levels_frame(game);
    return false;
}

} // namespace

void install() {
    kernel::add_call_hook({kFrame}, frame);
    kernel::add_call_hook({kItsOpening}, opening);
    kernel::add_call_hook({kStartStream, kAskStream}, stream_asked);
}

GameSettings now() {
    if (!in_game() || its_screen()) return {};
    return {true, (memory.u8(kHeadphones) & 1) != 0, (memory.u8(kWalk) & 1) != 0};
}

bool own_screen() { return its_screen(); }

void change(const GameSettings &wanted) {
    const GameSettings was = now();
    if (!was.known) return;
    native::write8(kWalk, wanted.b_walks);
    native::write8(kHeadphones, wanted.headphones);
    if (wanted.headphones != was.headphones) g_stereo = true;
}

void state_loaded() {
    g_stereo = true; // one made between a change and the next frame
    const std::lock_guard lock(g_lock);
    g_screen_left = 0;
}

void set_levels(const Levels &wanted, bool from_save) {
    const std::lock_guard lock(g_lock);
    g_levels = {std::clamp(wanted.music, 0, 100), std::clamp(wanted.effects, 0, 100)};
    g_from_save = from_save;
    g_screen_left = 0;
}

bool levels_changed(Levels &now) {
    const std::lock_guard lock(g_lock);
    if (!g_changed) return false;
    g_changed = false;
    now = g_levels;
    return true;
}

} // namespace game::game_settings
