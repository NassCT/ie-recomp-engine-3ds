#pragma once
// Who walks on the snow that lies (snow_cover.h) leaves footprints, which new snow fills again. People are found by the
// shadow the game draws under them. Only shapes and numbers here, without the game (test_weather_volume).
#include "weather.h"

#include <array>
#include <cmath>
#include <vector>

namespace pica::weather {

class Footprints {
public:
    using P = std::array<float, 3>;
    struct Print {
        P at{};
        float ux = 0, uz = 1; // the way it goes
        double filled = -2;   // how much snow had come down when it was made
    };
    static constexpr uint32_t kMost = 480; // then the oldest go
    static constexpr float kLong = .21f, kWide = .095f;

    // Who stands there in this picture. `snow`: how hard it falls.
    void walk(const std::vector<P> &standing, float snow, double seconds) {
        if (seconds < last_ || seconds > last_ + 2) feet_.clear(); // another moment: nobody walked from there to here
        if (seconds > last_) fallen_ += (seconds - last_) * double(snow) / kFills;
        last_ = seconds;
        for (Foot &f : feet_) f.seen = false;
        for (const P &p : standing) {
            Foot *nearest = nullptr;
            float best = .9f;
            for (Foot &f : feet_) {
                const float d = std::hypot(f.at[0] - p[0], f.at[2] - p[2]) + std::fabs(f.at[1] - p[1]);
                if (!f.seen && d < best) best = d, nearest = &f;
            }
            if (!nearest) {
                feet_.push_back({p, p, seconds, false, true});
                continue;
            }
            nearest->seen = true, nearest->seconds = seconds, nearest->at = p;
            const float dx = p[0] - nearest->last[0], dz = p[2] - nearest->last[2], gone = std::hypot(dx, dz);
            if (gone < kStride) continue;
            nearest->left = !nearest->left, nearest->last = p;
            const float ux = dx / gone, uz = dz / gone, side = nearest->left ? kApart : -kApart;
            prints_[next_] = {{p[0] - uz * side, p[1], p[2] + ux * side}, ux, uz, fallen_}, next_ = (next_ + 1) % kMost;
        }
        std::erase_if(feet_, [&](const Foot &f) { return f.seconds < seconds - .5; });
    }
    void clear() { prints_.fill({}), feet_.clear(), next_ = 0, fallen_ = 0; }
    // 1: just made, 0: filled again, or none.
    float deep(const Print &p) const { return float(std::max(0.0, 1 - (fallen_ - p.filled))); }
    const std::array<Print, kMost> &prints() const { return prints_; }

private:
    static constexpr double kFills = 50; // seconds of the hardest snow
    static constexpr float kStride = .58f, kApart = .13f;
    struct Foot {
        P at, last;
        double seconds;
        bool left, seen;
    };
    std::array<Print, kMost> prints_{};
    std::vector<Foot> feet_;
    size_t next_ = 0;
    double last_ = 0, fallen_ = 0;
};

} // namespace pica::weather
