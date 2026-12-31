// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "redraw.h"

#include <array>
#include <cstddef>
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

uint32_t word(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

// The picture with its last pixels repeated twice around it: no neighbour to clamp. A transparent pixel is all zeros.
struct Picture {
    static constexpr int kAround = 2;
    std::vector<uint8_t> bytes;
    int w, h;
    size_t line; // bytes from a row to the next

    Picture(const uint8_t *rgba, int width, int height) : w(width), h(height), line(size_t(width + 2 * kAround) * 4) {
        bytes.resize(line * size_t(height + 2 * kAround));
        for (int y = 0; y < h; y++) {
            uint8_t *to = &bytes[size_t(y + kAround) * line];
            const uint8_t *from = rgba + size_t(y) * size_t(w) * 4;
            std::memcpy(to + 4 * kAround, from, size_t(w) * 4);
            for (int x = kAround; x < w + kAround; x++)
                if (!to[4 * x + 3]) std::memset(to + 4 * x, 0, 4);
            for (int k = 0; k < kAround; k++) {
                std::memcpy(to + 4 * k, to + 4 * kAround, 4);
                std::memcpy(to + 4 * (w + kAround + k), to + 4 * (w + kAround - 1), 4);
            }
        }
        for (int k = 0; k < kAround; k++) {
            std::memcpy(&bytes[size_t(k) * line], &bytes[kAround * line], line);
            std::memcpy(&bytes[size_t(h + kAround + k) * line], &bytes[size_t(h + kAround - 1) * line], line);
        }
    }
    const uint8_t *row(int y) const { return &bytes[size_t(y + kAround) * line + 4 * kAround]; }
};
Pixel pixel(const uint8_t *p) { return {p[0], p[1], p[2], p[3]}; }

// The corner of the pixel `here` towards (dx, dy), in bytes: what cuts it, and whether the colour beside it (or the one above
// or below) comes in.
Cut corner(const uint8_t *here, ptrdiff_t dx, ptrdiff_t dy, bool &beside) {
    const auto at = [&](int i, int j) { return pixel(here + i * dx + j * dy); };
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
uint32_t edge(const Picture &pic, const uint8_t *here, uint32_t original) {
    const ptrdiff_t down = ptrdiff_t(pic.line);
    for (const ptrdiff_t near : {-down, ptrdiff_t(-4), ptrdiff_t(4), down, -down - 4, -down + 4, down - 4, down + 4})
        if (here[near + 3]) {
            uint8_t out[4] = {here[near], here[near + 1], here[near + 2], 0};
            return word(out);
        }
    return original;
}

// `in` over a part of `out`. A transparent side gives no colour of its own.
void mix(uint8_t *out, const Pixel &in, int part) {
    if (out[3] == 255 && in.a == 255) { // the usual case: the same sum, divided by what the compiler knows
        const auto both = [&](int was, int now) { return uint8_t(uint32_t(was * 255 * (256 - part) + now * 255 * part + 32640) / 65280u); };
        out[0] = both(out[0], in.r), out[1] = both(out[1], in.g), out[2] = both(out[2], in.b);
        return;
    }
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
    const Picture pic(rgba, int(width), int(height));
    const Cover &cover = kCover[scale - 2];
    const size_t n = size_t(scale), line = width * n * 4;
    const ptrdiff_t down = ptrdiff_t(pic.line);
    std::vector<uint8_t> out, rows(line * n); // the rows of one row of the picture: they stay in the cache
    out.reserve(rows.size() * height);
    for (int y = 0; y < pic.h; y++) {
        const uint8_t *from = pic.row(y), *original = rgba + size_t(y) * width * 4;
        uint8_t *to = rows.data();
        for (int x = 0; x < pic.w; x++) {
            const uint32_t me = from[4 * x + 3] ? word(from + 4 * x) : edge(pic, from + 4 * x, word(original + 4 * x));
            for (size_t k = 0; k < n; k++, to += 4) std::memcpy(to, &me, 4);
        }
        for (size_t k = 1; k < n; k++) std::memcpy(&rows[k * line], rows.data(), line);
        for (int x = 0; x < pic.w; x++) {
            // an outline has another colour on both sides of a corner: most pixels of a flat picture stop here
            const uint8_t *here = from + 4 * x;
            const uint32_t me = word(here);
            const bool left = word(here - 4) != me, right = word(here + 4) != me;
            if (!left && !right) continue;
            const bool above = word(here - down) != me, below = word(here + down) != me;
            for (int k = 0; k < 4; k++) {
                const bool back = k & 1, up = k & 2;
                if (!(back ? left : right) || !(up ? above : below)) continue;
                const ptrdiff_t dx = back ? -4 : 4, dy = up ? -down : down;
                bool beside = false;
                const Cut cut = corner(here, dx, dy, beside);
                if (cut == kNone) continue;
                const Pixel in = pixel(here + (beside ? dx : dy));
                for (int j = 0; j < scale; j++)
                    for (int i = 0; i < scale; i++) {
                        const int part = cover[size_t(cut)][size_t(j * scale + i)];
                        if (!part) continue;
                        const int ox = x * scale + (back ? scale - 1 - i : i), oy = up ? scale - 1 - j : j;
                        mix(&rows[size_t(oy) * line + size_t(ox) * 4], in, part);
                    }
            }
        }
        out.insert(out.end(), rows.begin(), rows.end());
    }
    return out;
}

} // namespace redraw
