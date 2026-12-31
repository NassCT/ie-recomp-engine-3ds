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
// And its view (world to eye, three rows), which the program goes through right before the projection.
inline constexpr int kView = 90;

inline constexpr float kMinZoom = 0.35f, kMaxZoom = 6.0f, kMaxPitch = 1.50f; // just under 90 degrees
inline constexpr float kMaxRoll = 0.8f, kMinDolly = -4.0f, kMaxDolly = 0.95f;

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

// The free camera shared between the two, in place: the view takes the move and the projection the turn. A projection
// holding the move has a last number in its w row, by which the program that thickens the players' outlines takes it
// for a flat one, and draws them as wide as the players. False, nothing changed, when `view` is no view.
inline bool move_view(float projection[4][4], float view[3][4], const View &v, double pivot) {
    for (int a = 0; a < 3; a++) {
        if (!std::isfinite(view[a][3])) return false;
        for (int b = a; b < 3; b++) {
            const double dot = double(view[a][0]) * view[b][0] + double(view[a][1]) * view[b][1] + double(view[a][2]) * view[b][2];
            if (!(std::fabs(dot - (a == b)) < .01)) return false;
        }
    }
    if (!v.moved()) return true;
    double m[4][4];
    scene_transform(v, pivot, m);
    const double zoom = std::clamp(v.zoom, kMinZoom, kMaxZoom);
    for (int r = 0; r < 3; r++) // turn (eye + back) is turn eye + move
        view[r][3] = float(view[r][3] + m[0][r] * m[0][3] + m[1][r] * m[1][3] + m[2][r] * m[2][3]);
    for (int r = 0; r < 4; r++) {
        double to[3] = {};
        for (int c = 0; c < 3; c++)
            for (int k = 0; k < 3; k++) to[c] += double(projection[r][k]) * m[k][c];
        for (int c = 0; c < 4; c++) projection[r][c] = float((c < 3 ? to[c] : projection[r][3]) * (r < 2 ? zoom : 1.0));
    }
    return true;
}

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

} // namespace pica::photo
