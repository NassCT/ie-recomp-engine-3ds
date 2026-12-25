#pragma once
// Whether the PC has time left for in-between pictures: the game's own speed comes first.
//
// While the game keeps its pace, all its threads wait for the next VBlank a good part of the time (a third
// or more in towns and matches). A PC that is too slow leaves none, and each picture added then takes from
// the game. So the pictures come in steps (none, one between two frames, as many as asked for), a step up
// after two seconds with time left, a step down after two seconds without any. A step up that takes it all is not
// tried again for a while, longer each time.
//
// Header-only, for the unit test.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cstdint>

namespace pica::gpu {

class Headroom {
public:
    enum Level { None = 0, One = 1, All = 2 };
    static constexpr int kWindow = 60;        // VBlanks: a second
    static constexpr double kLittle = 0.10;   // share of the time spent waiting: below, the game slows down
    static constexpr double kEnough = 0.18;   // from here on, there is room for more
    static constexpr int kSlowWindows = 2;    // in a row, before a step down
    static constexpr int kFreeWindows = 2;    // in a row, before a step up
    static constexpr int kTrial = 5;          // windows after a step up in which a step down is its fault
    static constexpr int kFirstRest = 10, kLongestRest = 300; // windows

    // At each VBlank: the real time, and the time spent waiting since the start (ns). `on`: smooth 3D is
    // wanted. True when the level changed.
    bool vblank(uint64_t now, uint64_t idle, bool on) {
        if (!on) level_ = None, since_up_ = kTrial, rest_ = left_ = 0; // chosen again: tried again
        if (++count_ < kWindow && started_) return false;
        const uint64_t time = now - now_, waited = idle - idle_;
        const bool judged = started_ && time < 5'000'000'000ull; // (not over a pause; slow motion takes four)
        count_ = 0, now_ = now, idle_ = idle, started_ = true;
        if (!judged || !on || !time) return false;
        share_ = double(waited) / double(time);
        if (left_ > 0) left_--;
        if (since_up_ < kTrial) since_up_++;
        else if (level_ == All) rest_ = 0; // it holds
        slow_ = share_ < kLittle ? slow_ + 1 : 0;
        free_ = share_ >= kEnough ? free_ + 1 : 0;
        if (slow_ >= kSlowWindows && level_ > None) {
            slow_ = 0, level_--;
            if (since_up_ < kTrial) left_ = rest_ = rest_ ? std::min(rest_ * 2, kLongestRest) : kFirstRest;
            since_up_ = kTrial; // (a load leaves no time either: it is not the pictures' fault)
            return true;
        }
        if (free_ >= kFreeWindows && level_ < All && left_ == 0) {
            free_ = 0, level_++, since_up_ = 0;
            return true;
        }
        return false;
    }

    int level() const { return level_; }
    double share() const { return share_; }

private:
    int level_ = None, count_ = 0, slow_ = 0, free_ = 0, since_up_ = kTrial;
    int rest_ = 0, left_ = 0; // the last rest, and what is left of it, in windows
    uint64_t now_ = 0, idle_ = 0;
    double share_ = 0;
    bool started_ = false;
};

} // namespace pica::gpu
