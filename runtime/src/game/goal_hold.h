#pragma once
// The score of a match as the player knows it. The game counts a goal when the shot is decided, then plays the film of
// the shot: what we write elsewhere (the presence of Discord, the statistics, the offer to see the goal again) waits for
// the word of the goal, so that it does not give it away.

namespace game::goal_hold {

class Hold {
  public:
    static constexpr int kNoFilm = 240;   // 8 s of play without a film: this goal has none, or it is over
    static constexpr int kLongest = 1800; // 60 s: never longer

    int shown[2] = {0, 0};

    bool held() const { return held_; }

    void reset() { *this = Hold(); }

    // A frame of the match. `film`: a film is on; `announced`: the word of the goal is on screen; `jumped`: a state was
    // loaded, or the player goes back in time: a goal held stays so if its film is still on.
    void frame(const int real[2], bool film, bool announced, bool jumped) {
        const int more = real[0] + real[1] - shown[0] - shown[1];
        const bool one = more == 1 && real[0] >= shown[0] && real[1] >= shown[1];
        if (!on_ || (jumped && !(held_ && film)) || !one || announced || (held_ && (quiet_ >= kNoFilm || waited_ >= kLongest))) {
            on_ = true, held_ = false, quiet_ = waited_ = 0;
            shown[0] = real[0], shown[1] = real[1];
            return;
        }
        held_ = true;
        ++waited_;
        quiet_ = film ? 0 : quiet_ + 1;
    }

  private:
    bool on_ = false, held_ = false;
    int quiet_ = 0, waited_ = 0;
};

} // namespace game::goal_hold
