// The outlines of the DS's flat pictures (outlines.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "outlines.h"

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>

namespace game::outlines {
namespace {

// A colour's brightness and tints, for the distance the eye sees (YUV, weighted 48:7:6).
struct Seen {
    int16_t y, u, v;
};
const Seen *seen_table() {
    static const std::unique_ptr<Seen[]> table = [] {
        std::unique_ptr<Seen[]> t(new Seen[0x8000]);
        for (int c = 0; c < 0x8000; c++) {
            const int r = (c & 31) * 255 / 31, g = (c >> 5 & 31) * 255 / 31, b = (c >> 10) * 255 / 31;
            t[c] = {int16_t((299 * r + 587 * g + 114 * b) / 1000), int16_t((-169 * r - 331 * g + 500 * b) / 1000),
                    int16_t((500 * r - 419 * g - 81 * b) / 1000)};
        }
        return t;
    }();
    return table.get();
}
const Seen *const g_seen = seen_table();

// Nothing and something are as far as two colours can be.
constexpr int kFar = 48 * 255 + 7 * 128 + 6 * 128;

inline int far_apart(uint16_t a, uint16_t b) {
    if (a == b) return 0;
    if (!a || !b) return kFar;
    const Seen &p = g_seen[a & 0x7FFF], &q = g_seen[b & 0x7FFF];
    return 48 * std::abs(p.y - q.y) + 7 * std::abs(p.u - q.u) + 6 * std::abs(p.v - q.v);
}

// The cut of the corner of `p` towards (dx, dy). In a square turned so that the corner is at its bottom right:
//        b  c
//     d  e  f  f2
//     g  h  i  i2
//     g2 h2 i3
inline uint32_t find_cut(uint16_t e, uint16_t f, uint16_t h, uint16_t i, uint16_t b, uint16_t c, uint16_t d, uint16_t g, uint16_t f2, uint16_t i2,
                         uint16_t h2, uint16_t i3, uint16_t g2) {
    // The two diagonals: along f-h (the outline cuts the corner of e) or along e-i.
    const int along = far_apart(e, c) + far_apart(e, g) + far_apart(i, h2) + far_apart(i, f2) + 4 * far_apart(h, f);
    const int across = far_apart(h, d) + far_apart(h, i3) + far_apart(f, i2) + far_apart(f, b) + 4 * far_apart(e, i);
    if (along >= across) return 0;
    // The square corners of a frame, and the end of a thin line, stay square.
    if (!((f != b && f != c) || (h != d && h != g) || (e == i && ((f != f2 && f != i2) || (h != h2 && h != i3))) || e == g || e == c)) return 0;
    // Where thin strokes meet (the bar of a t, the foot of an I): filled in, the meeting would be a blob.
    if (f == i && h == i && f2 != i && h2 != i && (i2 == i || i3 == i)) return 0;
    // And the ends of a bar or a foot that is one pixel out of its stem.
    if (d == e && g == e && g2 == e && f == h && h == i && i == b && b == c && h2 == h) return 0;
    const int flat = far_apart(f, g), steep = far_apart(h, c);
    const bool is_flat = flat * 2 <= steep && e != g && d != g, is_steep = flat >= steep * 2 && e != c && b != c;
    const uint32_t cut = is_flat && is_steep ? kBoth : is_flat ? kFlat : is_steep ? kSteep : kSlant;
    return cut | (far_apart(e, f) <= far_apart(e, h) ? 0u : 8u);
}

// Cover tables of a scale: 5 cuts, 4 corners.
struct Covers {
    std::once_flag made;
    std::vector<uint16_t> at;
};
Covers g_covers[kMaxScale + 1];

// Whether the point (x, y) of the pixel (0..1, the corner at (1, 1)) is past the line.
bool past(uint32_t cut, float x, float y) {
    const bool flat = y + 0.5f * x > 1.0f, steep = x + 0.5f * y > 1.0f;
    switch (cut) {
        case kSlant: return x + y > 1.5f;
        case kFlat: return flat;
        case kSteep: return steep;
        case kBoth: return flat || steep;
        default: return false;
    }
}

} // namespace

Corners find_corners(const uint16_t *p, int x, int y, int w, int h) {
    const uint16_t e = *p;
    // The common case: no corner has both sides of another colour.
    const uint16_t left = x > 0 ? p[-1] : e, right = x + 1 < w ? p[1] : e;
    const uint16_t up = y > 0 ? p[-w] : e, down = y + 1 < h ? p[w] : e;
    if ((left == e && right == e) || (up == e && down == e)) return 0;
    auto at = [&](int dx, int dy) { // the border repeats outwards
        const int cx = std::clamp(x + dx, 0, w - 1) - x, cy = std::clamp(y + dy, 0, h - 1) - y;
        return p[cy * w + cx];
    };
    Corners out = 0;
    for (int corner = 0; corner < 4; corner++) {
        const int sx = side_x(corner), sy = side_y(corner);
        const uint16_t f = sx > 0 ? right : left, v = sy > 0 ? down : up;
        if (f == e || v == e) continue;
        const uint32_t cut = find_cut(e, f, v, at(sx, sy), at(0, -sy), at(sx, -sy), at(-sx, 0), at(-sx, sy), at(2 * sx, 0), at(2 * sx, sy),
                                      at(0, 2 * sy), at(sx, 2 * sy), at(-sx, 2 * sy));
        out = Corners(out | cut << (4 * corner));
    }
    return out;
}

const uint16_t *cover(int scale, uint32_t cut, int corner) {
    Covers &c = g_covers[scale];
    std::call_once(c.made, [&] {
        constexpr int kSamples = 16;
        c.at.resize(size_t(5 * 4 * scale * scale));
        for (uint32_t k = 0; k < 5; k++)
            for (int q = 0; q < 4; q++)
                for (int i = 0; i < scale * scale; i++) {
                    int hits = 0;
                    for (int s = 0; s < kSamples * kSamples; s++) {
                        float x = (float(i % scale) + (float(s % kSamples) + 0.5f) / kSamples) / float(scale);
                        float y = (float(i / scale) + (float(s / kSamples) + 0.5f) / kSamples) / float(scale);
                        if (side_x(q) < 0) x = 1.0f - x;
                        if (side_y(q) < 0) y = 1.0f - y;
                        hits += past(k, x, y);
                    }
                    c.at[(k * 4 + uint32_t(q)) * size_t(scale * scale) + size_t(i)] = uint16_t(hits * 256 / (kSamples * kSamples));
                }
    });
    return c.at.data() + (cut * 4 + uint32_t(corner)) * size_t(scale * scale);
}

} // namespace game::outlines
