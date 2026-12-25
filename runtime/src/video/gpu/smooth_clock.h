#pragma once
// Smooth 3D on a screen faster than 60 Hz: which in-between pictures of a console's screen are made, and
// which one is shown at each refresh.
//
// The game draws a frame every second VBlank. Time is counted in VBlanks, and the pictures shown are
// `step` of a VBlank apart (0.5 at 120 Hz, 0.4155 at 144 Hz): each is numbered by its tick, and drawn
// for the very moment it is shown at, so that every refresh is one even step further than the last
// although 144 is no multiple of 60. The game and its sound keep their own pace: only the pictures
// between two of its frames change in number.
//
// A frame is planned before it is drawn (plan), then placed when it is done (came): right after the one
// before it, unless it came too late, or further ahead than it has to be.
//
// Header-only and SDL-independent, for the unit test.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pica::gpu {

class SmoothClock {
public:
    static constexpr double kFrom = 70;     // below, a picture per VBlank already is one per refresh, or nearly
    static constexpr double kMost = 360;    // pictures a second, however fast the screen is
    static constexpr int kMostBetween = 16; // in-between pictures of one frame
    static constexpr double kFrame = 2;     // VBlanks a frame of the game lasts

    // The pictures of the game's next frame. `at`: how far each in-between one is from the last frame to
    // this one. The frame itself is shown at the tick after them, unless the next frame has a picture there.
    struct Plan {
        int count = 0;
        float at[kMostBetween] = {};
        int64_t first = 0; // the tick of the first; the others follow, then the game's frame
    };

    // `rate` pictures a second (0: off)
    void configure(double rate, double vblank_ns) {
        vblank_ns_ = vblank_ns;
        rate_ = rate <= 0 ? 0 : std::min(rate, kMost);
        step_ = rate_ ? 1e9 / vblank_ns / rate_ : 1;
        end_ = 0, lead_ = kLead;
        placed_ = false, ticking_ = false, showing_ = false;
        frames_ = late_ = bad_ = 0;
    }
    double rate() const { return rate_; }
    double step() const { return step_; }

    // ---- the game's frames ----

    Plan plan() const {
        Plan p;
        p.first = next_tick();
        for (int64_t k = p.first; p.count < kMostBetween && double(k) * step_ < end_ + kFrame - kEps; k++)
            p.at[p.count++] = float((double(k) * step_ - end_) / kFrame);
        return p;
    }

    // The planned frame is done at `now` (in VBlanks): how many ticks later than planned it is shown.
    int64_t came(double now) {
        // (the pictures shown go up evenly, up to a tick ahead of the time: show)
        const double margin = double(next_tick() - 1) * step_ - now;
        int64_t shift = 0;
        const bool late = margin < 0;
        if (!placed_ || late || margin > lead_ + kFrame) {
            if (placed_ && late && margin > -4) lead_ = std::min(lead_ + 0.25, kMostLead);
            shift = int64_t(std::ceil((lead_ - margin) / step_ - kEps));
        }
        if (placed_) judge(late);
        placed_ = true;
        end_ += kFrame + double(shift) * step_;
        return shift;
    }
    // The game shows a frame at each VBlank (a film), or none any more: the next plan starts anew.
    void leave() { placed_ = false; }

    // True once the frames came late again and again: too many pictures for this PC.
    bool too_many() {
        if (bad_ < 2) return false;
        bad_ = 0;
        return true;
    }

    // ---- the time ----

    void vblank(uint64_t ns) {
        vblanks_++;
        const double offset = double(vblanks_) - double(ns) / vblank_ns_;
        if (!ticking_ || std::fabs(offset - offset_) > 1.5) offset_ = offset;
        else offset_ += (offset - offset_) * 0.05; // their jitter smoothed
        ticking_ = true;
    }
    // in VBlanks; it stops with them (a pause)
    double now(uint64_t ns) const {
        return ticking_ ? std::min(offset_ + double(ns) / vblank_ns_, double(vblanks_) + 1.5) : 0;
    }

    // The tick to show in a picture made at `now`. The presents wait for the screen and come at an even
    // pace: as long as they do, the tick goes up by the same number each time, whatever their jitter.
    int64_t show(double now) {
        const double target = now / step_;
        const double gone = target - last_target_;
        last_target_ = target;
        if (!showing_ || gone < 0 || gone > 24) {
            showing_ = true;
            pace_ = 1, off_ = 0;
            return tick_ = std::llround(target);
        }
        pace_ += (gone - pace_) / 32;
        const double each = std::round(pace_);
        if (each < 1 || std::fabs(pace_ - each) > 0.12) {
            off_ = 0;
            return tick_ = std::max(tick_, int64_t(std::llround(target)));
        }
        tick_ += int64_t(each);
        const double off = target - double(tick_);
        if (std::fabs(off) > 2.5) {
            off_ = 0;
            return tick_ = std::max(tick_ - int64_t(each), int64_t(std::llround(target)));
        }
        off_ += (off - off_) / 16;
        if (std::fabs(off_) > 0.75) { // the screen's rate is not quite the one it says
            const int64_t by = off_ > 0 ? 1 : -1;
            tick_ += by, off_ -= double(by);
        }
        return tick_;
    }

private:
    static constexpr double kEps = 1e-6;
    static constexpr double kLead = 0.5;     // VBlanks between a frame's end and its first picture
    static constexpr double kMostLead = 2.25;
    static constexpr int kJudged = 60;       // frames: two seconds

    int64_t next_tick() const { return int64_t(std::floor(end_ / step_ + kEps)) + 1; }

    void judge(bool late) {
        late_ += late;
        if (++frames_ < kJudged) return;
        bad_ = late_ * 4 > frames_ ? bad_ + 1 : 0;
        frames_ = late_ = 0;
    }

    double vblank_ns_ = 1e9 / 60, rate_ = 0, step_ = 1;
    double end_ = 0;       // when the last frame ends, in VBlanks
    double lead_ = kLead;
    bool placed_ = false;  // the last frame has its place
    int frames_ = 0, late_ = 0, bad_ = 0;
    int64_t vblanks_ = 0;
    double offset_ = 0;
    bool ticking_ = false;
    bool showing_ = false;
    double last_target_ = 0, pace_ = 1, off_ = 0;
    int64_t tick_ = 0;
};

} // namespace pica::gpu
