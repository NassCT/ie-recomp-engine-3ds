// The warning when the PC does not keep up with the 3D resolution chosen by hand (owner,
// 2026-12-20; roadmap 1.8.b; the DS engine's perf_warning.h, with the 3DS scales ×1 to ×8): the game tells the player and offers a lower resolution, and
// changes nothing without their consent (Auto, res_auto.h, is the one that changes it alone).
//
// Once a second the host gives the frames that took longer than a frame and the times the
// sound ran out during that second; each shown frame at full speed gives its work and the part
// of it drawn at the 3D resolution (as for res_auto.h). A second is slow with kLateFrames late
// frames or kStarves sound gaps. The PC does not keep up when kSlowNeeded of the last kWindow
// seconds were slow, and the 3D resolution is a real part of the work (kSharePermille of it):
// otherwise a lower resolution would not help. A scene load or a short heavy moment (a few
// seconds) is left alone, as are the first kStartSettleNs (the game loading) and the first
// kSettleNs after the pacing starts over (the pause menu, a pause, a savestate, a change of
// scale). The seconds with fast forward, rewinding, the benchmark or Auto are not judged.
//
// The suggestion: the highest of the menu's scales under the current one whose predicted work,
// (W - S) + S * n² / c² as in res_auto.h, fits kTargetPermille of a frame; at least one step
// down, and never below ×2 (the default), so the notice is only for scales above ×2.
// It is offered once per session: whatever the answer, or none, the game does not ask again.
// Pure logic, without SDL: tested alone by runtime/tests/test_perf_warning.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace frontend {

class SlowWarning {
public:
    static constexpr std::array<int, 6> kSteps{1, 2, 3, 4, 6, 8};  // the menu's
    static constexpr int kLowestOffer = 2;      // the default 3D resolution: never offered lower
    static constexpr uint64_t kSecond = 1000000000ull;
    static constexpr int kLateFrames = 6;       // frames over a frame's time in a second: slow
    static constexpr int kStarves = 2;          // times the sound ran out in a second: slow
    static constexpr int kWindow = 10;          // the last seconds judged...
    static constexpr int kSlowNeeded = 8;       // ...of which this many slow: the PC does not keep up
    static constexpr int kMinFrames = 30;       // shown frames measured over the window, at least
    static constexpr int kSharePermille = 250;  // the share of the work drawn at the 3D resolution
    static constexpr int kTargetPermille = 700; // the predicted work aimed at, per thousand of a frame
    static constexpr uint64_t kStartSettleNs = 20 * kSecond;  // after the start: not judged
    static constexpr uint64_t kSettleNs = 2 * kSecond;        // after the pacing starts over

    void configure(uint64_t now) {
        done_ = false;
        from_ = to_ = 0;
        restart(now);
        settle_until_ = now + kStartSettleNs;
    }

    // The pacing starts over (pause, menu, savestate) or a second is not judged: the window too.
    void restart(uint64_t now) {
        if (settle_until_ < now + kSettleNs) settle_until_ = now + kSettleNs;
        seconds_ = 0;
        next_ = 0;
        frames_ = 0;
        work_ = scaled_ = 0;
    }

    // A shown frame at full speed: its work and the part of it drawn at the 3D resolution (ns).
    void frame(uint64_t work_ns, uint64_t scaled_ns) {
        frames_++;
        work_ += double(work_ns);
        scaled_ += double(scaled_ns < work_ns ? scaled_ns : work_ns);
    }

    // Once a second, at `now`: the 3D resolution in use (chosen by hand), the frames over a
    // frame's time and the times the sound ran out during the second, and a frame's time (ns).
    // True once, when the player is to be told; then from() and to().
    bool second(uint64_t now, int scale, int late_frames, int starves, uint64_t period_ns) {
        if (done_) return false;
        if (now < settle_until_ || scale != scale_) {
            const bool changed = scale != scale_;
            scale_ = scale;
            frames_ = 0;
            work_ = scaled_ = 0;
            if (changed) restart(now);
            return false;
        }
        Second& s = window_[std::size_t(next_)];
        s = {late_frames >= kLateFrames || starves >= kStarves, frames_, work_, scaled_};
        next_ = (next_ + 1) % kWindow;
        if (seconds_ < kWindow) seconds_++;
        frames_ = 0;
        work_ = scaled_ = 0;
        if (seconds_ < kWindow || scale <= kLowestOffer || !period_ns) return false;
        int slow = 0, frames = 0;
        double work = 0, scaled = 0;
        for (const Second& w : window_) {
            slow += w.slow ? 1 : 0;
            frames += w.frames;
            work += w.work;
            scaled += w.scaled;
        }
        if (slow < kSlowNeeded || frames < kMinFrames) return false;
        work_avg_ = work / frames;
        scaled_avg_ = scaled / frames;
        slow_seconds_ = slow;
        // Mostly work outside the 3D resolution (the game itself, a load): lowering would not help.
        if (scaled_avg_ * 1000 < work_avg_ * kSharePermille) return false;
        const double target = double(period_ns) * kTargetPermille / 1000;
        int to = kLowestOffer;
        for (int n : kSteps) {
            if (n > kLowestOffer && n < scale && predicted(n) <= target) to = n;
        }
        from_ = scale;
        to_ = to;
        done_ = true;
        return true;
    }

    // Asked once: never again this session.
    void stop() { done_ = true; }
    bool done() const { return done_; }
    int from() const { return from_; }
    int to() const { return to_; }
    int slow_seconds() const { return slow_seconds_; }
    // The window's averages (ns) when it was judged, for the log.
    double work_ns() const { return work_avg_; }
    double scaled_ns() const { return scaled_avg_; }
    // The work predicted at `scale` from the judged window (ns).
    double predicted(int scale) const {
        const double c = scale_ > 0 ? scale_ : 1, rest = work_avg_ > scaled_avg_ ? work_avg_ - scaled_avg_ : 0;
        return rest + scaled_avg_ * (double(scale) * scale) / (c * c);
    }

private:
    struct Second {
        bool slow = false;
        int frames = 0;
        double work = 0, scaled = 0;
    };
    std::array<Second, kWindow> window_{};
    int seconds_ = 0, next_ = 0;
    int frames_ = 0;
    double work_ = 0, scaled_ = 0;
    int scale_ = 0;
    uint64_t settle_until_ = 0;
    bool done_ = false;
    int from_ = 0, to_ = 0, slow_seconds_ = 0;
    double work_avg_ = 0, scaled_avg_ = 0;
};

}  // namespace frontend
