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
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <utility>

#include "call_game.h"
#include "cartridge_names.h"
#include "control_words.h"
#include "frontend/frontend.h"
#include "frontend/goal_replay.h"
#include "frontend/ie3_match_memory.h"
#include "game_memory.h"
#include "goal_hold.h"
#include "ground_marks_hook.h"
#include "kernel/kernel.h"
#include "log.h"
#include "match_ai.h"
#include "match_duel.h"
#include "match_hide.h"
#include "match_view.h"
#include "memory.h"
#include "music_volume.h"
#include "portrait.h"
#include "roster.h"
#include "savestate.h"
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
constexpr uint32_t kForgetRun = 0x00DF6738u;     // (player): his drawn run
constexpr uint32_t kInField = 0x00EF3FC4u;       // (match, player, x, z, to x, to z): the nearest place he may run to
// Open play asks its scene for "something of yours is on" (a dialogue) before each part of a frame of the match
// (0x00D2B8F0, 0x00D2BEBC, 0x00D35E38), and lets it wait: the same answer holds it while L gives the orders.
constexpr uint32_t kSceneWaits = 0x00DE26B8u, kPlayScene = 0x00F3DEF8u;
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

// The same for match_view.h, with room on the game's stack for what a function writes.
class GuestCalls final : public match_view::Calls {
public:
    explicit GuestCalls(Ctx *ctx) : ctx_(ctx), stack_(ctx->r[13]) { ctx_->r[13] = (stack_ & ~7u) - kRoom; }
    ~GuestCalls() override { ctx_->r[13] = stack_; }
    GuestCalls(const GuestCalls &) = delete;
    GuestCalls &operator=(const GuestCalls &) = delete;
    uint32_t call(uint32_t address, std::initializer_list<uint32_t> args) override {
        return call_game(ctx_, address, args.begin(), args.size());
    }
    uint32_t scratch() override { return (stack_ & ~7u) - kRoom; }

private:
    static constexpr uint32_t kRoom = 64;
    Ctx *ctx_;
    uint32_t stack_;
};

// The match for our own display (match_view.h), while it is on.
match_view::Match shown_match; // under view_lock, as the next two
int shown_line = 0;
std::chrono::steady_clock::time_point match_time;
match_view::Chooser chooser;
match_view::LineUps line_ups;
match_view::Rewards rewards;
std::array<match_view::Player, match_view::kPlayers> met; // as last seen: the rivals who scored have left by the page of the victory
uint32_t loads_before = 0; // savestate::loads()
goal_hold::Hold score_known; // the score without a goal whose film has not shown it yet
uint32_t score_loads = 0;    // savestate::loads(), for it
constexpr uint32_t kGoals = 0x08B40AE8u; // the live score, a byte for each team
int clicked_before = 0; // Input::command, the last frame
frontend::MatchRumble rumble{frontend::ie3_match::kShotRange};
uint32_t rumble_loads = 0;      // savestate::loads(), for it
goal_hold::Hold rumble_score;   // the score the player knows, with or without the buttons
frontend::RumblePulse rumbling; // under view_lock: for the window to take

// The vibrations of this frame of a match, whoever plays it with what.
void feel_match(uint32_t manager) {
    if (frontend::goal_replay::active()) return;
    if (!rumble_wanted.load(std::memory_order_relaxed) || !memory.readable(manager, 0x38) || memory.u32(manager) != kPlayManager) {
        rumble.reset(), rumble_score.reset();
        return;
    }
    const uint32_t loads = savestate::loads();
    const bool jumped = loads != rumble_loads;
    if (jumped) rumble.reset(), rumble_loads = loads;
    frontend::MatchSample s;
    if (!memory.readable(kGoals, 2) || !frontend::ie3_match::read_sample(memory, s)) return;
    s.goals[0] = memory.u8(kGoals), s.goals[1] = memory.u8(kGoals + 1);
    const match_view::FilmSprites film = match_view::film_sprites(memory, manager);
    rumble_score.frame(s.goals, film.running, film.goal(), jumped);
    uint32_t main_vt = 0, sub_vt = 0;
    frontend::ie3_match::play_scenes(memory, main_vt, sub_vt);
    const frontend::RumblePulse pulse = rumble.frame(s, sub_vt == frontend::ie3_match::kVtSubPlayDuel, rumble_score.shown);
    if (!pulse) return;
    std::lock_guard lk(view_lock);
    if (pulse.rank >= rumbling.rank) rumbling = pulse;
}

bool faces_made = false; // for this match; let go after it

// The portraits of who is on the field, those of a choice first. Making one takes a moment: one a frame, then it is kept.
void add_faces(match_view::Match &match) {
    const uint32_t roster = match.on && memory.readable(kRoster, 4) ? memory.u32(kRoster) : 0;
    const uint32_t list = roster && memory.readable(roster, 0x1C) ? memory.u32(roster + 8) : 0;
    if (!list || !memory.readable(list, 4 * match_view::kPlayers)) return;
    const roster::Shirt worn[2] = {roster::shirt(memory, 0), roster::shirt(memory, 1)};
    bool made = false;
    const auto add = [&](int id, bool named = true) {
        if (id < 0 || id >= match_view::kPlayers || !(match.player[id].on || named) || match.player[id].face) return;
        const auto who = roster::person(memory, memory.u32(list + 4 * uint32_t(id)));
        Portrait p;
        if (who) made |= portrait(memory, *who, worn[id < match_view::kPlayers / 2 ? 0 : 1], !made, p);
        match.player[id].face_id = p.id, match.player[id].face = p.picture;
    };
    add(match.choice.us), add(match.choice.them), add(match.celebration.player);
    for (const auto &r : match.rivals) add(r.player);
    for (const auto &c : match.changes) add(c.out), add(c.in);
    for (const auto &one : match.reward.team) add(one.player);
    for (const auto &team : match.figures)
        for (const auto &goal : team.goals) add(goal.player);
    for (int id = 0; id < match_view::kPlayers; id++) add(id, false);
    faces_made |= made;
}

void publish_match(match_view::Match v, int line) {
    std::lock_guard lk(view_lock);
    shown_match = std::move(v);
    shown_line = line;
    match_time = std::chrono::steady_clock::now();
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

// One more place of the run the stylus draws, as the game's own handler adds it (0x00E06828): ten at most, inside the
// field, never the last one twice. The game draws the arrow.
void draw_run(Ctx *ctx, const Action &a) {
    const uint32_t roster = memory.u32(kRoster), list = memory.u32(roster + 8), match = memory.u32(kMatch);
    const uint32_t player = memory.u32(list + 4 * uint32_t(a.player));
    if (a.first) {
        call_game(ctx, kForgetRun, {player, 0, 0, 0, 0, 0});
        return;
    }
    const uint32_t motion = memory.u32(player + 0x88), count = memory.u8(motion + 0x85);
    if (count >= 10) return;
    GuestCalls game(ctx); // room for the place
    const uint32_t at = game.scratch();
    mem::write32(at, uint32_t(a.world_x));
    mem::write32(at + 4, uint32_t(a.world_z));
    game.call(kInField, {match, player, uint32_t(a.world_x), uint32_t(a.world_z), at, at + 4});
    const uint32_t x = memory.u32(at), z = memory.u32(at + 4), place = motion + 0x34 + 8 * count;
    if (count && memory.u32(place - 8) == x && memory.u32(place - 4) == z) return;
    mem::write32(place, x);
    mem::write32(place + 4, z);
    *mem::ptr(motion + 0x85) = uint8_t(count + 1);
    game.call(kStartRun, {match, player});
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

// NTR_MATCH_LOG=1: every choice the game waits for, with what it answered about each command.
void log_match(const match_view::Match &v) {
    static const bool on = std::getenv("NTR_MATCH_LOG") != nullptr;
    static uint32_t last = 0;
    if (!on) return;
    uint32_t key = 0;
    for (const auto &c : v.choice.commands) key = key * 1000003u + uint32_t(c.id * 16 + int(c.refusal)) + uint32_t(v.choice.us + 1) * 977u;
    if (key == last) return;
    last = key;
    if (!v.choice.waiting) return;
    const auto who = [&](int id) { return id >= 0 && id < match_view::kPlayers ? v.player[id].name : std::string("nobody"); };
    LOG("match: %02d:%02d %d-%d face %d%s, %s against %s, form %d-%d", v.seconds / 60, v.seconds % 60, v.score[0], v.score[1],
        int(v.choice.face), v.choice.defending ? " (defending)" : "", who(v.choice.us).c_str(), who(v.choice.them).c_str(), v.choice.form[0],
        v.choice.form[1]);
    for (const auto &c : v.choice.commands)
        LOG("match:   %d: %d %s kind %d element %d cost %d stage %d%c refusal %d", c.place, c.id, cartridge_names::command(c.id).c_str(),
            c.kind, c.element, c.cost, c.stage, c.series ? c.series : ' ', int(c.refusal));
}

// Nothing of a match is ours any more: none is played, or the buttons were given back to the game.
void let_go() {
    logic.reset();
    pending = {};
    press_left = 0;
    publish({});
    film_running.store(false, std::memory_order_relaxed), goal_announced.store(false, std::memory_order_relaxed);
    score_known.reset(), goal_held.store(false, std::memory_order_relaxed), score_told.store(0, std::memory_order_relaxed);
    if (faces_made) forget_portraits(), faces_made = false;
    line_ups = {}, rewards = {}, met = {};
    if (native_match.load(std::memory_order_relaxed)) publish_match({}, 0), match_hide::waiting(false), match_hide::placing(false, false), match_hide::announcing(false, false);
}

void on_pad(Ctx *ctx) {
    const uint32_t manager = ctx->r[0];
    if (!memory.readable(manager, 0x38) || memory.u32(manager) != kPlayManager) {
        let_go();
        return;
    }
    const frontend::Input in = frontend::input();
    Pad pad;
    const bool select = start_select.is_select(in.buttons);
    pad.down = split_select(ctx->r[1], select);
    pad.held = split_select(ctx->r[2], select);
    pad.x = float(in.circle_x) / 156.0f;
    pad.y = -float(in.circle_y) / 156.0f;
    static uint32_t loads_met = 0;
    if (const uint32_t loads = savestate::loads(); loads != loads_met) logic.reset(), loads_met = loads; // the orders of before
    logic.second_way = second_way.load(std::memory_order_relaxed);
    Result r = logic.frame(memory, manager, pad);
    const int clicked = in.command != clicked_before ? int(in.command) - 1 : -1;
    clicked_before = in.command;
    const match_view::FilmSprites film = match_view::film_sprites(memory, manager);
    film_running.store(film.running, std::memory_order_relaxed);
    goal_announced.store(film.goal(), std::memory_order_relaxed);
    if (memory.readable(kGoals, 2)) {
        const int real[2] = {memory.u8(kGoals), memory.u8(kGoals + 1)};
        const uint32_t loads = savestate::loads();
        const bool before = score_known.held();
        score_known.frame(real, film.running, film.goal(), loads != score_loads);
        score_loads = loads;
        if (score_known.held() != before) LOG("[match] %d - %d %s", real[0], real[1], before ? "shown" : "decided, its film first");
        goal_held.store(score_known.held(), std::memory_order_relaxed);
        score_told.store(1 + score_known.shown[0] * 256 + score_known.shown[1], std::memory_order_relaxed);
    }
    if (native_match.load(std::memory_order_relaxed)) {
        GuestCalls game(ctx);
        match_view::Match match = match_view::read(memory, game, manager);
        if (score_known.held()) match.score[0] = score_known.shown[0], match.score[1] = score_known.shown[1];
        // not asked of the drawing itself: a recording plays the same without a window, and in a goal's replay
        const bool ours = !field_elsewhere.load(std::memory_order_relaxed);
        const auto choice = ours ? chooser.frame(match, pad, clicked) : match_view::Chooser::Result{};
        if (!ours) chooser = {};
        if (choice.taken) { // ours, instead of the frame around the game's own buttons
            r.taken = choice.taken, r.action = {}, r.log.clear();
            r.view.choice = false;
            r.view.hints.clear();
        }
        if (choice.take >= 0) {
            Area button;
            if (match.choice.face != match_view::Face::Block) r.action.kind = Action::Command, r.action.place = choice.take;
            else if (match_view::button_of(memory, choice.take, button)) r.action.kind = Action::Press, r.action.x = button.cx(), r.action.y = button.cy();
            r.log = "command " + std::to_string(choice.take) + (r.action.kind == Action::Press ? ", its button" : " of the list");
        }
        if (const uint32_t loads = savestate::loads(); loads != loads_before) loads_before = loads, line_ups = {}, rewards = {}, met = {};
        line_ups.frame(match);
        rewards.frame(memory, manager, match);
        for (auto &item : match.reward.items) {
            item.name = roster::item_name(uint32_t(item.id));
            if (const auto known = roster::item(memory, uint32_t(item.id))) item.kind = known->kind;
        }
        using match_view::Stage;
        const bool placing = match.on && (match.stage == Stage::Change || match.stage == Stage::Challenge || match.stage == Stage::Placement || match.stage == Stage::TimeOut);
        const bool replay = match.on && match.stage == Stage::Replay;
        match_hide::placing(placing, replay);
        match_hide::announcing(match.on && match.notice != match_view::Notice::None, match.mini);
        if (ours && (placing || replay) && r.view.choice)
            for (const Area &b : match.buttons)
                if (b.id == r.view.area.id) match.button = b.id, r.view.choice = false; // ours shows it, not the frame
        if (ours && placing && r.view.tap) match.tap = true, r.view.hints.clear(); // our button says it
        log_match(match);
        add_faces(match);
        for (size_t i = size_t(match_view::kPlayers) / 2; i < met.size(); i++) {
            match_view::Player &one = match.player[i];
            if (match.stage != Stage::Reward) {
                if (!one.name.empty()) met[i] = one; // a frame with nothing to read keeps them
            }
            else if (one.name.empty()) one = met[i];
        }
        match_hide::waiting(match.choice.waiting && !match.choice.commands.empty());
        publish_match(std::move(match), chooser.line());
    }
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
    } else if (!busy && a.kind == Action::Path) {
        draw_run(ctx, a);
    } else if (!busy && a.kind == Action::Kick) {
        const int x = (a.world_x >> 12) - int32_t(memory.u32(kCameraX));
        const int z = (a.world_z >> 12) - int32_t(memory.u32(kCameraZ));
        call_game(ctx, kKick, {scene, uint32_t(x), uint32_t(z), uint32_t(a.world_x), uint32_t(a.world_z), 0});
    }
    if (!busy && a.kind == Action::Move) move_player(ctx, scene, a);
    if (!busy && a.kind == Action::Command) {
        GuestCalls game(ctx);
        match_view::take_command(memory, game, manager, a.place);
    }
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

void write_text(uint32_t manager) {
    const int speed = text_speed::speed.load(std::memory_order_relaxed);
    if (speed == text_speed::kGame || !memory.readable(manager + text_speed::kWindow, 0x3720)) return;
    if (!text_speed::writing(memory.u32(manager + text_speed::kFlags), memory.u8(manager + text_speed::kStep))) return;
    const uint32_t at = manager + text_speed::kCount;
    write16(at, uint16_t(text_speed::count(speed, int16_t(memory.u16(at)), int16_t(memory.u16(manager + text_speed::kLetters)))));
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
    if (!memory.readable(manager, 0x38) || memory.u32(manager) != kPlayManager) return;
    static match_ai::Given given;
    match_legend::Field field;
    for (const match_ai::Write &w : match_ai::frame(memory, manager, level, given, &field)) {
        if (w.size == 1) *mem::ptr(w.address) = uint8_t(w.value);
        else mem::write32(w.address, w.value);
    }
    if (level == match_ai::kNormal) return;
    static const bool duels = [] { // 0: the game's own choice, to compare
        const char *v = std::getenv("NTR_MATCH_DUELS");
        return !(v && v[0] == '0');
    }();
    DuelCalls game(ctx);
    const match_duel::Change c = duels ? match_duel::frame(memory, game, manager, level) : match_duel::Change{};
    static const bool logged = std::getenv("NTR_MATCH_LOG") != nullptr;
    float chance = 0;
    static const bool holder = [] { // 1: the rival with the ball too; measured no better than the game's own choice
        const char *v = std::getenv("NTR_MATCH_HOLDER");
        return v && v[0] == '1';
    }();
    const match_legend::Move move = holder ? match_duel::holder(memory, game, field, chance) : match_legend::Move{};
    if (logged && move.kind >= match_legend::Move::Pass)
        LOG("match: %d %s to %d, chance of a goal %.2f", field.holder, move.kind == match_legend::Move::Pass ? "passes" : "shoots", move.to, double(chance));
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

bool hold_match(Ctx *ctx) {
    if (!logic.stopped() || !playing() || memory.u32(ctx->r[0]) != kPlayScene) return false;
    ctx->r[0] = 1;
    return true;
}

bool on_call(Ctx *ctx, uint32_t target, RecompFn fn) {
    if (target == music_volume::kSetVolume) return on_volume(ctx);
    if (target == kSceneWaits) return hold_match(ctx);
    if (target == kPadDispatch) play_harder(ctx), ground::frame(memory, ctx->r[0]);
    if (target == kEventPad) {
        if (playing() && (ctx->r[1] & kA)) ctx->r[1] |= kStylusLifted;
        write_controls(ctx, ctx->r[0]);
        write_text(ctx->r[0]);
        return false;
    }
    static bool was_playing = false;
    if (target == kPadDispatch) feel_match(ctx->r[0]);
    if (!playing()) {
        if (was_playing) let_go();
        was_playing = false;
        return false;
    }
    was_playing = true;
    if (target == kTouchDispatch) return on_touch(ctx, fn);
    on_pad(ctx);
    return false;
}

// The manager of the events (dialogues), always there once the game's module is; the manager of the screen
// shown, and in the towns the class of its second scene while the field's menu is open.
constexpr uint32_t kEvents = 0x08B2BC0Cu, kEventsClass = 0x00F3CE30u, kDialogueOpen = 0x02u;
constexpr uint32_t kManager = 0x08B48980u, kPlayClass = 0x00F3CCA4u, kTownClass = 0x00F3E8A8u, kFieldMenuClass = 0x00F40434u;
std::atomic<bool> installed{false};

} // namespace

bool playing() {
    static const char *const forced = std::getenv("NTR_BUTTON_PLAY");
    return forced && *forced ? std::strcmp(forced, "0") != 0 : wanted.load(std::memory_order_relaxed);
}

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

bool in_match() {
    if (!installed.load(std::memory_order_acquire) || !memory.readable(kManager, 4)) return false;
    const uint32_t manager = memory.u32(kManager);
    return manager && memory.readable(manager, 4) && memory.u32(manager) == kPlayClass;
}

void install() {
    installed.store(true, std::memory_order_release);
    kernel::add_call_hook({kPadDispatch, kTouchDispatch, kEventPad, kSceneWaits, music_volume::kSetVolume}, on_call);
}

frontend::RumblePulse take_rumble() {
    std::lock_guard lk(view_lock);
    return std::exchange(rumbling, {});
}

match_view::Match match_shown(int &line) {
    std::lock_guard lk(view_lock);
    if (std::chrono::steady_clock::now() - match_time > std::chrono::milliseconds(400)) return {};
    line = shown_line;
    return shown_match;
}


View shown() {
    std::lock_guard lk(view_lock);
    // the game no longer reads its input (a menu of ours is open, a loading): nothing to show
    if (std::chrono::steady_clock::now() - view_time > std::chrono::milliseconds(400)) return {};
    return view;
}

} // namespace game::button_play
