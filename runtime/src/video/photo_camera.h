#pragma once
// Photo mode's free camera: its math, without the game (test_photo_camera). The DS engine's camera (photo_camera.h
// of ie-recomp-engine, MIT), with the same limits.
//
// The game's vertex shaders turn a model into the view of its camera, then into clip space with a projection kept in
// four of their constants (kProjection). In the view the camera is at the origin and looks towards -z, with x to the
// right and y up. The free camera moves the scene there, orbit around a pivot in front of the camera, pan, dolly and
// roll, and the zoom changes the projection's two scales: a new projection says all of it, whatever the shader does.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pica::photo {

// The constants of the vertex shaders where Inazuma Eleven 3 keeps its projection: rows for clip x, y, z and w.
inline constexpr int kProjection = 86;

inline constexpr float kMinZoom = 0.35f, kMaxZoom = 6.0f, kMaxPitch = 1.50f; // just under 90 degrees
inline constexpr float kMaxRoll = 0.8f, kMinDolly = -4.0f, kMaxDolly = 0.95f;

// And the three rows that turn a model's place into the view of the camera, for the programs that have them.
inline constexpr int kModelView = 90;

// Relative to the game's own camera (all zero / one: the game's view).
struct View {
    float yaw = 0, pitch = 0, roll = 0; // radians: around the pivot (yaw, pitch) and the view axis (roll)
    float pan_x = 0, pan_y = 0;         // sideways and up, in pivot distances
    float dolly = 0;                    // forward, in pivot distances (1 reaches the pivot)
    float zoom = 1;                     // 2 halves the field of view's tangent, 0.5 doubles it
    bool hide_flat = true;              // leave out what the game draws flat over the 3D: menus, names

    bool moved() const {
        return yaw != 0 || pitch != 0 || roll != 0 || pan_x != 0 || pan_y != 0 || dolly != 0 || zoom != 1;
    }
};

// Four rows of a projection with a perspective: w is minus the depth, z goes with the depth, x and y each have an axis.
inline bool is_perspective(const float rows[4][4]) {
    const auto dot = [&](int a, int b) {
        return double(rows[a][0]) * rows[b][0] + double(rows[a][1]) * rows[b][1] + double(rows[a][2]) * rows[b][2];
    };
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (!std::isfinite(rows[r][c])) return false;
    if (rows[3][0] != 0 || rows[3][1] != 0 || rows[3][3] != 0 || rows[3][2] >= 0) return false;
    if (rows[2][0] != 0 || rows[2][1] != 0 || rows[2][3] == 0) return false;
    const double xx = dot(0, 0), yy = dot(1, 1);
    return xx > 1e-9 && yy > 1e-9 && std::fabs(dot(0, 1)) < 1e-3 * std::sqrt(xx * yy);
}

// The scene's movement for the free camera: eye' = m * eye (column vectors), the pivot `pivot` in front of the camera.
inline void scene_transform(const View &v, double pivot, double m[4][4]) {
    const double cy = std::cos(-v.yaw), sy = std::sin(-v.yaw), cp = std::cos(-v.pitch), sp = std::sin(-v.pitch);
    const double cr = std::cos(-v.roll), sr = std::sin(-v.roll);
    const double ry[3][3] = {{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}};
    const double rx[3][3] = {{1, 0, 0}, {0, cp, -sp}, {0, sp, cp}};
    const double rz[3][3] = {{cr, -sr, 0}, {sr, cr, 0}, {0, 0, 1}};
    double a[3][3] = {}, r[3][3] = {}; // the yaw first, then the pitch, then the roll
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++) a[i][j] += rx[i][k] * ry[k][j];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++) r[i][j] += rz[i][k] * a[k][j];
    // the pivot to the origin, the turns, then back; the camera going right, up or forward moves the scene the other way
    const double back[3] = {-v.pan_x * pivot, -v.pan_y * pivot, -pivot + v.dolly * pivot};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) m[i][j] = r[i][j];
        m[i][3] = r[i][2] * pivot + back[i];
        m[3][i] = 0;
    }
    m[3][3] = 1;
}

// How far the picture is at some of its points, and from it the depth the camera turns around: what is in the middle,
// unless what is there is far behind what the picture shows. In a match the players are beside the middle, in front of a
// building: turning around the building threw them out of the picture. The ground in front of it is where they stand.
struct Depths {
    static constexpr int kSide = 5;             // points along each side, the middle one among them
    static constexpr float kStep = 0.3f;        // between them, half a picture being 1
    float at[kSide * kSide] = {};               // the nearest seen there (0: nothing)

    // A triangle, by the clip x, y and w of its corners; those behind the camera are no matter.
    void triangle(const float (&p)[3][3]) {
        double inverse[3][3]; // of the corners' matrix, times its determinant: how much of each corner a point has, over w
        for (int i = 0; i < 3; i++) {
            const float *b = p[(i + 1) % 3], *c = p[(i + 2) % 3];
            inverse[i][0] = double(b[1]) * c[2] - double(b[2]) * c[1];
            inverse[i][1] = double(b[2]) * c[0] - double(b[0]) * c[2];
            inverse[i][2] = double(b[0]) * c[1] - double(b[1]) * c[0];
        }
        const double all = p[0][0] * inverse[0][0] + p[0][1] * inverse[0][1] + p[0][2] * inverse[0][2];
        if (!std::isfinite(all) || all == 0) return;
        for (int k = 0; k < kSide * kSide; k++) {
            const double x = (k % kSide - kSide / 2) * kStep, y = (k / kSide - kSide / 2) * kStep;
            double sum = 0;
            bool inside = true;
            for (int i = 0; i < 3 && inside; i++) {
                const double share = (inverse[i][0] * x + inverse[i][1] * y + inverse[i][2]) / all;
                inside = share >= 0;
                sum += share;
            }
            if (!inside || !(sum > 0)) continue;
            const float w = float(1 / sum);
            if (at[k] == 0 || w < at[k]) at[k] = w;
        }
    }

    // 0 when nothing is seen at any of the points.
    float pivot() const {
        float seen[kSide * kSide];
        int count = 0;
        for (const float w : at)
            if (w > 0) seen[count++] = w;
        if (count == 0) return 0;
        std::sort(seen, seen + count);
        const float front = seen[count / 8], middle = at[kSide * kSide / 2];
        return middle > 0 && middle <= 1.5f * front ? middle : front;
    }
};

// The projection seen through the free camera, in place.
inline void move_projection(float rows[4][4], const View &v, double pivot) {
    if (!v.moved()) return;
    double m[4][4];
    scene_transform(v, pivot, m);
    const double zoom = std::clamp(v.zoom, kMinZoom, kMaxZoom);
    for (int r = 0; r < 4; r++) {
        double to[4] = {};
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++) to[c] += double(rows[r][k]) * m[k][c];
        for (int c = 0; c < 4; c++) rows[r][c] = float(to[c] * (r < 2 ? zoom : 1.0));
    }
}

// The same through both: the turns in the projection, the rest in the model's place. The program of the players tells a
// flat picture by the last number of the projection's w row, which must stay 0: else it draws their outline, a larger copy
// behind them, as for a flat picture, and it covers them.
inline void move_scene(float rows[4][4], float place[3][4], const View &v, double pivot) {
    if (!v.moved()) return;
    double m[4][4];
    scene_transform(v, pivot, m);
    const double zoom = std::clamp(v.zoom, kMinZoom, kMaxZoom);
    for (int r = 0; r < 4; r++) {
        double to[3] = {};
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < 3; k++) to[c] += double(rows[r][k]) * m[k][c];
        for (int c = 0; c < 3; c++) rows[r][c] = float(to[c] * (r < 2 ? zoom : 1.0));
        if (r < 2) rows[r][3] = float(rows[r][3] * zoom);
    }
    for (int r = 0; r < 3; r++) // turned back, since the projection turns it again
        place[r][3] = float(place[r][3] + m[0][r] * m[0][3] + m[1][r] * m[1][3] + m[2][r] * m[2][3]);
}

} // namespace pica::photo
