#pragma once
// The speedrun timer and the match statistics during play (roadmap 7.6; the DS engine's
// speedrun_game.cpp, docs/features/SPEEDRUN-STATS.md there): what IE3's memory says, fed to
// speedrun::Timer (speedrun.h) and MatchStatsTracker (match_stats.h). Solo only.
//
// Ie3Run is the pure part (unit tests): the game's state as ie3_save::parse_memory_window reads it
// (scene, live chapter, story step, the live score of an 11v11 match, the rival's name), the game
// clock, the 3DS buttons held. The functions below it run it on the game: sdl.cpp calls them.
//
// - The run starts when the player leaves the title screen for the story (a new game, or Continue
//   when no run goes; Continue after a lost match goes on with the run), with L + R + Select held
//   one second, or with "New run" in the pause menu's Speedrun page.
// - Splits come by themselves: each story match won (11 against 11, the live score when the match
//   scene ends; the 4v4 battles of the field are not milestones), each new chapter (the live
//   chapter), and the end of the story (the credits, or a chapter past 10): the run ends there.
// - In-game time: the game's own clock (the kernel's ticks), in 3DS frames; the pause menu stops the
//   game, so its time is not counted, nor is a goal replay's.
// - Rewind, fast forward, savestate loads and memory pokes mark the run assisted for good.
// - The statistics follow the game back in time (rewind, a state loaded): they are the ones of that
//   moment again. A state loaded out of a match leaves the match, with no card.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>

#include "ie3_save.h"
#include "match_stats.h"
#include "speedrun.h"

namespace frontend::speedrun {

// A match's statistics for the card and the pause menu's Match page. `detailed` is false while only
// the goals of a match are read.
struct MatchView {
    const MatchStatsTracker *stats = nullptr;
    std::string home, away; // team names (UTF-8), "" when unknown
    bool detailed = false;
    bool live = false; // the match is still going
    bool training_interrupted = false;
};

class Ie3Run {
public:
    // Translates the split names ("Chapter %d", "Win:", "The end"); identity when not set.
    std::function<const char *(const char *)> translate;
    // Writes the splits file (after every split and when a run ends); nothing when not set.
    std::function<void(const Timer &)> on_save;
    // Log lines ("[speedrun] ...", "[stats] ...").
    std::function<void(const std::string &)> on_log;

    // [ui] speedrun_timer and match_stats (Solo only: false online).
    void set_enabled(bool timer_on, bool stats_on);
    // The game's state, as often as it is read (every 100 ms in sdl.cpp).
    void state(const ie3_save::Ie3MemoryState &st);
    // The game's clock (kernel ticks); `counting` false while the time must not count (the pause menu).
    // `replay`: a goal replay shows another moment, then the game is back at this one.
    void clock(uint64_t ticks, bool counting = true, bool replay = false);
    // The game started again from its boot state (a story match lost): that ends the match, at the score read last.
    void game_restarted();
    // The 3DS buttons held (frontend.h BTN_*) and the host's time in ms: L + R + Select for a new run.
    void buttons(uint32_t held, uint64_t now_ms);
    // One frame of a match's memory (the detailed statistics); `detailed` false: only the goals.
    void match_sample(const MatchSample &s);
    void set_detailed(bool detailed) { detailed_ = detailed; }
    // The distance from the rival keeper at which a kicked ball is a shot, in the field's units.
    void set_shot_range(float range) { stats_.set_shot_range(range); }
    // Rewind, fast forward, savestate loads, memory pokes.
    void assist(const std::string &reason);
    // The pause menu's "New run".
    void restart();
    // At exit: the run is finished and written.
    void shutdown();

    const Timer &timer() const { return timer_; }
    Timer &timer() { return timer_; }
    bool timer_on() const { return timer_on_; }
    bool in_match() const { return in_match_; }
    // The match in progress or the last one, false before any.
    bool match_view(MatchView &view) const;
    // True once after a match ended with [ui] match_stats on (the card to show).
    bool take_card();

private:
    const char *tr(const char *text) const { return translate ? translate(text) : text; }
    void log(const std::string &line) const {
        if (on_log) on_log(line);
    }
    void save() const {
        if (on_save) on_save(timer_);
    }
    void new_run(const char *why);
    void split(const std::string &name, const std::string &key);
    void match_started();
    void match_ended();
    void match_left(const ie3_save::Ie3MemoryState &st); // its scene is over: the match too, or only its first half
    void story_end();
    void stats_follow_clock(); // the match's statistics at this moment of the game's clock

    Timer timer_;
    bool timer_on_ = false, stats_on_ = true;
    bool from_title_ = false;
    int last_chapter_ = -1;
    int wins_ = 0;
    bool finished_story_ = false;
    uint64_t combo_since_ = 0; // when L + R + Select began to be held (ms), 0: not held
    bool combo_done_ = false;
    std::string pending_assist_;
    uint64_t last_ticks_ = 0;
    bool have_ticks_ = false;
    uint64_t tick_rest_ = 0;
    // the match in progress, or the last one
    bool in_match_ = false, have_match_ = false, detailed_ = false;
    bool training_interrupted_ = false;
    MatchStatsTracker stats_;
    std::string away_;
    int goals_[2] = {0, 0};
    // The match as state() saw it last, its memory still there: what a restart of the game ends with.
    int state_goals_[2] = {0, 0};
    MatchStatsTracker state_stats_;
    int64_t state_samples_ = 0;
    int64_t match_samples_ = 0;
    bool card_pending_ = false;
    // A story scene can play between the halves: the Play scene ends, and the second half is another one. A match
    // left in its first half waits (`held_`) until that second half, or anything that says it was the end.
    bool second_half_ = false;
    bool held_ = false;
    bool restoring_ = false; // that second half's scene starts at 0-0, before the game puts the score back
    bool held_jumped_ = false; // a state loaded or a rewind since: maybe another moment, so never the end
    bool resumed_ = false;     // in that second half
    int held_step_ = 0;
    int held_goals_[2] = {0, 0};
    uint32_t match_clock_ = 0; // the match's clock at the last state()
    // The statistics twice a second, by the game's clock.
    struct Moment {
        MatchStatsTracker stats;
        int64_t samples = 0;
        bool second_half = false;
    };
    Moment held_stats_; // of the first half, for a rewind back into the scene
    std::map<uint64_t, Moment> moments_;
    uint64_t last_moment_ = 0;
    bool jumped_ = false;     // the clock jumped since the last frame of a match read
    bool replaying_ = false;  // a goal replay: the memory is another moment's
    uint64_t jump_until_ = 0; // until then, a change of scene comes from that jump
};

// --- on the game (speedrun_game.cpp) ----------------------------------------------------------

// Once, when the game starts: the game's title (the splits file's) and the settings file's stem
// (ie3ogre, ie3bomb...): the splits go to <data>/speedrun/<stem>.json (NTR_SPEEDRUN_FILE: another file).
void init(const std::string &game_title, const std::string &stem);
// Each turn of the main loop: the settings, the game's state read last, whether a match's memory can be
// read now (the Play scene of an 11v11 match), the buttons held, and whether the game is stopped or replays a goal.
void frame(bool timer_on, bool stats_on, const ie3_save::Ie3MemoryState &st, bool new_state, uint32_t buttons_held,
           bool paused, bool replay);
// rewind, fast_forward, save_state, debug (a memory poke). From any thread; counted at the next frame().
void assist(const char *reason);
void restart();
void shutdown();
const Timer &timer();
const std::filesystem::path &file(); // the splits file, empty before the timer was on
bool timer_on();
bool match_view(MatchView &view);
bool take_card();

} // namespace frontend::speedrun
