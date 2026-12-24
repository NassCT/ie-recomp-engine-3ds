// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "picture_labels.h"

#include "letters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>

namespace picture_labels {
namespace {

#include "picture_labels.inc"

uint32_t colour(const uint8_t *p) { return uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2]; }

// The steps, clockwise from the top.
constexpr int kSides[8][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};

} // namespace

std::span<const Picture> all() { return kPictures; }
std::span<const Word> words(const Line &line) { return std::span(kWords).subspan(line.word, line.words); }
std::span<const uint32_t> colours(const Line &line) { return std::span(kInks).subspan(line.ink, line.inks); }

std::span<const Line> find(uint64_t hash) {
    const Picture *end = std::end(kPictures);
    const Picture *p = std::lower_bound(std::begin(kPictures), end, hash, [](const Picture &a, uint64_t b) { return a.hash < b; });
    if (p == end || p->hash != hash) return {};
    return std::span(kLines).subspan(p->line, p->lines);
}

void write(std::span<const Line> lines, const uint8_t *rgba, uint8_t *large, int width, int height, int scale) {
    const auto at = [&](int x, int y) { return size_t(y) * size_t(width) + size_t(x); };
    // what is a letter, or drawn around one
    std::vector<uint8_t> ink(size_t(width) * size_t(height)), gone(ink.size());
    for (const Line &line : lines) {
        const std::span<const uint32_t> inks = colours(line);
        for (const Word &word : words(line))
            for (int y = line.top; y < std::min<int>(line.bottom, height); y++)
                for (int x = word.start; x < std::min<int>(word.end, width); x++) {
                    const uint8_t *p = rgba + 4 * at(x, y);
                    if (!p[3] || std::find(inks.begin(), inks.end(), colour(p)) == inks.end()) continue;
                    ink[at(x, y)] = gone[at(x, y)] = 1;
                    for (int side = 0; side < 8; side++) {
                        const int sx = x + kSides[side][0], sy = y + kSides[side][1];
                        if (!(line.around >> side & 1) || sx < 0 || sy < 0 || sx >= width || sy >= height) continue;
                        if (const uint8_t *q = rgba + 4 * at(sx, sy); q[3] && colour(q) == line.edge) gone[at(sx, sy)] = 1;
                    }
                }
    }
    // the picture without them: the nearest pixel left, on the same row
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            if (!gone[at(x, y)]) continue;
            const uint8_t none[4] = {}, *from = none;
            for (int d = 1; d < width && from == none; d++) {
                if (x - d >= 0 && !gone[at(x - d, y)]) from = rgba + 4 * at(x - d, y);
                else if (x + d < width && !gone[at(x + d, y)]) from = rgba + 4 * at(x + d, y);
            }
            for (int k = 0; k < scale; k++) {
                uint8_t *to = large + 4 * ((size_t(y) * size_t(scale) + size_t(k)) * size_t(width) + size_t(x)) * size_t(scale);
                for (int i = 0; i < scale; i++) std::memcpy(to + 4 * i, from, 4);
            }
        }

    for (const Line &line : lines) {
        const std::span<const Word> texts = words(line);
        // the colour of each row
        const int rows = line.bottom - line.top;
        if (rows <= 0 || line.bottom > height) continue;
        std::vector<const uint8_t *> row(static_cast<size_t>(rows));
        for (int y = 0; y < rows; y++) {
            int most = 0;
            for (const uint32_t c : std::span(kInks + line.ink, line.smooth ? 1 : line.inks)) {
                int same = 0;
                const uint8_t *one = nullptr;
                for (const Word &word : texts)
                    for (int x = word.start; x < std::min<int>(word.end, width); x++)
                        if (const uint8_t *p = rgba + 4 * at(x, line.top + y); ink[at(x, line.top + y)] && colour(p) == c) same++, one = p;
                if (same > most) most = same, row[size_t(y)] = one;
            }
        }
        for (int y = 1; y < rows; y++) if (!row[size_t(y)]) row[size_t(y)] = row[size_t(y) - 1];
        for (int y = rows - 2; y >= 0; y--) if (!row[size_t(y)]) row[size_t(y)] = row[size_t(y) + 1];
        if (!row[0]) continue; // not that picture

        // the letters, in the part of the picture they take: two pixels more on each side, for what is around them
        constexpr int kMargin = 2;
        const int left = std::max(0, int(texts.front().start) - kMargin), right = std::min(width, int(texts.back().end) + kMargin);
        const int top = std::max(0, int(line.top) - kMargin), bottom = std::min(height, int(line.bottom) + kMargin);
        const int w = (right - left) * scale, h = (bottom - top) * scale;
        std::vector<uint8_t> cover(size_t(w) * size_t(h));
        // heavier letters than those of our font: drawn a little smaller, then widened
        const float capital = float(line.capital * scale), more = (float(line.stroke * scale) / 4 - letters::stroke(capital)) / 2;
        const float reach = more > 0.04f * float(scale) ? std::min(more, capital / 8) : 0;
        for (const Word &word : texts)
            letters::draw_spaced(word.text, capital - 2 * reach, float((word.start - left) * scale) + reach,
                                 float((word.end - left) * scale) - reach, float((line.foot - top) * scale) - reach, cover, w, h);
        if (reach > 0) cover = letters::widened(cover, w, h, reach);

        std::vector<std::pair<int, int>> from; // where the edge comes from
        if (line.around == 0xFF) {
            const float far = 1.15f * float(scale);
            for (int y = -scale - 1; y <= scale + 1; y++)
                for (int x = -scale - 1; x <= scale + 1; x++)
                    if (float(x * x + y * y) <= far * far) from.emplace_back(x, y);
        } else {
            for (int side = 0; side < 8; side++)
                for (int k = 1; k <= scale && (line.around >> side & 1); k++) from.emplace_back(-k * kSides[side][0], -k * kSides[side][1]);
        }
        const float edge[3] = {float(line.edge >> 16 & 255), float(line.edge >> 8 & 255), float(line.edge & 255)};
        for (int y = 0; y < h; y++) {
            // between the middles of two of the game's rows
            const float in = std::clamp((float(y) + 0.5f) / float(scale) + float(top - line.top) - 0.5f, 0.0f, float(rows - 1));
            const int first = std::min(int(in), std::max(0, rows - 2));
            const uint8_t *above = row[size_t(first)], *below = row[size_t(std::min(first + 1, rows - 1))];
            for (int x = 0; x < w; x++) {
                const float letter = float(cover[size_t(y) * size_t(w) + size_t(x)]) / 255;
                int back = 0;
                if (letter < 1)
                    for (const auto &[dx, dy] : from) {
                        const int sx = x + dx, sy = y + dy;
                        if (sx >= 0 && sy >= 0 && sx < w && sy < h) back = std::max(back, int(cover[size_t(sy) * size_t(w) + size_t(sx)]));
                    }
                if (letter <= 0 && !back) continue;
                uint8_t *p = large + 4 * (size_t(top * scale + y) * size_t(width * scale) + size_t(left * scale + x));
                const auto over = [&](const float (&with)[3], float part) {
                    const float below_it = float(p[3]) / 255 * (1 - part), all = part + below_it;
                    if (all <= 0) return;
                    for (int c = 0; c < 3; c++) p[c] = uint8_t(std::lround((with[c] * part + float(p[c]) * below_it) / all));
                    p[3] = uint8_t(std::lround(all * 255));
                };
                over(edge, float(back) / 255);
                float mix[3];
                for (int c = 0; c < 3; c++) mix[c] = float(above[c]) + (float(below[c]) - float(above[c])) * (in - float(first));
                over(mix, letter);
            }
        }
    }
}

} // namespace picture_labels
