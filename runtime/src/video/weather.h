#pragma once
// Inazuma Eleven 3's added weather ([video] sky_weather): what falls and drifts in the world of the lower screen, and a mist
// that thickens with the distance through the PICA's own fog stage. Only shapes and tables here, without the game
// (test_weather); pica.cpp draws them after the world and before the flat layers.
#include "daylight.h"
#include "lamps.h"
#include "relief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string_view>
#include <utility>

namespace pica::weather {

using daylight::Tint;

enum class Mode { Default, Dynamic, Fog, Rain, Storm, Snow, Blizzard, Leaves, Petals, Clouds };
// The words of the settings, the same as the DS games'; and those this game wrote before.
inline constexpr std::array<std::string_view, 10> kModes = {"game", "changing", "fog", "rain", "storm", "snow", "blizzard", "leaves", "petals", "clouds"},
                                                   kFormer = {"default", "dynamic"};
inline Mode mode_from_name(std::string_view name) {
    for (size_t i = 0; i < kModes.size(); i++)
        if (kModes[i] == name || (!kFormer[i].empty() && kFormer[i] == name)) return Mode(i);
    return Mode::Default;
}
inline const char *name(Mode mode) { return kModes[size_t(mode)].data(); }

// How much of each thing is in the air, 0 to 1.
struct Air {
    float fog = 0, rain = 0, snow = 0, leaves = 0, petals = 0, clouds = 0, wind = 0, gloom = 0;
    float ease = 0; // not of the sky: how much is left out on a machine that does not keep up (effort.h)
    static constexpr int kParts = 8;
    float *parts() { return &fog; }
    const float *parts() const { return &fog; }
    bool active() const { return fog > 0 || rain > 0 || snow > 0 || leaves > 0 || petals > 0 || clouds > 0 || gloom > 0; }
};
inline float fewer(const Air &air) { return 1 - .4f * air.ease; } // of the drops and the flakes
inline Air air_of(Mode mode) {
    switch (mode) {
    case Mode::Fog: return {.fog = 1, .wind = .15f, .gloom = .10f};
    case Mode::Rain: return {.fog = .30f, .rain = .60f, .wind = .20f, .gloom = .55f};
    case Mode::Storm: return {.fog = .45f, .rain = 1, .wind = .80f, .gloom = 1};
    case Mode::Snow: return {.fog = .35f, .snow = .60f, .wind = .15f, .gloom = .15f};
    case Mode::Blizzard: return {.fog = 1, .snow = 1, .wind = 1, .gloom = .25f};
    case Mode::Leaves: return {.leaves = 1, .wind = .35f};
    case Mode::Petals: return {.petals = 1, .wind = .20f};
    case Mode::Clouds: return {.clouds = 1, .wind = .25f, .gloom = .15f};
    case Mode::Default:
    case Mode::Dynamic: break;
    }
    return {};
}
// The same number between 0 and 1 for the same turn, as the DS games draw it.
inline float chance(uint32_t v) {
    v ^= v >> 16, v *= 0x7FEB352Du, v ^= v >> 15, v *= 0x846CA68Bu, v ^= v >> 16;
    return float(v >> 8) / float(1 << 24);
}
// When it is for the player: what the PC's clock says, and the seconds since 1970 that go on with the game's own time.
struct When {
    int minutes = 12 * 60, month = 1;
    double date = 0;
    bool seasons = false; // the changing weather: only what the month has
};
// The changing weather of a turn of ten minutes. By the season: drawn, clear a quarter of the time. Else each round of turns
// has all of them once, a clear sky included, in an order drawn again each time, and never the same one twice in a row.
inline Mode weather_of(int64_t turn, int month, bool seasons) {
    if (seasons) {
        const float drawn = chance(uint32_t(turn) * 31u + 5u);
        const bool winter = month == 12 || month <= 2, spring = month >= 3 && month <= 5, autumn = month >= 9 && month <= 11;
        if (drawn < .16f) return Mode::Clouds;
        if (winter && drawn >= .82f && drawn < .9f) return Mode::Blizzard;
        if (autumn && drawn >= .75f) return Mode::Leaves;
        if (drawn < .4f) return Mode::Default;
        if (drawn < .52f) return Mode::Fog;
        if (drawn < .75f) return winter ? Mode::Snow : Mode::Rain;
        return winter ? (drawn < .9f ? Mode::Snow : Mode::Rain) : spring ? Mode::Petals : Mode::Storm;
    }
    constexpr std::array<Mode, 9> every = {Mode::Default, Mode::Petals, Mode::Snow, Mode::Rain, Mode::Storm, Mode::Fog, Mode::Blizzard, Mode::Leaves, Mode::Clouds};
    const auto order = [&](int64_t round) {
        std::array<Mode, 9> all = every;
        for (size_t k = all.size() - 1; k > 0; k--) std::swap(all[k], all[std::min(k, size_t(chance(uint32_t(round) * 97u + uint32_t(k)) * float(k + 1)))]);
        return all;
    };
    const int64_t count = int64_t(every.size()), round = turn / count;
    auto now = order(round);
    if (round > 0 && now[0] == order(round - 1).back()) std::swap(now[0], now[1]); // [1], not the last: the next round looks at that one
    return now[size_t(turn % count)];
}
// The next one comes in the last ten seconds of a turn.
inline int64_t turn_of(const When &when) { return int64_t((std::max(0.0, when.date) + 10) / 600); }
// How strong the rain, the snow or the mist of a turn is.
inline float strength(int64_t turn) { return .55f + .45f * chance(uint32_t(turn) * 13u + 3u); }
// What becomes of it where it is: snow instead of rain in the snow country, rain instead of snow in the south. A weather
// chosen by hand comes everywhere.
inline Mode current(Mode mode, std::string_view map, const When &when) {
    if (mode != Mode::Dynamic) return mode;
    const Mode now = weather_of(turn_of(when), when.month, when.seasons);
    if (daylight::cold(map)) return now == Mode::Rain || now == Mode::Storm ? Mode::Snow : now == Mode::Petals || now == Mode::Leaves ? Mode::Default : now;
    if (daylight::south(map)) return now == Mode::Snow || now == Mode::Blizzard ? Mode::Rain : now;
    return now;
}

// From one weather to the next in ten seconds of play. Arriving somewhere finds its weather already there.
inline constexpr double kChange = 10;
// How far the wind has carried things: its strength and that strength squared, added up over time. Places follow from
// these rather than from the clock times the wind of the moment, which would throw everything about as the wind rises.
struct Travel {
    double seconds = 0, wind = 0, gust = 0;
};
struct Sky {
    Air air, from_air;
    Tint light, from_light;
    double last = 0, since = -kChange;
    Travel travel;
    Mode weather = Mode::Default;
    float much = 1; // how strong it is asked for
    daylight::Mode hour = daylight::Mode::Default;
    std::array<char, 7> map{};
    bool known = false, resting = false;

    void step(const daylight::Where &w, Mode asked, daylight::Mode asked_hour, double seconds, const When &when = {}) {
        const Mode now = current(asked, w.name(), when);
        const float strong = asked == Mode::Dynamic ? strength(turn_of(when)) : 1;
        if (!known || (!resting && map != w.map) || seconds < last || seconds > last + 2) {
            since = seconds - kChange; // nothing to come from: elsewhere, another moment, or not looked at for a while
        } else if (now != weather || strong != much || asked_hour != hour) {
            from_air = air, from_light = light, since = seconds;
        }
        const float done = float(std::clamp((seconds - since) / kChange, 0.0, 1.0));
        Air to = air_of(now);
        if (now == Mode::Rain || now == Mode::Storm) to.rain *= strong;
        if (now == Mode::Snow) to.snow *= strong;
        if (now == Mode::Fog) to.fog *= strong;
        for (int i = 0; i < Air::kParts; i++) air.parts()[i] = from_air.parts()[i] + (to.parts()[i] - from_air.parts()[i]) * done;
        if (done >= 1) air = to;
        const Tint lit = daylight::tint(asked_hour, w.place, seconds, when.minutes);
        light = done >= 1 ? lit : daylight::mix(from_light, lit, done);
        if (known && seconds > last && seconds <= last + 2) {
            const double passed = seconds - last;
            travel.wind += passed * air.wind, travel.gust += passed * air.wind * air.wind;
        }
        travel.seconds = seconds;
        last = seconds, weather = now, much = strong, hour = asked_hour, map = w.map, known = true, resting = false;
    }
    // Nothing asked and nothing left in the air: only the moment is kept, for the first change to start from a clear sky.
    void rest(double seconds) { *this = {}, last = seconds, known = resting = true; }
    bool active() const { return air.active() || light.active(); }
};
// What the light of the hour and the clouds leave of the world's colours.
inline Tint over_world(const Sky &sky) { return sky.light * daylight::mix({}, {.72f, .78f, .88f}, sky.air.gloom); }

// The sun on what stands there: none at night nor where the game painted the evening into the place, little of it
// through clouds, mist or rain. In a match the players are in no painted light.
inline float sunlight(const Sky &sky, const daylight::Where &w) {
    if (w.place == daylight::Place::None || w.place == daylight::Place::Night || (w.place == daylight::Place::Evening && !w.match)) return 0;
    const float night = std::clamp((1 - sky.light.r) / .48f, 0.0f, 1.0f); // the night alone takes the red away
    const float veiled = std::max({sky.air.rain, sky.air.fog * .8f, sky.air.snow * .6f, sky.air.gloom * .9f});
    return (1 - night) * (1 - .75f * std::min(veiled, 1.0f));
}

// ---- the mist, by the PICA's fog stage ----
// Entry i of its table is the share of the pixel's own colour kept at depth i / 128: an 11-bit base and a signed
// 13-bit step to the next, over 2047.
using Lut = std::array<uint32_t, 128>;
// How the game's projection turns a distance into a depth: depth = far - near / distance, or in the scenes of the matches,
// which keep the distance itself (the PICA's other way to fill its depths), depth = far * distance + near.
struct Depth {
    float at_far = 0, near = 0;
    bool plain = false;
    bool valid() const {
        return std::isfinite(at_far) && std::isfinite(near) && (plain ? at_far > 1e-5f && std::fabs(near) < .1f : near > 0 && at_far > .5f);
    }
    float distance(float depth) const {
        return plain ? std::max(0.0f, (depth - near) / at_far) : depth >= at_far ? 1e9f : near / (at_far - depth);
    }
    bool operator==(const Depth &) const = default;
};
inline Depth depth_of(const float (&projection)[4][4], float scale, float offset, bool plain = false) {
    // clip z = z2 * z + z3 and w = -z, z negative in front of the eye
    return {offset - scale * projection[2][2], plain ? scale * projection[2][3] : -scale * projection[2][3], plain};
}
inline float smooth(float t) { const float x = std::clamp(t, 0.0f, 1.0f); return x * x * (3 - 2 * x); }
// `look`: the distance the camera looks at. Clear in front of it, half there a little past it, thickest at the back.
// `cover`: the clouds and the snow over what is far behind, where a scene shows the sky.
inline float kept(float distance, float look, float fog, float cover = 0) {
    return (1 - fog * (.20f * smooth(distance / look / .8f) + .62f * smooth((distance / look - .70f) / .95f))) *
           (1 - cover * smooth((distance / look - 1.5f) / 4));
}
inline Lut make_lut(const Depth &depth, float look, float fog, float cover = 0) {
    Lut out{};
    const auto sample = [&](int i) { return int(std::lround(2047 * kept(depth.distance(float(i) / 128), look, fog, cover))); };
    for (int i = 0; i < 128; i++) {
        const int base = sample(i), step = sample(i + 1) - base;
        out[size_t(i)] = uint32_t(base << 13) | (uint32_t(step) & 0x1FFFu);
    }
    return out;
}
struct Fog { // for one draw; the table is shared, so queued draws keep theirs
    std::shared_ptr<const Lut> table;
    std::array<uint8_t, 3> color{};
};
inline constexpr Tint kMist{.74f, .78f, .84f};
// In a match it hides the sky itself: it is darker than the light of the hour makes it, or the night would be bright blue.
inline Tint mist_of_match(Tint hour) {
    const float dim = std::clamp(1 - 1.4f * (1 - (hour.r + hour.g + hour.b) / 3), .3f, 1.0f);
    return kMist * Tint{dim, dim, dim};
}

// A draw takes the mist once all its triangles are known to be the world's. A plane facing the camera over the whole
// screen is a layer, not something standing in the mist.
struct DrawGuard {
    bool seen = false, world = true, depth_set = false, same_depth = true;
    float first_w = 0, xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
    void triangle(bool is_world) { seen = true, world &= is_world; }
    void vertex(const float *clip) {
        const float w = clip[3];
        if (!(w > 0) || !std::isfinite(w) || !std::isfinite(clip[0]) || !std::isfinite(clip[1])) {
            same_depth = false;
            return;
        }
        if (!depth_set) first_w = w, depth_set = true;
        else if (std::fabs(w - first_w) > .001f * first_w) same_depth = false;
        const float x = clip[0] / w, y = clip[1] / w;
        xlo = std::min(xlo, x), xhi = std::max(xhi, x);
        ylo = std::min(ylo, y), yhi = std::max(yhi, y);
    }
    bool allowed() const {
        const bool plane = depth_set && same_depth && xlo <= -.99f && xhi >= .99f && ylo <= -.99f && yhi >= .99f;
        return seen && world && !plane;
    }
};
// The world has a perspective (w is the distance); the flat layers have w = 1.
inline bool world_triangle(float w0, float w1, float w2) {
    if (!std::isfinite(w0) || !std::isfinite(w1) || !std::isfinite(w2)) return false;
    return std::fabs(w0 - 1) > 1e-4f || std::fabs(w1 - 1) > 1e-4f || std::fabs(w2 - 1) > 1e-4f;
}

// ---- what falls and drifts ----
struct Camera {
    float view[3][4];       // world to view, a rotation and a move
    float projection[4][4]; // view to clip
    float look = 0;         // how far it looks

    bool valid() const {
        for (const auto &row : view)
            for (float v : row)
                if (!std::isfinite(v)) return false;
        for (int a = 0; a < 3; a++)
            for (int b = a; b < 3; b++) {
                const float dot = view[a][0] * view[b][0] + view[a][1] * view[b][1] + view[a][2] * view[b][2];
                if (std::fabs(dot - float(a == b)) > .01f) return false;
            }
        return std::isfinite(look) && look > .5f && look < 2000;
    }
    // The camera of a point and what it looks at, upright. False when it looks straight up or down.
    bool aim(const daylight::Look &l) {
        look = l.distance();
        const float fx = (l.at[0] - l.eye[0]) / look, fy = (l.at[1] - l.eye[1]) / look, fz = (l.at[2] - l.eye[2]) / look;
        const float side = std::hypot(fx, fz);
        if (!(look > .5f) || !(side > 1e-3f)) return false;
        const float right[3] = {-fz / side, 0, fx / side};
        const float up[3] = {-fy * fx / side, side, -fy * fz / side}, back[3] = {-fx, -fy, -fz};
        for (int i = 0; i < 3; i++) view[0][i] = right[i], view[1][i] = up[i], view[2][i] = back[i];
        for (auto &row : view) row[3] = -(row[0] * l.eye[0] + row[1] * l.eye[1] + row[2] * l.eye[2]);
        return valid();
    }
    // The rows a program of the game draws with, when they are this camera's (the ground's, not a model's): the picture
    // may be a step ahead or behind what the memory says now.
    bool take(const float (&rows)[3][4]) {
        Camera other = *this;
        std::memcpy(other.view, rows, sizeof rows);
        for (int r = 0; r < 3; r++) {
            for (int i = 0; i < 3; i++)
                if (!(std::fabs(rows[r][i] - view[r][i]) < .05f)) return false;
            if (!(std::fabs(rows[r][3] - view[r][3]) < .05f * look)) return false;
        }
        if (!other.valid()) return false;
        *this = other;
        return true;
    }
    // The same in a scene of a match, whose camera may lean to a side, from the rows of a model at a scale of its own:
    // the stadium's when they put the eye where the memory says it is.
    bool take_scene(const float (&rows)[3][4]) {
        const float n = std::hypot(rows[0][0], rows[0][1], rows[0][2]);
        if (!(n > 1e-3f)) return false;
        Camera other = *this;
        for (int r = 0; r < 3; r++)
            for (int i = 0; i < 4; i++) other.view[r][i] = i < 3 ? rows[r][i] / n : rows[r][i];
        if (!other.valid()) return false;
        const std::array<float, 3> here = eye(), there = other.eye();
        if (std::hypot(here[0] - there[0], here[1] - there[1], here[2] - there[2]) > .05f * look) return false;
        *this = other;
        return true;
    }
    std::array<float, 3> eye() const {
        std::array<float, 3> e{};
        for (int i = 0; i < 3; i++) e[size_t(i)] = -(view[0][i] * view[0][3] + view[1][i] * view[1][3] + view[2][i] * view[2][3]);
        return e;
    }
};
struct Corner {
    float clip[4], rgba[4];
};

// ---- the matches ----
// The scenes of the duels, shots and techniques count in metres, near enough: what falls keeps one size from a wide
// view to a close one.
inline constexpr float kSceneLook = 12;
inline float cover_of(const Air &air) { return .85f * std::clamp(std::max(air.gloom, air.snow), 0.0f, 1.0f); }

// Some techniques leave the stadium for a place of their own (space, stripes that go by), where nothing falls: the game
// then draws it all 2000 units up. Its draws come after the players', so the last picture tells for those.
class Stadium {
public:
    // A draw of a scene: how high its model is, and its texture. True when the stadium goes or is back.
    bool pass(float height, uint32_t texture) {
        const bool up = std::fabs(height - 2000) < 1;
        if (up == away_ || (!up && texture != texture_)) return false;
        away_ = up, texture_ = texture;
        return true;
    }
    void leave() { away_ = false; }
    bool away() const { return away_; }

private:
    bool away_ = false;
    uint32_t texture_ = 0;
};

// Between them a match is seen from above, flat, the players standing on the pitch: 96 pixels of the lower screen for
// one unit of its scroll. Its rows are the scroll; those of the panels over it have no size.
struct Pitch {
    float x = 0, z = 0;
};
inline bool pitch_rows(const float (&rows)[3][4], Pitch &out) {
    if (!(rows[0][0] > 0 && rows[0][0] < .01f && std::fabs(rows[2][2] - rows[0][0]) < 1e-6f && std::fabs(rows[1][1] - 1) < 1e-3f)) return false;
    if (rows[0][1] != 0 || rows[0][2] != 0 || rows[2][0] != 0 || rows[2][1] != 0) return false;
    if (!(std::fabs(rows[0][3]) < 100 && std::fabs(rows[2][3]) < 100)) return false;
    out = {rows[0][3], rows[2][3]};
    return true;
}
inline bool panel_rows(const float (&rows)[3][4]) { return rows[0][0] == 0; }
// A camera leaning over that pitch, for what falls on it to come down the picture and to go by with the ground.
inline bool over_pitch(Camera &c, Pitch pitch) {
    constexpr float look = 28.5f, lean = .82f, wide = 2.175f, high = 2.9f; // lean: the sine of its angle to the ground
    constexpr float units = 96 * look / (160 * wide);                      // of the world for one of the scroll
    const float x = pitch.x * units, z = pitch.z * units / lean, level = std::sqrt(1 - lean * lean);
    if (!c.aim({{x, lean * look, z + level * look}, {x, 0, z}})) return false;
    const float flat[4][4] = {{0, high, 0, 0}, {-wide, 0, 0, 0}, {0, 0, .5f, 0}, {0, 0, -1, 0}}; // one depth for all
    std::memcpy(c.projection, flat, sizeof flat);
    return true;
}
// The mist has no distance to grow with there: a veil of it.
inline constexpr float kPitchVeil = .34f;

// The same numbers for a given particle at every frame: its place, its pace, its phase.
inline float noise(uint32_t i, uint32_t salt) {
    uint32_t h = i * 0x9E3779B1u ^ salt * 0x85EBCA77u;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    return float((h ^ (h >> 15)) >> 8) / float(1 << 24);
}

// The same, soft: from one whole number to the next.
inline float soft_noise(double x, double z, uint32_t salt) {
    const int fx = whole(x), fz = whole(z);
    const float tx = smooth(float(x - fx)), tz = smooth(float(z - fz));
    const auto n = [&](int a, int b) { return noise(uint32_t(fx + a) * 7919u + uint32_t(fz + b), salt); };
    return between(between(n(0, 0), n(1, 0), tx), between(n(0, 1), n(1, 1), tx), tz);
}

inline Tint petal_colour(uint32_t i) { return daylight::mix({1, .66f, .78f}, {1, .88f, .93f}, noise(i, 69)); }

// Particles live in a box of the world that repeats along each axis; the copy drawn is the one in front of the camera,
// so they stay in the world when it moves. The box follows the camera's distance by steps, not to slide with a zoom.
template <class Triangle>
class Falling {
public:
    Falling(const Camera &c, const Air &air, Tint light, const Travel &travel, Triangle &&out, const Relief *relief, Lamplight lamps)
        : c_(c), air_(air), light_(light), travel_(travel), out_(out), relief_(relief), lamps_(lamps), unit_(std::pow(1.25f, std::round(std::log(c.look / 28.5f) / std::log(1.25f)))) {
        const std::array<float, 3> e = c.eye();
        for (size_t i = 0; i < 3; i++) middle_[i] = e[i] - c.view[2][i] * c.look * .62f;
        box_ = 26 * unit_;
    }

    void draw() {
        const uint32_t mist = relief_ ? 0 : count(kPuffs, air_.fog), rain = count(kDrops, air_.rain * fewer(air_)), snow = count(kFlakes, air_.snow * fewer(air_)),
                       leaves = count(kLeaves, air_.leaves), petals = count(kPetals, air_.petals);
        id_ = 0;
        for (uint32_t i = 0; i < mist; i++) id_ = i * kPuffSides, puff(i);
        for (uint32_t i = 0; i < rain; i++) id_ = kPuffs * kPuffSides + i, drop(i);
        for (uint32_t i = 0; i < snow; i++) id_ = kPuffs * kPuffSides + kDrops + i * kFlakeSides, flake(i);
        for (uint32_t i = 0; i < leaves; i++) id_ = kPuffs * kPuffSides + kDrops + kFlakes * kFlakeSides + i * 2, leaf(i);
        for (uint32_t i = 0; i < petals; i++) id_ = kPuffs * kPuffSides + kDrops + kFlakes * kFlakeSides + (kLeaves + i) * 2, petal(i);
    }

    static constexpr uint32_t kPuffs = 18, kDrops = 1500, kFlakes = 2200, kLeaves = 260, kPetals = 560, kPuffSides = 16, kFlakeSides = 6;
    static constexpr uint32_t kTriangles = kPuffs * kPuffSides + kDrops + kFlakes * kFlakeSides + (kLeaves + kPetals) * 2;

private:
    using P = std::array<float, 3>;
    static uint32_t count(uint32_t most, float share) { return uint32_t(std::lround(float(most) * std::clamp(share, 0.0f, 1.0f))); }

    // How a kind of particle moves, in units a second: in still air, and what the wind and its square add.
    struct Pace {
        P still{}, wind{}, gust{};
    };
    P speed(const Pace &pace) const {
        P v{};
        for (size_t a = 0; a < 3; a++) v[a] = pace.still[a] + pace.wind[a] * air_.wind + pace.gust[a] * air_.wind * air_.wind;
        return v;
    }
    // Particle i's place now: it started somewhere in the box and went its way since.
    P place(uint32_t i, uint32_t salt, const Pace &pace) const {
        P p{};
        for (size_t a = 0; a < 3; a++) {
            const double way = travel_.seconds * pace.still[a] + travel_.wind * pace.wind[a] + travel_.gust * pace.gust[a];
            const double at = double(noise(i, salt + uint32_t(a))) * box_ + way * unit_ - middle_[a];
            p[a] = middle_[a] + float(at - std::floor(at / box_ + .5) * box_);
        }
        return p;
    }
    P to_view(const P &p) const {
        P v{};
        for (int r = 0; r < 3; r++) v[size_t(r)] = c_.view[r][0] * p[0] + c_.view[r][1] * p[1] + c_.view[r][2] * p[2] + c_.view[r][3];
        return v;
    }
    P turn(const P &d) const {
        P v{};
        for (int r = 0; r < 3; r++) v[size_t(r)] = c_.view[r][0] * d[0] + c_.view[r][1] * d[1] + c_.view[r][2] * d[2];
        return v;
    }
    Corner corner(float x, float y, float z, Tint colour, float alpha) const {
        Corner k;
        for (int r = 0; r < 4; r++) k.clip[r] = c_.projection[r][0] * x + c_.projection[r][1] * y + c_.projection[r][2] * z + c_.projection[r][3];
        k.rgba[0] = std::min(1.0f, colour.r * light_.r), k.rgba[1] = std::min(1.0f, colour.g * light_.g);
        k.rgba[2] = std::min(1.0f, colour.b * light_.b), k.rgba[3] = alpha;
        return k;
    }
    // In front of the camera and near the picture (the wide screens show more at the sides, up and down in the console's
    // memory). By the projection, which the photo mode turns.
    bool near_picture(const P &v, float margin) const {
        const auto row = [&](int r) { return c_.projection[r][0] * v[0] + c_.projection[r][1] * v[1] + c_.projection[r][2] * v[2] + c_.projection[r][3]; };
        const auto focal = [&](int r) { return std::hypot(c_.projection[r][0], c_.projection[r][1], c_.projection[r][2]); };
        const float ahead = row(3);
        if (ahead < .30f * c_.look) return false; // not in its face
        return std::fabs(row(0)) < ahead * 1.3f + margin * focal(0) && std::fabs(row(1)) < ahead * 2.6f + margin * focal(1);
    }

    // Soft at the rim, all its colour in the middle. (ux, uy): its long half, `wide` times as long as the other one.
    template <int Sides>
    void disc(const P &v, float ux, float uy, float wide, Tint colour, float alpha) {
        static const auto circle = [] {
            std::array<std::array<float, 2>, Sides + 1> out{};
            for (int i = 0; i <= Sides; i++) out[size_t(i)] = {float(std::cos(i * 6.283185307 / Sides)), float(std::sin(i * 6.283185307 / Sides))};
            return out;
        }();
        const auto rim = [&](int i) {
            const float along = circle[size_t(i)][0], across = circle[size_t(i)][1] / wide;
            return corner(v[0] + ux * along - uy * across, v[1] + uy * along + ux * across, v[2], colour, 0);
        };
        const Corner middle = corner(v[0], v[1], v[2], colour, alpha);
        Corner last = rim(0);
        for (int i = 1; i <= Sides; i++) {
            const Corner next = rim(i);
            out_(id_++, middle, last, next);
            last = next;
        }
    }
    // A streak from v along d, facing the camera, fading at its tail.
    void streak(const P &v, const P &d, float half, Tint colour, float alpha) {
        const float n = std::hypot(d[0], d[1]);
        if (n < 1e-5f) return;
        const float sx = -d[1] / n * half, sy = d[0] / n * half;
        const Corner a = corner(v[0] - sx, v[1] - sy, v[2], colour, alpha), b = corner(v[0] + sx, v[1] + sy, v[2], colour, alpha);
        const Corner e = corner(v[0] - d[0], v[1] - d[1], v[2] - d[2], colour, 0);
        out_(id_, a, b, e);
    }

    void drop(uint32_t i) {
        const float fall = 17 + 6 * noise(i, 15);
        const Pace pace = {{1.2f * fall / 20, -fall, 0}, {7 * fall / 20, 0, 1.5f}, {}};
        const P p = place(i, 11, pace), v = to_view(p);
        if (!near_picture(v, 1) || (relief_ && sheltered(*relief_, p))) return;
        const float length = (.030f + .022f * noise(i, 16)) * unit_;
        P d = turn(speed(pace));
        for (float &x : d) x *= length;
        const float lamp = lamps_.lit() ? lamps_.at(p[0], p[1], p[2]) : 0;
        const Tint colour{.80f + lamp * kLampLight.r / light_.r, .87f + lamp * kLampLight.g / light_.g, .98f + lamp * kLampLight.b / light_.b};
        streak(v, d, .020f * unit_, colour, std::min(1.0f, .30f + .25f * noise(i, 17) + .4f * lamp));
    }
    void flake(uint32_t i) {
        const float gust = air_.wind * air_.wind;
        const Pace pace = {{.5f, -(1.5f + 1.3f * noise(i, 25)), .3f}, {}, {13, -5, 2.5f}};
        P p = place(i, 21, pace);
        const float phase = 6.2832f * noise(i, 26), sway = (1 - gust) * .35f * unit_;
        p[0] += sway * float(std::sin(std::fmod(travel_.seconds * (.7 + .8 * noise(i, 27)), 6.283185307) + phase));
        const P v = to_view(p);
        if (!near_picture(v, 1)) return;
        const float size = (.055f + .075f * noise(i, 28) * noise(i, 29)) * unit_;
        // drawn out along its way by the wind
        const P way = turn(speed(pace));
        const float n = std::hypot(way[0], way[1]), wide = 1 + 3.5f * gust;
        const float ux = n > 1e-5f ? way[0] / n : 1, uy = n > 1e-5f ? way[1] / n : 0, along = size * (1 + 2.6f * gust);
        disc<int(kFlakeSides)>(v, ux * along, uy * along, wide, {1, 1, 1}, .95f - .20f * gust);
    }
    void leaf(uint32_t i) {
        constexpr std::array<Tint, 4> colours = {Tint{.86f, .45f, .13f}, {.78f, .27f, .13f}, {.91f, .68f, .22f}, {.60f, .38f, .16f}};
        const Pace pace = {{.9f, -(.75f + .5f * noise(i, 35)), .25f}, {2.2f, 0, 0}, {}};
        P p = place(i, 31, pace);
        const float phase = 6.2832f * noise(i, 36), spin = float(std::fmod(travel_.seconds * (1.3 + 1.7 * noise(i, 37)), 6.283185307)) + phase;
        p[0] += .5f * unit_ * std::sin(spin * .5f + phase), p[1] += .12f * unit_ * std::cos(spin);
        const P v = to_view(p);
        if (!near_picture(v, 1)) return;
        const float size = (.15f + .07f * noise(i, 38)) * unit_, flat = .25f + .75f * std::fabs(std::cos(spin));
        const float ux = std::cos(phase + spin * .4f) * size, uy = std::sin(phase + spin * .4f) * size;
        const float wx = -uy * .48f * flat, wy = ux * .48f * flat;
        Tint colour = colours[size_t(noise(i, 39) * 3.999f)];
        const float shade = .72f + .28f * flat;
        colour = colour * Tint{shade, shade, shade};
        const Corner a = corner(v[0] + ux, v[1] + uy, v[2], colour, 1), b = corner(v[0] + wx, v[1] + wy, v[2], colour, 1);
        const Corner d = corner(v[0] - ux, v[1] - uy, v[2], colour, 1), e = corner(v[0] - wx, v[1] - wy, v[2], colour, 1);
        out_(id_, a, b, d), out_(id_ + 1, a, d, e);
    }
    // Of a cherry tree: small, light, turning over as it comes down.
    void petal(uint32_t i) {
        const Pace pace = {{.55f, -(.55f + .4f * noise(i, 65)), .2f}, {2.6f, 0, .6f}, {}};
        P p = place(i, 61, pace);
        const float phase = 6.2832f * noise(i, 66), spin = float(std::fmod(travel_.seconds * (1.1 + 1.6 * noise(i, 67)), 6.283185307)) + phase;
        p[0] += .45f * unit_ * std::sin(spin + phase), p[2] += .25f * unit_ * std::cos(spin);
        const P v = to_view(p);
        if (!near_picture(v, 1)) return;
        const float size = (.065f + .04f * noise(i, 68)) * unit_, flat = .35f + .65f * std::fabs(std::cos(spin));
        const float ux = std::cos(phase + spin * .5f) * size, uy = std::sin(phase + spin * .5f) * size;
        const float wx = -uy * .72f * flat, wy = ux * .72f * flat;
        const Tint colour = petal_colour(i) * daylight::mix({.86f, .84f, .88f}, {}, flat);
        const Corner a = corner(v[0] + ux, v[1] + uy, v[2], colour, 1), b = corner(v[0] + wx, v[1] + wy, v[2], colour, 1);
        const Corner d = corner(v[0] - ux, v[1] - uy, v[2], colour, 1), e = corner(v[0] - wx, v[1] - wy, v[2], colour, 1);
        out_(id_, a, b, d), out_(id_ + 1, a, d, e);
    }
    // A bank of mist, wide and low. Faint near the camera and at the edges of the box, where it comes and goes.
    void puff(uint32_t i) {
        const Pace pace = {{.35f, 0, .12f}, {}, {3.5f, 0, 0}};
        const P p = place(i, 41, pace), v = to_view(p);
        const float rx = (3.0f + 2.5f * noise(i, 44)) * unit_;
        if (!near_picture(v, rx)) return;
        float edge = 1;
        for (size_t a = 0; a < 3; a++) edge *= std::clamp((.5f - std::fabs(p[a] - middle_[a]) / box_) * 6, 0.0f, 1.0f);
        const float ahead = std::clamp((-v[2] / c_.look - .45f) / .30f, 0.0f, 1.0f);
        const float alpha = .30f * air_.fog * edge * ahead;
        if (alpha > .004f) disc<int(kPuffSides)>(v, rx, 0, 2.4f, {.93f, .95f, .98f}, alpha);
    }

    const Camera &c_;
    const Air air_;
    const Tint light_;
    const Travel travel_;
    Triangle &out_;
    const Relief *relief_; // the scenery's heights, where they are known: no banks then, the mist is a field of its own
    const Lamplight lamps_;
    const float unit_;
    std::array<float, 3> middle_{};
    float box_ = 0;
    uint32_t id_ = 0; // of the next triangle: a particle's own are the same ones at every frame
};
// `out` takes a triangle's number (below kFallingTriangles, always the same for a given particle) and its corners.
inline constexpr uint32_t kFallingTriangles = Falling<void (*)(uint32_t, const Corner &, const Corner &, const Corner &)>::kTriangles;
template <class Triangle>
void falling(const Camera &c, const Air &air, Tint light, const Travel &travel, Triangle &&out, const Relief *relief = nullptr, Lamplight lamps = {}) {
    Falling<Triangle>(c, air, light, travel, std::forward<Triangle>(out), relief, lamps).draw();
}

} // namespace pica::weather
