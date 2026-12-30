#pragma once
// Match statistics (roadmap 7.6; the DS engine's ntr/match_stats.h, docs/features/SPEEDRUN-STATS.md
// there): what the game's memory says each frame of a match, turned into the numbers of the statistics
// card (goals, shots, saves, possession, passes, balls won, techniques). Pure logic: speedrun_game.cpp
// reads the memory into a MatchSample, the card (pause_menu.cpp) reads the totals. Header only, for the
// unit tests. Distances are in the field's own units (IE3: world units, kShotRange set by the caller).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include <array>
#include <cmath>
#include <cstdint>

namespace frontend {

// One frame of a match as read from memory. Team 0 is the player's, 1 the rival.
struct MatchSample {
    bool open_play = false;         // the ball is in play (not a set piece, a duel menu, a cut-in)
    int goals[2] = {0, 0};          // the real score
    int holder = -1;                // the ball holder's roster index, -1 when nobody holds it
    int holder_team = -1;           // 0, 1, or -1 when nobody holds it
    bool holder_keeper = false;     // the holder is his team's keeper
    float ball_x = 0, ball_y = 0;   // the ball's place, in pixels of the field
    int shot_team = -1;             // a team the game itself shows shooting now (IE3: the shot scenes), -1 none
    bool have_keeper[2] = {};       // each keeper position is known independently
    float keeper_x[2] = {0, 0}, keeper_y[2] = {0, 0};  // each team's keeper (the goal he guards)
    static constexpr int kPlayers = 32;
    int tp[kPlayers];               // TP now per roster index, -1 when not on the field
    int team[kPlayers];             // 0 or 1 per roster index, -1 when not on the field
    uint64_t who[kPlayers] = {};    // identity of the observed roster actor
    MatchSample() {
        for (int i = 0; i < kPlayers; ++i) tp[i] = team[i] = -1;
    }
};

struct TeamMatchStats {
    int goals = 0;
    int shots = 0;        // the ball kicked and reaching the rival's goal area (goals included)
    int saves = 0;        // a shot of the rival caught by this team's keeper
    int passes = 0;       // the ball kicked and received by a teammate
    int balls_won = 0;    // the ball taken from the rival (tackle, interception, loose ball)
    int techniques = 0;   // techniques used (a player spends TP)
    int tp_spent = 0;    // sum of observed TP decreases for the same actor
    int64_t possession_frames = 0;
};

// Optional per-match training targets: no rewards, save changes or online record. These are
// observations since the first sample, so joining a match late does not credit earlier goals.
struct MatchTrainingProgress {
    static constexpr int kGoals = 2, kTechniques = 3, kBudget = 40;
    bool measured = false;
    int goals = 0, techniques = 0, tp_spent = 0;
    bool goals_reached() const { return measured && goals >= kGoals; }
    bool techniques_reached() const { return measured && techniques >= kTechniques; }
    bool budget_reached() const { return measured && goals >= 1 && tp_spent <= kBudget; }
};

class MatchStatsTracker {
public:
    // Distance from a keeper under which a kicked ball counts as a shot at his goal.
    static constexpr float kShotRange = 64;
    // A kick followed by this many frames without a holder is over (out of play, a long loose ball).
    static constexpr int kFlightFrames = 240;

    void reset() {
        const float range = shot_range_;
        *this = MatchStatsTracker();
        shot_range_ = range;
    }
    // The field's units differ between the games (DS pixels, 3DS world units).
    void set_shot_range(float range) { shot_range_ = range; }

    void sample(const MatchSample& s) {
        ++frames_;
        if (frames_ == 1) first_home_goals_ = s.goals[0];
        // Goals: the real score, whatever happened (a penalty, a goal in a cut-in).
        bool scored = false;
        for (int t = 0; t < 2; ++t) {
            // The first frame takes the score as it is (a match joined late, a savestate).
            if (frames_ > 1 && s.goals[t] > team_[t].goals) {
                scored = true;
                // A goal comes from a shot: counted once if the flight was not already one.
                if (!(flight_team_ == t && flight_shot_)) ++team_[t].shots;
                flight_team_ = -1;
                flight_shot_ = false;
            }
            team_[t].goals = s.goals[t];
        }
        // Techniques: a player of the field spending TP (TP never goes down otherwise).
        for (int i = 0; i < MatchSample::kPlayers; ++i) {
            if (s.team[i] == 0 && s.tp[i] >= 0) observed_home_ = true;
            if (s.team[i] >= 0 && s.team[i] < 2 && last_tp_[i] >= 0 && s.tp[i] >= 0 &&
                s.tp[i] < last_tp_[i] && s.team[i] == last_team_[i] && s.who[i] == last_who_[i]) {
                ++team_[s.team[i]].techniques;
                team_[s.team[i]].tp_spent += last_tp_[i] - s.tp[i];
            }
            last_tp_[i] = s.tp[i];
            last_team_[i] = s.team[i];
            last_who_[i] = s.who[i];
        }
        if (s.holder_team >= 0 && s.open_play) ++team_[s.holder_team].possession_frames;
        if (scored) {  // the goal ends the ball's story: the kick-off starts a new one
            flight_team_ = loose_from_ = -1;
            last_holder_team_ = s.holder_team;
            return;
        }

        // The ball's story: who holds it, who kicked it, where it went.
        if (s.holder_team >= 0) {
            if (last_holder_team_ < 0 && flight_team_ >= 0) {
                // A kick ends in someone's feet (or hands).
                const int kicker = flight_team_;
                if (s.holder_team == kicker) {
                    if (s.holder != flight_from_) ++team_[kicker].passes;
                } else {
                    ++team_[s.holder_team].balls_won;
                    if (flight_shot_ && s.holder_keeper) ++team_[s.holder_team].saves;
                }
            } else if (last_holder_team_ >= 0 && last_holder_team_ != s.holder_team) {
                ++team_[s.holder_team].balls_won;  // taken from the holder's feet (a tackle, a duel)
            } else if (last_holder_team_ < 0 && flight_team_ < 0 && loose_from_ >= 0 && loose_from_ != s.holder_team) {
                ++team_[s.holder_team].balls_won;  // a loose ball picked up by the other team
            }
            flight_team_ = -1;
            flight_shot_ = false;
            flight_left_ = 0;
            loose_from_ = s.holder_team;
            last_holder_ = s.holder;
        } else {
            if (last_holder_team_ >= 0) {  // the holder let go of the ball: a kick
                flight_team_ = last_holder_team_;
                flight_from_ = last_holder_;
                flight_shot_ = false;
                flight_left_ = kFlightFrames;
            }
            if (s.shot_team >= 0 && !(flight_team_ == s.shot_team && flight_shot_)) {
                // A shot the game shows (a cut-in, the keeper's menu), even when the kick was not seen.
                flight_team_ = s.shot_team;
                flight_from_ = -1;
                flight_shot_ = true;
                flight_left_ = kFlightFrames;
                ++team_[s.shot_team].shots;
            }
            if (flight_team_ >= 0) {
                const int rival = 1 - flight_team_;
                if (!flight_shot_ && s.have_keeper[rival]) {
                    const float dx = s.ball_x - s.keeper_x[rival], dy = s.ball_y - s.keeper_y[rival];
                    if (std::sqrt(dx * dx + dy * dy) < shot_range_) {
                        flight_shot_ = true;
                        ++team_[flight_team_].shots;
                    }
                }
                // The flight's time runs in open play only (a cut-in or a menu stops the ball).
                if (s.open_play && --flight_left_ <= 0) {
                    flight_team_ = -1;
                    flight_shot_ = false;
                }
            }
        }
        last_holder_team_ = s.holder_team;
    }

    const TeamMatchStats& team(int t) const { return team_[t & 1]; }
    MatchTrainingProgress training() const {
        return {observed_home_, team_[0].goals > first_home_goals_ ? team_[0].goals - first_home_goals_ : 0,
                team_[0].techniques, team_[0].tp_spent};
    }
    // For a copy that is shown: the score without a goal the player has not seen yet.
    void show_goals(int home, int away) { team_[0].goals = home, team_[1].goals = away; }
    int64_t frames() const { return frames_; }
    // The share of the ball (0-100) of team `t`, -1 until measured.
    // Round one team and take the complement: the displayed shares always sum to 100.
    int possession_percent(int t) const {
        const int64_t total = team_[0].possession_frames + team_[1].possession_frames;
        if (total <= 0) return -1;
        const int home = int(std::lround(100.0 * double(team_[0].possession_frames) / double(total)));
        return (t & 1) ? 100 - home : home;
    }

private:
    float shot_range_ = kShotRange;
    std::array<TeamMatchStats, 2> team_{};
    int64_t frames_ = 0;
    int first_home_goals_ = 0;
    bool observed_home_ = false;
    int last_holder_team_ = -1;
    int last_holder_ = -1;
    int flight_team_ = -1;   // the team that kicked the ball still in the air, -1 when none
    int flight_from_ = -1;   // the roster index of that kicker
    bool flight_shot_ = false;
    int flight_left_ = 0;
    int loose_from_ = -1;    // the team that held the ball last
    int last_tp_[MatchSample::kPlayers] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                                           -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    uint64_t last_who_[MatchSample::kPlayers] = {};
    int last_team_[MatchSample::kPlayers] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                                             -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
};

} // namespace frontend
