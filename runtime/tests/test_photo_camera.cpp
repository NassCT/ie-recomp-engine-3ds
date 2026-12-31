// Photo mode's free camera (video/photo_camera.h): the projection it gives.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/photo_camera.h"

#include <cstdio>

using namespace pica::photo;

namespace {
int failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++;                                      \
    } while (0)

// a town's of the game: the screens are turned, clip x goes with the view's y
struct Projection {
    float rows[4][4] = {{0, 7.116035f, 0, 0}, {-5.337352f, 0, 0, 0}, {0, 0, -1.001953f, -1.001953f}, {0, 0, -1, 0}};
};
struct Point {
    float x, y, w; // right, up (after the division), the depth
};
Point see(const Projection &p, double x, double y, double z) {
    const double e[4] = {x, y, z, 1};
    double c[4] = {};
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 4; k++) c[r] += double(p.rows[r][k]) * e[k];
    return {float(-c[1] / c[3]), float(c[0] / c[3]), float(c[3])};
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

Projection through(const View &v, double pivot = 10) {
    Projection p;
    move_projection(p.rows, v, pivot);
    return p;
}
} // namespace

int main() {
    const Projection game;
    CHECK(is_perspective(game.rows));
    Projection flat;
    flat.rows[3][2] = 0, flat.rows[3][3] = 1; // a menu's
    CHECK(!is_perspective(flat.rows));
    Projection same = through({});
    CHECK(std::memcmp(same.rows, game.rows, sizeof game.rows) == 0); // not moved: the same bytes

    // the pivot stays in the middle, at its distance, however the camera turns
    View v;
    v.yaw = 0.7f, v.pitch = -0.4f, v.roll = 0.3f;
    Point at = see(through(v), 0, 0, -10);
    CHECK(near(at.x, 0) && near(at.y, 0) && near(at.w, 10));
    CHECK(is_perspective(game.rows));

    // turning right around the pivot (dragging to the right): what is nearer than it goes to the left of it
    v = {};
    v.yaw = 0.2f;
    CHECK(see(through(v), 0, 0, -8).x * see(through(v), 0, 0, -12).x < 0);
    // the camera to the right and up: the scene to the left and down; forward: nearer
    v = {};
    v.pan_x = 0.1f, v.pan_y = 0.1f;
    at = see(through(v), 0, 0, -10);
    CHECK(at.x < 0 && at.y < 0 && near(at.w, 10));
    v = {};
    v.dolly = 0.5f;
    CHECK(near(see(through(v), 0, 0, -10).w, 5));
    // the zoom: twice as large in the middle, the depth as it was
    v = {};
    v.zoom = 2;
    CHECK(near(see(through(v), 0.3, 0.2, -10).x, 2 * see(game, 0.3, 0.2, -10).x));
    CHECK(near(see(through(v), 0.3, 0.2, -10).y, 2 * see(game, 0.3, 0.2, -10).y) && near(see(through(v), 0, 0, -10).w, 10));

    // through the projection and the model's place: the same picture, and a w row that still says « perspective »
    v = {};
    v.yaw = 0.6f, v.pitch = -0.3f, v.roll = 0.2f, v.pan_x = 0.1f, v.pan_y = -0.2f, v.dolly = 0.3f, v.zoom = 1.5f;
    Projection both;
    float place[3][4] = {{0.8f, -0.6f, 0, 2}, {0.6f, 0.8f, 0, -1}, {0, 0, 1, -9}};
    const float was[3][4] = {{0.8f, -0.6f, 0, 2}, {0.6f, 0.8f, 0, -1}, {0, 0, 1, -9}};
    move_scene(both.rows, place, v, 10);
    CHECK(both.rows[3][3] == 0);
    const double corners[3][3] = {{1, 2, 3}, {-4, 0, 1}, {0, 0, 0}};
    for (const auto &c : corners) {
        double now[3], before[3];
        for (int r = 0; r < 3; r++) {
            now[r] = place[r][0] * c[0] + place[r][1] * c[1] + place[r][2] * c[2] + place[r][3];
            before[r] = was[r][0] * c[0] + was[r][1] * c[1] + was[r][2] * c[2] + was[r][3];
        }
        const Point a = see(both, now[0], now[1], now[2]), b = see(through(v), before[0], before[1], before[2]);
        CHECK(near(a.x, b.x) && near(a.y, b.y) && near(a.w, b.w));
    }

    if (failures == 0) std::printf("test_photo_camera: ok\n");
    return failures != 0;
}
