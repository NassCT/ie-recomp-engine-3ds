#include "video/weather.h"

#include <cassert>
#include <cstdio>
#include <set>
#include <vector>

namespace w = pica::weather;
namespace d = pica::daylight;

// As raster.cpp and the GPU's shader read the table.
float kept_at(const w::Lut &lut, float depth) {
    const float i = depth * 128, whole = std::clamp(std::floor(i), 0.0f, 127.0f);
    const uint32_t e = lut[size_t(whole)];
    return float((e >> 13) & 0x7FF) / 2047 + float(int32_t(e << 19) >> 19) / 2047 * (i - whole);
}
d::Where at(const char *map) {
    d::Where where;
    for (size_t i = 0; i < 7; i++) where.map[i] = map[i];
    where.place = d::place_of(map);
    return where;
}
// Mark's street, as the game draws it.
w::Camera street() {
    w::Camera c{};
    d::Look l;
    l.eye = {-8, 17.778f, 12.44f}, l.at = {-8, .209f, -10};
    c.projection[0][1] = 7.116f, c.projection[1][0] = -5.3374f, c.projection[2][2] = c.projection[2][3] = 1.002f, c.projection[3][2] = -1;
    assert(c.aim(l));
    return c;
}

int main() {
    for (const auto name : w::kModes) assert(w::name(w::mode_from_name(name)) == name);
    assert(w::mode_from_name("bogus") == w::Mode::Default);

    // the camera built from its two points is the one the game drew with
    const w::Camera c = street();
    const float rows[3][4] = {{1, 0, 0, 8}, {0, .7874f, -.6165f, -6.3293f}, {0, .6165f, .7874f, -20.7544f}};
    for (int r = 0; r < 3; r++)
        for (int i = 0; i < 4; i++) assert(std::fabs(c.view[r][i] - rows[r][i]) < .02f);
    w::Camera same = c;
    assert(same.take(rows) && same.view[2][3] == rows[2][3]);
    float model[3][4];
    std::memcpy(model, rows, sizeof model), model[0][3] += 9;
    assert(!same.take(model)); // something standing in the world, not the world
    d::Look down;
    down.eye = {0, 10, 0};
    w::Camera none = c;
    assert(!none.aim(down) && !none.aim({}));

    // the mist: clear near, thicker with the distance, through the game's own depths
    const w::Depth depth = w::depth_of(c.projection, -1, 0);
    assert(depth.valid() && std::fabs(depth.at_far - 1.002f) < 1e-5f && std::fabs(depth.near - 1.002f) < 1e-5f);
    const w::Lut lut = w::make_lut(depth, c.look, 1);
    float last = 1.1f;
    for (int i = 0; i <= 512; i++) {
        const float now = kept_at(lut, float(i) / 512);
        assert(now <= last + 1e-6f && now > .1f && now <= 1);
        last = now;
    }
    const auto from = [&](float distance) { return kept_at(lut, depth.at_far - depth.near / distance); };
    assert(from(5) > .85f && from(21) > from(29) + .08f && from(29) > from(36) + .08f && from(200) < .25f);
    for (float x : {.1f, .9f, .97f, 1.0f}) assert(kept_at(w::make_lut(depth, c.look, 0), x) == 1);

    // the sun on the walls: full by day, a little through the rain, none at night, indoors or under a painted evening
    const auto sun = [&](d::Where where, w::Mode mode, d::Mode hour) {
        w::Sky one;
        one.step(where, mode, hour, 100);
        return w::sunlight(one, where);
    };
    d::Where noon = at("mr02b05"), dusk = noon, inside = noon;
    dusk.place = d::Place::Evening, inside.place = d::Place::None;
    assert(sun(noon, w::Mode::Default, d::Mode::Default) == 1);
    const float wet = sun(noon, w::Mode::Rain, d::Mode::Default);
    assert(wet > .2f && wet < .6f && sun(noon, w::Mode::Fog, d::Mode::Default) < .7f);
    assert(sun(noon, w::Mode::Default, d::Mode::Night) < .05f && sun(noon, w::Mode::Default, d::Mode::Sunset) > .5f);
    assert(sun(inside, w::Mode::Default, d::Mode::Default) == 0 && sun(dusk, w::Mode::Default, d::Mode::Default) == 0);
    dusk.match = true; // the players are in no painted light
    assert(sun(dusk, w::Mode::Default, d::Mode::Default) > 0);

    // ten seconds from one weather to the next, whatever the change; at once elsewhere or at another moment
    w::Sky sky;
    sky.step(at("mr02b05"), w::Mode::Snow, d::Mode::Default, 100);
    assert(sky.air.snow == w::air_of(w::Mode::Snow).snow);
    double t = 100;
    const auto play = [&](const char *map, w::Mode mode, d::Mode hour, double seconds) {
        for (const double end = t + seconds; t < end - 1e-9;) sky.step(at(map), mode, hour, t += .05);
    };
    play("mr02b05", w::Mode::Storm, d::Mode::Sunset, 5);
    assert(sky.air.snow > .2f && sky.air.snow < .4f && sky.air.rain > .4f && sky.air.rain < .6f && sky.light.b > .75f && sky.light.b < .9f);
    play("mr02b05", w::Mode::Storm, d::Mode::Sunset, 5.2);
    assert(sky.air.snow == 0 && sky.air.rain == 1 && sky.light.b == .64f);
    play("mr02b05", w::Mode::Default, d::Mode::Default, 2); // half way back, then somewhere else
    assert(sky.active());
    play("mr10b03", w::Mode::Fog, d::Mode::Sunset, .05);
    assert(sky.air.fog == 1 && sky.air.rain == 0 && !sky.light.active());
    play("mr10b03", w::Mode::Default, d::Mode::Default, .05);
    assert(sky.air.fog > .9f);
    sky.step(at("mr10b03"), w::Mode::Default, d::Mode::Default, 3); // an earlier moment, loaded back
    assert(!sky.active());

    // from a sky left alone, the first weather asked for comes little by little too
    sky.rest(t = 200);
    play("mr02b05", w::Mode::Storm, d::Mode::Night, 5);
    assert(sky.air.rain > .4f && sky.air.rain < .6f && sky.light.r > .7f && sky.light.r < .8f);

    // while the wind rises, late in a long game, what falls keeps going its way: no jump from one frame to the next
    for (const auto to : {w::Mode::Storm, w::Mode::Blizzard}) {
        sky.step(at("mr10b05"), to == w::Mode::Storm ? w::Mode::Rain : w::Mode::Snow, d::Mode::Default, t = 36000);
        std::vector<std::array<float, 2>> was(w::kFallingTriangles, {9, 9}), now = was;
        int followed = 0, jumped = 0;
        for (int i = 0; i < 100; i++, was = now) {
            sky.step(at("mr10b05"), to, d::Mode::Default, t += 1. / 30);
            now.assign(now.size(), {9, 9});
            w::falling(c, sky.air, {}, sky.travel, [&](uint32_t id, const w::Corner &p, const w::Corner &, const w::Corner &) {
                now[id] = {p.clip[0] / p.clip[3], p.clip[1] / p.clip[3]};
                if (was[id][0] == 9) return;
                followed++, jumped += std::hypot(now[id][0] - was[id][0], now[id][1] - was[id][1]) > .5f;
            });
        }
        assert(followed > 10000 && jumped < followed / 50); // (those that left by a side of the box and came back)
    }

    // the changing weather: without the seasons, each round has every weather once, and never the same twice in a row
    const auto turn = [](const char *map, int n, int month, bool seasons) { return w::current(w::Mode::Dynamic, map, {.month = month, .date = n * 600. + 5, .seasons = seasons}); };
    w::Mode before = w::Mode::Dynamic;
    for (int round = 3000000; round < 3000200; round++) {
        std::set<w::Mode> had;
        for (int k = 0; k < 9; k++) {
            const w::Mode now = turn("mr02b05", round * 9 + k, 1, false);
            assert(now != before && now != w::Mode::Dynamic && had.insert(now).second);
            before = now;
        }
    }
    // with them, only what the month has; never rain or petals in the snow country, never snow in the south
    for (int month = 1; month <= 12; month++) {
        std::set<w::Mode> had, cold, south;
        for (int n = 2950000; n < 2951000; n++) had.insert(turn("mr02b05", n, month, true)), cold.insert(turn("mr10b05", n, month, true)), south.insert(turn("mr15b01", n, month, true));
        const bool winter = month == 12 || month <= 2, spring = month >= 3 && month <= 5, autumn = month >= 9 && month <= 11;
        assert(had.count(w::Mode::Snow) == winter && had.count(w::Mode::Blizzard) == winter && had.count(w::Mode::Petals) == spring && had.count(w::Mode::Leaves) == autumn);
        assert(had.count(w::Mode::Default) && had.count(w::Mode::Clouds) && had.count(w::Mode::Rain) && had.count(w::Mode::Fog));
        for (const auto m : cold) assert(m != w::Mode::Rain && m != w::Mode::Storm && m != w::Mode::Petals && m != w::Mode::Leaves);
        assert(!south.count(w::Mode::Snow) && !south.count(w::Mode::Blizzard));
    }
    // the same weathers at the same moment as in the DS games (the numbers: their sky_look.h, weather_of)
    constexpr const char *kDs[] = {"game", "changing", "snow", "rain", "storm", "fog", "petals", "blizzard", "leaves", "clouds"};
    constexpr int kAll[] = {8, 5, 6, 4, 0, 3, 9, 7, 9, 7, 2, 4, 0, 6, 3, 8, 5, 7}, kWinter[] = {5, 0, 3, 9, 2, 0, 2, 0, 2, 9, 0, 5, 0, 0, 2, 5, 9, 2};
    constexpr int kSpring[] = {5, 0, 6, 9, 6, 0, 6, 0, 3, 9, 0, 5, 0, 0, 3, 5, 9, 3};
    for (int k = 0; k < 18; k++) {
        assert(w::name(w::weather_of(2998000 + k, 1, false)) == kDs[kAll[k]]);
        assert(w::name(w::weather_of(2998000 + k, 1, true)) == kDs[kWinter[k]] && w::name(w::weather_of(2998000 + k, 4, true)) == kDs[kSpring[k]]);
    }
    assert(std::fabs(w::strength(2998000) - .9361f) < .0001f);
    // the next one comes in the last ten seconds, little by little, as strong as its turn says
    assert(w::turn_of({.date = 1189}) == 1 && w::turn_of({.date = 1190}) == 2);
    {
        w::Sky changing;
        const double turn_5 = (2998000. + 5) * 600 - 10; // rain, after a clear sky
        for (int i = 0; i < 400; i++) {
            const double s = 500 + i * .1;
            changing.step(at("mr02b05"), w::Mode::Dynamic, d::Mode::Default, s, {.date = turn_5 - 20 + i * .1});
            if (i < 199) assert(!changing.air.active());
            if (i == 250) assert(changing.air.rain > 0 && changing.air.rain < .5f);
        }
        assert(std::fabs(changing.air.rain - .60f * w::strength(2998005)) < .001f);
    }
    // what is chosen by hand comes everywhere
    assert(w::current(w::Mode::Rain, "mr10b05", {}) == w::Mode::Rain && w::current(w::Mode::Snow, "mr15b01", {}) == w::Mode::Snow);
    // the words of the settings, and the former ones
    for (const char *word : {"game", "changing", "petals", "leaves", "clouds", "snow", "blizzard", "rain", "storm", "fog"}) assert(w::name(w::mode_from_name(word)) == word);
    assert(w::mode_from_name("default") == w::Mode::Default && w::mode_from_name("dynamic") == w::Mode::Dynamic && w::mode_from_name("") == w::Mode::Default);

    // what falls stays in front of the camera, finite, within the cost it is given
    for (const auto mode : {w::Mode::Fog, w::Mode::Rain, w::Mode::Storm, w::Mode::Snow, w::Mode::Blizzard, w::Mode::Leaves, w::Mode::Petals})
        for (double s : {0.0, 12.3, 86400.0 * 30}) {
            int n = 0, seen = 0;
            uint32_t last = 0;
            w::falling(c, w::air_of(mode), {}, {s, s * .8, s * .64}, [&](uint32_t id, const w::Corner &p, const w::Corner &q, const w::Corner &r) {
                assert(!n++ || id > last); // each its own number, in order: the pictures in between follow it
                last = id;
                assert(id < w::kFallingTriangles);
                for (const w::Corner *k : {&p, &q, &r}) {
                    for (float v : k->clip) assert(std::isfinite(v));
                    for (float v : k->rgba) assert(v >= 0 && v <= 1);
                }
                assert(p.clip[3] > 1);
                seen += std::fabs(p.clip[0]) < p.clip[3] && std::fabs(p.clip[1]) < p.clip[3];
            });
            assert(n < 12000 && seen > (mode == w::Mode::Fog || mode == w::Mode::Leaves || mode == w::Mode::Petals ? 5 : 50));
        }
    // a particle keeps its place in the world when the camera moves
    const auto places = [](const w::Camera &camera) {
        std::vector<std::array<float, 3>> out;
        w::falling(camera, {.leaves = 1}, {}, {40}, [&](uint32_t, const w::Corner &p, const w::Corner &, const w::Corner &r) {
            // back from the clip space: the middle of the leaf in the view, then in the world
            const float x = (p.clip[1] + r.clip[1]) / 2 / -5.3374f, y = (p.clip[0] + r.clip[0]) / 2 / 7.116f, z = -p.clip[3];
            std::array<float, 3> o{};
            for (size_t i = 0; i < 3; i++)
                o[i] = camera.view[0][i] * (x - camera.view[0][3]) + camera.view[1][i] * (y - camera.view[1][3]) + camera.view[2][i] * (z - camera.view[2][3]);
            out.push_back(o);
        });
        return out;
    };
    w::Camera moved = c;
    d::Look l;
    l.eye = {-7, 17.778f, 13.44f}, l.at = {-7, .209f, -9};
    assert(moved.aim(l));
    int kept = 0, all = 0;
    const auto first = places(c), second = places(moved);
    for (const auto &p : first) {
        all++;
        for (const auto &q : second)
            if (std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]) < .02f) { kept++; break; }
    }
    assert(all > 20 && kept * 10 > all * 7);

    // a layer over the whole screen or a flat piece never takes the mist
    w::DrawGuard guard;
    assert(!guard.allowed());
    guard.triangle(true);
    const float layer[4][4] = {{-5, -5, 0, 5}, {5, -5, 0, 5}, {-5, 5, 0, 5}, {5, 5, 0, 5}};
    for (const auto &v : layer) guard.vertex(v);
    assert(!guard.allowed());
    const float far[4] = {0, 0, 0, 9};
    guard.vertex(far);
    assert(guard.allowed());
    guard.triangle(w::world_triangle(1, 1, 1));
    assert(!guard.allowed());
    // a match seen from above: its rows as the game sends them, those of a player's shadow and of a panel
    w::Pitch pitch;
    const float ground[3][4] = {{.000169541905f, 0, 0, -2.70833182f}, {0, 1.00000024f, 0, 4000.00024f}, {0, 0, .00016954192f, -1.37782824f}};
    const float shadow[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, -1}}, panel[3][4] = {{0, 0, 0, 1}, {1, 0, 0, 0}, {0, 1, 0, 0}};
    assert(w::pitch_rows(ground, pitch) && pitch.x == ground[0][3] && pitch.z == ground[2][3]);
    assert(!w::pitch_rows(shadow, pitch) && !w::pitch_rows(panel, pitch));
    assert(!w::panel_rows(ground) && !w::panel_rows(shadow) && w::panel_rows(panel));
    // what lies on the ground goes by with it, 96 pixels for a unit of the scroll
    const auto seen = [](w::Pitch at) {
        w::Camera over{};
        assert(w::over_pitch(over, at));
        const float v = over.view[2][3], up = over.view[1][3], right = over.view[0][3], ahead = -v; // the world's middle, on the ground
        return std::array<float, 2>{over.projection[1][0] * right / ahead * -160, over.projection[0][1] * up / ahead * 120};
    };
    const auto middle = seen({0, 0}), aside = seen({.1f, 0}), below = seen({0, .1f});
    assert(std::fabs(middle[0]) < .01f && std::fabs(middle[1]) < .01f);
    assert(std::fabs(aside[0] + 9.6f) < .05f && std::fabs(aside[1]) < .01f);
    assert(std::fabs(below[0]) < .01f && std::fabs(below[1] - 9.6f) < .2f);
    // a technique that leaves the stadium: it is drawn 2000 units up, after the players; then back in its place
    w::Stadium stadium;
    assert(!stadium.pass(1.2f, 7) && !stadium.away());
    assert(stadium.pass(2000, 9) && stadium.away() && !stadium.pass(2000, 10));
    assert(!stadium.pass(1.2f, 7) && stadium.away()); // the next picture's players come before it
    assert(stadium.pass(0, 9) && !stadium.away());
    assert(stadium.pass(2000, 9));
    stadium.leave();
    assert(!stadium.away());
    const w::Tint day = w::mist_of_match({1, 1, 1}), dark = w::mist_of_match({.52f, .60f, .86f});
    assert(day.r == w::kMist.r && dark.r < .7f * day.r && dark.r > .29f * day.r);
    // a scene of a match: the camera is known from the rows of a model at 25 times its size, even leaning to a side, when
    // they put the eye where it is
    w::Camera scene = street();
    const auto eye = scene.eye();
    float scaled[3][4];
    for (int i = 0; i < 4; i++) {
        const float size = i < 3 ? 25.0f : 1.0f;
        scaled[0][i] = (scene.view[0][i] * .8f - scene.view[1][i] * .6f) * size;
        scaled[1][i] = (scene.view[0][i] * .6f + scene.view[1][i] * .8f) * size;
        scaled[2][i] = scene.view[2][i] * size;
    }
    assert(!w::Camera(scene).take(scaled) && scene.take_scene(scaled) && scene.view[0][3] == scaled[0][3]);
    for (size_t i = 0; i < 3; i++) assert(std::fabs(scene.eye()[i] - eye[i]) < 1e-3f);
    scaled[0][3] += 3;
    assert(!scene.take_scene(scaled));
    // the depths of those scenes are the distance itself
    const float lens[4][4] = {{0, 2.9f, 0, 0}, {-1.74f, 0, 0, 0}, {0, 0, 1, .1001f}, {0, 0, -1, 0}};
    const w::Depth plain = w::depth_of(lens, -1.0f / 1024, 0, true);
    assert(plain.valid() && std::fabs(plain.distance((20 - .1001f) / 1024) - 20) < .01f);
    assert(w::kept(70, 12, 0, 1) < .01f && w::kept(10, 12, 0, 1) == 1);
    std::puts("weather: ok");
}
