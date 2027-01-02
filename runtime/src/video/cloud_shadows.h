#pragma once
// The shadows of the passing clouds, which go over the ground by day (weather.h, Mode::Clouds). Only shapes here, without
// the game (test_weather_volume).
#include "weather_volume.h"

namespace pica::weather {

// The squares of ground they are drawn on, around what the camera looks at; a square that comes up to the eye is cut.
inline constexpr int kCloudSide = 48;
inline constexpr uint32_t kCloudTriangles = uint32_t(kCloudSide * kCloudSide * 4);

// How much of them there is: none at night, where the game painted it too, nor under rain, snow or mist.
inline float cloud_shade(const Air &air, Tint light) {
    const float day = smooth(((light.r + light.g + light.b) / 3 - .67f) / .17f);
    return air.clouds * day * (1 - std::clamp(std::max({air.rain, air.snow, air.fog}), 0.0f, 1.0f));
}
// At a place of the world, 0 to 1. They drift with the wind. `size`: of one.
inline float cloud_at(float x, float z, float size, const Travel &travel) {
    const double way = travel.seconds * .06 + travel.wind * .14, u = x / double(size) - way, v = z / double(size) - way * .35;
    const float n = .68f * soft_noise(u, v, 81) + .32f * soft_noise(u * 2.3 + 7, v * 2.3 - way * .4, 82);
    return smooth((n - .48f) / .16f);
}
// What is there is to be multiplied by `out`'s colours. `height`: the ground's. A little nearer the eye than the ground, so
// that the depth can leave out what stands in front of it.
template <class Triangle>
void cloud_shadows(const Camera &c, float height, float size, float much, const Travel &travel, Triangle &&out) {
    if (!(much > 0) || !(size > 0)) return;
    const float cell = size / 8, half = cell * kCloudSide / 2, near = .03f * c.look;
    float eye[3], ahead[3];
    for (int i = 0; i < 3; i++) eye[i] = -(c.view[0][i] * c.view[0][3] + c.view[1][i] * c.view[1][3] + c.view[2][i] * c.view[2][3]), ahead[i] = -c.view[2][i];
    // the middle: where it looks at the ground, as long as the ground under the eye stays within reach
    const float side = std::hypot(ahead[0], ahead[2]), most = .6f * half;
    const float drop = eye[1] - height, reach = ahead[1] * drop < -1e-4f * std::fabs(drop) ? std::min(-drop / ahead[1] * side, most) : most;
    const float mx = eye[0] + (side > 1e-3f ? ahead[0] / side * reach : 0), mz = eye[2] + (side > 1e-3f ? ahead[2] / side * reach : 0);
    if (!std::isfinite(mx) || !std::isfinite(mz) || std::fabs(mx) > 1e5f || std::fabs(mz) > 1e5f) return;
    const int x0 = int(std::floor(mx / cell)) - kCloudSide / 2, z0 = int(std::floor(mz / cell)) - kCloudSide / 2;

    struct Point {
        Corner k;
        float x = 0, z = 0;
        int out = 0; // the sides of the picture it is past
        bool shaded = false;
    };
    const auto at = [&](int i, int k) {
        Point p;
        p.x = float(x0 + i) * cell, p.z = float(z0 + k) * cell;
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = .998f * (c.view[r][0] * p.x + c.view[r][1] * height + c.view[r][2] * p.z + c.view[r][3]);
        for (int r = 0; r < 4; r++) p.k.clip[r] = c.projection[r][0] * v[0] + c.projection[r][1] * v[1] + c.projection[r][2] * v[2] + c.projection[r][3];
        // with the margins of a wide picture: in the console's memory the sides of the screen are up and down
        const float w = p.k.clip[3], wide = 1.1f * w, high = 2.7f * w;
        p.out = (w < near ? 1 : 0) | (p.k.clip[0] < -wide ? 2 : 0) | (p.k.clip[0] > wide ? 4 : 0) | (p.k.clip[1] < -high ? 8 : 0) | (p.k.clip[1] > high ? 16 : 0);
        return p;
    };
    const auto shade = [&](Point &p) {
        if (p.shaded) return;
        p.shaded = true;
        const float rim = std::max(std::fabs(p.x - mx), std::fabs(p.z - mz)) / half;
        const float dark = .40f * much * cloud_at(p.x, p.z, size, travel) * (1 - smooth((rim - .6f) / .34f));
        p.k.rgba[0] = 1 - dark, p.k.rgba[1] = 1 - .93f * dark, p.k.rgba[2] = 1 - .80f * dark, p.k.rgba[3] = 1;
    };
    // Cut at the eye: a triangle becomes one or two.
    const auto cut = [&](uint32_t id, const Corner &a, const Corner &b, const Corner &d) {
        const Corner *from[3] = {&a, &b, &d};
        Corner kept[4];
        int n = 0;
        for (int i = 0; i < 3; i++) {
            const Corner &p = *from[i], &q = *from[(i + 1) % 3];
            const bool in = p.clip[3] >= near;
            if (in) kept[n++] = p;
            if (in == (q.clip[3] >= near)) continue;
            const float t = (near - p.clip[3]) / (q.clip[3] - p.clip[3]);
            for (int r = 0; r < 4; r++) kept[n].clip[r] = p.clip[r] + (q.clip[r] - p.clip[r]) * t, kept[n].rgba[r] = p.rgba[r] + (q.rgba[r] - p.rgba[r]) * t;
            n++;
        }
        if (n >= 3) out(id, kept[0], kept[1], kept[2]);
        if (n == 4) out(id + 1, kept[0], kept[2], kept[3]);
    };
    std::array<Point, size_t(kCloudSide + 1)> before, now;
    const auto turn = [](int v) { return uint32_t((v % kCloudSide + kCloudSide) % kCloudSide); };
    for (int k = 0; k <= kCloudSide; k++) {
        for (int i = 0; i <= kCloudSide; i++) now[size_t(i)] = at(i, k);
        for (int i = 0; k && i < kCloudSide; i++) {
            Point &a = before[size_t(i)], &b = before[size_t(i + 1)], &d = now[size_t(i)], &e = now[size_t(i + 1)];
            // (past the same side of the picture; those behind the eye have no sides)
            if (a.out & b.out & d.out & e.out & 1) continue;
            if (!((a.out | b.out | d.out | e.out) & 1) && (a.out & b.out & d.out & e.out)) continue;
            shade(a), shade(b), shade(d), shade(e);
            if (a.k.rgba[0] + b.k.rgba[0] + d.k.rgba[0] + e.k.rgba[0] > 3.995f) continue;
            const uint32_t id = (turn(z0 + k - 1) * uint32_t(kCloudSide) + turn(x0 + i)) * 4; // by its place in the world
            cut(id, a.k, b.k, d.k), cut(id + 2, b.k, e.k, d.k);
        }
        before = now;
    }
}

} // namespace pica::weather
