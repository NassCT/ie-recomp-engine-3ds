#pragma once
// A trial within the weather trial (NTR_WEATHER_VOLUME=1, in three places): weather that knows the shape of the scenery.
// Each picture's world is laid down as a map of heights around the camera. The rain stops at the first roof below it and
// splashes there, and fills puddles; the mist is a fluid that the wind pushes along the ground, around the walls and the
// people walking. The street lamps light them all as the day goes.
// Only shapes and numbers here, without the game (test_weather_volume).
#include "lamps.h"
#include "puddles.h"
#include "weather.h"

#include <string>
#include <vector>

namespace pica::weather {

// Mark's street, the station's square, the forecourt of the Football Federation: level ground.
inline bool volume_place(std::string_view map) { return map == "mr02b05" || map == "mr02b07" || map == "mr20b05"; }

// The way back from what the console's programs give out to the world.
class Unproject {
public:
    explicit Unproject(const Camera &c) : c_(c) {
        const float (&p)[4][4] = c.projection;
        const float a[3][3] = {{p[0][0], p[0][1], p[0][2]}, {p[1][0], p[1][1], p[1][2]}, {p[3][0], p[3][1], p[3][2]}};
        const auto minor = [&](int r, int k) {
            const int r1 = (r + 1) % 3, r2 = (r + 2) % 3, k1 = (k + 1) % 3, k2 = (k + 2) % 3;
            return a[r1][k1] * a[r2][k2] - a[r1][k2] * a[r2][k1];
        };
        const float det = a[0][0] * minor(0, 0) + a[0][1] * minor(0, 1) + a[0][2] * minor(0, 2);
        valid_ = std::isfinite(det) && std::fabs(det) > 1e-6f;
        for (int r = 0; r < 3 && valid_; r++)
            for (int k = 0; k < 3; k++) back_[r][k] = minor(k, r) / det;
    }
    bool valid() const { return valid_; }
    std::array<float, 3> world(const float *clip) const {
        const float from[3] = {clip[0] - c_.projection[0][3], clip[1] - c_.projection[1][3], clip[3] - c_.projection[3][3]};
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = back_[r][0] * from[0] + back_[r][1] * from[1] + back_[r][2] * from[2] - c_.view[r][3];
        std::array<float, 3> out{};
        for (size_t i = 0; i < 3; i++) out[i] = c_.view[0][i] * v[0] + c_.view[1][i] * v[1] + c_.view[2][i] * v[2];
        return out;
    }

private:
    const Camera &c_;
    float back_[3][3]{};
    bool valid_ = false;
};

// The mist over the ground, seen from above: how much of it in each cell, and where it goes. An incompressible fluid
// (its push on itself solved a few times over), carried by the wind, stopped by what stands higher than the knees.
class MistField {
public:
    static constexpr float kStep = 1.0f / 30;
    // `strength`: how hard it blows, 0 to 1. The clock may stand still (a pause, a photo): nothing moves then.
    // `walker`: where the player is; walking pushes the mist aside and drags it along.
    void step(const Relief &relief, float strength, double seconds, std::array<float, 2> walker) {
        const bool first = !known_ || seconds < last_ || seconds > last_ + 1;
        if (first || !(relief.plot == plot_)) move(relief.plot, first);
        mark(relief);
        const float passed = float(seconds - last_);
        walks_ = {};
        if (!first && passed > .01f && std::hypot(walker[0] - walker_[0], walker[1] - walker_[1]) < 14 * passed)
            walks_ = {(walker[0] - walker_[0]) / passed, (walker[1] - walker_[1]) / passed};
        if (first || passed > .01f) walker_ = walker;
        if (first) {
            for (int k = 0; k < kSide; k++)
                for (int i = 0; i < kSide; i++) dense_[Plot::at(i, k)] = solid_[Plot::at(i, k)] ? 0 : bank(i, k, seconds);
            last_ = seconds - 1, known_ = true; // a second of it, for the wind to find its way
        }
        for (; last_ + kStep <= seconds; last_ += kStep) advance(1.2f + 3.2f * strength, last_);
    }
    float dense(int i, int k) const { return inside(i, k) ? dense_[Plot::at(i, k)] : 0; }
    bool solid(int i, int k) const { return inside(i, k) && solid_[Plot::at(i, k)]; }
    std::array<float, 2> way(int i, int k) const { return inside(i, k) ? std::array{u_[Plot::at(i, k)], w_[Plot::at(i, k)]} : std::array{0.0f, 0.0f}; }
    const Plot &plot() const { return plot_; }

private:
    static constexpr int kSide = Plot::kSide;
    static bool inside(int i, int k) { return i >= 0 && k >= 0 && i < kSide && k < kSide; }
    // Banks and clearings that drift, from three sizes of soft noise.
    float bank(int i, int k, double seconds) const {
        const double x = double(plot_.x + i) * Plot::kCell - seconds * .9, z = double(plot_.z + k) * Plot::kCell - seconds * .3;
        const float n = .55f * soft_noise(x / 9, z / 9, 71) + .30f * soft_noise(x / 3.7, z / 3.7, 72) + .15f * soft_noise(x / 1.6, z / 1.6, 73);
        return std::clamp((n - .30f) * 2.7f, 0.0f, 1.0f);
    }
    void move(Plot to, bool empty) {
        const int dx = to.x - plot_.x, dz = to.z - plot_.z;
        const size_t cells = size_t(kSide) * kSide;
        for (auto *field : {&dense_, &u_, &w_, &push_}) {
            next_.assign(cells, 0);
            if (!empty && field->size() == cells)
                for (int k = 0; k < kSide; k++)
                    for (int i = 0; i < kSide; i++) next_[Plot::at(i, k)] = (*field)[Plot::at(std::clamp(i + dx, 0, kSide - 1), std::clamp(k + dz, 0, kSide - 1))];
            field->swap(next_);
        }
        next_.assign(cells, 0), other_.assign(cells, 0), solid_.assign(cells, 0), plot_ = to;
    }
    void mark(const Relief &relief) {
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) solid_[Plot::at(i, k)] = relief.stands(i, k);
    }
    float sample(const std::vector<float> &f, float x, float z) const {
        x = std::clamp(x, 0.0f, float(kSide) - 1.001f), z = std::clamp(z, 0.0f, float(kSide) - 1.001f);
        const int i = int(x), k = int(z);
        const float tx = x - float(i), tz = z - float(k);
        return std::lerp(std::lerp(f[Plot::at(i, k)], f[Plot::at(i + 1, k)], tx), std::lerp(f[Plot::at(i, k + 1)], f[Plot::at(i + 1, k + 1)], tx), tz);
    }
    void advance(float blow, double seconds) {
        const float reach = kStep / Plot::kCell;
        // carried along by itself, and pulled back towards the wind
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) {
                const size_t c = Plot::at(i, k);
                const float x = float(i) - u_[c] * reach, z = float(k) - w_[c] * reach;
                const bool edge = i == 0 || k == 0 || i == kSide - 1 || k == kSide - 1;
                const float pull = edge ? 1 : .06f;
                next_[c] = solid_[c] ? 0 : std::lerp(sample(u_, x, z), blow, pull);
                other_[c] = solid_[c] ? 0 : std::lerp(sample(w_, x, z), blow * .32f, pull);
            }
        u_.swap(next_), w_.swap(other_);
        const float pace = std::hypot(walks_[0], walks_[1]), x0 = walker_[0] / Plot::kCell - float(plot_.x), z0 = walker_[1] / Plot::kCell - float(plot_.z);
        for (int k = int(z0) - 5; pace > .5f && k <= int(z0) + 6; k++)
            for (int i = int(x0) - 5; i <= int(x0) + 6; i++) {
                if (!inside(i, k) || solid_[Plot::at(i, k)]) continue;
                const size_t c = Plot::at(i, k);
                const float near = 1 - smooth(std::hypot(float(i) - x0, float(k) - z0) / 5);
                u_[c] = std::lerp(u_[c], walks_[0], .5f * near), w_[c] = std::lerp(w_[c], walks_[1], .5f * near);
                dense_[c] *= 1 - .30f * near * std::min(1.0f, pace / 5);
            }
        // it cannot pile up nor go through a wall: around, then
        for (int turn = 0; turn < 16; turn++)
            for (int k = 1; k < kSide - 1; k++)
                for (int i = 1 + (k + turn) % 2; i < kSide - 1; i += 2) {
                    const size_t c = Plot::at(i, k);
                    if (solid_[c]) continue;
                    const float here = push_[c];
                    const auto beside = [&](size_t n) { return solid_[n] ? here : push_[n]; };
                    const float spread = .5f * (u_[c + 1] - u_[c - 1] + w_[c + size_t(kSide)] - w_[c - size_t(kSide)]);
                    push_[c] = .25f * (beside(c + 1) + beside(c - 1) + beside(c + size_t(kSide)) + beside(c - size_t(kSide)) - spread);
                }
        for (int k = 1; k < kSide - 1; k++)
            for (int i = 1; i < kSide - 1; i++) {
                const size_t c = Plot::at(i, k);
                if (solid_[c]) continue;
                const auto beside = [&](size_t n) { return solid_[n] ? push_[c] : push_[n]; };
                u_[c] -= .5f * (beside(c + 1) - beside(c - 1)), w_[c] -= .5f * (beside(c + size_t(kSide)) - beside(c - size_t(kSide)));
                u_[c] = std::clamp(u_[c], -12.0f, 12.0f), w_[c] = std::clamp(w_[c], -12.0f, 12.0f);
            }
        for (int k = 0; k < kSide; k++)
            for (int i = 0; i < kSide; i++) {
                const size_t c = Plot::at(i, k);
                next_[c] = solid_[c] ? 0 : sample(dense_, float(i) - u_[c] * reach, float(k) - w_[c] * reach);
            }
        dense_.swap(next_);
        // new banks form slowly, a quarter of the rows at a time
        for (int k = int(turn_++ % 4); k < kSide; k += 4)
            for (int i = 0; i < kSide; i++)
                if (float &d = dense_[Plot::at(i, k)]; !solid_[Plot::at(i, k)]) d = std::lerp(d, bank(i, k, seconds), .047f);
    }

    Plot plot_;
    std::vector<float> dense_, u_, w_, push_, next_, other_;
    std::vector<uint8_t> solid_;
    double last_ = 0;
    uint32_t turn_ = 0;
    std::array<float, 2> walker_{}, walks_{};
    bool known_ = false;
};

struct Volume {
    Relief relief;
    Ground ground;
    MistField mist;
    Puddles puddles;
    Lamplight lamps;
    std::string place;
    std::vector<float> seen; // this picture's world: three corners of x, y, z, w each, as the programs gave them
    static constexpr size_t kMost = 60000 * 12;
    void corner(const float *clip) { seen.insert(seen.end(), clip, clip + 4); }
    // Everything the picture's world has been seen to be: its heights, and the next step of the mist and of the water.
    bool settle(const Camera &c, const daylight::Look &look, const Air &air, std::string_view map, double seconds) {
        const Unproject back(c);
        if (!back.valid()) return seen.clear(), false;
        relief.begin(Plot::around(look.at[0], look.at[2]), look.at[1]);
        for (size_t i = 0; i + 12 <= seen.size(); i += 12)
            if (seen[i + 3] > 0 && seen[i + 7] > 0 && seen[i + 11] > 0) relief.triangle(back.world(&seen[i]), back.world(&seen[i + 4]), back.world(&seen[i + 8]));
        seen.clear();
        if (air.fog > 0) mist.step(relief, air.wind, seconds, {look.at[0], look.at[2]});
        if (map != place) ground.forget(), place = map;
        ground.survey(relief);
        puddles.step(ground, map, lamps.lamps, air.rain, seconds);
        return true;
    }
};

// Sheets of the mist one above the other, thinner as they go up, each with its own holes; and the splashes.
inline constexpr int kSheets = 7, kSheetSide = Plot::kSide / 2;
inline constexpr uint32_t kSplashes = 700, kSplashSides = 9, kSplashTriangles = kSplashSides * 2 + 3;
inline constexpr uint32_t kSplashFirst = uint32_t(kSheets * kSheetSide * kSheetSide * 2), kPuddleFirst = kSplashFirst + kSplashes * kSplashTriangles;
inline constexpr int kPuddleSide = 176; // the cells of the puddles drawn are fewer than that on a side
inline constexpr uint32_t kHaloFirst = kPuddleFirst + uint32_t(kPuddleSide * kPuddleSide * 4), kHaloSides = 16, kHaloTriangles = kHaloSides * 9;
inline constexpr uint32_t kVolumeTriangles = kHaloFirst + uint32_t(kMostLamps) * kHaloTriangles;
// The light on the ground, drawn apart: it multiplies what is there.
inline constexpr int kPoolSide = 32;
inline constexpr uint32_t kPoolTriangles = uint32_t(kMostLamps) * uint32_t(kPoolSide * kPoolSide * 2);

template <class Triangle>
class Surroundings {
public:
    Surroundings(const Volume &v, const Camera &c, const Air &air, Tint light, double seconds, Triangle &out)
        : v_(v), c_(c), air_(air), light_(light), seconds_(seconds), out_(out) {}
    // The ground under each lamp, brought back out of the night: its colour says how much is added of what is there.
    void pools() {
        for (size_t l = 0; l < v_.lamps.lamps.size(); l++) pool(uint32_t(l), v_.lamps.lamps[l]);
    }
    void draw() {
        if (v_.puddles.wet() > 0) puddles();
        if (v_.lamps.lit())
            for (size_t l = 0; l < v_.lamps.lamps.size(); l++) halo(uint32_t(l), v_.lamps.lamps[l]);
        if (air_.rain > 0)
            for (uint32_t i = 0; i < uint32_t(std::lround(float(kSplashes) * air_.rain)); i++) splash(i);
        if (air_.fog > 0)
            for (int s = 0; s < kSheets; s++) sheet(s);
    }

private:
    Corner corner(float x, float y, float z, Tint colour, float alpha) const {
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = c_.view[r][0] * x + c_.view[r][1] * y + c_.view[r][2] * z + c_.view[r][3];
        Corner k;
        for (int r = 0; r < 4; r++) k.clip[r] = c_.projection[r][0] * v[0] + c_.projection[r][1] * v[1] + c_.projection[r][2] * v[2] + c_.projection[r][3];
        k.rgba[0] = std::min(1.0f, colour.r * light_.r), k.rgba[1] = std::min(1.0f, colour.g * light_.g);
        k.rgba[2] = std::min(1.0f, colour.b * light_.b), k.rgba[3] = alpha;
        return k;
    }
    bool shown(const Corner &k) const { return k.clip[3] > .2f * c_.look && std::fabs(k.clip[0]) < 1.6f * k.clip[3] && std::fabs(k.clip[1]) < 2.8f * k.clip[3]; }

    static void add(Corner &k, float lamp) {
        k.rgba[0] = std::min(1.0f, k.rgba[0] + lamp * kLampLight.r), k.rgba[1] = std::min(1.0f, k.rgba[1] + lamp * kLampLight.g);
        k.rgba[2] = std::min(1.0f, k.rgba[2] + lamp * kLampLight.b);
    }

    void pool(uint32_t l, const Lamp &lamp) {
        constexpr int side = kPoolSide;
        constexpr float cell = 2 * Lamplight::kReach / float(side);
        std::array<Corner, size_t(side + 1)> before, now;
        for (int k = 0; k <= side; k++) {
            for (int i = 0; i <= side; i++) {
                const float dx = float(i) * cell - Lamplight::kReach, dz = float(k) * cell - Lamplight::kReach;
                const float much = v_.lamps.on * Lamplight::fall(std::hypot(dx, dz), 9);
                Corner &out = now[size_t(i)];
                out = corner(lamp.x + dx, v_.ground.under(lamp.x + dx, lamp.z + dz, v_.relief.floor) + .04f, lamp.z + dz, {}, 1);
                out.rgba[0] = much, out.rgba[1] = .80f * much, out.rgba[2] = .22f * much;
            }
            for (int i = 0; k && i < side; i++) {
                const Corner &a = before[size_t(i)], &b = before[size_t(i + 1)], &c = now[size_t(i)], &d = now[size_t(i + 1)];
                if (a.rgba[0] + b.rgba[0] + c.rgba[0] + d.rgba[0] < .01f || !(shown(a) || shown(b) || shown(c) || shown(d))) continue;
                if (std::min({a.clip[3], b.clip[3], c.clip[3], d.clip[3]}) < .1f * c_.look) continue;
                const uint32_t id = (l * uint32_t(side * side) + uint32_t((k - 1) * side + i)) * 2;
                out_(id, a, b, c), out_(id + 1, b, d, c);
            }
            before = now;
        }
    }
    // The glass itself, its glare, and the ball of light in the wet air.
    void halo(uint32_t l, const Lamp &lamp) {
        uint32_t id = kHaloFirst + l * kHaloTriangles;
        const float on = v_.lamps.on, air = std::min(1.0f, .25f + .6f * air_.fog + .3f * air_.rain);
        const auto disc = [&](float x, float radius, float nearer, Tint colour, float alpha) {
            const auto point = [&](float along, float up, float a) {
                std::array<float, 3> p{x, lamp.y, lamp.z};
                for (size_t i = 0; i < 3; i++) p[i] += c_.view[0][i] * along + c_.view[1][i] * up + c_.view[2][i] * nearer;
                Corner k = corner(p[0], p[1], p[2], {}, a);
                k.rgba[0] = colour.r, k.rgba[1] = colour.g, k.rgba[2] = colour.b;
                return k;
            };
            const Corner middle = point(0, 0, alpha);
            if (!shown(middle)) return;
            for (uint32_t s = 0; s < kHaloSides; s++) {
                const auto rim = [&](uint32_t t) { const float w = float(t) * 6.2831853f / float(kHaloSides); return point(radius * std::cos(w), radius * std::sin(w), 0); };
                out_(id + s, middle, rim(s), rim(s + 1));
            }
        };
        for (int side = lamp.side > 0 ? -1 : 0; side <= (lamp.side > 0 ? 1 : 0); side++) {
            const float share = lamp.side > 0 ? .6f : 1, x = lamp.x + float(side) * lamp.side;
            disc(x, 2.4f, 1.2f, kLampLight, .42f * share * air * on), id += kHaloSides;
            disc(x, .75f, .5f, {1, .88f, .62f}, .60f * on), id += kHaloSides;
            disc(x, .30f, .4f, {1, .97f, .86f}, on), id += kHaloSides;
        }
    }

    // The water over the flat ground, cut along its edge, in a wet margin.
    void puddles() {
        const Puddles &water = v_.puddles;
        const Mirror mirror(v_.relief, v_.lamps, c_, air_.rain, seconds_);
        constexpr int first = (Puddles::kSide - kPuddleSide) / 2 + 1, side = kPuddleSide - 1;
        struct Point {
            Corner k{};
            float depth = -1;
        };
        static thread_local std::array<Point, size_t(side + 1)> before, now;
        const auto point = [&](int i, int k) {
            Point p;
            p.depth = water.depth(v_.ground, i, k);
            if (p.depth <= -.5f) return p;
            const float x = float(water.plot().x * 2 + i) * Puddles::kCell, z = float(water.plot().z * 2 + k) * Puddles::kCell, y = v_.ground.under(x, z, v_.relief.floor) + .03f;
            p.k = corner(x, y, z, {.10f, .11f, .14f}, .34f * smooth((p.depth + Puddles::kMargin) / Puddles::kMargin));
            if (!shown(p.k)) return Point{};
            if (p.depth <= 0) return p;
            float lamp = 0;
            Tint colour = mirror.colour(x, y, z, light_, lamp);
            colour = daylight::mix(colour, {1, .86f, .58f}, .85f * lamp);
            const float deep = smooth(p.depth / .06f), seen[3] = {colour.r, colour.g, colour.b};
            for (int c = 0; c < 3; c++) p.k.rgba[c] = std::lerp(p.k.rgba[c], seen[c], deep);
            p.k.rgba[3] = .34f + deep * (.30f + .30f * lamp);
            return p;
        };
        for (int k = 0; k <= side; k++) {
            for (int i = 0; i <= side; i++) now[size_t(i)] = point(first + i, first + k);
            for (int i = 0; k && i < side; i++) {
                const Point &a = before[size_t(i)], &b = before[size_t(i + 1)], &c = now[size_t(i)], &d = now[size_t(i + 1)];
                if (std::max({a.depth, b.depth, c.depth, d.depth}) <= -Puddles::kMargin) continue;
                const uint32_t wx = uint32_t(water.plot().x * 2 + i + 1024 * kPuddleSide) % uint32_t(kPuddleSide);
                const uint32_t wz = uint32_t(water.plot().z * 2 + k + 1024 * kPuddleSide) % uint32_t(kPuddleSide);
                const uint32_t id = kPuddleFirst + (wz * uint32_t(kPuddleSide) + wx) * 4;
                cut(id, a, b, c), cut(id + 2, b, d, c);
            }
            before = now;
        }
    }
    // The part of a triangle that is wet: up to two triangles. A corner off the ground known, or off the picture, has none.
    template <class Point>
    void cut(uint32_t id, const Point &a, const Point &b, const Point &c) {
        const Point *p[3] = {&a, &b, &c};
        std::array<Corner, 4> kept{};
        int n = 0;
        for (int i = 0; i < 3; i++) {
            const Point &from = *p[i], &to = *p[(i + 1) % 3];
            if (from.depth <= -.5f) return;
            const float x = from.depth + Puddles::kMargin, y = to.depth + Puddles::kMargin;
            if (x > 0) kept[size_t(n++)] = from.k;
            if ((x > 0) == (y > 0)) continue;
            if (to.depth <= -.5f) return;
            const float t = x / (x - y);
            Corner &k = kept[size_t(n++)];
            for (int j = 0; j < 4; j++) k.clip[j] = std::lerp(from.k.clip[j], to.k.clip[j], t), k.rgba[j] = std::lerp(from.k.rgba[j], to.k.rgba[j], t);
        }
        if (n >= 3) out_(id, kept[0], kept[1], kept[2]);
        if (n == 4) out_(id + 1, kept[0], kept[2], kept[3]);
    }

    void sheet(int s) {
        constexpr int side = kSheetSide;
        const Plot &plot = v_.mist.plot();
        const float up = float(s) / float(kSheets - 1), y = v_.relief.floor + .20f + 2.9f * up;
        // the light comes from above and one side: a mound of mist has a bright flank and a dim one
        const auto heap = [&](int i, int k) { return .25f * (2 * v_.mist.dense(i, k) + v_.mist.dense(i + 1, k) + v_.mist.dense(i, k + 1)); };
        std::array<Corner, size_t(side + 1)> before, now;
        for (int k = 0; k <= side; k++) {
            for (int i = 0; i <= side; i++) {
                const int ci = std::min(i * 2, Plot::kSide - 1), ck = std::min(k * 2, Plot::kSide - 1);
                const float x = float(plot.x + ci) * Plot::kCell, z = float(plot.z + ck) * Plot::kCell, here = heap(ci, ck);
                Corner &out = now[size_t(i)];
                out = corner(x, y, z, {1, 1, 1}, 0);
                if (here <= .58f * up || !shown(out)) continue;
                // each sheet ragged in its own way, the upper ones going faster
                const float rag = 1 - .5f * soft_noise((double(x) - seconds_ * (1.0 + .8 * up)) / 2.6, (double(z) - seconds_ * .3) / 2.6, 81u + uint32_t(s) / 2);
                const float d = smooth((here * rag - .58f * up) / .42f), lee = smooth((heap(ci - 3, ck - 3) * rag - .58f * up) / .42f);
                const float shade = std::clamp(.80f + .14f * up + .22f * (d - lee), .60f, 1.0f), rim = float(std::min({i, k, side - i, side - k}));
                const float lamp = v_.lamps.lit() ? v_.lamps.at(x, y, z) : 0;
                out = corner(x, y, z, {shade * .95f, shade * .98f, shade}, .40f * air_.fog * d * (1 - .45f * up) * std::clamp(rim / 5, 0.0f, 1.0f) * (1 + 1.2f * lamp));
                add(out, 1.5f * lamp);
            }
            for (int i = 0; k && i < side; i++) {
                const Corner &a = before[size_t(i)], &b = before[size_t(i + 1)], &c = now[size_t(i)], &d = now[size_t(i + 1)];
                if (a.rgba[3] + b.rgba[3] + c.rgba[3] + d.rgba[3] < .012f || !(shown(a) || shown(b) || shown(c) || shown(d))) continue;
                if (std::min({a.clip[3], b.clip[3], c.clip[3], d.clip[3]}) < .1f * c_.look) continue;
                // numbered by their place in the world, to be the same ones when the plot moves
                const uint32_t wx = uint32_t(plot.x / 2 + i) % uint32_t(side), wz = uint32_t(plot.z / 2 + k) % uint32_t(side);
                const uint32_t id = (uint32_t(s) * uint32_t(side * side) + wz * uint32_t(side) + wx) * 2;
                out_(id, a, b, c), out_(id + 1, b, d, c);
            }
            before = now;
        }
    }
    // Where a drop lands: a ring that widens and three beads that jump, on whatever is highest there.
    void splash(uint32_t i) {
        constexpr double life = .36;
        const double turn = seconds_ / life + double(noise(i, 51));
        const uint32_t again = uint32_t(uint64_t(std::max(0.0, std::floor(turn))) % 100000u) * 977u + i;
        const float age = float(turn - std::floor(turn));
        const Plot &plot = v_.relief.plot;
        const float x = float(plot.x) * Plot::kCell + (.18f + .64f * noise(again, 52)) * Plot::kSide * Plot::kCell;
        const float z = float(plot.z) * Plot::kCell + (.18f + .64f * noise(again, 53)) * Plot::kSide * Plot::kCell;
        const float y = v_.relief.top(x, z);
        if (y == kNoGround) return;
        for (const auto &[dx, dz] : {std::pair{.5f, 0.0f}, {-.5f, 0.0f}, {0.0f, .5f}, {0.0f, -.5f}})
            if (std::fabs(v_.relief.top(x + dx, z + dz) - y) > .3f) return; // an edge or a wall
        const bool water_there = v_.puddles.depth_at(v_.ground, x, z) > 0; // wider there, and finer
        const float alpha = .70f * (1 - age), wide = .05f + (water_there ? .42f : .20f) * age, inner = wide * (water_there ? .80f : .68f), over = y + .05f;
        constexpr Tint water{.86f, .92f, 1};
        if (!shown(corner(x, over, z, water, 0))) return;
        uint32_t id = kSplashFirst + i * kSplashTriangles;
        const auto ring = [&](int s, float r, float a) {
            const float turned = float(s) * 6.2831853f / float(kSplashSides);
            return corner(x + r * std::cos(turned), over, z + r * std::sin(turned), water, a);
        };
        for (int s = 0; s < int(kSplashSides); s++) {
            const Corner a = ring(s, wide, alpha), b = ring(s + 1, wide, alpha), c = ring(s, inner, 0), d = ring(s + 1, inner, 0);
            out_(id++, a, b, c), out_(id++, b, d, c);
        }
        for (int s = 0; s < 3; s++) {
            const float way = 6.2831853f * (noise(again, 54) + float(s) / 3), far = .22f * age, high = 1.5f * age * (1 - age);
            const float bx = x + far * std::cos(way), bz = z + far * std::sin(way);
            const float sx = c_.view[0][0] * .035f, sz = c_.view[0][2] * .035f;
            out_(id++, corner(bx - sx, over + high, bz - sz, water, alpha), corner(bx + sx, over + high, bz + sz, water, alpha), corner(bx, over + high + .11f, bz, water, alpha * .4f));
        }
    }

    const Volume &v_;
    const Camera &c_;
    const Air air_;
    const Tint light_;
    const double seconds_;
    Triangle &out_;
};
template <class Triangle>
void surroundings(const Volume &v, const Camera &c, const Air &air, Tint light, double seconds, Triangle &&out) {
    Surroundings<std::remove_reference_t<Triangle>>(v, c, air, light, seconds, out).draw();
}
template <class Triangle>
void lamplight(const Volume &v, const Camera &c, Triangle &&out) {
    Surroundings<std::remove_reference_t<Triangle>>(v, c, {}, {}, 0, out).pools();
}

} // namespace pica::weather
