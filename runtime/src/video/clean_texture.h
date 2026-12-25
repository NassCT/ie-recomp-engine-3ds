// Cleaner textures for the 3D (experiment, off: NTR_CLEAN_TEXTURES=1; docs/SMOOTH-3D.md).
// The DS engine's file (clean_texture.h of ie-recomp-engine, MIT), as it is there.
//
// The textures of the scenery and of the models are 32 to 128 pixels wide. This draws one again kZoom times larger, in
// four steps:
//
//   1. it is enlarged along its lines: each new pixel is a mean of the old ones around it, long in the direction the
//      picture runs there and short across it, so that a slanted line is a line and no staircase;
//   2. each pixel takes the mean color of the calmest of the areas around it (Kuwahara): the speckles of the 16-color
//      pictures go, the sides stay;
//   3. what these steps took from the game's picture is given back: a shoe's holes, a lock of hair, the light of an eye;
//   4. a side between two colors, which the enlarging made soft, is made sharp again.
//
// Transparent pixels never lend their color. Made from the player's cartridge when a texture is first seen, never stored.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ntr::clean {

constexpr int kZoomShift = 2;
constexpr int kZoom = 1 << kZoomShift;

struct Pixel {
    float r = 0, g = 0, b = 0, a = 0;  // 0 to 31
};

// How a texture goes on past its sides: as the game repeats it.
struct Wrap {
    bool repeat_s = false, repeat_t = false, flip_s = false, flip_t = false;
};

inline int wrapped(int v, int size, bool repeat, bool flip) {
    if (!repeat) return std::clamp(v, 0, size - 1);
    const int turn = v >= 0 ? v / size : -((size - 1 - v) / size);
    const int at = v - turn * size;
    return flip && (turn & 1) ? size - 1 - at : at;
}

struct Picture {
    int w = 0, h = 0;
    std::vector<Pixel> px;
    Picture(int width, int height) : w(width), h(height), px(size_t(width) * size_t(height)) {}
    Pixel& at(int x, int y) { return px[size_t(y) * size_t(w) + size_t(x)]; }
    const Pixel& at(int x, int y) const { return px[size_t(y) * size_t(w) + size_t(x)]; }
};

// Which way the picture runs at each of its pixels (the structure tensor, smoothed): the direction across the lines,
// and how much it is a line there (0: none, 1: a straight side).
struct Flow {
    float x = 1, y = 0, line = 0;
};

inline std::vector<Flow> flow_of(const Picture& in, const Wrap& wrap) {
    const auto px = [&](int x, int y) -> const Pixel& {
        return in.at(wrapped(x, in.w, wrap.repeat_s, wrap.flip_s), wrapped(y, in.h, wrap.repeat_t, wrap.flip_t));
    };
    std::vector<std::array<float, 3>> tensor(in.px.size());
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            // Sobel, on the three colors and on what is drawn at all.
            const auto side = [&](auto part) {
                float v[3][3];
                for (int j = 0; j < 3; j++)
                    for (int i = 0; i < 3; i++) v[j][i] = part(px(x + i - 1, y + j - 1));
                const float gx = v[0][2] + 2 * v[1][2] + v[2][2] - v[0][0] - 2 * v[1][0] - v[2][0];
                const float gy = v[2][0] + 2 * v[2][1] + v[2][2] - v[0][0] - 2 * v[0][1] - v[0][2];
                return std::array<float, 3>{gx * gx, gx * gy, gy * gy};
            };
            auto& t = tensor[size_t(y) * size_t(in.w) + size_t(x)];
            t = {};
            const std::array<float, 3> parts[4] = {side([](const Pixel& p) { return p.a > 0 ? p.r : 0; }), side([](const Pixel& p) { return p.a > 0 ? p.g : 0; }),
                                                   side([](const Pixel& p) { return p.a > 0 ? p.b : 0; }), side([](const Pixel& p) { return p.a; })};
            for (const auto& p : parts)
                for (int k = 0; k < 3; k++) t[size_t(k)] += p[size_t(k)];
        }
    }
    std::vector<Flow> out(in.px.size());
    float near[5][5];
    for (int j = 0; j < 5; j++)
        for (int i = 0; i < 5; i++) near[j][i] = std::exp(-float((i - 2) * (i - 2) + (j - 2) * (j - 2)) / 2.2f);
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            float e = 0, f = 0, g = 0;
            for (int j = -2; j <= 2; j++) {
                for (int i = -2; i <= 2; i++) {
                    const float k = near[j + 2][i + 2];
                    const auto& t = tensor[size_t(wrapped(y + j, in.h, wrap.repeat_t, wrap.flip_t)) * size_t(in.w) +
                                           size_t(wrapped(x + i, in.w, wrap.repeat_s, wrap.flip_s))];
                    e += t[0] * k, f += t[1] * k, g += t[2] * k;
                }
            }
            const float root = std::sqrt((e - g) * (e - g) + 4 * f * f), most = (e + g + root) / 2, least = (e + g - root) / 2;
            Flow& w = out[size_t(y) * size_t(in.w) + size_t(x)];
            const float angle = 0.5f * std::atan2(2 * f, e - g);
            w.x = std::cos(angle), w.y = std::sin(angle);
            w.line = most > 1 ? (most - least) / (most + least) : 0;
        }
    }
    return out;
}

// `in` with kEdge more pixels on each side, as the texture goes on there.
constexpr int kEdge = 3;
inline Picture with_edge(const Picture& in, const Wrap& wrap) {
    Picture out(in.w + 2 * kEdge, in.h + 2 * kEdge);
    for (int y = 0; y < out.h; y++) {
        const int from = wrapped(y - kEdge, in.h, wrap.repeat_t, wrap.flip_t);
        for (int x = 0; x < out.w; x++) out.at(x, y) = in.at(wrapped(x - kEdge, in.w, wrap.repeat_s, wrap.flip_s), from);
    }
    return out;
}

// Step 1's weights: of the 6x6 old pixels around each of the kZoom x kZoom new ones that an old one becomes.
constexpr int kTaps = 6;
struct Weights {
    float of[kZoom * kZoom][kTaps * kTaps];
};
inline Weights weights(float x, float y, float across, float along) {
    Weights out;
    for (int n = 0; n < kZoom * kZoom; n++) {
        const float sx = (float(n % kZoom) + 0.5f) / kZoom - 0.5f, sy = (float(n / kZoom) + 0.5f) / kZoom - 0.5f;
        const int bx = int(std::floor(sx)), by = int(std::floor(sy));
        for (int t = 0; t < kTaps * kTaps; t++) {
            const float dx = float(bx + t % kTaps - 2) - sx, dy = float(by + t / kTaps - 2) - sy;
            const float c = (dx * x + dy * y) / across, l = (dy * x - dx * y) / along;
            out.of[n][t] = std::exp(-0.5f * (c * c + l * l));
        }
    }
    return out;
}

constexpr int kWays = 32, kLines = 9;  // the directions and the strengths of a line that have their own weights
inline const Weights& weights_along(const Flow& w) {
    // Never freed: a thread may still be at work when the game closes.
    static const std::vector<Weights>& known = *[] {
        auto* const made = new std::vector<Weights>;
        std::vector<Weights>& v = *made;
        for (int way = 0; way < kWays; way++) {
            for (int line = 0; line < kLines; line++) {
                const float angle = float(way) * 3.14159265f / kWays, k = float(line) / (kLines - 1);
                v.push_back(weights(std::cos(angle), std::sin(angle), 0.50f, 0.50f + 0.75f * k * k));
            }
        }
        return made;
    }();
    const int way = int(std::lround(std::atan2(w.y, w.x) * (kWays / 3.14159265f)) + 2 * kWays) % kWays;
    return known[size_t(way * kLines + std::clamp(int(std::lround(w.line * (kLines - 1))), 0, kLines - 1))];
}

// Step 1.
inline Picture enlarge(const Picture& in, const std::vector<Flow>& flow, const Wrap& wrap) {
    const Picture wide = with_edge(in, wrap);
    // Each old pixel ready to be added: its color and 1, or nothing where it is empty.
    std::vector<std::array<float, 4>> ready(wide.px.size());
    bool full = true;
    for (size_t i = 0; i < ready.size(); i++) {
        const Pixel& p = wide.px[i];
        if (p.a > 0) ready[i] = {p.r, p.g, p.b, 1};
        full = full && p.a == wide.px[0].a;
    }
    Picture out(in.w * kZoom, in.h * kZoom);
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            const Weights& along = weights_along(flow[size_t(y) * size_t(in.w) + size_t(x)]);
            for (int n = 0; n < kZoom * kZoom; n++) {
                // The first old pixel: two before the one at or before the new one's place.
                const int fx = x + kEdge - 2 - (n % kZoom < kZoom / 2), fy = y + kEdge - 2 - (n / kZoom < kZoom / 2);
                float sum[4] = {}, a = 0, all = 0;
                for (int j = 0; j < kTaps; j++) {
                    const size_t row = size_t(fy + j) * size_t(wide.w) + size_t(fx);
                    const float* k = &along.of[n][j * kTaps];
                    for (int i = 0; i < kTaps; i++) {
                        const float* p = ready[row + size_t(i)].data();
                        for (int c = 0; c < 4; c++) sum[c] += k[i] * p[c];
                    }
                    if (full) continue;
                    for (int i = 0; i < kTaps; i++) all += k[i], a += k[i] * wide.px[row + size_t(i)].a;
                }
                if (sum[3] <= 0) continue;
                const float one = 1 / sum[3];
                out.at(x * kZoom + n % kZoom, y * kZoom + n / kZoom) = {sum[0] * one, sum[1] * one, sum[2] * one, full ? wide.px[0].a : a / all};
            }
        }
    }
    return out;
}

// The same without a direction, and closer: what step 3 adds. Empty pixels count for nothing.
inline Picture spread(const Picture& in, const Wrap& wrap) {
    constexpr int kNear = 4;  // old pixels across: beyond, the weights are under 0.001
    static const auto weight = [] {
        std::array<std::array<float, kNear>, kZoom> w;
        for (int n = 0; n < kZoom; n++) {
            const float at = (float(n) + 0.5f) / kZoom - 0.5f;
            for (int t = 0; t < kNear; t++) {
                const float d = std::floor(at) + float(t - 1) - at;
                w[size_t(n)][size_t(t)] = std::exp(-0.5f * d * d / (0.40f * 0.40f));
            }
        }
        return w;
    }();
    const Picture wide = with_edge(in, wrap);
    const auto first = [](int x, int n) { return x + kEdge - 1 - (n < kZoom / 2); };
    std::vector<std::array<float, 4>> rows(size_t(in.w * kZoom) * size_t(wide.h));  // enlarged across only
    for (int y = 0; y < wide.h; y++) {
        for (int x = 0; x < in.w * kZoom; x++) {
            const int n = x % kZoom;
            const Pixel* p = &wide.at(first(x / kZoom, n), y);
            auto& to = rows[size_t(y) * size_t(in.w * kZoom) + size_t(x)];
            for (int t = 0; t < kNear; t++) {
                const float k = p[t].a > 0 ? weight[size_t(n)][size_t(t)] : 0;
                to[0] += k * p[t].r, to[1] += k * p[t].g, to[2] += k * p[t].b, to[3] += k;
            }
        }
    }
    Picture out(in.w * kZoom, in.h * kZoom);
    for (int y = 0; y < out.h; y++) {
        const int n = y % kZoom, from = first(y / kZoom, n);
        for (int x = 0; x < out.w; x++) {
            float sum[4] = {};
            for (int t = 0; t < kNear; t++) {
                const float* p = rows[size_t(from + t) * size_t(out.w) + size_t(x)].data();
                for (int c = 0; c < 4; c++) sum[c] += weight[size_t(n)][size_t(t)] * p[c];
            }
            if (sum[3] > 0) out.at(x, y) = {sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3], 31};
        }
    }
    return out;
}

// Step 2.
inline Picture calm(const Picture& in, const Wrap& wrap) {
    constexpr int kArea = 4;  // new pixels: one of the game's
    static_assert(kArea == 4 && kArea - 1 <= kEdge);
    const Picture wide = with_edge(in, wrap);
    // The sums over the kArea x kArea pixels from each one on: their colors, how many are drawn, and the squares.
    using Sum = std::array<float, 5>;
    std::vector<Sum> sums(wide.px.size());
    for (size_t i = 0; i < sums.size(); i++) {
        const Pixel& p = wide.px[i];
        if (p.a > 0) sums[i] = {p.r, p.g, p.b, 1, p.r * p.r + p.g * p.g + p.b * p.b};
    }
    const size_t line = size_t(wide.w);
    for (const size_t step : {size_t(1), size_t(2), line, 2 * line}) {  // of 2, of 4; then the rows
        for (size_t i = 0; i + step < sums.size(); i++) {
            for (size_t k = 0; k < 5; k++) sums[i][k] += sums[i + step][k];
        }
    }
    Picture out(in.w, in.h);
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            Pixel& o = out.at(x, y);
            o = in.at(x, y);
            if (o.a <= 0) continue;
            float r = 0, g = 0, b = 0, total = 0;
            for (int q = 0; q < 4; q++) {
                const Sum& at = sums[size_t(y + kEdge - (q & 2 ? 0 : kArea - 1)) * line + size_t(x + kEdge - (q & 1 ? 0 : kArea - 1))];
                if (at[3] < 4) continue;
                const float one = 1 / at[3], m[3] = {at[0] * one, at[1] * one, at[2] * one};
                const float spread = std::max(0.0f, at[4] * one - m[0] * m[0] - m[1] * m[1] - m[2] * m[2]);
                const float weight = 1 / (0.05f + spread * spread * spread * spread);  // nearly all to the calmest
                r += m[0] * weight, g += m[1] * weight, b += m[2] * weight, total += weight;
            }
            if (total > 0) o.r = r / total, o.g = g / total, o.b = b / total;
        }
    }
    return out;
}

// Step 4: a pixel between the colors found on both sides of it, across the line, goes most of the way to the nearer.
inline Picture sharpen(const Picture& in, const std::vector<Flow>& flow, int src_w, const Wrap& wrap) {
    Picture out(in.w, in.h);
    constexpr float kStep = float(kZoom) * 0.75f;
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            Pixel& o = out.at(x, y);
            o = in.at(x, y);
            if (o.a <= 0) continue;
            const Flow& w = flow[size_t(y / kZoom) * size_t(src_w) + size_t(x / kZoom)];
            const auto far = [&](float d) {
                return in.at(wrapped(int(std::floor(float(x) + w.x * d + 0.5f)), in.w, wrap.repeat_s, wrap.flip_s),
                             wrapped(int(std::floor(float(y) + w.y * d + 0.5f)), in.h, wrap.repeat_t, wrap.flip_t));
            };
            const Pixel p = far(-kStep), q = far(kStep);
            if (p.a <= 0 || q.a <= 0) continue;
            const float dr = q.r - p.r, dg = q.g - p.g, db = q.b - p.b, size = dr * dr + dg * dg + db * db;
            if (size < 6) continue;  // a shade, not a side
            const float t = std::clamp(((o.r - p.r) * dr + (o.g - p.g) * dg + (o.b - p.b) * db) / size, 0.0f, 1.0f);
            const float hard = std::clamp((t - 0.5f) * 3.0f + 0.5f, 0.0f, 1.0f), much = std::min(1.0f, (size - 6) / 40) * w.line;
            const float move = (hard - t) * much;
            o.r += dr * move, o.g += dg * move, o.b += db * move;
        }
    }
    return out;
}

// The colors around each pixel of the game's picture, itself included.
struct Range {
    float least[3] = {31, 31, 31}, most[3] = {0, 0, 0};
};
inline std::vector<Range> ranges_of(const Picture& in, const Wrap& wrap) {
    std::vector<Range> out(in.px.size());
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            Range& o = out[size_t(y) * size_t(in.w) + size_t(x)];
            for (int n = 0; n < 9; n++) {
                const Pixel& p = in.at(wrapped(x + n % 3 - 1, in.w, wrap.repeat_s, wrap.flip_s), wrapped(y + n / 3 - 1, in.h, wrap.repeat_t, wrap.flip_t));
                if (p.a <= 0) continue;
                const float c[3] = {p.r, p.g, p.b};
                for (int k = 0; k < 3; k++) o.least[k] = std::min(o.least[k], c[k]), o.most[k] = std::max(o.most[k], c[k]);
            }
        }
    }
    return out;
}

// Step 3: what the steps above took from the game's picture, given back: the mean of the new pixels of each old one has to be its
// color, but for kSpeckle. A shoe's holes, a lock of hair, the light of an eye stay.
// No color that the game does not have around: or a white line on the grass would get a dark band on each side.
constexpr float kSpeckle = 0.8f;
inline void give_back(Picture& out, const Picture& in, const std::vector<Range>& range, const Wrap& wrap) {
    Picture lost(in.w, in.h);
    for (int y = 0; y < in.h; y++) {
        for (int x = 0; x < in.w; x++) {
            const Pixel& want = in.at(x, y);
            Pixel& o = lost.at(x, y);
            float r = 0, g = 0, b = 0, n = 0;
            for (int j = 0; j < kZoom; j++) {
                for (int i = 0; i < kZoom; i++) {
                    const Pixel& p = out.at(x * kZoom + i, y * kZoom + j);
                    if (p.a > 0) r += p.r, g += p.g, b += p.b, n++;
                }
            }
            if (want.a <= 0 || n == 0) continue;
            o = {want.r - r / n, want.g - g / n, want.b - b / n, want.a};
            const float much = std::sqrt(o.r * o.r + o.g * o.g + o.b * o.b), keep = much > kSpeckle ? (much - kSpeckle) / much : 0;
            o.r *= keep, o.g *= keep, o.b *= keep;
        }
    }
    const Picture add = spread(lost, wrap);
    for (int y = 0; y < out.h; y++) {
        for (int x = 0; x < out.w; x++) {
            Pixel& p = out.at(x, y);
            if (p.a <= 0) continue;
            const Pixel& more = add.at(x, y);
            const Range& of = range[size_t(y / kZoom) * size_t(in.w) + size_t(x / kZoom)];
            if (of.least[0] > of.most[0]) continue;  // the game draws nothing there
            p.r = std::clamp(p.r + more.r, of.least[0], of.most[0]), p.g = std::clamp(p.g + more.g, of.least[1], of.most[1]);
            p.b = std::clamp(p.b + more.b, of.least[2], of.most[2]);
        }
    }
}

// The same for how much of each old pixel is drawn, or the holes of a net would become small and round.
inline void give_back_holes(Picture& out, const Picture& in, const Wrap& wrap) {
    if (std::all_of(in.px.begin(), in.px.end(), [&](const Pixel& p) { return p.a == in.px[0].a; })) return;
    for (int turn = 0; turn < 3; turn++) {
        Picture lost(in.w, in.h);
        for (int y = 0; y < in.h; y++) {
            for (int x = 0; x < in.w; x++) {
                float a = 0;
                for (int n = 0; n < kZoom * kZoom; n++) a += out.at(x * kZoom + n % kZoom, y * kZoom + n / kZoom).a;
                lost.at(x, y) = {in.at(x, y).a - a / (kZoom * kZoom), 0, 0, 31};
            }
        }
        const Picture add = spread(lost, wrap);
        for (size_t i = 0; i < out.px.size(); i++) out.px[i].a = std::clamp(out.px[i].a + add.px[i].r, 0.0f, 31.0f);
    }
}

// A glow or a smoke, that goes from nothing to full by degrees. Its shades are not speckles, and it has no sides: it is
// only enlarged, or it would become a plate with steps around it.
inline bool by_degrees(const Picture& in) {
    const auto drawn = std::count_if(in.px.begin(), in.px.end(), [](const Pixel& p) { return p.a > 0; });
    const auto part = std::count_if(in.px.begin(), in.px.end(), [](const Pixel& p) { return p.a > 0 && p.a < 31; });
    return part * 4 > drawn;
}

inline Picture clean(const Picture& in, const Wrap& wrap) {
    const std::vector<Flow> flow = flow_of(in, wrap);
    Picture out = enlarge(in, flow, wrap);
    if (by_degrees(in)) return out;
    give_back_holes(out, in, wrap);
    out = calm(out, wrap);
    const std::vector<Range> range = ranges_of(in, wrap);
    for (int i = 0; i < 3; i++) give_back(out, in, range, wrap);
    return sharpen(out, flow, in.w, wrap);
}

}  // namespace ntr::clean
