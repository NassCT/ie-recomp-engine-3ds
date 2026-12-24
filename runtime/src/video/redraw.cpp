// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "redraw.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

namespace redraw {
namespace {

enum Cut { kNone, kSlant, kFlat, kSteep, kBoth, kCuts };

// How much of each enlarged pixel a cut of the bottom right corner covers, out of 256. The other corners are its mirrors.
constexpr int kLargest = 8;
using Cover = std::array<std::array<uint16_t, kLargest * kLargest>, kCuts>;
Cover cover_of(int scale) {
    Cover out{};
    constexpr int kFine = 16; // measures inside an enlarged pixel, each way
    const float side = float(scale * kFine);
    for (int cut = kSlant; cut < kCuts; cut++)
        for (int y = 0; y < scale; y++)
            for (int x = 0; x < scale; x++) {
                int in = 0;
                for (int j = 0; j < kFine; j++)
                    for (int i = 0; i < kFine; i++) {
                        const float fx = (float(x * kFine + i) + 0.5f) / side, fy = (float(y * kFine + j) + 0.5f) / side;
                        const bool flat = fy + fx / 2 > 1, steep = fx + fy / 2 > 1;
                        in += cut == kSlant ? fx + fy > 1.5f : cut == kFlat ? flat : cut == kSteep ? steep : flat || steep;
                    }
                out[size_t(cut)][size_t(y * scale + x)] = uint16_t(in);
            }
    return out;
}
const Cover kCover[kLargest - 1] = {cover_of(2), cover_of(3), cover_of(4), cover_of(5), cover_of(6), cover_of(7), cover_of(8)};

struct Pixel {
    int r, g, b, a;
};

// How different two colours look; transparent ones are all the same.
int apart(const Pixel &p, const Pixel &q) {
    if (!p.a && !q.a) return 0;
    if (!p.a || !q.a) return 768;
    const int r = p.r - q.r, g = p.g - q.g, b = p.b - q.b;
    const int y = 77 * r + 150 * g + 29 * b, u = 128 * b - 43 * r - 85 * g, v = 128 * r - 107 * g - 21 * b;
    return (3 * std::abs(y) + std::abs(u) + std::abs(v)) / 256 + std::abs(p.a - q.a);
}
constexpr int kSame = 40;
bool same(const Pixel &p, const Pixel &q) { return apart(p, q) < kSame; }

struct Picture {
    const uint8_t *rgba;
    int w, h;
    Pixel at(int x, int y) const {
        const uint8_t *p = rgba + (size_t(std::clamp(y, 0, h - 1)) * size_t(w) + size_t(std::clamp(x, 0, w - 1))) * 4;
        return p[3] ? Pixel{p[0], p[1], p[2], p[3]} : Pixel{0, 0, 0, 0};
    }
};

// The corner of the pixel at (x, y) towards (dx, dy): what cuts it, and whether the colour beside it (or the one above
// or below) comes in.
Cut corner(const Picture &pic, int x, int y, int dx, int dy, bool &beside) {
    const auto at = [&](int i, int j) { return pic.at(x + i * dx, y + j * dy); };
    const Pixel e = at(0, 0), f = at(1, 0), h = at(0, 1);
    if (same(e, f) || same(e, h)) return kNone;
    // Part of a slanted line only if it goes on, one step further on a side: the corner of a frame, the end of a stroke and
    // the dot of an i are square, and a picture may be stretched.
    const Pixel c = at(1, -1), g = at(-1, 1);
    if (!same(e, g) && !same(e, c)) return kNone;
    const Pixel i = at(1, 1), b = at(0, -1), d = at(-1, 0);
    const Pixel f4 = at(2, 0), h5 = at(0, 2), i4 = at(2, 1), i5 = at(1, 2);
    const int along = apart(e, c) + apart(e, g) + apart(i, f4) + apart(i, h5) + 4 * apart(h, f);
    const int across = apart(h, d) + apart(h, i5) + apart(f, i4) + apart(f, b) + 4 * apart(e, i);
    if (along >= across) return kNone;
    beside = apart(e, f) <= apart(e, h);
    const int fg = apart(f, g), hc = apart(h, c);
    const bool flat = 2 * fg <= hc && !same(e, g) && !same(d, g), steep = 2 * hc <= fg && !same(e, c) && !same(b, c);
    return flat && steep ? kBoth : flat ? kFlat : steep ? kSteep : kSlant;
}

// A transparent pixel takes the colour of a visible one beside it: a linear filter mixes the hidden colours in.
std::vector<uint8_t> with_edges(const Picture &pic) {
    std::vector<uint8_t> out(pic.rgba, pic.rgba + size_t(pic.w) * size_t(pic.h) * 4);
    for (int y = 0; y < pic.h; y++)
        for (int x = 0; x < pic.w; x++) {
            uint8_t *to = &out[(size_t(y) * size_t(pic.w) + size_t(x)) * 4];
            if (to[3]) continue;
            static constexpr int kNear[8][2] = {{0, -1}, {-1, 0}, {1, 0}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
            for (const auto &n : kNear) {
                const Pixel p = pic.at(x + n[0], y + n[1]);
                if (!p.a) continue;
                to[0] = uint8_t(p.r), to[1] = uint8_t(p.g), to[2] = uint8_t(p.b);
                break;
            }
        }
    return out;
}

// `in` over a part of `out`. A transparent side gives no colour of its own.
void mix(uint8_t *out, const Pixel &in, int part) {
    const int a = out[3] * (256 - part), b = in.a * part, all = a + b;
    if (all) {
        out[0] = uint8_t((out[0] * a + in.r * b + all / 2) / all);
        out[1] = uint8_t((out[1] * a + in.g * b + all / 2) / all);
        out[2] = uint8_t((out[2] * a + in.b * b + all / 2) / all);
    }
    out[3] = uint8_t((all + 128) / 256);
}

} // namespace

int scale_for(uint32_t width, uint32_t height) {
    const uint64_t pixels = uint64_t(width) * height;
    return width < 4 || height < 4 || pixels > 512 * 512 ? 1 : pixels > 256 * 256 ? 2 : pixels > 128 * 128 ? 6 : 8;
}

std::vector<uint8_t> enlarge(const uint8_t *rgba, uint32_t width, uint32_t height, int scale) {
    const std::vector<uint8_t> edges = with_edges({rgba, int(width), int(height)});
    rgba = edges.data();
    const Picture pic{rgba, int(width), int(height)};
    const Cover &cover = kCover[scale - 2];
    const size_t line = size_t(width) * size_t(scale) * 4;
    std::vector<uint8_t> out(line * height * size_t(scale));
    for (int y = 0; y < pic.h; y++) {
        uint8_t *row = &out[size_t(y) * size_t(scale) * line];
        const uint8_t *from = rgba + size_t(y) * width * 4;
        for (int x = 0; x < pic.w; x++)
            for (int k = 0; k < scale; k++) std::memcpy(row + (size_t(x) * size_t(scale) + size_t(k)) * 4, from + size_t(x) * 4, 4);
        for (int k = 1; k < scale; k++) std::memcpy(row + size_t(k) * line, row, line);
        for (int x = 0; x < pic.w; x++) {
            uint32_t me, near;
            std::memcpy(&me, from + size_t(x) * 4, 4);
            // an outline has another colour on both sides of a corner: most pixels of a flat picture stop here
            const auto differs = [&](int i, int j) {
                const int nx = x + i, ny = y + j;
                if (nx < 0 || ny < 0 || nx >= pic.w || ny >= pic.h) return false;
                std::memcpy(&near, rgba + (size_t(ny) * width + size_t(nx)) * 4, 4);
                return near != me;
            };
            const bool left = differs(-1, 0), right = differs(1, 0), up = differs(0, -1), down = differs(0, 1);
            if (!((left || right) && (up || down))) continue;
            for (int k = 0; k < 4; k++) {
                const int dx = k & 1 ? -1 : 1, dy = k & 2 ? -1 : 1;
                if (!(dx < 0 ? left : right) || !(dy < 0 ? up : down)) continue;
                bool beside = false;
                const Cut cut = corner(pic, x, y, dx, dy, beside);
                if (cut == kNone) continue;
                const Pixel in = beside ? pic.at(x + dx, y) : pic.at(x, y + dy);
                for (int j = 0; j < scale; j++)
                    for (int i = 0; i < scale; i++) {
                        const int part = cover[size_t(cut)][size_t(j * scale + i)];
                        if (!part) continue;
                        const int ox = x * scale + (dx < 0 ? scale - 1 - i : i), oy = dy < 0 ? scale - 1 - j : j;
                        mix(row + size_t(oy) * line + size_t(ox) * 4, in, part);
                    }
            }
        }
    }
    return out;
}

} // namespace redraw
