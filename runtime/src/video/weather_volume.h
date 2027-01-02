#pragma once
// Weather that knows the shape of the scenery (NTR_WEATHER_VOLUME=0 leaves it out, to compare).
// Each picture's world is laid down as a map of heights around the camera. The rain stops at the first roof below it and
// splashes there, and fills puddles; the mist is a fluid that the wind pushes along the ground, around the walls and the
// people walking. The street lamps light them all as the day goes.
// Only shapes and numbers here, without the game (test_weather_volume).
#include "footprints.h"
#include "lamps.h"
#include "puddles.h"
#include "weather.h"

#include <string>
#include <vector>

namespace pica::weather {

// Every place outdoors that the weather knows (daylight.h): each was opened in the rain and looked at.
inline bool volume_place(std::string_view map) { return daylight::place_of(map) != daylight::Place::None; }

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
        const float passed = float(seconds - walked_at_); // since the walker's last place, not since the last step
        walks_ = {};
        if (!first && passed > .01f && std::hypot(walker[0] - walker_[0], walker[1] - walker_[1]) < 14 * passed)
            walks_ = {(walker[0] - walker_[0]) / passed, (walker[1] - walker_[1]) / passed};
        if (first || passed > .01f) walker_ = walker, walked_at_ = seconds;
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
        return between(between(f[Plot::at(i, k)], f[Plot::at(i + 1, k)], tx), between(f[Plot::at(i, k + 1)], f[Plot::at(i + 1, k + 1)], tx), tz);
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
                next_[c] = solid_[c] ? 0 : between(sample(u_, x, z), blow, pull);
                other_[c] = solid_[c] ? 0 : between(sample(w_, x, z), blow * .32f, pull);
            }
        u_.swap(next_), w_.swap(other_);
        const float pace = std::hypot(walks_[0], walks_[1]), x0 = walker_[0] / Plot::kCell - float(plot_.x), z0 = walker_[1] / Plot::kCell - float(plot_.z);
        for (int k = int(z0) - 5; pace > .5f && k <= int(z0) + 6; k++)
            for (int i = int(x0) - 5; i <= int(x0) + 6; i++) {
                if (!inside(i, k) || solid_[Plot::at(i, k)]) continue;
                const size_t c = Plot::at(i, k);
                const float near = 1 - smooth(std::hypot(float(i) - x0, float(k) - z0) / 5);
                u_[c] = between(u_[c], walks_[0], .5f * near), w_[c] = between(w_[c], walks_[1], .5f * near);
                dense_[c] *= 1 - .30f * near * std::min(1.0f, pace / 5);
            }
        // it cannot pile up nor go through a wall: around, then
        for (int turn = 0; turn < 8; turn++)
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
                if (float &d = dense_[Plot::at(i, k)]; !solid_[Plot::at(i, k)]) d = between(d, bank(i, k, seconds), .047f);
    }

    Plot plot_;
    std::vector<float> dense_, u_, w_, push_, next_, other_;
    std::vector<uint8_t> solid_;
    double last_ = 0, walked_at_ = 0;
    uint32_t turn_ = 0;
    std::array<float, 2> walker_{}, walks_{};
    bool known_ = false;
};

struct Volume {
    Relief relief;
    Ground ground;
    MistField mist;
    Puddles puddles;
    Left snow; // on the ground (snow_cover.h)
    Footprints prints;
    Lamplight lamps;
    std::array<Lamp, kMostLamps> near{}; // of a place with more than that
    std::string place;
    // This picture's world, a triangle after the other: its corners in the world, once settled, and what is painted on it.
    struct Shape {
        float clip[3][4], paint[3][2];
        std::array<std::array<float, 3>, 3> at;
        uint32_t cloth; // the draw it comes from
        bool ahead;     // of the eye, all of it
    };
    std::vector<Shape> seen;
    std::vector<Shape> marks; // what hides nothing behind it: the shadows of people are of those
    static constexpr size_t kMost = 60000, kMostMarks = 4000;

    // Everything the picture's world has been seen to be: its heights, and the next step of the mist and of the water.
    // `paint(cloth, u, v)`: a colour of what a draw is painted with.
    template <class Paint>
    bool settle(const Camera &c, const daylight::Look &look, const Air &air, std::string_view map, double seconds, Paint &&paint) {
        const Unproject back(c);
        if (!back.valid()) return seen.clear(), false;
        // who walks changes the heights a little: they are taken again every fourth picture, or when the place moves
        const Plot around = Plot::around(look.at[0], look.at[2]);
        const bool again = map != place || !(relief.plot == around) || std::fabs(relief.floor - look.at[1]) > .05f || seconds < measured_ || ++pictures_ % 4 == 0;
        if (again) relief.begin(around, look.at[1]), measured_ = seconds;
        else if (!lamps.lit() && snow.much() <= 0) return follow(look, air, seconds), true;
        for (size_t n = 0; n < seen.size(); n++) {
            Shape &s = seen[n];
            s.ahead = s.clip[0][3] > 0 && s.clip[1][3] > 0 && s.clip[2][3] > 0;
            if (!s.ahead) continue;
            for (size_t i = 0; i < 3; i++) s.at[i] = back.world(s.clip[i]);
            if (again) relief.triangle(s.at[0], s.at[1], s.at[2], uint32_t(n));
        }
        if (map != place) ground.forget(), prints.clear(), place = map;
        if (again) ground.survey(relief, [&](int i, int k) { return lawn(i, k, paint); });
        follow(look, air, seconds);
        return true;
    }

private:
    void follow(const daylight::Look &look, const Air &air, double seconds) {
        if (air.fog > 0) mist.step(relief, air.wind, seconds, {look.at[0], look.at[2]});
        puddles.lay(ground, lamps_of(place));
    }
    // Grass is told by its colour, more green than anything else, in the middle of a cell and around it.
    template <class Paint>
    bool lawn(int i, int k, Paint &&paint) const {
        const uint32_t from = relief.from(i, k);
        if (from >= seen.size()) return false;
        const Shape &s = seen[from];
        const auto &[a, b, c] = s.at;
        const float area = (b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0]);
        if (!(std::fabs(area) > 1e-6f)) return false;
        Tint sum{0, 0, 0};
        for (const auto &[dx, dz] : {std::pair{0.0f, 0.0f}, {.2f, .1f}, {-.2f, -.1f}, {.1f, -.2f}, {-.1f, .2f}}) {
            const float x = float(relief.plot.x + i) * Plot::kCell + dx, z = float(relief.plot.z + k) * Plot::kCell + dz;
            const float u = ((b[0] - x) * (c[2] - z) - (b[2] - z) * (c[0] - x)) / area, v = ((c[0] - x) * (a[2] - z) - (c[2] - z) * (a[0] - x)) / area;
            const Tint t = paint(s.cloth, u * s.paint[0][0] + v * s.paint[1][0] + (1 - u - v) * s.paint[2][0],
                                 u * s.paint[0][1] + v * s.paint[1][1] + (1 - u - v) * s.paint[2][1]);
            sum.r += t.r, sum.g += t.g, sum.b += t.b;
        }
        return sum.g > 1.15f * sum.r && sum.g > 1.25f * sum.b;
    }
    uint32_t pictures_ = 0;
    double measured_ = 0;
};

// Sheets of the mist one above the other, thinner as they go up, each with its own holes; and the splashes.
inline constexpr int kSheets = 7, kSheetSide = Plot::kSide / 2;
inline constexpr uint32_t kSplashes = 700, kSplashSides = 9, kSplashTriangles = kSplashSides * 2 + 3;
inline constexpr uint32_t kSplashFirst = uint32_t(kSheets * kSheetSide * kSheetSide * 2), kPuddleFirst = kSplashFirst + kSplashes * kSplashTriangles;
inline constexpr int kPuddleSide = 176; // the cells of the puddles drawn are fewer than that on a side
inline constexpr int kPuddleTriangles = 10; // of a cell, at most: its two halves, each up to two of water and three of wet ground
inline constexpr uint32_t kHaloFirst = kPuddleFirst + uint32_t(kPuddleSide * kPuddleSide * kPuddleTriangles), kHaloSides = 16, kHaloTriangles = kHaloSides * 3 * uint32_t(kMostHeads);
inline constexpr uint32_t kStrewnFirst = kHaloFirst + uint32_t(kMostLamps) * kHaloTriangles; // the petals on the ground, one to a cell at most
inline constexpr uint32_t kVolumeTriangles = kStrewnFirst + uint32_t(Plot::kSide * Plot::kSide) * 2;
inline constexpr uint32_t kPrintSides = 10, kPrintTriangles = kPrintSides * 3; // drawn apart, before the light of the lamps
// The light on the ground, drawn apart: it multiplies what is there.
inline constexpr int kPoolSide = 24;
// What stands around the lamps is drawn again in their light, in pieces no longer than this.
inline constexpr float kPiece = 1.7f;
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
        if (air_.petals > 0) strewn();
        if (v_.lamps.lit())
            for (size_t l = 0; l < v_.lamps.lamps.size(); l++) halo(uint32_t(l), v_.lamps.lamps[l]);
        if (air_.rain > 0)
            for (uint32_t i = 0; i < uint32_t(std::lround(float(kSplashes) * air_.rain * fewer(air_))); i++) splash(i);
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

    // Whether a square of the ground may be on the picture: a corner of it, its middle, or the middle of a side.
    bool seen(float x, float z, float half) const {
        for (int k = -1; k <= 1; k++)
            for (int i = -1; i <= 1; i++)
                if (shown(corner(x + float(i) * half, v_.relief.floor, z + float(k) * half, {}, 0))) return true;
        return false;
    }
    static void add(Corner &k, float lamp) {
        k.rgba[0] = std::min(1.0f, k.rgba[0] + lamp * kLampLight.r), k.rgba[1] = std::min(1.0f, k.rgba[1] + lamp * kLampLight.g);
        k.rgba[2] = std::min(1.0f, k.rgba[2] + lamp * kLampLight.b);
    }

    void pool(uint32_t l, const Lamp &lamp) {
        constexpr int side = kPoolSide;
        constexpr float cell = 2 * Lamplight::kReach / float(side);
        if (lamp.y < v_.relief.floor || lamp.y > v_.relief.floor + 8 || !seen(lamp.x, lamp.z, Lamplight::kReach)) return;
        std::array<Corner, size_t(side + 1)> before, now;
        for (int k = 0; k <= side; k++) {
            for (int i = 0; i <= side; i++) {
                const float dx = float(i) * cell - Lamplight::kReach, dz = float(k) * cell - Lamplight::kReach;
                const float much = lamp.strength * v_.lamps.on * Lamplight::fall(std::hypot(dx, dz), 9);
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
        const auto disc = [&](float x, float z, float radius, float nearer, Tint colour, float alpha) {
            const auto point = [&](float along, float up, float a) {
                std::array<float, 3> p{x, lamp.y, z};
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
        lamp.each([&](float x, float z, float share) {
            disc(x, z, 2.4f, 1.2f, kLampLight, .42f * share * air * on), id += kHaloSides;
            disc(x, z, .75f, .5f, {1, .88f, .62f}, .60f * on), id += kHaloSides;
            disc(x, z, .30f, .4f, {1, .97f, .86f}, on), id += kHaloSides;
        });
    }

    // The water over the flat ground, cut sharp along its edge, and the wet ground around it, that dries outwards.
    void puddles() {
        const Puddles &water = v_.puddles;
        const Mirror mirror(v_.relief, v_.lamps, c_, air_.rain, seconds_);
        constexpr float kNear = .35f; // no deeper step between two cells side by side
        constexpr int first = (Puddles::kSide - kPuddleSide) / 2 + 1, side = kPuddleSide - 1;
        struct Point {
            Corner wet{}, water{};
            float depth = -1;
        };
        static thread_local std::array<Point, size_t(side + 1)> before, now;
        // On a machine that does not keep up, what the water shows is looked for at one point of four, and is between them
        // at the others.
        struct Seen {
            Tint colour{};
            float lamp = 0;
        };
        const auto mix = [](const Seen &a, const Seen &b, float t) { return Seen{daylight::mix(a.colour, b.colour, t), between(a.lamp, b.lamp, t)}; };
        constexpr int some = Puddles::kSide / 2 + 2;
        static thread_local std::vector<Seen> found;
        static thread_local std::vector<bool> known;
        if (air_.ease > 0) found.resize(size_t(some * some)), known.assign(size_t(some * some), false);
        const auto at = [&](int i, int k) {
            const size_t n = size_t(k * some + i);
            if (!known[n]) {
                const float x = float(water.plot().x + i) * 2 * Puddles::kCell, z = float(water.plot().z + k) * 2 * Puddles::kCell;
                known[n] = true, found[n].colour = mirror.colour(x, v_.ground.under(x, z, v_.relief.floor) + .03f, z, light_, found[n].lamp);
            }
            return found[n];
        };
        const auto half = [&](int i, int k) {
            const int di = i % 2, dk = k % 2;
            i /= 2, k /= 2;
            const auto row = [&](int z) { return di ? mix(at(i, z), at(i + 1, z), .5f) : at(i, z); };
            return dk ? mix(row(k), row(k + 1), .5f) : row(k);
        };
        const auto point = [&](int i, int k) {
            Point p;
            p.depth = water.depth(v_.ground, i, k);
            if (p.depth <= -.5f) return p;
            const float x = float(water.plot().x * 2 + i) * Puddles::kCell, z = float(water.plot().z * 2 + k) * Puddles::kCell, y = v_.ground.under(x, z, v_.relief.floor) + .03f;
            p.wet = corner(x, y, z, {.10f, .09f, .10f}, .36f * smooth((p.depth + Puddles::kMargin) / Puddles::kMargin));
            if (!shown(p.wet)) return Point{};
            if (p.depth <= -kNear) return p; // no water in the cells around
            Seen seen{};
            if (air_.ease < 1) seen.colour = mirror.colour(x, y, z, light_, seen.lamp);
            if (air_.ease > 0) seen = mix(seen, half(i, k), air_.ease);
            const float lamp = seen.lamp;
            Tint colour = seen.colour;
            colour = daylight::mix(colour, {1, .86f, .58f}, .85f * lamp);
            const float deep = smooth(p.depth / .12f);
            p.water = corner(x, y, z, colour, .60f + .12f * deep + .20f * lamp);
            return p;
        };
        constexpr int block = 8;
        std::array<bool, size_t(side / block + 1)> there{};
        for (int k = 0; k <= side; k++) {
            if (k % block == 0)
                for (int b = 0; b <= side / block; b++)
                    there[size_t(b)] = seen((float(water.plot().x * 2 + first + b * block) + block / 2) * Puddles::kCell,
                                            (float(water.plot().z * 2 + first + k) + block / 2) * Puddles::kCell, float(block) * Puddles::kCell);
            for (int i = 0; i <= side; i++) now[size_t(i)] = there[size_t(i / block)] ? point(first + i, first + k) : Point{};
            for (int i = 0; k && i < side; i++) {
                const Point &a = before[size_t(i)], &b = before[size_t(i + 1)], &c = now[size_t(i)], &d = now[size_t(i + 1)];
                if (std::max({a.depth, b.depth, c.depth, d.depth}) <= -Puddles::kMargin) continue;
                const uint32_t wx = uint32_t(water.plot().x * 2 + i + 1024 * kPuddleSide) % uint32_t(kPuddleSide);
                const uint32_t wz = uint32_t(water.plot().z * 2 + k + 1024 * kPuddleSide) % uint32_t(kPuddleSide);
                const uint32_t id = kPuddleFirst + (wz * uint32_t(kPuddleSide) + wx) * uint32_t(kPuddleTriangles);
                cut(id, a, b, c), cut(id + 5, b, d, c);
            }
            before = now;
        }
    }
    // The part of a triangle under water, and the part with the wet ground beside it. A corner off the ground known, or off
    // the picture, has none.
    template <class Point>
    void cut(uint32_t id, const Point &a, const Point &b, const Point &c) {
        if (std::min({a.depth, b.depth, c.depth}) <= -.5f) return;
        if (std::max({a.depth, b.depth, c.depth}) > 0) fan(id, clip(corners<Point>({&a, &b, &c}, &Point::water), 0, 1));
        fan(id + 2, clip(clip(corners<Point>({&a, &b, &c}, &Point::wet), -Puddles::kMargin, 1), 0, -1));
    }
    struct Side { // some corners of a piece of ground, around it, with how far under water each is
        std::array<Corner, 5> k{};
        std::array<float, 5> depth{};
        int n = 0;
    };
    template <class Point>
    static Side corners(std::array<const Point *, 3> p, Corner Point::*what) {
        Side all;
        for (const Point *one : p) all.k[size_t(all.n)] = one->*what, all.depth[size_t(all.n++)] = one->depth;
        return all;
    }
    // What is over `level` (way 1) or under it (way -1).
    static Side clip(const Side &all, float level, float way) {
        Side kept;
        for (int i = 0; i < all.n; i++) {
            const size_t from = size_t(i), to = size_t((i + 1) % all.n);
            const float x = (all.depth[from] - level) * way, y = (all.depth[to] - level) * way;
            if (x > 0) kept.k[size_t(kept.n)] = all.k[from], kept.depth[size_t(kept.n++)] = all.depth[from];
            if ((x > 0) == (y > 0)) continue;
            const float t = x / (x - y);
            Corner &k = kept.k[size_t(kept.n)];
            for (int j = 0; j < 4; j++) k.clip[j] = between(all.k[from].clip[j], all.k[to].clip[j], t), k.rgba[j] = between(all.k[from].rgba[j], all.k[to].rgba[j], t);
            kept.depth[size_t(kept.n++)] = level;
        }
        return kept;
    }
    void fan(uint32_t id, const Side &piece) {
        for (int i = 2; i < piece.n; i++) out_(id + uint32_t(i - 2), piece.k[0], piece.k[size_t(i - 1)], piece.k[size_t(i)]);
    }

    void sheet(int s) {
        constexpr int side = kSheetSide;
        const Plot &plot = v_.mist.plot();
        // a thin mist makes do with every other sheet, a little thicker; and with two on a machine that does not keep up
        const float full = smooth((air_.fog - .45f) / .3f), every = 1.6f - .6f * full * (1 - air_.ease), two = (1 - full) * air_.ease;
        const float share = s % 2 ? full * (1 - air_.ease) : every * (s % 4 ? 1 - two : 1 + two);
        if (share <= 0) return;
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
                out = corner(x, y, z, {shade * .95f, shade * .98f, shade}, .40f * share * air_.fog * d * (1 - .45f * up) * std::clamp(rim / 5, 0.0f, 1.0f) * (1 + 1.2f * lamp));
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
    // The petals that lie, by drifts, on the flat ground.
    void strewn() {
        const Plot &plot = v_.ground.plot();
        for (int k = 0; k < Plot::kSide; k++)
            for (int i = 0; i < Plot::kSide; i++) {
                const float level = v_.ground.level(i, k);
                if (level == kNoGround) continue;
                const int wx = plot.x + i, wz = plot.z + k;
                const uint32_t one = uint32_t(wx) * 7919u + uint32_t(wz);
                const float drift = smooth((soft_noise(wx * .11, wz * .11, 71) - .35f) / .45f);
                if (noise(one, 72) >= air_.petals * (.05f + .55f * drift)) continue;
                const float x = (float(wx) + noise(one, 73) - .5f) * Plot::kCell, z = (float(wz) + noise(one, 74) - .5f) * Plot::kCell, y = level + .03f;
                const Tint colour = petal_colour(one) * Tint{.93f, .92f, .94f};
                if (!shown(corner(x, y, z, colour, 0))) continue;
                const float turned = 6.2831853f * noise(one, 75), size = .08f + .05f * noise(one, 76), ux = std::cos(turned) * size, uz = std::sin(turned) * size;
                const Corner a = corner(x + ux, y, z + uz, colour, .95f), b = corner(x - .7f * uz, y, z + .7f * ux, colour, .95f);
                const Corner d = corner(x - ux, y, z - uz, colour, .95f), e = corner(x + .7f * uz, y, z - .7f * ux, colour, .95f);
                // numbered by their place in the world, to be the same ones when the plot moves
                const uint32_t id = kStrewnFirst + (uint32_t(wz) % uint32_t(Plot::kSide) * uint32_t(Plot::kSide) + uint32_t(wx) % uint32_t(Plot::kSide)) * 2;
                out_(id, a, b, d), out_(id + 1, a, d, e);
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
// Whether a piece of what stands there is all on one side of the picture, out of it (the margins of near_picture).
inline bool off_picture(const Camera &c, const std::array<float, 3> &p, const std::array<float, 3> &q, const std::array<float, 3> &r) {
    unsigned out = 15;
    for (const auto *at : {&p, &q, &r}) {
        float v[3];
        for (int i = 0; i < 3; i++) v[i] = c.view[i][0] * (*at)[0] + c.view[i][1] * (*at)[1] + c.view[i][2] * (*at)[2] + c.view[i][3];
        const auto row = [&](int i) { return c.projection[i][0] * v[0] + c.projection[i][1] * v[1] + c.projection[i][2] * v[2] + c.projection[i][3]; };
        const float x = row(0), y = row(1), ahead = row(3);
        out &= unsigned(x > 1.6f * ahead) | unsigned(x < -1.6f * ahead) << 1 | unsigned(y > 2.8f * ahead) << 2 | unsigned(y < -2.8f * ahead) << 3;
    }
    return out != 0;
}
// The light of the lamps on what stands around them, people and walls: each piece drawn again over itself, to be multiplied
// with what is there like the pools. `out(shape, corners, paint)`: with its place on what it is painted with, for the
// holes of it to stay holes. `all`: with what is out of the picture, for the pieces to be the same ones at the next one.
template <class Out>
class Lit {
public:
    Lit(const Volume &v, const Camera &c, bool all, Out &out) : v_(v), c_(c), eye_(c.eye()), all_(all), out_(out) {}
    void draw() {
        for (const Volume::Shape &s : v_.seen)
            if (s.ahead) shape(s);
    }

private:
    using P = std::array<float, 3>;
    struct Point {
        P at;
        float u, v;
    };
    static float far(const P &a, const P &b) { return length(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
    bool near(const P &p, float margin) const {
        for (const Lamp &l : v_.lamps.lamps)
            if (far(p, {l.x, l.y, l.z}) < Lamplight::kReach + margin) return true;
        return false;
    }
    void shape(const Volume::Shape &s) {
        const auto &[a, b, c] = s.at;
        const float size = std::max({far(a, b), far(b, c), far(c, a)});
        if (!(size < 200)) return;
        const P middle{(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3};
        if (!near(middle, size)) return;
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        normal_ = {uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
        const float n = length(normal_[0], normal_[1], normal_[2]);
        if (!(n > 1e-6f)) return;
        const float sees = normal_[0] * (eye_[0] - a[0]) + normal_[1] * (eye_[1] - a[1]) + normal_[2] * (eye_[2] - a[2]);
        for (float &x : normal_) x /= sees < 0 ? -n : n;
        const float high = v_.relief.floor + .6f, low = v_.relief.floor - .6f;
        if (normal_[1] > .95f && std::max({a[1], b[1], c[1]}) < high && std::min({a[1], b[1], c[1]}) > low) return; // the pools' own
        base_ = size < 3.2f && std::fabs(normal_[1]) < .9f ? .35f : 0; // a person is a flat picture: some of it from any side
        const auto faces = [&](const Lamp &l) { return (l.x - a[0]) * normal_[0] + (l.y - a[1]) * normal_[1] + (l.z - a[2]) * normal_[2] > 0; };
        if (base_ == 0 && std::none_of(v_.lamps.lamps.begin(), v_.lamps.lamps.end(), faces)) return;
        shape_ = &s;
        const auto point = [&](size_t i) { return Point{s.at[i], s.paint[i][0], s.paint[i][1]}; };
        piece(point(0), point(1), point(2), 0);
    }
    void piece(const Point &a, const Point &b, const Point &c, int depth) {
        const float ab = far(a.at, b.at), bc = far(b.at, c.at), ca = far(c.at, a.at), most = std::max({ab, bc, ca});
        const P middle{(a.at[0] + b.at[0] + c.at[0]) / 3, (a.at[1] + b.at[1] + c.at[1]) / 3, (a.at[2] + b.at[2] + c.at[2]) / 3};
        if (!near(middle, most) || (!all_ && off_picture(c_, a.at, b.at, c.at))) return;
        if (most > kPiece && depth < 16 && base_ == 0) {
            const auto half = [](const Point &p, const Point &q) {
                return Point{{(p.at[0] + q.at[0]) / 2, (p.at[1] + q.at[1]) / 2, (p.at[2] + q.at[2]) / 2}, (p.u + q.u) / 2, (p.v + q.v) / 2};
            };
            if (ab == most) { const Point m = half(a, b); piece(a, m, c, depth + 1), piece(m, b, c, depth + 1); }
            else if (bc == most) { const Point m = half(b, c); piece(a, b, m, depth + 1), piece(a, m, c, depth + 1); }
            else { const Point m = half(c, a); piece(a, b, m, depth + 1), piece(m, b, c, depth + 1); }
            return;
        }
        // the flat ground has its pools already
        const float up = std::fabs(middle[1] - v_.relief.floor);
        if (normal_[1] > .95f && (up < .6f || std::fabs(middle[1] - v_.ground.under(middle[0], middle[2], v_.relief.floor)) < .08f)) return;
        const Point *p[3] = {&a, &b, &c};
        Corner k[3];
        float paint[3][2], sum = 0;
        for (int i = 0; i < 3; i++) {
            const float much = light(p[i]->at);
            sum += much;
            k[i] = corner(p[i]->at), paint[i][0] = p[i]->u, paint[i][1] = p[i]->v;
            k[i].rgba[0] = much, k[i].rgba[1] = .80f * much, k[i].rgba[2] = .22f * much, k[i].rgba[3] = 1;
        }
        if (sum > .02f) out_(*shape_, k, paint);
    }
    float light(const P &p) const {
        float sum = 0;
        for (const Lamp &l : v_.lamps.lamps) {
            const P to{l.x - p[0], l.y - p[1], l.z - p[2]};
            const float n = std::max(.05f, length(to[0], to[1], to[2]));
            const float faces = std::max(0.0f, (to[0] * normal_[0] + to[1] * normal_[1] + to[2] * normal_[2]) / n);
            sum += l.strength * Lamplight::fall(std::max(0.0f, n - 2), 9) * (base_ + (1 - base_) * std::min(1.0f, 1.4f * faces));
        }
        sum *= v_.lamps.on; // between several lamps the colours do not burn out
        return sum < .5f ? sum : .5f + .25f * (1 - std::exp((.5f - sum) / .25f));
    }
    // A little nearer the eye than what it covers, to win over it.
    Corner corner(const P &p) const {
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = c_.view[r][0] * p[0] + c_.view[r][1] * p[1] + c_.view[r][2] * p[2] + c_.view[r][3];
        for (float &x : v) x *= .998f;
        Corner k;
        for (int r = 0; r < 4; r++) k.clip[r] = c_.projection[r][0] * v[0] + c_.projection[r][1] * v[1] + c_.projection[r][2] * v[2] + c_.projection[r][3];
        return k;
    }

    const Volume &v_;
    const Camera &c_;
    const P eye_;
    const bool all_;
    Out &out_;
    P normal_{};
    float base_ = 0;
    const Volume::Shape *shape_ = nullptr;
};
template <class Out>
void lamplit(const Volume &v, const Camera &c, bool all, Out &&out) {
    Lit<std::remove_reference_t<Out>>(v, c, all, out).draw();
}
template <class Triangle>
void lamplight(const Volume &v, const Camera &c, Triangle &&out) {
    Surroundings<std::remove_reference_t<Triangle>>(v, c, {}, {}, 0, out).pools();
}

} // namespace pica::weather
