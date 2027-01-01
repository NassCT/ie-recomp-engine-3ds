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

    // what the camera turns around: the ground the players stand on, not the building behind them
    const auto ground = [](Depths &d, float depth) { // 1 under the camera, from behind it to `depth`, in a picture 2 high
        const float corners[4][3] = {{-90, -1, -5}, {90, -1, -5}, {90, -1, depth}, {-90, -1, depth}}; // clip x, y, w
        const int of[2][3] = {{0, 1, 2}, {0, 2, 3}};
        for (const auto &t : of) {
            float p[3][3];
            for (int i = 0; i < 3; i++) std::memcpy(p[i], corners[t[i]], sizeof p[i]);
            d.triangle(p);
        }
    };
    const auto wall = [](Depths &d, float w, float half = 1) {
        const float a[3][3] = {{-3 * half * w, -half * w, w}, {3 * half * w, -half * w, w}, {0, 5 * half * w, w}};
        d.triangle(a);
    };
    Depths match;
    CHECK(match.pivot() == 0); // nothing there
    ground(match, 50);
    CHECK(near(match.at[2], 1 / .6f) && near(match.at[7], 1 / .3f) && match.at[12] == 0); // 1 down, seen .6 and .3 under the middle
    wall(match, 40);
    CHECK(near(match.at[12], 40) && near(match.at[2], 1 / .6f));
    CHECK(match.pivot() < 5);
    Depths town; // all of it about as far: its middle, as before
    wall(town, 12), wall(town, 10, .1f);
    CHECK(near(town.pivot(), 10));
    Depths slope; // the middle a little farther than the front: still the middle
    wall(slope, 13);
    for (int k = 0; k < 10; k++) slope.at[k] = 10;
    CHECK(near(slope.pivot(), 13));
    Depths sky; // a player in the air, beside the middle
    wall(sky, 700);
    for (const int k : {3, 8, 13, 18}) sky.at[k] = 5;
    CHECK(near(sky.pivot(), 5));
    Depths turned; // the corners the other way round
    const float back[3][3] = {{0, 50, 10}, {30, -10, 10}, {-30, -10, 10}};
    turned.triangle(back);
    CHECK(near(turned.at[12], 10));
    Depths nothing_in_the_middle;
    ground(nothing_in_the_middle, 3.4f);
    CHECK(nothing_in_the_middle.at[12] == 0 && nothing_in_the_middle.pivot() > 0);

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
