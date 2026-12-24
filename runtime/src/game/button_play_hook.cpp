// The game reads its input twice a frame through its screen manager: one function hands the buttons
// to the screen shown, the next hands it the stylus. Both are called through the manager's table of
// functions, so the runtime can step in before them: the first gives the logic (button_play.cpp) the
// buttons and hides from the game the ones it took; the second, where the game itself acts on a
// stylus, does what the logic asked, with the game's own functions for a kick and a run, and with
// the screen's own handler for a button on the picture.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "button_play_hook.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>

#include "control_words.h"
#include "frontend/frontend.h"
#include "game_memory.h"
#include "kernel/kernel.h"
#include "log.h"
#include "match_ai.h"
#include "match_duel.h"
#include "memory.h"
#include "music_volume.h"
#include "text_speed.h"

namespace game::button_play {
namespace {

constexpr uint32_t kPadDispatch = 0x00C9A0ECu;   // (manager, pressed, held)
constexpr uint32_t kTouchDispatch = 0x00C9A23Cu; // (manager, {u16 x, y, touching, not valid})
// The manager of the events (dialogues, tutorials, films) has a function of its own for the buttons. It
// writes a stylus lifted anywhere as one more button, 0x4000, and some of its pictures ("Get your stylus
// ready!") wait for that one alone.
constexpr uint32_t kEventPad = 0x00CE11BCu, kStylusLifted = 0x4000u;
constexpr uint32_t kKick = 0x00D312D8u;          // (scene, x, y, world x, world z, from the shoot button)
constexpr uint32_t kStartRun = 0x00EED184u;      // (match, player): the action of a run drawn by the stylus
constexpr uint32_t kHeld = 0x00E1E4D0u;          // (placement, x, y): what the stylus does there, first the player it holds
constexpr uint32_t kPlayManager = 0x00F3CCA4u;   // the class of the matches' screen manager
constexpr uint32_t kMatch = 0x08B1E0C0u;         // a pointer to the match
constexpr uint32_t kRoster = 0x08B1E390u;
constexpr uint32_t kCameraX = 0x08B1E3E4u, kCameraZ = 0x08B1E3E8u;
// a dialogue or a fade has the screen: the game's touch handlers do nothing then
constexpr uint32_t kDialogue = 0x08B2BB94u + 0x14u, kFade = 0x08B2A6D8u + 0x14A6u, kSceneBusy = 0x08B48920u;
constexpr uint8_t kActionRun = 0x0A, kActionDribble = 0x19;
constexpr int kPressFrames = 3; // the stylus stays down, as a quick tap does

void write16(uint32_t address, uint16_t v) { std::memcpy(mem::ptr(address), &v, 2); }

GameMemory memory;
Logic logic;
StartSelect start_select;
Action pending;
int press_left = 0, press_x = 0, press_y = 0; // a button of the picture being pressed
std::mutex view_lock;
View view;
std::chrono::steady_clock::time_point view_time;

void publish(View v) {
    std::lock_guard lk(view_lock);
    view = std::move(v);
    view_time = std::chrono::steady_clock::now();
}

// A function of the game, called from inside one of its own: the registers come back as they were.
uint32_t call_game(Ctx *ctx, uint32_t address, std::initializer_list<uint32_t> args) {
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

uint32_t scene_of(uint32_t manager) {
    return memory.u32(manager + (memory.u8(manager + 0x34) ? 0x30 : 0x2C));
}

void start_run(Ctx *ctx, const Action &a) {
    const uint32_t roster = memory.u32(kRoster), list = memory.u32(roster + 8);
    const uint32_t player = memory.u32(list + 4 * uint32_t(a.player)), motion = memory.u32(player + 0x88);
    // The path the stylus draws: up to ten points (+0x34, x and z), the one he runs to (+0x84) and how
    // many there are (+0x85). Here one point, moved ahead of him on every frame. The game leaves the
    // run by itself for a player without a point.
    mem::write32(motion + 0x34, uint32_t(a.world_x));
    mem::write32(motion + 0x38, uint32_t(a.world_z));
    *mem::ptr(motion + 0x84) = 0;
    *mem::ptr(motion + 0x85) = 1;
    const uint8_t action = memory.u8(motion + 0x1C);
    if (action == kActionRun || action == kActionDribble) {
        mem::write32(motion, uint32_t(a.world_x));
        mem::write32(motion + 4, uint32_t(a.world_z));
    } else {
        call_game(ctx, kStartRun, {memory.u32(kMatch), player, 0, 0, 0, 0});
    }
}

// The placement keeps what the stylus holds: +0x0F down, +0x10 our player (-1: none), +0x1C begun, +0x20 where,
// +0x28 what else it could be (0: nothing). Set for one call of its routine, then as with the stylus up.
void move_player(Ctx *ctx, uint32_t scene, const Action &a) {
    const auto hold = [&](bool down) {
        *mem::ptr(scene + 0x0F) = down;
        mem::write32(scene + 0x10, down ? uint32_t(a.player) : ~0u);
        *mem::ptr(scene + 0x1C) = down;
        mem::write32(scene + 0x20, ~0u);
        mem::write32(scene + 0x24, ~0u);
        *mem::ptr(scene + 0x28) = 0;
    };
    if (memory.u8(scene + 0x0F)) return; // the player's own stylus is still down
    hold(true);
    call_game(ctx, kHeld, {scene, uint32_t(a.x) - memory.u32(kCameraX), uint32_t(a.y) - memory.u32(kCameraZ), 0, 0, 0});
    hold(false);
}

void on_pad(Ctx *ctx) {
    const uint32_t manager = ctx->r[0];
    if (!memory.readable(manager, 0x38) || memory.u32(manager) != kPlayManager) {
        logic.reset();
        pending = {};
        press_left = 0;
        publish({});
        return;
    }
    const frontend::Input in = frontend::input();
    Pad pad;
    const bool select = start_select.is_select(in.buttons);
    pad.down = split_select(ctx->r[1], select);
    pad.held = split_select(ctx->r[2], select);
    pad.x = float(in.circle_x) / 156.0f;
    pad.y = -float(in.circle_y) / 156.0f;
    Result r = logic.frame(memory, manager, pad);
    if (select && (r.taken & kSelect)) r.taken |= kStart; // the game's name for it
    ctx->r[1] &= ~r.taken;
    ctx->r[2] = (ctx->r[2] & ~r.taken) | r.given;
    pending = r.action;
    static const bool logged = std::getenv("NTR_BUTTON_LOG") != nullptr;
    if (logged && !r.log.empty()) LOG("buttons: %s", r.log.c_str());
    publish(std::move(r.view));
}

// True: the game's function ran here, with a stylus of ours.
bool on_touch(Ctx *ctx, RecompFn fn) {
    const uint32_t manager = ctx->r[0], touch = ctx->r[1];
    const Action a = pending;
    pending = {};
    if (!memory.readable(manager, 0x38) || memory.u32(manager) != kPlayManager) return false;
    if (memory.u16(touch + 4)) { // the player's own stylus wins
        press_left = 0;
        return false;
    }
    const uint32_t scene = scene_of(manager);
    const bool busy = !scene || memory.u8(kDialogue) || memory.u8(kFade) || memory.u8(kSceneBusy);
    if (a.kind == Action::Press) {
        press_left = kPressFrames;
        press_x = a.x * 4 / 5; // the handlers take the DS's 256 x 192
        press_y = a.y * 4 / 5;
    } else if (!busy && a.kind == Action::Run) {
        start_run(ctx, a);
    } else if (!busy && a.kind == Action::Kick) {
        const int x = (a.world_x >> 12) - int32_t(memory.u32(kCameraX));
        const int z = (a.world_z >> 12) - int32_t(memory.u32(kCameraZ));
        call_game(ctx, kKick, {scene, uint32_t(x), uint32_t(z), uint32_t(a.world_x), uint32_t(a.world_z), 0});
    }
    if (!busy && a.kind == Action::Move) move_player(ctx, scene, a);
    if (press_left > 0) {
        press_left--;
        const uint16_t was[4] = {memory.u16(touch), memory.u16(touch + 2), memory.u16(touch + 4), memory.u16(touch + 6)};
        write16(touch, uint16_t(press_x));
        write16(touch + 2, uint16_t(press_y));
        write16(touch + 4, 1);
        write16(touch + 6, 0);
        fn(ctx);
        for (uint32_t i = 0; i < 4; i++) write16(touch + 2 * i, was[i]);
        return true;
    }
    return false;
}

bool enabled = true; // the matches with the buttons

void write_text(uint32_t manager) {
    const int speed = text_speed::speed.load(std::memory_order_relaxed);
    if (speed == text_speed::kGame || !memory.readable(manager + text_speed::kWindow, 0x3720)) return;
    if (!text_speed::writing(memory.u32(manager + text_speed::kFlags), memory.u8(manager + text_speed::kStep))) return;
    const uint32_t at = manager + text_speed::kCount;
    write16(at, uint16_t(text_speed::count(speed, int16_t(memory.u16(at)))));
}

// The player's controls in the dialogues (control_words.h). The game copies a whole line into the talk
// window, cut in rows and pages, and starts its printer (step 1) before the next frame's buttons: the
// line is replaced there, measured with the game's own function and font.
constexpr uint32_t kWindow = text_speed::kWindow, kText = kWindow + 0x3508u, kTextRoom = 0x200u; // up to the printer's fields
constexpr uint32_t kRowWidth = kWindow + 0x371Eu, kPageRows = kWindow + 0x3720u;
constexpr int kRowMore = 44; // the frame has room for 300 pixels where the field says 256
constexpr uint32_t kLetterWidth = 0x00DDFE18u; // (font, a letter) -> pixels
constexpr uint32_t kFont = 0x08B1E0B0u;        // a pointer to the dialogues' font

void write_controls(Ctx *ctx, uint32_t manager) {
    if (!memory.readable(manager + kWindow, 0x3724) || memory.u8(manager + text_speed::kStep) != 1) return;
    const uint32_t at = manager + kText;
    const char *shown = reinterpret_cast<const char *>(mem::ptr(at));
    const size_t size = size_t(std::find(shown, shown + kTextRoom, char(0)) - shown);
    if (size == 0 || size == kTextRoom) return;
    const uint64_t original = control_words::text_fingerprint({shown, size});
    const control_words::Sentence *ours = control_words::sentence_for(original);
    control_words::Words words;
    if (!ours || !control_words::words(ours->language, words)) return;
    const std::string bytes = control_words::game_bytes(control_words::fill(ours->text, words));
    if (bytes.empty()) return; // a button bound to nothing, a letter the font has not
    const uint32_t font = memory.u32(kFont), stack = ctx->r[13];
    const std::string text = control_words::cut_rows(bytes, int16_t(memory.u16(manager + kRowWidth)) + kRowMore,
                                                     std::max<int>(1, int16_t(memory.u16(manager + kPageRows))), [&](const char *letter) {
        ctx->r[13] = stack - 8; // the letter on the game's stack, for its function to read
        std::memcpy(mem::ptr(ctx->r[13]), letter, 3);
        const uint32_t w = call_game(ctx, kLetterWidth, {font, ctx->r[13], 0, 0, 0, 0});
        ctx->r[13] = stack;
        return int(int32_t(w)) + 1; // the pixel between two letters
    });
    if (text.size() >= kTextRoom) return;
    std::memcpy(mem::ptr(at), text.c_str(), text.size() + 1);
    LOG("controls: a line of dialogue with the player's controls (%016llx)", static_cast<unsigned long long>(original));
}

// The game's functions for match_duel: called below what the running one keeps on its stack.
struct DuelCalls final : match_duel::Calls {
    explicit DuelCalls(Ctx *c) : ctx(c), stack(c->r[13]) { ctx->r[13] -= 0x40; }
    ~DuelCalls() override { ctx->r[13] = stack; }
    DuelCalls(const DuelCalls &) = delete;
    DuelCalls &operator=(const DuelCalls &) = delete;
    uint32_t call(uint32_t address, std::initializer_list<uint32_t> args) override { return call_game(ctx, address, args); }
    uint32_t scratch() override { return stack - 0x40; }
    void write16(uint32_t address, uint16_t v) override { button_play::write16(address, v); }
    Ctx *ctx;
    uint32_t stack;
};

// The match difficulty, once a frame of a match, before the game moves its players.
void play_harder(Ctx *ctx) {
    const uint32_t manager = ctx->r[0];
    const int level = match_ai::level.load(std::memory_order_relaxed);
    if (level == match_ai::kNormal || !memory.readable(manager, 0x38) || memory.u32(manager) != kPlayManager) return;
    for (const match_ai::Write &w : match_ai::frame(memory, manager, level)) {
        if (w.size == 1) *mem::ptr(w.address) = uint8_t(w.value);
        else mem::write32(w.address, w.value);
    }
    static const bool duels = [] { // 0: the game's own choice, to compare
        const char *v = std::getenv("NTR_MATCH_DUELS");
        return !(v && v[0] == '0');
    }();
    if (!duels) return;
    DuelCalls game(ctx);
    const match_duel::Change c = match_duel::frame(memory, game, manager, level);
    static const bool logged = std::getenv("NTR_MATCH_LOG") != nullptr;
    static constexpr const char *kRoles[] = {"attack", "defence", "shot", "save"};
    if (logged && c.made) LOG("match: %s, player %d against %d, command %u -> %u", kRoles[int(c.role)], c.player, c.opponent, c.from, c.to);
}

// A volume for a music that has no voice yet, stored in place of the game's function, which stops the game there.
bool on_volume(Ctx *ctx) {
    const auto writes = music_volume::waiting(memory, ctx->r[0], ctx->r[1]);
    if (writes.empty()) return false;
    for (const match_ai::Write &w : writes) {
        if (w.size == 1) *mem::ptr(w.address) = uint8_t(w.value);
        else mem::write32(w.address, w.value);
    }
    LOG("[sound] volume set before the music had a voice: kept for its start");
    ctx->r[0] = 0;
    return true;
}

bool on_call(Ctx *ctx, uint32_t target, RecompFn fn) {
    if (target == music_volume::kSetVolume) return on_volume(ctx);
    if (target == kPadDispatch) play_harder(ctx);
    if (target == kEventPad) {
        if (enabled && (ctx->r[1] & kA)) ctx->r[1] |= kStylusLifted;
        write_controls(ctx, ctx->r[0]);
        write_text(ctx->r[0]);
        return false;
    }
    if (!enabled) return false;
    if (target == kTouchDispatch) return on_touch(ctx, fn);
    on_pad(ctx);
    return false;
}

// The manager of the events (dialogues), always there once the game's module is; the manager of the screen
// shown, and in the towns the class of its second scene while the field's menu is open.
constexpr uint32_t kEvents = 0x08B2BC0Cu, kEventsClass = 0x00F3CE30u, kDialogueOpen = 0x02u;
constexpr uint32_t kManager = 0x08B48980u, kTownClass = 0x00F3E8A8u, kFieldMenuClass = 0x00F40434u;
std::atomic<bool> installed{false};

} // namespace

bool reading() { // from the window's thread: a value read in the middle of a change is right on the next picture
    if (!installed.load(std::memory_order_acquire)) return false;
    if (shown().choice) return true;
    if (!memory.readable(kEvents, 0x2700) || memory.u32(kEvents) != kEventsClass) return false;
    if (memory.u32(kEvents + text_speed::kFlags) & kDialogueOpen) return true;
    const uint32_t manager = memory.readable(kManager, 4) ? memory.u32(kManager) : 0;
    if (!manager || !memory.readable(manager, 0x34) || memory.u32(manager) != kTownClass) return false;
    const uint32_t scene = memory.u32(manager + 0x30);
    return scene && memory.readable(scene, 4) && memory.u32(scene) == kFieldMenuClass;
}

void install() {
    installed.store(true, std::memory_order_release);
    const char *off = std::getenv("NTR_BUTTON_PLAY");
    enabled = !(off && std::strcmp(off, "0") == 0);
    kernel::add_call_hook({kPadDispatch, kTouchDispatch, kEventPad, music_volume::kSetVolume}, on_call);
}

View shown() {
    std::lock_guard lk(view_lock);
    // the game no longer reads its input (a menu of ours is open, a loading): nothing to show
    if (std::chrono::steady_clock::now() - view_time > std::chrono::milliseconds(400)) return {};
    return view;
}

} // namespace game::button_play
