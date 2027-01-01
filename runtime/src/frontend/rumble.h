// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
//
// The gamepad's vibrations in a match ([gamepad] rumble, off by default; a trial, NTR_TRIALS=1): a short pulse for a shot, a
// technique, a save, a duel won or lost, a goal when it is shown. Never one that lasts: each ends by itself within half a
// second, and the window stops them for a menu, a page or its end. Pure logic: the window gives the match as the statistics
// read it, and passes the pulse to SDL. Header only, for the unit tests.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string_view>

#include "match_stats.h"

namespace frontend {

struct RumblePulse {
    float low = 0, high = 0;  // the heavy motor and the light one, 0 to 1
    int ms = 0;               // 0: nothing
    int rank = 0;             // a weaker one does not cut a stronger one
    explicit operator bool() const { return ms > 0; }
};

// The setting's four words.
inline float rumble_strength(std::string_view word) {
    return word == "light" ? 0.35f : word == "medium" ? 0.65f : word == "strong" ? 1.0f : 0.0f;
}

class MatchRumble {
public:
    static constexpr RumblePulse kGoal{1.0f, 0.8f, 450, 6}, kGoalAgainst{0.6f, 0.2f, 350, 6};
    static constexpr RumblePulse kSave{0.8f, 0.4f, 220, 5};
    static constexpr RumblePulse kPowerShot{0.9f, 0.6f, 280, 4}, kShot{0.5f, 0.3f, 150, 3};
    static constexpr RumblePulse kTechnique{0.5f, 0.7f, 200, 3}, kTechniqueAgainst{0.3f, 0.3f, 140, 2};
    static constexpr RumblePulse kDuelWon{0.2f, 0.7f, 120, 2}, kDuelLost{0.6f, 0.0f, 180, 2};
    static constexpr int kPowerFrames = 900;  // a shot this soon after its team's technique is that technique's
    static constexpr int kDuelFrames = 90;    // of play, for someone to have the ball after a duel

    explicit MatchRumble(float shot_range = MatchStatsTracker::kShotRange) { range_ = shot_range, stats_.set_shot_range(shot_range); }

    // No match, another one, or this one from another moment (a state loaded, a rewind): nothing of before counts.
    void reset() { *this = MatchRumble(range_); }

    // A frame of the match. `duel`: the game asks for a duel's command. `shown`: the score the player has seen, not the one
    // the game decides before the end of the shot; -1: not known.
    RumblePulse frame(const MatchSample& s, bool duel, const int (&shown)[2]) {
        const TeamMatchStats before[2] = {stats_.team(0), stats_.team(1)};
        MatchSample seen = s;  // a goal decided but not shown yet must not be felt as a shot either
        for (int t = 0; t < 2; ++t) seen.goals[t] = shown[t] >= 0 ? shown[t] : shown_[t];
        stats_.sample(seen);
        RumblePulse out;
        const auto felt = [&](const RumblePulse& p) { if (p.rank > out.rank) out = p; };
        for (int t = 0; t < 2; ++t) {
            const TeamMatchStats& now = stats_.team(t);
            if (power_[t] > 0) --power_[t];
            if (now.techniques > before[t].techniques) felt(t ? kTechniqueAgainst : kTechnique), power_[t] = kPowerFrames;
            if (now.shots > before[t].shots) felt(power_[t] ? kPowerShot : kShot), power_[t] = 0;
            if (now.saves > before[t].saves) felt(kSave);
        }
        // The duel: who has the ball once the play goes on.
        if (duel) {
            duel_left_ = kDuelFrames;
        } else if (duel_left_ > 0 && s.open_play) {
            --duel_left_;
            if (s.holder_team >= 0) felt(s.holder_team == 0 ? kDuelWon : kDuelLost), duel_left_ = 0;
        }
        if (shown[0] >= 0 && shown[1] >= 0) {
            if (known_ && shown[0] + shown[1] == shown_[0] + shown_[1] + 1) felt(shown[0] > shown_[0] ? kGoal : kGoalAgainst), duel_left_ = 0;
            else if (known_ && shown[0] + shown[1] != shown_[0] + shown_[1]) out = {};  // several at once: a shoot-out's, not felt
            known_ = true, shown_[0] = shown[0], shown_[1] = shown[1];
        }
        if (first_) first_ = false, out = {};  // a match joined: nothing to compare with
        return out;
    }

private:
    MatchStatsTracker stats_;
    float range_ = 0;
    int power_[2] = {0, 0};
    int duel_left_ = 0;
    int shown_[2] = {0, 0};
    bool known_ = false, first_ = true;
};

// What the motors do now: one pulse at a time, at the strength chosen.
class RumbleMotors {
public:
    struct Order {
        uint16_t low = 0, high = 0;
        uint32_t ms = 0;
    };
    // True: give `order` to the gamepad.
    bool play(const RumblePulse& p, float strength, uint64_t now_ms, Order& order) {
        if (!p || strength <= 0 || (now_ms < until_ && p.rank <= rank_)) return false;
        const auto motor = [&](float v) { return uint16_t(std::clamp(v * strength, 0.0f, 1.0f) * 65535.0f); };
        order = {motor(p.low), motor(p.high), uint32_t(p.ms)};
        until_ = now_ms + uint64_t(p.ms), rank_ = p.rank;
        return true;
    }
    // True: a pulse is on, stop it.
    bool stop(uint64_t now_ms) {
        const bool on = now_ms < until_;
        until_ = 0, rank_ = 0;
        return on;
    }

private:
    uint64_t until_ = 0;
    int rank_ = 0;
};

}  // namespace frontend
