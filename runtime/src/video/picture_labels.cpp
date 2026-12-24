// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "picture_labels.h"

#include "letters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <vector>

namespace picture_labels {
namespace {

#include "picture_labels.inc"

uint32_t colour(const uint8_t *p) { return uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2]; }

// The steps, clockwise from the top.
constexpr int kSides[8][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};

// Each of `to` at least what is `dx`, `dy` further in `from`.
void raise(std::vector<uint8_t> &to, const std::vector<uint8_t> &from, int w, int h, int dx, int dy) {
    const int first = std::max(0, -dx), count = std::min(w, w - dx) - first;
    for (int y = std::max(0, -dy); y < std::min(h, h - dy); y++) {
        uint8_t *a = to.data() + size_t(y) * size_t(w) + first;
        const uint8_t *b = from.data() + size_t(y + dy) * size_t(w) + size_t(first + dx);
        for (int i = 0; i < count; i++) a[i] = std::max(a[i], b[i]);
    }
}

// What is drawn behind the letters: an outline (`reach` quarters of a pixel of the game), or a shadow on some sides.
std::vector<uint8_t> around(const std::vector<uint8_t> &cover, int w, int h, int scale, int sides, int reach) {
    if (sides != 0xFF) {
        std::vector<uint8_t> out(cover.size());
        for (int side = 0; side < 8; side++)
            for (int k = 1; k <= scale && (sides >> side & 1); k++) raise(out, cover, w, h, -k * kSides[side][0], -k * kSides[side][1]);
        return out;
    }
    // a disc, by its rows: the widest of each height
    const float far = (float(reach) / 4 + 0.15f) * float(scale);
    std::vector<uint8_t> out = cover, wide = cover;
    for (int x = 0; float(x) <= far; x++) {
        if (x > 0) raise(wide, cover, w, h, x, 0), raise(wide, cover, w, h, -x, 0);
        for (int y = 0; float(x * x + y * y) <= far * far; y++)
            if (float((x + 1) * (x + 1) + y * y) > far * far) raise(out, wide, w, h, 0, y), raise(out, wide, w, h, 0, -y);
    }
    return out;
}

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

// Whether a pixel of a word is of a letter.
static bool inked(const uint8_t *p, std::span<const uint32_t> inks) {
    return p[3] && std::find(inks.begin(), inks.end(), colour(p)) != inks.end();
}

std::vector<uint8_t> without(std::span<const Line> lines, const std::vector<uint8_t> &rgba, int width, int height) {
    const auto at = [&](int x, int y) { return size_t(y) * size_t(width) + size_t(x); };
    std::vector<uint8_t> out = rgba, gone(size_t(width) * size_t(height)); // what is a letter, or drawn around one
    for (const Line &line : lines)
        for (const Word &word : words(line))
            for (int y = std::max(0, line.top - 1); y < std::min(line.bottom + 1, height); y++)
                for (int x = std::max(0, word.start - 1); x < std::min(word.end + 1, width); x++) {
                    if (!inked(&rgba[4 * at(x, y)], colours(line))) continue;
                    // a pixel further, only the faint side of a letter
                    const bool inside = y >= line.top && y < line.bottom && x >= word.start && x < word.end;
                    if (!inside && rgba[4 * at(x, y) + 3] >= 64) continue;
                    gone[at(x, y)] = 1;
                    const auto clear = [&](int sx, int sy) {
                        if (sx < 0 || sy < 0 || sx >= width || sy >= height) return;
                        if (const uint8_t *q = &rgba[4 * at(sx, sy)]; q[3] && (colour(q) == line.edge || (line.drop && colour(q) == line.drop))) gone[at(sx, sy)] = 1;
                    };
                    for (int side = 0; side < 8; side++)
                        if (line.around >> side & 1) clear(x + kSides[side][0], y + kSides[side][1]);
                    const int far = line.drop || line.reach > 4 ? (line.reach + 3) / 4 + (line.drop != 0) : 0; // a wide outline, or its shadow: all of it
                    for (int k = 0; far && k < (2 * far + 1) * (2 * far + 1); k++) clear(x + k % (2 * far + 1) - far, y + k / (2 * far + 1) - far);
                }
    // in their place, the nearest pixel left on the same row
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            if (!gone[at(x, y)]) continue;
            const uint8_t none[4] = {}, *from = none;
            for (int d = 1; d < width && from == none; d++) {
                if (x - d >= 0 && !gone[at(x - d, y)]) from = &rgba[4 * at(x - d, y)];
                else if (x + d < width && !gone[at(x + d, y)]) from = &rgba[4 * at(x + d, y)];
            }
            std::memcpy(&out[4 * at(x, y)], from, 4);
        }
    return out;
}

void write(std::span<const Line> lines, const uint8_t *rgba, uint8_t *large, int width, int height, int scale) {
    const auto at = [&](int x, int y) { return size_t(y) * size_t(width) + size_t(x); };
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
                        if (const uint8_t *p = rgba + 4 * at(x, line.top + y); p[3] && colour(p) == c) same++, one = p;
                if (same > most) most = same, row[size_t(y)] = one;
            }
        }
        for (int y = 1; y < rows; y++) if (!row[size_t(y)]) row[size_t(y)] = row[size_t(y) - 1];
        for (int y = rows - 2; y >= 0; y--) if (!row[size_t(y)]) row[size_t(y)] = row[size_t(y) + 1];
        if (!row[0]) continue; // not that picture

        // the letters, in the part of the picture they take: more on each side, for what is around them
        const int margin = std::max(2, line.reach / 4 + 1) + (line.drop != 0);
        const int left = std::max(0, int(texts.front().start) - margin), right = std::min(width, int(texts.back().end) + margin);
        const int top = std::max(0, int(line.top) - margin), bottom = std::min(height, int(line.bottom) + margin);
        const int w = (right - left) * scale, h = (bottom - top) * scale;
        std::vector<uint8_t> cover(size_t(w) * size_t(h));
        // heavier letters than those of our font: drawn a little smaller, then widened
        const float capital = float(line.capital * scale), more = (float(line.stroke * scale) / 4 - letters::stroke(capital)) / 2;
        const float reach = !line.stroke ? 0.35f * float(scale) : more > 0.04f * float(scale) ? std::min(more, capital / 8) : 0;
        for (const Word &word : texts) {
            const float from = float((word.start - left) * scale), to = float((word.end - left) * scale), foot = float((line.foot - top) * scale);
            if (line.stroke) letters::draw_spaced(word.text, capital - 2 * reach, from + reach, to - reach, foot - reach, cover, w, h);
            else letters::draw_word(word.text, capital - 2 * reach, from + reach, to - reach, foot - reach, cover, w, h, true);
        }
        if (reach > 0) cover = letters::widened(cover, w, h, reach);

        const std::vector<uint8_t> behind = around(cover, w, h, scale, line.around, line.reach);
        std::vector<uint8_t> shadow(line.drop ? behind.size() : 0);
        if (line.drop) raise(shadow, behind, w, h, -scale, -scale);
        const auto rgb = [](uint32_t c) { return std::array{float(c >> 16 & 255), float(c >> 8 & 255), float(c & 255)}; };
        const std::array<float, 3> edge = rgb(line.edge), drop = rgb(line.drop);
        for (int y = 0; y < h; y++) {
            // between the middles of two of the game's rows
            const float in = std::clamp((float(y) + 0.5f) / float(scale) + float(top - line.top) - 0.5f, 0.0f, float(rows - 1));
            const int first = std::min(int(in), std::max(0, rows - 2));
            const uint8_t *above = row[size_t(first)], *below = row[size_t(std::min(first + 1, rows - 1))];
            for (int x = 0; x < w; x++) {
                const float letter = float(cover[size_t(y) * size_t(w) + size_t(x)]) / 255;
                const int back = behind[size_t(y) * size_t(w) + size_t(x)];
                const int dark = line.drop ? shadow[size_t(y) * size_t(w) + size_t(x)] : 0;
                if (letter <= 0 && !back && !dark) continue;
                uint8_t *p = large + 4 * (size_t(top * scale + y) * size_t(width * scale) + size_t(left * scale + x));
                const auto over = [&](const std::array<float, 3> &with, float part) {
                    const float below_it = float(p[3]) / 255 * (1 - part), all = part + below_it;
                    if (all <= 0) return;
                    for (int c = 0; c < 3; c++) p[c] = uint8_t(std::lround((with[c] * part + float(p[c]) * below_it) / all));
                    p[3] = uint8_t(std::lround(all * 255));
                };
                if (dark) over(drop, float(dark) / 255);
                over(edge, float(back) / 255);
                std::array<float, 3> mix;
                for (int c = 0; c < 3; c++) mix[c] = float(above[c]) + (float(below[c]) - float(above[c])) * (in - float(first));
                over(mix, letter);
            }
        }
    }
}

} // namespace picture_labels
