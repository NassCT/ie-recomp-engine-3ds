// Photo mode's free camera (video/photo_camera.h): the projection it gives.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/photo_camera.h"

#include <array>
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

    // shared between the view and the projection: the same picture, and nothing left in the last number of the w row
    v = {};
    v.yaw = 0.7f, v.pitch = -0.4f, v.roll = 0.3f, v.pan_x = 0.2f, v.pan_y = -0.1f, v.dolly = 0.3f, v.zoom = 1.5f;
    float view[3][4] = {{0.8f, 0, 0.6f, 3}, {0, 1, 0, -2}, {-0.6f, 0, 0.8f, -9}};
    const float before[3][4] = {{0.8f, 0, 0.6f, 3}, {0, 1, 0, -2}, {-0.6f, 0, 0.8f, -9}};
    Projection shared = game;
    CHECK(move_view(shared.rows, view, v, 10) && shared.rows[3][3] == 0);
    for (const auto &q : {std::array{1.0, 2.0, 3.0}, std::array{-4.0, 0.5, 1.0}, std::array{0.0, 0.0, 0.0}}) {
        const auto eye = [&](const float (&rows)[3][4], int r) { return rows[r][0] * q[0] + rows[r][1] * q[1] + rows[r][2] * q[2] + rows[r][3]; };
        const Point a = see(through(v), eye(before, 0), eye(before, 1), eye(before, 2));
        const Point b = see(shared, eye(view, 0), eye(view, 1), eye(view, 2));
        CHECK(near(a.x, b.x) && near(a.y, b.y) && near(a.w, b.w));
    }
    view[0][0] = 5; // no view: left alone
    shared = game;
    CHECK(!move_view(shared.rows, view, v, 10) && std::memcmp(shared.rows, game.rows, sizeof game.rows) == 0);

    if (failures == 0) std::printf("test_photo_camera: ok\n");
    return failures != 0;
}
