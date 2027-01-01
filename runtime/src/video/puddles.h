#pragma once
// The puddles of the weather that knows the scenery (weather_volume.h): they fill under the rain in the hollows of the
// flat ground, and dry after it. They show the sky, the dark of what stands behind them and the lamps, on a surface
// that the drops shake. Only shapes and numbers here, without the game (test_weather_volume).
#include "lamps.h"
#include "weather.h"

#include <vector>

namespace pica::weather {

// What a weather leaves on the ground of a place: it comes little by little, and goes slower.
class Left {
public:
    // The time that goes by, wherever nothing else is drawn too; `full`: what this weather leaves in the end. `settled`: it
    // was there before one came, and so was what it leaves; else it has just begun. True in a new place.
    bool pass(std::string_view map, float full, bool settled, double seconds, float comes, float goes) {
        const bool fresh = !known_ || map != std::string_view(map_.data(), map_.size()) || seconds < last_;
        if (fresh) {
            much_ = settled ? full : 0, known_ = true;
            for (size_t i = 0; i < map_.size(); i++) map_[i] = i < map.size() ? map[i] : '\0';
        } else {
            const float passed = float(seconds - last_);
            much_ = much_ < full ? std::min(full, much_ + passed / comes) : std::max(full, much_ - passed / goes);
        }
        last_ = seconds;
        return fresh;
    }
    void clear() { known_ = false, much_ = 0; }
    float much() const { return much_; }

private:
    std::array<char, 7> map_{};
    double last_ = 0;
    float much_ = 0;
    bool known_ = false;
};

class Puddles {
public:
    static constexpr int kSide = Plot::kSide * 2; // cells of a quarter of a unit
    static constexpr float kCell = Plot::kCell / 2;
    static constexpr float kMargin = .06f; // the wet ground around the water

    void pass(std::string_view map, float rain, bool settled, double seconds) {
        if (left_.pass(map, rain > 0 ? .5f + .5f * rain : 0, settled, seconds, 75, 150)) hollow_.clear();
    }
    // Where the hollows are, around the camera.
    void lay(const Ground &ground, std::span<const Lamp> lamps) {
        if (wet() > 0 && (hollow_.empty() || !(plot_ == ground.plot()))) move(ground.plot(), lamps, hollow_.empty());
    }
    void clear() { left_.clear(); }
    float wet() const { return left_.much(); }

    // How far a corner of the grid is under water; below 0 out of it, by at most kMargin where the ground is wet. -1: far
    // from any, or not on the ground known.
    float depth(const Ground &ground, int i, int k) const {
        if (wet() <= 0 || hollow_.empty() || i < 0 || k < 0 || i >= kSide - 2 || k >= kSide - 2) return -1;
        const float h = hollow_[size_t(k) * size_t(kSide) + size_t(i)] - between(.86f, .635f, wet());
        if (h <= -.25f) return -1;
        const int a = i / 2, b = k / 2, c = (i + 1) / 2, d = (k + 1) / 2;
        const float open = .25f * (ground.open(a, b) + ground.open(c, b) + ground.open(a, d) + ground.open(c, d));
        return open <= 0 ? -1 : h - .28f * (1 - open); // drawing back from a wall or a kerb
    }
    float depth_at(const Ground &ground, float x, float z) const {
        return depth(ground, int(std::floor(x / kCell + .5f)) - plot_.x * 2, int(std::floor(z / kCell + .5f)) - plot_.z * 2);
    }
    const Plot &plot() const { return plot_; }

private:
    // Soft noise in three sizes; and one hollow at the foot of each lamp, on the side one looks from, to see it in the water.
    static float hollow(int wx, int wz, std::span<const Lamp> lamps) {
        const double x = double(wx) * kCell, z = double(wz) * kCell;
        float foot = 0;
        for (const Lamp &l : lamps) foot = std::max(foot, 1 - smooth(float(std::hypot((x - double(l.x)) / 1.5, z - double(l.z) - 2.2)) / 2.4f));
        return .16f * foot + .62f * soft_noise(x / 2.9, z / 2.3, 91) + .32f * soft_noise(x / 1.4, z / 1.1, 92) + .06f * soft_noise(x / .8, z / .8, 93);
    }
    void move(Plot to, std::span<const Lamp> lamps, bool empty) {
        std::vector<float> next(size_t(kSide) * size_t(kSide));
        const int dx = (to.x - plot_.x) * 2, dz = (to.z - plot_.z) * 2;
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) {
                const int a = i + dx, b = k + dz;
                const bool kept = !empty && a >= 0 && b >= 0 && a < kSide && b < kSide;
                next[size_t(k) * size_t(kSide) + size_t(i)] = kept ? hollow_[size_t(b) * size_t(kSide) + size_t(a)] : hollow(to.x * 2 + i, to.z * 2 + k, lamps);
            }
        hollow_.swap(next), plot_ = to;
    }

    Plot plot_;
    std::vector<float> hollow_;
    Left left_;
};

// What the water shows at a point: the way the look bounces off it, followed over the heights of the scenery.
class Mirror {
public:
    Mirror(const Relief &relief, const Lamplight &lamps, const Camera &c, float rain, double seconds)
        : relief_(relief), lamps_(lamps), eye_(c.eye()), right_{c.view[0][0], c.view[0][2]}, shake_(.02f + .09f * rain), seconds_(seconds) {}
    // `light`: of the hour, on what is not a lamp.
    Tint colour(float x, float y, float z, Tint light, float &lamp) const {
        float dx = x - eye_[0], dy = y - eye_[1], dz = z - eye_[2];
        const float n = length(dx, dy, dz);
        dx /= n, dy /= -n, dz /= n;
        dx += shake_ * (soft_noise(x * 2.2 + seconds_ * 2.6, z * 2.2, 95) - .5f) * 2;
        dz += shake_ * (soft_noise(x * 2.2, z * 2.2 - seconds_ * 2.3, 96) - .5f) * 2;
        float open = 1;
        for (const float s : {.5f, 1.2f, 2.2f, 3.6f, 5.5f, 9.0f})
            open = std::min(open, clear(x + dx * s, z + dz * s, y + .15f + dy * s, .5f + .15f * s));
        open = smooth(open);
        lamp = 0;
        for (const Lamp &l : lamps_.lamps) {
            if (std::fabs(x - l.x) > 6 || std::fabs(z - l.z) > 6) continue; // it shows near its foot
            l.each([&](float at_x, float at_z, float share) {
                float lx = at_x - x, ly = l.y - y, lz = at_z - z;
                const float far = length(lx, ly, lz);
                lx = lx / far - dx, ly = ly / far - dy, lz = lz / far - dz;
                const float across = lx * right_[0] + lz * right_[1], along2 = std::max(0.0f, lx * lx + ly * ly + lz * lz - across * across);
                lamp += share * std::exp(-across * across / .010f - along2 / .10f);
            });
        }
        lamp = (1 - std::exp(-1.2f * lamp)) * lamps_.on;
        // The clouds of the rain, lighter and darker, far above: they go by with the look, not with the ground. Their grey
        // keeps only some of the colour of the hour, or the water would look like the earth under it.
        const float cloud = smooth((soft_noise(double(dx / dy) * 2.6 + seconds_ * .02, double(dz / dy) * 2.6, 97) - .28f) * 2.3f);
        const Tint above = daylight::mix({.27f, .33f, .42f}, {.62f, .71f, .82f}, cloud);
        // And the clouds of the night are darker than what the night leaves of the ground.
        const float grey = (light.r + light.g + light.b) / 3, dark = .35f + .65f * std::min(1.0f, grey);
        return daylight::mix({.13f, .16f, .21f}, above, open) * daylight::mix(light, {grey, grey, grey}, .6f) * Tint{dark, dark, dark};
    }

private:
    // How much of the sky shows past what stands there, 0 to 1: between the four cells around, or a post makes squares.
    float clear(float x, float z, float y, float soft) const {
        const float at_x = x / Plot::kCell - float(relief_.plot.x), at_z = z / Plot::kCell - float(relief_.plot.z);
        const int i = whole(at_x), k = whole(at_z);
        const float u = at_x - float(i), v = at_z - float(k);
        const auto past = [&](int di, int dk) { return std::clamp(.5f + (y - relief_.cell(i + di, k + dk)) / soft, 0.0f, 1.0f); };
        return between(between(past(0, 0), past(1, 0), u), between(past(0, 1), past(1, 1), u), v);
    }

    const Relief &relief_;
    const Lamplight &lamps_;
    const std::array<float, 3> eye_;
    const std::array<float, 2> right_;
    const float shake_;
    const double seconds_;
};

} // namespace pica::weather
