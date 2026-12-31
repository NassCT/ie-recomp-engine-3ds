// The trial of the weather that knows the scenery: the map of heights, the way back from the picture to the world, the
// mist that goes around a wall and a walker, the rain that stops at a roof, the numbers of the triangles.
#undef NDEBUG
#include "video/weather_volume.h"

#include <cassert>
#include <cstdio>
#include <set>

namespace w = pica::weather;
using P = std::array<float, 3>;

static void quad(w::Relief &r, P a, P b, P c, P d) { r.triangle(a, b, c), r.triangle(a, c, d); }
static void wall(w::Relief &r, float x0, float z0, float x1, float z1, float low, float high) {
    quad(r, {x0, low, z0}, {x1, low, z1}, {x1, high, z1}, {x0, high, z0});
}
static void ground(w::Relief &r) { quad(r, {-32, 0, -32}, {32, 0, -32}, {32, 0, 32}, {-32, 0, 32}); }

int main() {
    assert(w::volume_place("mr02b05") && !w::volume_place("mr02b04") && !w::volume_place(""));

    // from the world to the picture and back
    w::Camera c{};
    const pica::daylight::Look look{{100, 24, 16}, {100, 0, 0}};
    assert(c.aim(look));
    const float lens[4][4] = {{0, 2.9f, 0, 0}, {-1.74f, 0, 0, 0}, {0, 0, 1, .1f}, {0, 0, -1, 0}};
    std::memcpy(c.projection, lens, sizeof lens);
    const auto clip_of = [&](P p) {
        std::array<float, 4> out{};
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = c.view[r][0] * p[0] + c.view[r][1] * p[1] + c.view[r][2] * p[2] + c.view[r][3];
        for (int r = 0; r < 4; r++) out[size_t(r)] = c.projection[r][0] * v[0] + c.projection[r][1] * v[1] + c.projection[r][2] * v[2] + c.projection[r][3];
        return out;
    };
    const w::Unproject back(c);
    assert(back.valid());
    for (const P p : {P{100, 0, 0}, P{93, 4, -7}, P{110, -2, 5}}) {
        const P q = back.world(clip_of(p).data());
        for (size_t i = 0; i < 3; i++) assert(std::fabs(p[i] - q[i]) < 1e-3f);
    }
    std::memset(c.projection, 0, sizeof c.projection);
    assert(!w::Unproject(c).valid());
    std::memcpy(c.projection, lens, sizeof lens);

    // heights: a ground, a house, a roof held up in the air, a cable
    w::Relief r;
    assert(r.top(0, 0) == w::kNoGround && !r.stands(3, 3));
    r.begin(w::Plot::around(0, 0), 0);
    ground(r);
    wall(r, 4, -6, 4, 6, 0, 5), wall(r, 10, -6, 10, 6, 0, 5);
    quad(r, {4, 5, -6}, {10, 5, -6}, {10, 5, 6}, {4, 5, 6});
    quad(r, {-14, 3, -5}, {-6, 3, -5}, {-6, 3, 5}, {-14, 3, 5});
    quad(r, {-30, 6, 20}, {30, 6, 20}, {30, 6, 20.05f}, {-30, 6, 20.05f});
    const auto cell = [&](float x) { return int(std::lround(x / w::Plot::kCell)) - r.plot.x; };
    const auto row = [&](float z) { return int(std::lround(z / w::Plot::kCell)) - r.plot.z; };
    assert(r.top(0, 0) == 0 && std::fabs(r.top(7, 0) - 5) < 1e-3f && std::fabs(r.top(-10, 0) - 3) < 1e-3f);
    assert(r.stands(cell(4), row(0)) && !r.stands(cell(0), row(0)));
    assert(!r.stands(cell(-10), row(0)) && !r.stands(cell(0), row(20))); // overhead: the mist goes by
    assert(w::sheltered(r, {-10, 1, 0}) && !w::sheltered(r, {-10, 4, 0}) && !w::sheltered(r, {0, 1, 0}));
    assert(!w::sheltered(r, {0, 1, 20})); // a cable keeps no one dry
    r.triangle({NAN, 0, 0}, {1, 0, 0}, {0, 0, 1}), r.triangle({1e20f, 0, 0}, {-1e20f, 0, 0}, {0, 0, 1e20f});

    // the mist: none in a wall, none through it, faster past its ends than behind it
    w::MistField m;
    r.begin(w::Plot::around(0, 0), 0);
    ground(r), wall(r, 0, -5, 0, 5, 0, 5);
    double t = 50;
    for (int i = 0; i < 180; i++) m.step(r, .5f, t += 1.0 / 30, {20, 20});
    assert(m.solid(cell(0), row(0)) && m.dense(cell(0), row(0)) == 0);
    const float behind = m.way(cell(1.5f), row(0))[0], past = m.way(cell(0), row(7))[0], open = m.way(cell(-20), row(-20))[0];
    assert(behind < .5f * open && past > open);
    float most = 0;
    for (int k = 0; k < w::Plot::kSide; k++)
        for (int i = 0; i < w::Plot::kSide; i++) {
            const float d = m.dense(i, k);
            assert(d >= 0 && d <= 1.001f), most = std::max(most, d);
        }
    assert(most > .6f);
    // the clock stands still: so does the mist
    const float kept = m.dense(cell(-9), row(3));
    m.step(r, .5f, t, {20, 20});
    assert(m.dense(cell(-9), row(3)) == kept);
    // the camera moves on: the mist stays where it is in the world
    r.begin(w::Plot::around(8, 0), 0);
    ground(r), wall(r, 0, -5, 0, 5, 0, 5);
    m.step(r, .5f, t, {20, 20});
    assert(m.plot() == r.plot && std::fabs(m.dense(cell(-9), row(3)) - kept) < 1e-6f);

    // someone walks through it: thinner behind than where nobody went
    w::MistField calm = m, crossed = m;
    for (int i = 0; i < 45; i++) {
        t += 1.0 / 30;
        calm.step(r, .1f, t, {14, 9}), crossed.step(r, .1f, t, {14 - 5.0f * float(i) / 30, 9});
    }
    float before = 0, after = 0;
    for (int x = 7; x <= 11; x++) before += calm.dense(cell(float(x)), row(9)), after += crossed.dense(cell(float(x)), row(9));
    assert(after < .8f * before);

    // the picture: every number once, below the count, shares between 0 and 1; the same for a frozen moment
    w::Volume v;
    for (int pass = 0; pass < 2; pass++) {
        for (const P p : {P{70, 0, -30}, P{130, 0, -30}, P{100, 0, 14}}) v.corner(clip_of(p).data());
        assert(v.settle(c, look, .2f, 60) && v.seen.empty());
    }
    assert(std::fabs(v.relief.top(100, 0)) < .01f);
    const auto drawn = [&](w::Air air) {
        std::set<uint32_t> ids;
        double sum = 0;
        w::surroundings(v, c, air, {}, 60, [&](uint32_t id, const w::Corner &a, const w::Corner &b, const w::Corner &d) {
            assert(id < w::kVolumeTriangles && ids.insert(id).second);
            for (const w::Corner *k : {&a, &b, &d}) {
                for (float x : k->clip) assert(std::isfinite(x)), sum += x;
                for (float x : k->rgba) assert(x >= 0 && x <= 1);
            }
        });
        return std::pair{ids.size(), sum};
    };
    const auto rain = drawn({.rain = 1}), fog = drawn({.fog = 1});
    assert(rain.first > 100 && fog.first > 1000 && drawn({}).first == 0 && drawn({.fog = 1}) == fog);
    std::puts("weather volume: ok");
}
