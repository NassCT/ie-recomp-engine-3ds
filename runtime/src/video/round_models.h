#pragma once
// Rounder 3D models (experiment, off: NTR_SMOOTH_MODELS=1; docs/SMOOTH-3D.md): the DS engine's smooth_models.h, for a game
// that sends its models in hundreds of small strips.
//
// Each triangle of a model is cut into 16, whose new corners lie on a curved surface that goes through the corners of the
// game and follows the way the surface turns around them ("curved PN triangles", Vlachos et al. 2001). The corners of the
// game do not move, the texture and the colors neither.
//
//   - two triangles share a corner when it is at the same place in space, whatever draw they came with: so a command list is
//     read twice, first for where all its triangles are, then to draw them (pica.cpp);
//   - each side is curved once, for all the triangles that have it: no gap can open between them;
//   - where the surface turns more than kCrease (a box, a goal post, a collar), it stays a sharp side;
//   - what is flat stays flat;
//   - what the game put on a surface (a seam, a number) stays seen on it, though it bulges (the depth, in cut());
//   - all the triangles of a draw are cut, or none, and a draw that was cut goes on being cut: the in-between frames of the
//     GPU renderer go from a draw of one frame to the same of the next by the number of its triangles.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace pica::round_models {

struct Vec {
    double x = 0, y = 0, z = 0;
    Vec operator+(const Vec &o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec &o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(double k) const { return {x * k, y * k, z * k}; }
};
inline double dot(const Vec &a, const Vec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(const Vec &a, const Vec &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(const Vec &a) { return std::sqrt(dot(a, a)); }
inline Vec unit(const Vec &a) {
    const double l = length(a);
    return l > 0 ? a * (1 / l) : Vec{};
}

// A projection: the rows of clip x, y, z and w.
using Rows = std::array<std::array<float, 4>, 4>;

inline constexpr int kCut = 4; // pieces each side is cut into
inline constexpr int kPieces = kCut * kCut;
inline constexpr double kSeen = 0.5;    // pixels: a side that would bend by less stays straight
inline constexpr double kCrease = 50.0; // degrees between two triangles from which their side stays sharp
inline constexpr double kJoin = 0.004;  // of a model's mean side: corners closer than this are the same one
inline constexpr uint32_t kMost = 128;  // triangles around a corner
inline constexpr double kOut = 0.3;     // of a triangle's size: how far past its sides its plane is still followed
inline constexpr int kRemember = 600;   // lists: a draw that was cut goes on being cut

inline bool invert(const Rows &in, double out[4][4]) {
    double a[4][8], largest = 0;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) a[r][c] = in[size_t(r)][size_t(c)], a[r][c + 4] = r == c, largest = std::max(largest, std::fabs(a[r][c]));
    for (int c = 0; c < 4; c++) {
        int best = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(a[r][c]) > std::fabs(a[best][c])) best = r;
        if (!(std::fabs(a[best][c]) > 1e-9 * largest)) return false;
        for (int k = 0; k < 8; k++) std::swap(a[c][k], a[best][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] /= d;
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) out[r][c] = a[r][c + 4];
    return true;
}

// The triangles of a command list. First begin(), then draw(), corner() and triangle() for each of its draws, and
// finish(); then `cuts` and cut() while it is drawn.
class Models {
public:
    void begin() {
        draws_.clear(), faces_.clear(), points_.clear(), place_.clear(), projections_.clear(), edges_.clear();
        lists_++;
    }

    // A draw with a perspective. `target`: what it draws to; `key`: what it draws, the same in the next frame.
    // False: left out.
    bool draw(uint32_t index, const Rows &rows, uint32_t target, uint64_t key) {
        uint32_t p = 0;
        while (p < projections_.size() && (projections_[p].target != target || projections_[p].rows != rows)) p++;
        if (p == projections_.size()) {
            projections_.push_back({rows, target, {}, false});
            projections_[p].ok = invert(rows, projections_[p].back);
        }
        if (!projections_[p].ok) return false;
        draws_.push_back({index, p, uint32_t(place_.size()), uint32_t(faces_.size()), key, false});
        return true;
    }
    // The next corner of the draw, in clip space.
    void corner(const float clip[4]) {
        const auto &b = projections_[draws_.back().projection].back;
        double v[3] = {};
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) v[r] += b[r][c] * double(clip[c]);
        const bool sound = std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
        place_.push_back(sound ? Vec{v[0], v[1], v[2]} : Vec{});
    }
    // A triangle between three corners of the draw.
    void triangle(uint32_t a, uint32_t b, uint32_t c) {
        Face t;
        t.point[0] = a, t.point[1] = b, t.point[2] = c;
        faces_.push_back(t);
    }

    // `half_width`, `half_height`: of the picture, in its own pixels.
    void finish(double half_width, double half_height) {
        half_[0] = half_width, half_[1] = half_height;
        draws_.push_back({~0u, 0, uint32_t(place_.size()), uint32_t(faces_.size()), 0, false});
        join();
        find_normals();
        curve_edges();
        for (size_t d = 0; d + 1 < draws_.size(); d++) {
            Draw &draw = draws_[d];
            for (uint32_t i = draw.first_face; i < draws_[d + 1].first_face && !draw.cut; i++)
                for (uint32_t e : faces_[i].edge) draw.cut |= edges_[e].curved;
            if (draw.cut) seen_[draw.key] = lists_;
            else if (const auto it = seen_.find(draw.key); it != seen_.end()) draw.cut = lists_ - it->second < kRemember;
        }
        for (size_t d = 0; d + 1 < draws_.size(); d++)
            for (uint32_t i = draws_[d].first_face; i < draws_[d + 1].first_face && !draws_[d].cut; i++)
                for (uint32_t e : faces_[i].edge) edges_[e].whole = true;
        if (seen_.size() > 20000) std::erase_if(seen_, [&](const auto &s) { return lists_ - s.second >= kRemember; });
        next_ = 0;
    }

    // Whether the draw `index` has its triangles cut (they are `triangles`); the draws are asked for in their order.
    bool cuts(uint32_t index, uint32_t &triangles) {
        while (next_ + 1 < draws_.size() && draws_[next_].index < index) next_++;
        if (next_ + 1 >= draws_.size() || draws_[next_].index != index) return false;
        triangles = draws_[next_ + 1].first_face - draws_[next_].first_face;
        return draws_[next_].cut;
    }

    // A new corner: where it is, and how much it has of each of the triangle's.
    struct Corner {
        double clip[4];
        float part[3];
        int same = -1; // it is that corner of the triangle
    };
    struct Pieces {
        Corner corner[(kCut + 1) * (kCut + 2) / 2];
        uint8_t of[kPieces][3];
    };

    // The pieces of triangle `n` of the draw last asked for, seen through the projection `rows`.
    void cut(uint32_t n, const Rows &rows, Pieces &out) const {
        const Face &t = faces_[draws_[next_].first_face + n];
        const Vec p[3] = {points_[t.point[0]], points_[t.point[1]], points_[t.point[2]]};
        // The control points of side k, near its corners k and k + 1.
        Vec near_from[3], near_to[3], sum;
        for (int k = 0; k < 3; k++) {
            const Edge &e = edges_[t.edge[k]];
            const bool forward = e.a == t.point[k];
            near_from[k] = forward ? e.near_a : e.near_b, near_to[k] = forward ? e.near_b : e.near_a;
            sum = sum + near_from[k] + near_to[k];
        }
        const Vec middle = sum * (1.0 / 6) + (sum * (1.0 / 6) - (p[0] + p[1] + p[2]) * (1.0 / 3)) * 0.5;
        // The flat triangles over the picture: this one, and the two of each side.
        const Plane own = seen_flat(t, rows);
        Plane plane[3][2];
        bool shared[3], fold[3], at_edge = false; // fold: one of the two looks away
        for (int k = 0; k < 3; k++) {
            const Edge &e = edges_[t.edge[k]];
            shared[k] = e.shared;
            if (!e.shared) continue;
            for (int q = 0; q < 2; q++) plane[k][q] = seen_flat(faces_[e.face[q]], rows);
            fold[k] = (plane[k][0].facing > 0) != (plane[k][1].facing > 0), at_edge |= fold[k];
        }

        uint8_t slot[kCut + 1][kCut + 1];
        int count = 0;
        for (int i = 0; i <= kCut; i++) {
            for (int j = 0; j <= kCut - i; j++) {
                const int part[3] = {kCut - i - j, i, j};
                Corner &g = out.corner[count];
                slot[i][j] = uint8_t(count++);
                g.same = -1;
                double w[3];
                for (int k = 0; k < 3; k++) {
                    w[k] = double(part[k]) / kCut, g.part[k] = float(w[k]);
                    if (part[k] == kCut) g.same = k;
                }
                int side = -1;
                for (int k = 0; k < 3; k++)
                    if (part[(k + 2) % 3] == 0) side = k;
                // A side that a triangle left whole has too is straight, but on the grid of the pixels the new corners would
                // not be quite on its line, and leave holes: they go to its ends.
                if (g.same < 0 && side >= 0 && edges_[t.edge[side]].whole) g.same = part[side] >= part[(side + 1) % 3] ? side : (side + 1) % 3;
                if (t.nothing) g.same = 0;
                if (g.same >= 0) continue; // a corner of the game, as it came
                Vec at;
                if (side >= 0) {
                    const Edge &e = edges_[t.edge[side]];
                    at = on_edge(e, e.a == t.point[side] ? part[(side + 1) % 3] : part[side]);
                } else {
                    at = middle * (6 * w[0] * w[1] * w[2]);
                    for (int k = 0; k < 3; k++) {
                        const int l = (k + 1) % 3;
                        at = at + p[k] * (w[k] * w[k] * w[k]) + near_from[k] * (3 * w[k] * w[k] * w[l]) + near_to[k] * (3 * w[k] * w[l] * w[l]);
                    }
                }
                for (size_t r = 0; r < 4; r++) g.clip[r] = at.x * rows[r][0] + at.y * rows[r][1] + at.z * rows[r][2] + rows[r][3];
                // Its depth is the one the flat model has at that place of the picture, there in this triangle or in the next
                // one: what the game put on it stays seen, and what it hid stays hidden, though the surface has moved.
                if (!(g.clip[3] > 0)) continue;
                const double px = g.clip[0] / g.clip[3], py = g.clip[1] / g.clip[3];
                const Plane *on = &own;
                double out_by = 1e9;
                bool edge = at_edge;
                const auto consider = [&](const Plane &one) {
                    if (const double by = one.outside(px, py); by < out_by) on = &one, out_by = by;
                };
                if (side >= 0 && shared[side]) {
                    // All the triangles of a side have this corner: they must find the very same place, or a gap could open.
                    const Plane &a = plane[side][0], &b = plane[side][1];
                    edge = fold[side];
                    consider(a), consider(b);
                    if (edge && out_by <= 0 && a.outside(px, py) <= 0 && b.outside(px, py) <= 0)
                        on = a.near_at(px, py) > b.near_at(px, py) ? &a : &b; // folded inwards: the one that is seen
                } else {
                    consider(own);
                    for (int k = 0; k < 3 && out_by > 0; k++)
                        if (shared[k] && !fold[k]) consider(plane[k][0]), consider(plane[k][1]);
                }
                // Past the edge of the flat model there was nothing: its own depth, or what is behind would come before it.
                if (out_by > (edge ? 1e-6 : kOut)) continue;
                // Both z / w and w: the game measures its depth with one or the other.
                const double near = on->near_at(px, py), w_there = 1 / near, z_there = on->z_at(px, py);
                if (!(near > 0)) continue;
                if (out_by > 1e-6 && w_there < g.clip[3]) continue; // a little past its sides: the farther of the two
                g.clip[0] = px * w_there, g.clip[1] = py * w_there, g.clip[2] = z_there * w_there, g.clip[3] = w_there;
            }
        }
        int n_piece = 0;
        const auto piece = [&](uint8_t a, uint8_t b, uint8_t c) { out.of[n_piece][0] = a, out.of[n_piece][1] = b, out.of[n_piece++][2] = c; };
        for (int i = 0; i < kCut; i++) {
            for (int j = 0; j < kCut - i; j++) {
                piece(slot[i][j], slot[i + 1][j], slot[i][j + 1]);
                if (j < kCut - i - 1) piece(slot[i + 1][j], slot[i + 1][j + 1], slot[i][j + 1]);
            }
        }
    }

private:
    // A flat triangle over the picture: 1 / w and z / w go straight across the screen, and are what `part` has of the
    // corners' 1 and z. So it holds when a corner is behind the viewer too.
    struct Plane {
        double part[3][3]; // of each corner, by x, y and 1 of the screen
        double z[3], w[3];
        double facing = 0; // its sign is the way it turns on the screen; 0: seen as a line
        bool seen = false; // all of it before the viewer

        double of(int k, double px, double py) const { return part[k][0] * px + part[k][1] * py + part[k][2]; }
        // How far out of it a place is, in parts of its size; 0: in it.
        double outside(double px, double py) const {
            if (facing == 0) return 1e9;
            const double q[3] = {of(0, px, py), of(1, px, py), of(2, px, py)}, all = q[0] + q[1] + q[2];
            if (!seen && !(all > 0)) return 1e9;
            double least = 0;
            for (int k = 0; k < 3; k++) least = std::min(least, seen ? q[k] * w[k] : q[k] / all);
            return -least;
        }
        double near_at(double px, double py) const { // 1 / w
            return held(of(0, px, py) + of(1, px, py) + of(2, px, py), 1 / w[0], 1 / w[1], 1 / w[2]);
        }
        double z_at(double px, double py) const { // z / w
            return held(of(0, px, py) * z[0] + of(1, px, py) * z[1] + of(2, px, py) * z[2], z[0] / w[0], z[1] / w[1], z[2] / w[2]);
        }
        // Seen from the side, it runs away.
        double held(double v, double a, double b, double c) const {
            if (!seen) return v;
            const double least = std::min({a, b, c}), most = std::max({a, b, c});
            return std::clamp(v, least - std::min(most - least, std::fabs(least) / 2), 2 * most - least);
        }
    };
    struct Projection {
        Rows rows;
        uint32_t target;
        double back[4][4];
        bool ok;
    };
    struct Draw {
        uint32_t index, projection, first_corner, first_face;
        uint64_t key;
        bool cut;
    };
    struct Face {
        uint32_t point[3];   // in points_ (before join(): of the draw's corners)
        uint32_t edge[3];    // corner k to k + 1, in edges_
        uint32_t projection = 0;
        Vec normal;          // of its plane, unit
        double angle[3];     // at each corner
        Vec at[3];           // the normal of the surface at each corner, for this face
        bool nothing = false; // it has a corner twice, as the game joins two strips: its pieces are nothing too
    };
    struct Edge {
        uint32_t a = 0, b = 0; // points, a < b
        Vec near_a, near_b;    // the control points of the curve
        int sides = 0;         // the triangles that have it
        uint32_t face[2] = {}; // the first of them, and if it is `shared` the one that goes on with the surface
        uint32_t far = 0;      // the third point of the first
        bool forward = false;  // the first goes from a to b
        bool shared = false;
        uint32_t projection = 0;
        bool curved = false;
        bool whole = false;    // a triangle that is not cut has it
    };

    std::vector<Projection> projections_;
    std::vector<Draw> draws_; // and one after the last
    std::vector<Vec> place_;  // the corners as they came
    std::vector<Vec> points_;
    std::vector<Face> faces_;
    std::vector<Edge> edges_;
    std::vector<uint32_t> first_around_, around_; // the faces at each point: 3 * face + corner
    std::unordered_map<uint64_t, uint64_t> seen_; // by a draw's key: the last list it was cut in for its own curves
    uint64_t lists_ = 0;
    size_t next_ = 0;
    double half_[2] = {200, 120};

    static bool flat(const Face &t) { return dot(t.normal, t.normal) < 0.5; } // no area

    Plane seen_flat(const Face &t, const Rows &rows) const {
        Plane to;
        Vec c[3]; // clip x, y, w
        for (int k = 0; k < 3; k++) {
            const Vec &at = points_[t.point[k]];
            const auto row = [&](size_t r) { return at.x * rows[r][0] + at.y * rows[r][1] + at.z * rows[r][2] + rows[r][3]; };
            c[k] = {row(0), row(1), row(3)}, to.z[k] = row(2), to.w[k] = c[k].z;
        }
        to.seen = c[0].z > 0 && c[1].z > 0 && c[2].z > 0;
        to.facing = dot(c[0], cross(c[1], c[2]));
        if (to.facing == 0) return to;
        for (int k = 0; k < 3; k++) {
            const Vec v = cross(c[(k + 1) % 3], c[(k + 2) % 3]) * (1 / to.facing);
            to.part[k][0] = v.x, to.part[k][1] = v.y, to.part[k][2] = v.z;
        }
        return to;
    }

    // The corners at the same place are one point.
    void join() {
        // The mean side of the triangles of each projection: they are of one size, or the small ones would be joined.
        std::vector<uint32_t> point(place_.size());
        for (uint32_t p = 0; p < projections_.size(); p++) {
            std::vector<double> sides;
            for (size_t d = 0; d + 1 < draws_.size(); d++) {
                if (draws_[d].projection != p) continue;
                double side = 0;
                const uint32_t from = draws_[d].first_face, to = draws_[d + 1].first_face;
                for (uint32_t i = from; i < to; i++)
                    side += length(place_[draws_[d].first_corner + faces_[i].point[0]] - place_[draws_[d].first_corner + faces_[i].point[1]]);
                if (to > from) sides.push_back(side / (to - from));
            }
            if (sides.empty()) continue;
            std::nth_element(sides.begin(), sides.begin() + std::ptrdiff_t(sides.size() / 4), sides.end()); // a small one's
            const double reach = std::max(sides[sides.size() / 4] * kJoin, 1e-7);
            std::unordered_map<uint64_t, uint32_t> last; // by cell: its last point, then the one before it...
            std::vector<uint32_t> before;
            const uint32_t base = uint32_t(points_.size());
            for (size_t d = 0; d + 1 < draws_.size(); d++) {
                if (draws_[d].projection != p) continue;
                for (uint32_t i = draws_[d].first_corner; i < draws_[d + 1].first_corner; i++) {
                    const Vec &at = place_[i];
                    const double in[3] = {at.x / (reach * 4), at.y / (reach * 4), at.z / (reach * 4)};
                    int64_t cell[3], other[3];
                    for (int k = 0; k < 3; k++) {
                        const double whole = std::floor(std::clamp(in[k], -1e15, 1e15));
                        cell[k] = int64_t(whole), other[k] = cell[k] + (in[k] - whole < 0.5 ? -1 : 1);
                    }
                    const auto key = [](int64_t x, int64_t y, int64_t z) {
                        return (uint64_t(x) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(y) * 0xC2B2AE3D27D4EB4Full) ^ (uint64_t(z) * 0x165667B19E3779F9ull);
                    };
                    uint32_t found = ~0u;
                    for (int n = 0; n < 8 && found == ~0u; n++) {
                        const auto it = last.find(key(n & 1 ? other[0] : cell[0], n & 2 ? other[1] : cell[1], n & 4 ? other[2] : cell[2]));
                        for (uint32_t q = it == last.end() ? ~0u : it->second; q != ~0u; q = before[q - base])
                            if (length(points_[q] - at) <= reach) {
                                found = q;
                                break;
                            }
                    }
                    if (found == ~0u) {
                        found = uint32_t(points_.size());
                        points_.push_back(at);
                        const auto [it, fresh] = last.try_emplace(key(cell[0], cell[1], cell[2]), found);
                        before.push_back(fresh ? ~0u : it->second);
                        it->second = found;
                    }
                    point[i] = found;
                }
            }
        }
        for (size_t d = 0; d + 1 < draws_.size(); d++) {
            for (uint32_t i = draws_[d].first_face; i < draws_[d + 1].first_face; i++) {
                Face &t = faces_[i];
                t.projection = draws_[d].projection;
                // The very same place: two corners that are only near each other leave a thin triangle, to be painted.
                const auto twice = [&](int k, int l) {
                    const Vec &u = place_[draws_[d].first_corner + t.point[k]], &v = place_[draws_[d].first_corner + t.point[l]];
                    return u.x == v.x && u.y == v.y && u.z == v.z;
                };
                t.nothing = twice(0, 1) || twice(1, 2) || twice(2, 0);
                for (uint32_t &q : t.point) q = point[draws_[d].first_corner + q];
                const Vec p0 = points_[t.point[0]], p1 = points_[t.point[1]], p2 = points_[t.point[2]];
                t.normal = unit(cross(p1 - p0, p2 - p0));
                for (size_t k = 0; k < 3; k++) {
                    const Vec here = points_[t.point[k]];
                    const Vec u = unit(points_[t.point[(k + 1) % 3]] - here), v = unit(points_[t.point[(k + 2) % 3]] - here);
                    t.angle[k] = std::acos(std::clamp(dot(u, v), -1.0, 1.0));
                }
            }
        }
    }

    // The normal at each corner of a face: of the faces around that point that it reaches without a sharp side, each
    // counting for its angle there.
    void find_normals() {
        first_around_.assign(points_.size() + 1, 0);
        for (const Face &t : faces_)
            for (uint32_t q : t.point) first_around_[q + 1]++;
        for (size_t i = 1; i < first_around_.size(); i++) first_around_[i] += first_around_[i - 1];
        around_.resize(faces_.size() * 3);
        std::vector<uint32_t> at(first_around_.begin(), first_around_.end() - 1);
        for (uint32_t i = 0; i < faces_.size(); i++)
            for (uint32_t k = 0; k < 3; k++) around_[at[faces_[i].point[k]]++] = 3 * i + k;
        const double limit = std::cos(kCrease * 3.14159265358979323846 / 180);
        for (Face &t : faces_) {
            for (int k = 0; k < 3; k++) {
                if (first_around_[t.point[k] + 1] - first_around_[t.point[k]] > kMost) { // no model: things thrown to one place
                    t.at[k] = t.normal;
                    continue;
                }
                Vec sum;
                for (uint32_t n = first_around_[t.point[k]]; n < first_around_[t.point[k] + 1]; n++) {
                    const Face &o = faces_[around_[n] / 3];
                    if (flat(o) || (!flat(t) && dot(o.normal, t.normal) < limit)) continue;
                    sum = sum + o.normal * o.angle[around_[n] % 3];
                }
                t.at[k] = unit(sum);
            }
        }
    }

    // The control point of the curve from p to q, near p, where the surface has the normal n.
    static Vec control(const Vec &p, const Vec &q, const Vec &n) {
        const Vec way = q - p;
        const double most = length(way) * 0.5; // a normal far from the side's: not a surface to follow
        return (p * 2 + q - n * std::clamp(dot(way, n), -most, most)) * (1.0 / 3);
    }

    void curve_edges() {
        std::unordered_map<uint64_t, uint32_t> found;
        found.reserve(faces_.size() * 2);
        for (Face &t : faces_) {
            for (int k = 0; k < 3; k++) {
                const int j = (k + 1) % 3;
                const uint32_t p = t.point[k], q = t.point[j];
                const auto [it, fresh] = found.try_emplace(uint64_t(std::min(p, q)) << 32 | std::max(p, q), uint32_t(edges_.size()));
                if (fresh) {
                    Edge &e = edges_.emplace_back();
                    e.a = std::min(p, q), e.b = std::max(p, q), e.projection = t.projection;
                }
                t.edge[k] = it->second;
                if (flat(t)) continue;
                Edge &e = edges_[it->second];
                const Vec from_p = control(points_[p], points_[q], t.at[k]), from_q = control(points_[q], points_[p], t.at[j]);
                e.near_a = e.near_a + (p < q ? from_p : from_q);
                e.near_b = e.near_b + (p < q ? from_q : from_p);
                // The one across goes along the side the other way. The same triangle again (a light laid over it), or its back,
                // is none.
                const uint32_t me = uint32_t(&t - faces_.data()), far = t.point[(k + 2) % 3];
                if (e.sides++ == 0) e.face[0] = me, e.far = far, e.forward = p < q;
                else if (!e.shared && far != e.far && (p < q) != e.forward) e.face[1] = me, e.shared = true;
            }
        }
        for (Edge &e : edges_) {
            const Vec a = points_[e.a], b = points_[e.b], third_a = (a * 2 + b) * (1.0 / 3), third_b = (b * 2 + a) * (1.0 / 3);
            if (e.sides) {
                e.near_a = e.near_a * (1.0 / e.sides), e.near_b = e.near_b * (1.0 / e.sides);
                const double bend = std::max(length(e.near_a - third_a), length(e.near_b - third_b));
                e.curved = bend > length(b - a) * 0.004 && pixels(e, bend) > kSeen;
            }
            if (!e.curved) e.near_a = third_a, e.near_b = third_b;
        }
    }

    // How many pixels a length at the nearer end of an edge makes, at most.
    double pixels(const Edge &e, double size) const {
        const Rows &m = projections_[e.projection].rows;
        const auto w = [&](const Vec &p) { return p.x * m[3][0] + p.y * m[3][1] + p.z * m[3][2] + m[3][3]; };
        const double near = std::min(w(points_[e.a]), w(points_[e.b]));
        const double zoom = std::max(length({m[0][0], m[0][1], m[0][2]}) * half_[0], length({m[1][0], m[1][1], m[1][2]}) * half_[1]);
        return near > 0 ? size * zoom / near : 1e9;
    }

    Vec on_edge(const Edge &e, int step) const { // step / kCut of the way from a to b
        const double t = double(step) / kCut, s = 1 - t;
        return points_[e.a] * (s * s * s) + e.near_a * (3 * s * s * t) + e.near_b * (3 * s * t * t) + points_[e.b] * (t * t * t);
    }
};

} // namespace pica::round_models
