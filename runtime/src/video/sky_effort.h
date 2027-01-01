#pragma once
// How much the added weather is lightened on a machine that does not keep up, drawn by the processor: from 0 to 1 of
// weather::Air::ease, little by little so that nothing is seen to jump.
//
// Each picture of the game gives the work it took to draw. Besides it the game has its own to do, about a third of the
// time of a picture, which is 1/30 s; past the rest, pictures are left out. Every half second (a window) is judged by
// its average:
//   - lighter: three windows in a row above 64 % of the time of a picture;
//   - back: 10 seconds under 45 %. When it is needed again within 20 seconds, the next try waits twice as long (at most
//     8 minutes): it does not come and go.
// A change takes two seconds, and is not judged meanwhile.
// Pure logic, without SDL: tested alone by runtime/tests/test_sky_effort.cpp.

#include <algorithm>
#include <cstdint>

namespace pica {

class SkyEffort {
public:
    static constexpr uint64_t kSecond = 1'000'000'000ull, kPictureNs = kSecond / 30;
    static constexpr uint64_t kWindowNs = kSecond / 2, kGlideNs = 2 * kSecond, kGapNs = kSecond / 2;
    static constexpr uint64_t kTrialNs = 20 * kSecond, kRestNs = 10 * kSecond, kMaxRestNs = 480 * kSecond;
    static constexpr int kMinPictures = 4, kOverWindows = 3, kOverPermille = 640, kUnderPermille = 450;

    // `pictures` of the game were drawn since the last call, in `work` in all. True when the weather starts to change.
    bool drawn(uint64_t now, uint64_t work, uint64_t pictures) {
        const uint64_t since = now - last_;
        last_ = now;
        if (since > kGapNs) { // paused, or there was no weather
            clear(now), over_ = 0, under_since_ = now;
            return false;
        }
        const float way = float(double(since) / double(kGlideNs)), to = light_ ? 1.0f : 0.0f;
        ease_ = ease_ < to ? std::min(to, ease_ + way) : std::max(to, ease_ - way);
        if (ease_ != to) {
            clear(now), over_ = 0, under_since_ = now;
            return false;
        }
        pictures_ += pictures, work_ += work;
        if (now - window_ < kWindowNs || pictures_ < kMinPictures) return false;
        mean_ = work_ / pictures_;
        const uint64_t share = mean_ * 1000 / kPictureNs;
        clear(now);
        over_ = share > kOverPermille ? over_ + 1 : 0;
        if (share > kUnderPermille) under_since_ = now;
        if (!light_ && over_ >= kOverWindows) {
            if (tried_ && now - tried_ < kTrialNs) rest_ = std::min(rest_ * 2, kMaxRestNs);
            tried_ = 0, light_ = true;
            return true;
        }
        if (light_ && now - under_since_ >= rest_) {
            tried_ = now, light_ = false;
            return true;
        }
        return false;
    }

    bool light() const { return light_; }
    float ease() const { return ease_; }
    uint64_t mean_ns() const { return mean_; } // of a picture of the last window, for the log

private:
    void clear(uint64_t now) { window_ = now, pictures_ = 0, work_ = 0; }
    bool light_ = false;
    int over_ = 0;
    float ease_ = 0;
    uint64_t pictures_ = 0, work_ = 0, mean_ = 0;
    uint64_t last_ = 0, window_ = 0, under_since_ = 0, tried_ = 0, rest_ = kRestNs;
};

} // namespace pica
