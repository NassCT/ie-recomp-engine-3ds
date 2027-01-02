// The trial of the weather that knows the scenery: the map of heights, the way back from the picture to the world, the
// mist that goes around a wall and a walker, the rain that stops at a roof, the numbers of the triangles.
#undef NDEBUG
#include "video/cloud_shadows.h"
#include "video/snow_cover.h"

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
    assert(w::volume_place("mr02b05") && w::volume_place("mr02b07") && w::volume_place("mr20b05") && !w::volume_place("mr02i05") && !w::volume_place(""));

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
    v.puddles.pass("mr02b05", 1, true, 60);
    for (int pass = 0; pass < 2; pass++) {
        w::Volume::Shape shape{};
        int i = 0;
        for (const P p : {P{70, 0, -30}, P{130, 0, -30}, P{100, 0, 14}}) { std::memcpy(shape.clip[i], clip_of(p).data(), 16), shape.paint[i][0] = p[0], shape.paint[i++][1] = p[2]; }
        shape.cloth = 5, v.seen = {shape};
        const auto paint = [](uint32_t cloth, float u, float) { // what the ground is painted with: a lawn from x = 104 on
            assert(cloth == 5);
            return u > 104 ? w::Tint{60, 150, 20} : w::Tint{120, 120, 120};
        };
        assert(v.settle(c, look, {.fog = 1, .rain = 1, .wind = .2f}, "mr02b05", 60, paint));
    }
    assert(std::fabs(v.relief.top(100, 0)) < .01f);
    const auto bare = [&](float x) { return v.ground.open(int(x / w::Plot::kCell) - v.ground.plot().x, -v.ground.plot().z); };
    assert(bare(100) == 1 && bare(107) == 0 && std::fabs(v.ground.under(107, 0, 9)) < .01f); // no water on the lawn, but it is the ground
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
    const auto wet = drawn({}), rain = drawn({.rain = 1}), fog = drawn({.fog = 1});
    assert(v.puddles.wet() == 1 && wet.first > 100); // the water is there without the drops
    assert(rain.first > wet.first + 100 && fog.first > wet.first + 1000 && drawn({.fog = 1}) == fog);
    v.puddles.clear();
    assert(drawn({}).first == 0 && drawn({.fog = 1}).first == fog.first - wet.first);

    // the lamps: on as the light goes, brighter near them, on the ground, in the air and in the water
    const auto needed = [](pica::daylight::Tint t) { return w::Lamplight::needed(t); };
    assert(needed({}) == 0 && needed({.52f, .60f, .86f}) == 1);
    assert(needed({1, .80f, .64f}) > .05f && needed({1, .80f, .64f}) < needed({.72f, .78f, .88f}) && needed({.72f, .78f, .88f}) < 1);
    assert(w::lamps_of("mr02b07").size() == 4 && w::lamps_of("mr20b05").size() == 2 && w::lamps_of("mr02b05").empty() && w::lamps_of("").empty());
    // more lamps than are lit at once: the nearest; the glasses of a post
    std::array<w::Lamp, w::kMostLamps> room{};
    const auto cape = w::lamps_of("mr21b02"), close = w::nearest(cape, 30, 0, room);
    assert(cape.size() > w::kMostLamps && close.size() == w::kMostLamps && w::nearest(w::lamps_of("mr02b07"), 0, 0, room).size() == 4);
    for (const auto &l : close) assert(l.x > 0);
    const auto was = room;
    w::nearest(cape, 12, 0, room);
    int stayed = 0;
    for (size_t i = 0; i < room.size(); i++)
        for (size_t k = 0; k < was.size(); k++)
            if (room[i].x == was[k].x && room[i].z == was[k].z) stayed++, assert(i == k);
    assert(stayed > 0 && stayed < int(w::kMostLamps));
    for (int heads = 1; heads <= int(w::kMostHeads); heads++) {
        int seen = 0;
        w::Lamp{0, 3, 0, 1, 1, heads}.each([&](float x, float z, float) { seen++, assert(std::fabs(x) == std::fabs(z)); });
        assert(seen == heads);
    }
    static constexpr w::Lamp posts[] = {{98, 3.2f, -3}, {104, 3, -3, .6f}};
    const w::Lamplight light{posts, 1};
    assert(light.lit() && light.at(98, 2, -3) > 2 * light.at(98, 0, 1) && light.at(98, 0, -20) == 0);
    assert(!(w::Lamplight{posts, 0}.lit()) && !(w::Lamplight{{}, 1}.lit()));
    v.lamps = light;
    const auto lit = drawn({});
    assert(lit.first > 60 && lit.first <= 2 * w::kHaloTriangles);
    std::set<uint32_t> pools;
    float brightest = 0;
    w::lamplight(v, c, [&](uint32_t id, const w::Corner &a, const w::Corner &, const w::Corner &) {
        assert(id < w::kPoolTriangles && pools.insert(id).second && a.rgba[0] >= 0 && a.rgba[0] <= 1);
        brightest = std::max(brightest, a.rgba[0]);
    });
    assert(pools.size() > 200 && brightest > .8f);
    // what stands there is lit on the side of the lamp, a person from any side, the flat ground by the pools alone
    w::Volume around = v;
    around.seen.clear();
    const auto stand = [&](P p, P q, P t) {
        w::Volume::Shape s{};
        s.at = {p, q, t}, s.ahead = true;
        around.seen = {s};
        float most = 0;
        int pieces = 0;
        w::lamplit(around, c, true, [&](const w::Volume::Shape &, const w::Corner (&k)[3], const float (&)[3][2]) {
            for (const w::Corner &x : k) most = std::max(most, x.rgba[0]), assert(x.rgba[0] >= 0 && x.rgba[0] <= 1 && std::isfinite(x.clip[3]));
            pieces++;
        });
        return std::pair{pieces, most};
    };
    const auto wall_lit = stand({94, 0, -6}, {104, 0, -6}, {94, 8, -6}); // behind the lamp, facing it and the eye
    assert(wall_lit.first > 8 && wall_lit.second > .5f);
    assert(stand({94, 0, -1}, {104, 0, -1}, {94, 8, -1}).first == 0); // in front of it: we see its dark side
    const auto person = stand({97.5f, 0, -1}, {98.5f, 0, -1}, {98, 1.6f, -1});
    assert(person.first == 1 && person.second > .1f && person.second < wall_lit.second);
    assert(stand({90, 0, -10}, {110, 0, -10}, {100, 0, 10}).first == 0);
    assert(stand({94, 0, -60}, {104, 0, -60}, {94, 8, -60}).first == 0);
    // the mirror: the lamp shows between its foot and the eye, not behind it nor at its side
    r.begin(w::Plot::around(100, 0), 0);
    ground(r);
    const w::Mirror mirror(r, light, c, 0, 0);
    const auto shine = [&](float x, float z) { float lamp = 0; mirror.colour(x, 0, z, {}, lamp); return lamp; };
    assert(shine(98.2f, -.3f) > .5f && shine(98.2f, -6) < .05f && shine(95, -.3f) < .05f);
    float none = 0;
    const float sky = mirror.colour(100, 0, 8, {}, none).r;
    quad(r, {90, 9, 2}, {110, 9, 2}, {110, 9, 6}, {90, 9, 6});
    assert(mirror.colour(100, 0, 8, {}, none).r < .5f * sky); // a house behind the water

    // the ground: known where it is flat, kept under someone who comes to stand on it, forgotten elsewhere
    w::Ground land;
    r.begin(w::Plot::around(0, 0), 0);
    ground(r);
    land.survey(r, [](int, int) { return false; });
    assert(land.level(cell(3), row(3)) == 0 && land.open(cell(3), row(3)) == 1);
    r.begin(w::Plot::around(0, 0), 0);
    ground(r), wall(r, 2.6f, 3, 3.4f, 3, 0, 1.6f);
    land.survey(r, [](int, int) { return false; });
    assert(land.level(cell(3), row(3)) == 0 && land.under(3, 3, 7) == 0);
    land.forget(), land.survey(r, [](int, int) { return false; });
    assert(land.level(cell(3), row(3)) == w::kNoGround && land.level(cell(8), row(8)) == 0 && land.level(-1, 400) == w::kNoGround);

    // the water: there on arriving in the rain, filling and drying slowly, none in the dry, none against a wall
    w::Puddles pond;
    const auto wetness = [&](float rain_now, double at) { return pond.pass("mr02b07", rain_now, false, at), pond.wet(); };
    assert(wetness(.01f, 10) == 0 && wetness(1, 11) < .05f && wetness(1, 12) > 0); // the rain begins
    double at = 12;
    while (at < 100) wetness(1, at += 1);
    assert(pond.wet() == 1 && pond.depth(land, 100, 100) == -1);
    pond.lay(land, {});
    int under = 0;
    for (int k = 0; k < w::Puddles::kSide; k++)
        for (int i = 0; i < w::Puddles::kSide; i++) under += pond.depth(land, i, k) > 0;
    const float share = float(under) / float(w::Puddles::kSide * w::Puddles::kSide);
    assert(share > .05f && share < .45f);
    assert(pond.depth(land, (cell(3)) * 2, row(3) * 2) <= 0 && pond.depth(land, -5, 9000) == -1);
    for (int i = 0; i < 60; i++) wetness(0, at += 1);
    assert(pond.wet() > .4f && pond.wet() < .8f);
    for (int i = 0; i < 120; i++) wetness(0, at += 1);
    assert(pond.wet() == 0);
    assert(wetness(1, at += 30) > .3f && pond.wet() < .5f); // the time spent in a menu counts
    pond.pass("mr20b05", .6f, true, at += 1);
    assert(pond.wet() == .8f && pond.depth(land, 100, 100) == -1); // elsewhere, where it was raining already

    // the snow that lies: on what faces up, not on a wall nor on a person, nor under a roof, half on leaves; it thaws faster in the rain
    w::Left snow;
    assert(snow.pass("mr02b07", 1, false, 10, 90, 150) && snow.much() == 0);
    assert(!snow.pass("mr02b07", 1, false, 55, 90, 150) && std::fabs(snow.much() - .5f) < .01f);
    w::Left thaws = snow;
    snow.pass("mr02b07", 0, false, 65, 90, 150), thaws.pass("mr02b07", 0, false, 65, 90, 40);
    assert(snow.much() > thaws.much() && thaws.much() > 0);
    w::Volume white;
    white.snow.pass("mr02b07", 1, true, 10, 90, 150);
    white.relief.begin(w::Plot::around(100, 0), 0);
    const auto covered = [&](P p, P q, P o, bool leaves = false) {
        w::Volume::Shape one{};
        one.at = {p, q, o}, one.ahead = true;
        white.seen = {one};
        float share = 0;
        w::snow_cover(white, c, {.snow = 1}, {}, true, [&](const w::Volume::Shape &) { return leaves; }, [&](const w::Volume::Shape &, const w::Corner (&k)[3], const float (&)[3][2]) {
            for (const w::Corner &x : k) {
                for (float v2 : x.rgba) assert(v2 >= 0 && v2 <= 1);
                share = std::max(share, x.rgba[3]);
            }
        });
        return share;
    };
    const float full = covered({90, 0, -10}, {110, 0, -10}, {100, 0, 10});
    assert(full > .7f && covered({94, 0, -6}, {104, 0, -6}, {94, 8, -6}) == 0 && covered({97.5f, 0, -1}, {98.5f, 0, -1}, {98, 1.2f, -1.9f}) == 0);
    { // drawn by the processor, the pieces out of the picture are left out, and only those
        w::Volume::Shape one{};
        one.at = {P{60, 0, -20}, {140, 0, -20}, {100, 0, 20}}, one.ahead = true;
        white.seen = {one};
        const auto pieces = [&](bool all, bool inside) {
            int n = 0;
            w::snow_cover(white, c, {.snow = 1}, {}, all, [](const w::Volume::Shape &) { return false; }, [&](const w::Volume::Shape &, const w::Corner (&k)[3], const float (&)[3][2]) {
                bool seen = false;
                for (const w::Corner &x : k) seen |= x.clip[3] > 0 && std::fabs(x.clip[0]) <= x.clip[3] && std::fabs(x.clip[1]) <= x.clip[3];
                n += !inside || seen;
            });
            return n;
        };
        assert(pieces(true, true) > 10 && pieces(false, true) == pieces(true, true) && pieces(false, false) < pieces(true, false));
    }
    const float leafy = covered({90, 4, -10}, {110, 4, -10}, {100, 4, 10}, true);
    assert(leafy > .3f && leafy < .6f * full);
    quad(white.relief, {80, 6, -20}, {120, 6, -20}, {120, 6, 20}, {80, 6, 20});
    assert(covered({96, 0, -4}, {104, 0, -4}, {100, 0, 4}) == 0);
    white.snow.clear();

    // footprints: a step to the left, one to the right, behind who walks; none where nobody moves, and new snow fills them
    w::Footprints steps;
    const auto made = [&] {
        int n = 0;
        for (const auto &p : steps.prints()) n += steps.deep(p) > 0;
        return n;
    };
    double clock = 100;
    for (int i = 0; i <= 60; i++) steps.walk({{float(i) * .1f, 0, 0}, {3, 0, 4}}, 0, clock += 1.0 / 30);
    assert(made() >= 9 && made() <= 10);
    assert(steps.prints()[0].at[2] * steps.prints()[1].at[2] < 0 && steps.prints()[0].ux > .99f);
    const int earlier = made();
    steps.walk({{40, 0, 0}}, 0, clock += 1.0 / 30); // by a door, not on foot
    steps.walk({{40, 0, 0}}, 0, clock += 300);
    assert(made() == earlier);
    steps.walk({{41, 0, 0}}, 1, clock += 25); // a menu was open
    assert(made() == earlier && std::fabs(steps.deep(steps.prints()[0]) - .5f) < .01f);
    steps.walk({}, 1, clock += 30);
    assert(made() == 0);

    // whoever stands there is found by the two halves of their shadow, once; the prints are drawn where snow lies
    white.snow.pass("mr02b07", 1, true, 10, 90, 150);
    white.relief.begin(w::Plot::around(100, 0), 0);
    const auto stands = [&](float x, double when) {
        w::Volume::Shape one{}, two{};
        one.at = {P{x - .5f, 0, -.5f}, P{x + .5f, 0, -.5f}, P{x - .5f, 0, .5f}}, two.at = {P{x + .5f, 0, -.5f}, P{x + .5f, 0, .5f}, P{x - .5f, 0, .5f}};
        one.ahead = two.ahead = true;
        white.marks = {one, two};
        w::tread(white, 0, when);
    };
    for (int i = 0; i <= 40; i++) stands(98 + float(i) * .1f, 200 + i / 30.0);
    int trodden = 0, pieces = 0;
    for (const auto &p : white.prints.prints()) trodden += white.prints.deep(p) > 0;
    assert(trodden == 6);
    w::footprints(white, c, {.snow = 1}, {}, [&](uint32_t id, const w::Corner &, const w::Corner &, const w::Corner &) { assert(id < w::Footprints::kMost * w::kPrintTriangles), pieces++; });
    assert(pieces > 0 && pieces <= trodden * int(w::kPrintTriangles));
    white.snow.clear();
    // the shadows of the clouds: on the ground the picture shows, moving, none at night nor in the rain
    int cells = 0, dark = 0, other = 0;
    std::vector<float> first(w::kCloudTriangles, 1);
    w::cloud_shadows(c, 0, 7.5f, 1, {100, 30, 30}, [&](uint32_t id, const w::Corner &a, const w::Corner &b, const w::Corner &d) {
        assert(id < w::kCloudTriangles);
        cells++, first[id] = a.rgba[0];
        for (const w::Corner *k : {&a, &b, &d}) {
            for (float v : k->clip) assert(std::isfinite(v));
            assert(k->clip[3] > 0 && k->rgba[0] >= .6f && k->rgba[0] <= 1 && k->rgba[3] == 1);
            dark += k->rgba[0] < .8f;
        }
    });
    w::cloud_shadows(c, 0, 7.5f, 1, {130, 50, 40}, [&](uint32_t id, const w::Corner &a, const w::Corner &, const w::Corner &) { other += std::fabs(a.rgba[0] - first[id]) > .02f; });
    assert(cells > 100 && dark > 50 && other > 50);
    // from an eye close to the ground, looking along it: the squares at its feet are cut, nothing comes from behind it
    w::Camera low = c;
    assert(low.aim({{100, 1.2f, 16}, {100, 1, 0}}));
    int cut_cells = 0;
    std::set<uint32_t> ids;
    w::cloud_shadows(low, 0, 15, 1, {100, 30, 30}, [&](uint32_t id, const w::Corner &a, const w::Corner &b, const w::Corner &d) {
        assert(id < w::kCloudTriangles && ids.insert(id).second);
        for (const w::Corner *k : {&a, &b, &d}) assert(k->clip[3] >= .029f * low.look && k->rgba[0] >= .59f && k->rgba[0] <= 1);
        cut_cells++;
    });
    assert(cut_cells > 50);
    assert(w::cloud_shade({.clouds = 1}, {}) == 1 && w::cloud_shade({.clouds = 1}, pica::daylight::tint(pica::daylight::Mode::Night, pica::daylight::Place::Day, 0)) == 0 && w::cloud_shade({.rain = 1, .clouds = 1}, {}) == 0);
    std::puts("weather volume: ok");
}
