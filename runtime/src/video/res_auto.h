#pragma once
// Automatic 3D resolution controller ([video] resolution_3d = auto) for the 3DS engine.
//
// Modeled after the DS engine's AutoResolution controller: tracks frame rendering work over
// 0.5 s windows and selects the highest 3D scale in {1, 2, 3, 4, 6, 8} that stays comfortably within
// the frame budget without oscillating:
//   - Startup settle: ignores the first 5 s (boot / initial scene load).
//   - Step down: 3 consecutive over-budget windows (> 90 % of budget, 1.5 s) step down to the
//     highest scale predicted <= 70 % of budget, with a x2 floor against transient spikes
//     (stepping from x2 down to x1 requires 8 consecutive over-budget windows, 4 s).
//     If non-3D work alone fills > 60 % of the budget, or if a scale fails within 10 s of a
//     step-up trial, step down by one level only.
//     Any scale left for being too slow is blocked for 30 s, doubling up to 8 min on repeat.
//   - Slow frames: `frame` is also called when the console shows the same picture again, with next to no work, so
//     the average says how busy the renderer is, and a game that has slowed down leaves it idle half of the time.
//     The game draws 30 pictures a second at most: one that takes over 80 % of 1/30 s on average, most of it at
//     the 3D scale, counts as over budget too, and a scale is only tried if its pictures would take 70 % or less.
//   - Step up: 10 consecutive 3D windows (5 s) where the next scale is predicted <= 70 % of
//     budget (<= 60 % if that scale previously failed), at least 10 s after the last change and
//     past any backoff block -> step up by 1. Pure-2D windows neither advance nor reset the
//     step-up counter.
//
// Pure header with zero SDL dependencies, tested standalone in Release by runtime/tests/test_res_auto.cpp.

#include <algorithm>
#include <array>
#include <cstdint>

namespace pica {

// Combines PICA/GX render work and SDL presentation timings into (work_ns, scaled_ns) while
// ignoring idle VSync waits on healthy frames and still catching genuine GPU VBlank misses.
inline void effective_auto_work_ns(uint64_t pica_work_ns, uint64_t pica_scaled_ns, uint64_t pica_cmd_ns,
                                   uint64_t sdl_pre_present_ns, uint64_t sdl_total_present_ns,
                                   uint64_t present_elapsed_ns, uint64_t budget_ns, bool hw_vsync,
                                   uint64_t &out_work_ns, uint64_t &out_scaled_ns) {
    const uint64_t clamped_scaled = std::min(pica_scaled_ns, pica_work_ns);
    const uint64_t raw_work = pica_work_ns + sdl_pre_present_ns;
    uint64_t work = raw_work;
    uint64_t scaled = clamped_scaled + sdl_pre_present_ns;

    if (!hw_vsync) {
        if (sdl_total_present_ns > work) {
            const uint64_t extra = sdl_total_present_ns - work;
            work = sdl_total_present_ns;
            scaled += extra;
        }
    } else if (budget_ns > 0 && present_elapsed_ns > budget_ns + budget_ns / 4) {
        // Missed VBlank despite hardware VSync: count the real stall time minus non-scaled CPU work.
        if (present_elapsed_ns > work) {
            work = present_elapsed_ns;
            const uint64_t non_scaled = std::min(present_elapsed_ns, pica_cmd_ns);
            scaled = std::max(scaled, present_elapsed_ns - non_scaled);
        }
    }

    out_work_ns = work;
    out_scaled_ns = std::min(scaled, work);
}

class AutoResolution {
public:
    static constexpr std::array<int, 6> kSteps{1, 2, 3, 4, 6, 8};
    static constexpr int kStartScale = 2; // default starting scale for Auto
    static constexpr uint64_t kSecond = 1'000'000'000ull;
    static constexpr uint64_t kWindowNs = kSecond / 2;       // 0.5 s averaging window
    static constexpr int kMinWindowFrames = 8;               // minimum frames to judge a window
    static constexpr uint64_t kSettleNs = kSecond / 2;       // settle time after scale change / restart
    static constexpr uint64_t kStartSettleNs = 5 * kSecond;  // startup settle (boot / loading)
    static constexpr int kTargetPermille = 700;              // target predicted work (70 % of budget)
    static constexpr int kOverPermille = 900;                // over-budget threshold (90 % of budget)
    static constexpr int kOverWindows = 3;                   // 1.5 s consecutive over-budget -> step down
    static constexpr int kFloorWindows = 8;                  // 4.0 s consecutive over-budget -> x2 to x1
    static constexpr int kFloorIndex = 1;                    // x2 floor against transient spikes
    static constexpr int kRetryPermille = 600;               // stricter 60 % target when retrying a failed scale
    static constexpr int kRestPermille = 600;                // high non-3D share -> step down one level only
    static constexpr int kUpWindows = 10;                    // 5.0 s consecutive 3D windows -> step up
    static constexpr uint64_t kCooldownNs = 10 * kSecond;    // cooldown after any change before stepping up
    static constexpr uint64_t kBlockNs = 30 * kSecond;       // initial block on a scale that failed
    static constexpr uint64_t kMaxBlockNs = 480 * kSecond;   // exponential backoff cap (8 min)
    static constexpr uint64_t kPictureNs = kSecond / 30;     // the time of one of the game's pictures
    static constexpr int kSlowPicturePermille = 800;         // a picture over 80 % of it -> over budget
    static constexpr int k3dPermille = 250;                  // >= 25 % frames with 3D -> counts as 3D window

    void configure(uint64_t now, int start = kStartScale, int max_scale = kSteps.back()) {
        max_ = std::clamp(max_scale, 1, kSteps.back());
        index_ = 0;
        for (size_t i = 0; i < kSteps.size(); i++) {
            if (kSteps[i] <= std::min(start, max_)) index_ = int(i);
        }
        blocked_until_.fill(0);
        block_ns_.fill(kBlockNs);
        went_up_ = false;
        changed_at_ = now;
        restart(now);
        settle_until_ = now + kStartSettleNs;
    }

    // Resets the current window and hysteresis streaks after pause, fast-forward, focus loss, or
    // display mode transitions.
    void restart(uint64_t now) {
        settle_until_ = now + kSettleNs;
        clear_window(now);
        over_ = 0;
        under_ = 0;
    }

    // Feeds one shown frame at timestamp `now` (ns). `picture_ns`: the work of the picture the game drew for it, and
    // `picture_scaled_ns` its part at the 3D scale (0: the same picture again). Returns true when scale() changed.
    bool frame(uint64_t now, uint64_t work_ns, uint64_t scaled_ns, bool drew_3d, int shown_scale,
               uint64_t period_ns, uint64_t picture_ns = 0, uint64_t picture_scaled_ns = 0) {
        if (shown_scale != scale() || now < settle_until_ || !period_ns) return false;
        if (!frames_) window_start_ = now;
        frames_++;
        work_ += double(work_ns);
        scaled_ += double(std::min(scaled_ns, work_ns));
        frames_3d_ += drew_3d ? 1 : 0;
        if (picture_ns) {
            pictures_++;
            picture_work_ += double(picture_ns);
            picture_scaled_ += double(std::min(picture_scaled_ns, picture_ns));
        }
        if (now - window_start_ < kWindowNs || frames_ < kMinWindowFrames) return false;
        return judge(now, double(period_ns));
    }

    int scale() const { return kSteps[size_t(index_)]; }
    double work_ns() const { return last_work_; }
    double scaled_ns() const { return last_scaled_; }

    double predicted(int target_scale) const {
        const double c = double(scale());
        const double rest = std::max(0.0, last_work_ - last_scaled_);
        return rest + last_scaled_ * (double(target_scale) * double(target_scale)) / (c * c);
    }

    // the same for one of the game's pictures (0: none measured)
    double predicted_picture(int target_scale) const {
        const double c = double(scale());
        return last_picture_ - last_picture_scaled_ +
               last_picture_scaled_ * (double(target_scale) * double(target_scale)) / (c * c);
    }

private:
    bool judge(uint64_t now, double period) {
        last_work_ = work_ / double(frames_);
        last_scaled_ = scaled_ / double(frames_);
        last_picture_ = pictures_ ? picture_work_ / double(pictures_) : 0.0;
        last_picture_scaled_ = pictures_ ? picture_scaled_ / double(pictures_) : 0.0;
        const bool drew_3d = frames_3d_ * 1000 >= frames_ * k3dPermille;
        clear_window(now);

        const double target = period * double(kTargetPermille) / 1000.0;
        const bool slow_pictures = last_picture_ > double(kPictureNs) * double(kSlowPicturePermille) / 1000.0 &&
                                   last_picture_scaled_ * 2.0 > last_picture_;
        const double picture_target = double(kPictureNs) * double(kTargetPermille) / 1000.0;
        over_ = slow_pictures || last_work_ > period * double(kOverPermille) / 1000.0 ? over_ + 1 : 0;
        const bool down = index_ > kFloorIndex ? over_ >= kOverWindows : (index_ > 0 && over_ >= kFloorWindows);
        if (down) {
            const int floor = index_ > kFloorIndex ? kFloorIndex : 0;
            int to = floor;
            for (int i = index_ - 1; i > floor; i--) {
                if (predicted(kSteps[size_t(i)]) <= target && predicted_picture(kSteps[size_t(i)]) <= picture_target) {
                    to = i;
                    break;
                }
            }
            if (last_work_ - last_scaled_ > period * double(kRestPermille) / 1000.0) {
                to = std::max(to, index_ - 1);
            }
            if (went_up_ && now - changed_at_ < kCooldownNs) {
                to = std::max(to, index_ - 1);
            }
            blocked_until_[size_t(index_)] = now + block_ns_[size_t(index_)];
            block_ns_[size_t(index_)] = std::min(block_ns_[size_t(index_)] * 2, kMaxBlockNs);
            change(now, to);
            return true;
        }

        const int up = index_ + 1;
        if (up >= int(kSteps.size()) || kSteps[size_t(up)] > max_) return false;
        if (!drew_3d) return false;
        const bool previously_failed = blocked_until_[size_t(up)] != 0;
        const double limit = previously_failed ? (period * double(kRetryPermille) / 1000.0) : target;
        if (predicted(kSteps[size_t(up)]) > limit || predicted_picture(kSteps[size_t(up)]) > picture_target) {
            under_ = 0;
            return false;
        }
        under_++;
        if (under_ >= kUpWindows && now - changed_at_ >= kCooldownNs && now >= blocked_until_[size_t(up)]) {
            change(now, up);
            return true;
        }
        return false;
    }

    void change(uint64_t now, int to) {
        went_up_ = to > index_;
        index_ = to;
        changed_at_ = now;
        restart(now);
    }

    void clear_window(uint64_t now) {
        window_start_ = now;
        frames_ = 0;
        frames_3d_ = 0;
        pictures_ = 0;
        work_ = 0.0;
        scaled_ = 0.0;
        picture_work_ = 0.0;
        picture_scaled_ = 0.0;
    }

    int index_ = 1; // x2
    int max_ = kSteps.back();
    uint64_t changed_at_ = 0;
    uint64_t settle_until_ = 0;
    uint64_t window_start_ = 0;
    int frames_ = 0;
    int frames_3d_ = 0;
    double work_ = 0.0;
    double scaled_ = 0.0;
    double last_work_ = 0.0;
    double last_scaled_ = 0.0;
    int pictures_ = 0;
    double picture_work_ = 0.0;
    double picture_scaled_ = 0.0;
    double last_picture_ = 0.0;
    double last_picture_scaled_ = 0.0;
    int over_ = 0;
    int under_ = 0;
    bool went_up_ = false;
    std::array<uint64_t, kSteps.size()> blocked_until_{};
    std::array<uint64_t, kSteps.size()> block_ns_{kBlockNs, kBlockNs, kBlockNs, kBlockNs};
};

} // namespace pica
