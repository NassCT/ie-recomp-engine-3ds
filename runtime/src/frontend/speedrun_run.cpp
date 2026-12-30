// Ie3Run (speedrun_game.h): the speedrun timer's and the match statistics' rules on IE3's state.
// Pure: no memory read here (speedrun_game.cpp does that), for the unit tests.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cstdio>
#include <iterator>

#include "frontend.h"
#include "speedrun_game.h"

namespace frontend::speedrun {

namespace {
constexpr uint32_t kResetCombo = BTN_L | BTN_R | BTN_SELECT;
constexpr uint64_t kResetHoldMs = 1000;
// a jump of the clock (a state loaded with its own clock): not time played
constexpr uint64_t kMaxStepTicks = 10 * kTicksPerSecond;
constexpr int64_t kCardMinFrames = 600; // not for a match left at once (10 s)
constexpr uint64_t kJumpTicks = 2 * kTicksPerSecond; // the state is read ten times a second: long enough to see the new one
constexpr uint64_t kMomentTicks = kTicksPerSecond / 2;
constexpr size_t kMaxMoments = 7200;    // an hour of matches
} // namespace

void Ie3Run::set_enabled(bool timer_on, bool stats_on) {
    stats_on_ = stats_on;
    if (timer_on == timer_on_) return;
    timer_on_ = timer_on;
    if (!timer_on && timer_.running()) {
        timer_.finish();
        save();
        timer_.reset();
    }
    from_title_ = false;
    combo_since_ = 0;
}

void Ie3Run::new_run(const char *why) {
    if (timer_.running() && timer_.finish()) log("[speedrun] new personal best");
    timer_.start();
    if (!pending_assist_.empty()) timer_.assist(pending_assist_); // a savestate loaded from the title screen
    pending_assist_.clear();
    last_chapter_ = -1;
    wins_ = 0;
    finished_story_ = false;
    tick_rest_ = 0;
    log(std::string("[speedrun] run started (") + why + ")");
}

void Ie3Run::split(const std::string &name, const std::string &key) {
    if (!timer_.split(name, key)) return;
    log("[speedrun] split " + key + " at " + format(timer_.frames()) + (timer_.assisted() ? " (assisted)" : ""));
    save();
}

void Ie3Run::story_end() {
    if (finished_story_ || !timer_.running()) return;
    finished_story_ = true;
    split(tr("The end"), "end");
    if (timer_.finish()) log("[speedrun] new personal best");
    save();
}

void Ie3Run::match_started() {
    in_match_ = true;
    have_match_ = true;
    training_interrupted_ = false;
    stats_.reset();
    goals_[0] = goals_[1] = state_goals_[0] = state_goals_[1] = 0;
    away_.clear();
    match_samples_ = state_samples_ = 0;
    state_stats_.reset();
    card_pending_ = false;
    second_half_ = held_ = restoring_ = held_jumped_ = resumed_ = false;
    if (last_ticks_ >= jump_until_) jumped_ = false; // a jump from before this match
    match_clock_ = 0;
    log("[stats] match started");
}

void Ie3Run::match_ended() {
    in_match_ = held_ = false;
    const TeamMatchStats &h = stats_.team(0), &a = stats_.team(1);
    char line[400];
    std::snprintf(line, sizeof line,
                  "[stats] match over %d-%d (vs %s): possession %d%%, shots %d-%d, saves %d-%d, passes %d-%d, "
                  "balls won %d-%d, techniques %d-%d, %lld frames read",
                  goals_[0], goals_[1], away_.c_str(), stats_.possession_percent(0), h.shots, a.shots, h.saves, a.saves,
                  h.passes, a.passes, h.balls_won, a.balls_won, h.techniques, a.techniques, (long long)match_samples_);
    log(line);
    if (stats_on_ && match_samples_ >= kCardMinFrames) card_pending_ = true;
    // a story match won (11 against 11: the 4v4 battles never come here)
    if (goals_[0] > goals_[1] && timer_.running()) {
        ++wins_;
        // a rival the game has not named (or a name with no ASCII) is known by the number of the win
        const std::string key = ascii_key(away_);
        const std::string rival = away_.empty() ? "#" + std::to_string(wins_) : away_;
        split(std::string(tr("Win:")) + " " + rival, "win:" + (key.empty() ? "#" + std::to_string(wins_) : key));
    }
}

void Ie3Run::match_left(const ie3_save::Ie3MemoryState &st) {
    // match_clock_ 0: the clock was never seen to run, so nothing says which half it was.
    if (st.scene_id != ie3_save::kSceneAdventure || second_half_ || !match_clock_) {
        match_ended();
        return;
    }
    in_match_ = false;
    held_ = true;
    held_jumped_ = resumed_ = false;
    held_step_ = st.story_step;
    held_goals_[0] = goals_[0];
    held_goals_[1] = goals_[1];
    held_stats_ = {stats_, match_samples_, false};
    log("[stats] match left in its first half, at " + std::to_string(goals_[0]) + "-" + std::to_string(goals_[1]));
}

void Ie3Run::game_restarted() {
    if (held_) match_ended();
    if (!in_match_) return;
    // The samples since may come from another module's memory, or from after the clock went back.
    goals_[0] = state_goals_[0];
    goals_[1] = state_goals_[1];
    stats_ = state_stats_;
    match_samples_ = state_samples_;
    match_ended();
}

void Ie3Run::state(const ie3_save::Ie3MemoryState &st) {
    if (!st.valid || replaying_) return;
    // The match: from the Play scene of an 11v11 match to the next scene.
    const bool match = st.scene_id == ie3_save::kScenePlay && !st.is_4v4;
    if (held_ && last_ticks_ < jump_until_) held_jumped_ = true;
    if (held_ && match && st.second_half_scene) {
        held_ = false;
        in_match_ = second_half_ = restoring_ = resumed_ = true;
        jumped_ = false; // the moments of this half are not those of the first
        match_clock_ = 0;
        log("[stats] match resumed");
    } else if (held_ && (match || st.scene_id == ie3_save::kSceneTitle || st.scene_id == ie3_save::kSceneEndroll ||
                         (st.scene_id == ie3_save::kSceneAdventure && st.pending_scene_id == 0 &&
                          st.story_step != held_step_))) {
        if (held_jumped_) {
            held_ = have_match_ = false;
            log("[stats] match left");
        } else match_ended(); // it was the end of the match (The Empire, step 61800: over at Axel's shot)
    }
    if (match && !in_match_) {
        match_started();
        second_half_ = st.second_half_scene; // a state loaded, or the game's Continue, in that half
    }
    if (in_match_) {
        if (st.scene_id == ie3_save::kScenePlay) {
            // the clock starts again from 0 at half-time (a rewind also takes it back: stats_follow_clock)
            if (st.match_clock < match_clock_ && last_ticks_ >= jump_until_) second_half_ = true;
            match_clock_ = st.match_clock;
            if (st.match_clock || (st.home_score >= state_goals_[0] && st.away_score >= state_goals_[1]))
                restoring_ = false;
            if (st.home_score < 100 && st.away_score < 100 && !restoring_) {
                goals_[0] = state_goals_[0] = st.home_score;
                goals_[1] = state_goals_[1] = st.away_score;
            }
            if (!st.opponent_team_name.empty() && st.opponent_team_name.find_first_not_of('?') != std::string::npos)
                away_ = st.opponent_team_name;
            state_stats_ = stats_;
            state_samples_ = match_samples_;
        } else if (last_ticks_ < jump_until_) { // a state loaded, or a rewind to before the match: not its end
            in_match_ = false;
            if (resumed_ && st.scene_id == ie3_save::kSceneAdventure && st.story_step == held_step_) {
                held_ = held_jumped_ = true; // back in the scene between the halves
                resumed_ = false;
                stats_ = held_stats_.stats;
                match_samples_ = held_stats_.samples;
                for (int t = 0; t < 2; ++t) goals_[t] = state_goals_[t] = held_goals_[t];
                return;
            }
            have_match_ = false;
            log("[stats] match left");
        } else {
            match_left(st);
        }
    }
    if (!timer_on_) return;
    // From the title screen to the story (a new game, or Continue when no run goes).
    if (st.scene_id == ie3_save::kSceneTitle) {
        from_title_ = true;
        pending_assist_.clear();
        return;
    }
    if (st.scene_id == ie3_save::kScenePlay) from_title_ = false;
    if (st.scene_id != ie3_save::kSceneAdventure || st.pending_scene_id != 0) {
        if (st.scene_id == ie3_save::kSceneEndroll) story_end();
        return;
    }
    if (from_title_) {
        from_title_ = false;
        const bool new_game = st.live_chapter <= 1 && st.story_step < ie3_save::kPrologueStepMax;
        if (!timer_.running()) new_run(new_game ? "new game" : "left the title screen");
        else if (new_game) new_run("new game");
    }
    if (!timer_.running()) return;
    const int chapter = st.live_chapter;
    if (chapter > 10) {
        story_end();
        return;
    }
    if (last_chapter_ >= 0 && chapter > last_chapter_) {
        char name[64];
        std::snprintf(name, sizeof name, tr("Chapter %d"), chapter);
        split(name, "chapter:" + std::to_string(chapter));
    }
    last_chapter_ = chapter;
}

void Ie3Run::clock(uint64_t ticks, bool counting, bool replay) {
    replaying_ = replay;
    if (replay) { // it goes back in time, then to where the match was: no jump of the match
        have_ticks_ = false;
        jump_until_ = 0;
        return;
    }
    if (!have_ticks_) {
        have_ticks_ = true;
        last_ticks_ = ticks;
        return;
    }
    if (ticks < last_ticks_ || ticks - last_ticks_ > kMaxStepTicks) {
        jumped_ = true;
        jump_until_ = ticks + kJumpTicks;
    }
    uint64_t step = ticks > last_ticks_ ? ticks - last_ticks_ : 0;
    last_ticks_ = ticks;
    if (step > kMaxStepTicks || !counting) return;
    tick_rest_ += step;
    const int64_t frames = int64_t(tick_rest_ / kTicksPerFrame);
    tick_rest_ %= kTicksPerFrame;
    if (timer_on_ && timer_.running()) timer_.add_frames(frames);
    else tick_rest_ = 0;
}

void Ie3Run::buttons(uint32_t held, uint64_t now_ms) {
    if (!timer_on_ || (held & kResetCombo) != kResetCombo) {
        combo_since_ = 0;
        combo_done_ = false;
        return;
    }
    if (!combo_since_) combo_since_ = now_ms ? now_ms : 1;
    if (!combo_done_ && now_ms - combo_since_ >= kResetHoldMs) {
        combo_done_ = true;
        pending_assist_.clear(); // a fresh start, whatever was used before it
        new_run("L + R + Select");
    }
}

void Ie3Run::stats_follow_clock() {
    const uint64_t now = last_ticks_;
    if (jumped_) {
        training_interrupted_ = true;
        jumped_ = restoring_ = false;
        auto it = moments_.upper_bound(now);
        if (it != moments_.begin() && now - std::prev(it)->first <= 2 * kMomentTicks) {
            --it;
            stats_ = it->second.stats;
            match_samples_ = it->second.samples;
            second_half_ = it->second.second_half;
        } else { // a moment never seen (a state of another day): counted from here
            stats_.reset();
            match_samples_ = 0;
            second_half_ = true; // not known: the match ends with its scene
        }
        last_moment_ = now;
        return;
    }
    if (!moments_.empty() && now >= last_moment_ && now - last_moment_ < kMomentTicks) return;
    if (now > last_moment_) moments_.erase(moments_.upper_bound(last_moment_), moments_.upper_bound(now)); // played again
    if (moments_.size() >= kMaxMoments) moments_.erase(moments_.begin());
    moments_[now] = {stats_, match_samples_, second_half_};
    last_moment_ = now;
}

void Ie3Run::match_sample(const MatchSample &s) {
    if (!in_match_) return;
    stats_follow_clock();
    MatchSample with_goals = s;
    for (int t = 0; t < 2; ++t) {
        if (s.goals[t] >= 0 && s.goals[t] < 100 && !restoring_) goals_[t] = s.goals[t]; // read this frame
        with_goals.goals[t] = goals_[t];
    }
    stats_.sample(with_goals);
    ++match_samples_;
}

void Ie3Run::assist(const std::string &reason) {
    if (reason.empty()) return;
    if ((in_match_ || held_) && (reason == "rewind" || reason == "save_state" || reason == "debug"))
        training_interrupted_ = true;
    if (!timer_on_) return;
    if (!timer_.running()) {
        pending_assist_ = reason; // kept until the title screen: a run starting now is assisted
        return;
    }
    if (!timer_.assisted()) log("[speedrun] run assisted (" + reason + ")");
    timer_.assist(reason);
}

void Ie3Run::restart() {
    if (timer_on_) new_run("menu");
}

void Ie3Run::shutdown() {
    if (!timer_.running()) return;
    if (timer_.finish()) log("[speedrun] new personal best");
    save();
}

bool Ie3Run::match_view(MatchView &view) const {
    if (!have_match_) return false;
    view.stats = &stats_;
    view.home.clear();
    view.away = away_;
    view.detailed = detailed_;
    view.live = in_match_ || (held_ && !held_jumped_);
    view.training_interrupted = training_interrupted_;
    return true;
}

bool Ie3Run::take_card() {
    const bool pending = card_pending_;
    card_pending_ = false;
    return pending;
}

} // namespace frontend::speedrun
