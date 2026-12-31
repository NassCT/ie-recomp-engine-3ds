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
        int i = 0;
        for (uint8_t one[16], two[16]; i + 16 <= count; i += 16) { // sixteen at once, which the compiler does in one step
            std::memcpy(one, a + i, 16), std::memcpy(two, b + i, 16);
            for (int k = 0; k < 16; k++) one[k] = one[k] > two[k] ? one[k] : two[k];
            std::memcpy(a + i, one, 16);
        }
        for (; i < count; i++) a[i] = std::max(a[i], b[i]);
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

// The pixels of a smoothed line: those a fifth of the way or more from what is behind to its colour (with an outline: those on the way
// from the outline to the letters), and the ones around them.
static void mark_soft(const Line &line, const std::vector<uint8_t> &rgba, std::vector<uint8_t> &gone, int width, int height) {
    using Colour = std::array<float, 3>;
    const auto rgb = [](uint32_t c) { return Colour{float(c >> 16 & 255), float(c >> 8 & 255), float(c & 255)}; };
    // how far a colour is on the way from `a` to `b`, and how far from that way
    const auto along = [](const Colour &p, const Colour &a, const Colour &b) {
        float dot = 0, all = 0;
        for (size_t c = 0; c < 3; c++) dot += (p[c] - a[c]) * (b[c] - a[c]), all += (b[c] - a[c]) * (b[c] - a[c]);
        return dot / std::max(1.0f, all);
    };
    const auto from_way = [&](const Colour &p, const Colour &a, const Colour &b) {
        const float t = std::clamp(along(p, a, b), 0.0f, 1.0f);
        float d = 0;
        for (size_t c = 0; c < 3; c++) d += (p[c] - a[c] - t * (b[c] - a[c])) * (p[c] - a[c] - t * (b[c] - a[c]));
        return std::sqrt(d);
    };
    const Colour ink = rgb(kInks[line.ink]), ground = rgb(line.ground), edge = rgb(line.edge);
    const float far = line.around ? from_way(ground, edge, ink) / 2 : 0;
    const int over = line.around ? 2 : 1;
    for (const Word &word : words(line))
        for (int y = std::max(0, line.top - over); y < std::min(height, line.bottom + over); y++)
            for (int x = std::max(0, word.start - over); x < std::min(width, word.end + over); x++) {
                const uint8_t *q = &rgba[4 * (size_t(y) * size_t(width) + size_t(x))];
                const Colour p{float(q[0]), float(q[1]), float(q[2])};
                if (line.around ? from_way(p, edge, ink) >= far : along(p, ground, ink) < 0.2f) continue;
                for (int b = std::max(0, y - 1); b <= std::min(height - 1, y + 1); b++)
                    for (int a = std::max(0, x - 1); a <= std::min(width - 1, x + 1); a++) gone[size_t(b) * size_t(width) + size_t(a)] = 1;
            }
}

// In the place of what is gone, the row goes on from what is left of it to what is right.
static void join(const std::vector<uint8_t> &gone, std::vector<uint8_t> &rgba, int width, int height) {
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const uint8_t *no = &gone[size_t(y) * size_t(width)];
            if (!no[x]) continue;
            int end = x;
            while (end < width && no[end]) end++;
            uint8_t *row = &rgba[4 * size_t(y) * size_t(width)];
            const uint8_t *before = x > 0 ? row + 4 * (x - 1) : end < width ? row + 4 * end : nullptr, *after = end < width ? row + 4 * end : before;
            if (!before) break;
            const std::array<int, 4> a{before[0], before[1], before[2], before[3]}, b{after[0], after[1], after[2], after[3]};
            const auto apart = [](const std::array<int, 4> &p, const std::array<int, 4> &q) { return std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) + std::abs(p[3] - q[3]); };
            // The point of a star on one side is not what is behind the word: then all of it is like the side also found above, all along.
            const std::array<int, 4> *only = nullptr;
            int like_a = 0, like_b = 0;
            for (int quarter = 1; quarter <= 3 && apart(a, b) > 180; quarter++)
                for (int up = y - 1, i = x + (end - x) * quarter / 4; up >= 0; up--)
                    if (!gone[size_t(up) * size_t(width) + size_t(i)]) {
                        const uint8_t *q = &rgba[4 * (size_t(up) * size_t(width) + size_t(i))];
                        const std::array<int, 4> above{q[0], q[1], q[2], q[3]};
                        like_a += apart(above, b) > 180 && apart(above, a) < 90, like_b += apart(above, a) > 180 && apart(above, b) < 90;
                        break;
                    }
            if (like_a == 3) only = &a;
            if (like_b == 3) only = &b;
            for (int i = x; i < end; i++)
                for (size_t c = 0; c < 4; c++) row[4 * size_t(i) + c] = uint8_t(only ? (*only)[c] : a[c] + (b[c] - a[c]) * (i - x + 1) / (end - x + 1));
            x = end;
        }
}

std::vector<uint8_t> without(std::span<const Line> lines, const std::vector<uint8_t> &rgba, int width, int height) {
    const auto at = [&](int x, int y) { return size_t(y) * size_t(width) + size_t(x); };
    std::vector<uint8_t> out = rgba, gone(size_t(width) * size_t(height)); // what is a letter, or drawn around one
    for (const Line &line : lines) if (line.soft) mark_soft(line, rgba, gone, width, height);
    join(gone, out, width, height);
    std::fill(gone.begin(), gone.end(), uint8_t(0));
    for (const Line &line : lines)
        for (const Word &word : line.soft || line.logo ? std::span<const Word>() : words(line))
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
    // what is around two letters, between them: it touches neither
    for (const Line &line : lines)
        for (const Word &word : line.soft || line.logo || !line.around ? std::span<const Word>() : words(line))
            for (int y = std::max(0, line.top - 1); y < std::min(line.bottom + 1, height); y++)
                for (int x = std::max(1, int(word.start)); x < std::min<int>(word.end, width - 1); x++)
                    if (const uint8_t *q = &rgba[4 * at(x, y)]; q[3] && colour(q) == line.edge && gone[at(x - 1, y)] && gone[at(x + 1, y)]) gone[at(x, y)] = 1;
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
    for (const Line &line : lines) {
        if (!line.logo) continue;
        const int margin = (line.reach + line.rim_reach) / 4 + 1 + (line.drop != 0), lean = line.lean ? line.lean / 4 + 1 : 0;
        for (int y = std::max(0, line.top - margin); y < std::min(height, line.bottom + margin); y++)
            for (int x = std::max(0, words(line).front().start - margin); x < std::min(width, words(line).back().end + margin + lean); x++) {
                const std::array<uint8_t, 4> behind{uint8_t(line.ground >> 16), uint8_t(line.ground >> 8), uint8_t(line.ground), uint8_t(line.ground ? 255 : 0)};
                std::memcpy(&out[4 * at(x, y)], behind.data(), 4);
            }
    }
    return out;
}

// The game's « g » and « p » go less far under the line than ours: on a sheet of buttons, ours would end on the next one.
static void shorten_tails(std::vector<uint8_t> &cover, int width, int height, int foot, int bottom) {
    int end = height;
    while (end > bottom && std::all_of(&cover[size_t(end - 1) * size_t(width)], &cover[size_t(end - 1) * size_t(width)] + width, [](uint8_t c) { return c < 32; })) end--;
    if (bottom <= foot || end <= bottom) return;
    while (foot > 0 && float(end - foot) > 1.8f * float(bottom - foot)) foot--; // little room: the foot of the letters gives some
    const std::vector<uint8_t> from = cover;
    const float times = float(end - foot) / float(bottom - foot);
    for (int y = foot; y < height; y++) {
        const float in = float(foot) + (float(y - foot) + 0.5f) * times - 0.5f;
        const int first = int(in);
        const float part = in - float(first);
        for (int x = 0; x < width; x++) {
            const auto of = [&](int row) { return row < end ? float(from[size_t(row) * size_t(width) + size_t(x)]) : 0.0f; };
            cover[size_t(y) * size_t(width) + size_t(x)] = uint8_t(std::lround(of(first) + (of(first + 1) - of(first)) * part));
        }
    }
}

// Leaning letters: each row goes right by its height over the foot.
static void lean(std::vector<uint8_t> &cover, int width, int height, float foot, float each) {
    std::vector<uint8_t> row(static_cast<size_t>(width));
    for (int y = 0; y < height; y++) {
        uint8_t *to = &cover[size_t(y) * size_t(width)];
        std::copy(to, to + width, row.begin());
        const float shift = (foot - float(y) - 0.5f) * each;
        for (int x = 0; x < width; x++) {
            const float in = float(x) - shift;
            const int first = int(std::floor(in));
            const auto of = [&](int c) { return c >= 0 && c < width ? float(row[size_t(c)]) : 0.0f; };
            to[x] = uint8_t(std::lround(of(first) + (of(first + 1) - of(first)) * (in - float(first))));
        }
    }
}

enum Part { kRim = 1, kLetters = 2 };

// std::lround of what is not negative, without a call to the library for each pixel.
static uint8_t rounded(float v) {
    const int whole = int(v);
    return uint8_t(whole + (v - float(whole) >= 0.5f));
}

static void write_line(const Line &line, const uint8_t *rgba, uint8_t *large, int width, int height, int scale, int parts) {
    const auto at = [&](int x, int y) { return size_t(y) * size_t(width) + size_t(x); };
    const std::span<const Word> texts = words(line);
    // the colour of each row
    const int rows = line.bottom - line.top;
    if (rows <= 0 || line.bottom > height) return;
    const bool own = line.soft || line.logo; // colours of its own
    std::vector<const uint8_t *> row(static_cast<size_t>(rows));
    std::vector<std::array<uint8_t, 4>> given(own ? static_cast<size_t>(rows) : 0);
    for (int y = 0; y < rows && own; y++) {
        const uint32_t c = kInks[line.ink + y * line.inks / rows];
        given[size_t(y)] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c), 255};
        row[size_t(y)] = given[size_t(y)].data();
    }
    for (int y = 0; y < rows && !own; y++) {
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
    if (!row[0]) return; // not that picture

    // the letters, in the part of the picture they take: more on each side, for what is around them
    const int margin = std::max(2, (line.reach + line.rim_reach) / 4 + 1) + (line.drop != 0) + (std::abs(line.lean) + 3) / 4;
    const int left = std::max(0, int(texts.front().start) - margin), right = std::min(width, int(texts.back().end) + margin);
    const int top = std::max(0, int(line.top) - margin), bottom = std::min(height, int(line.bottom) + margin);
    const int w = (right - left) * scale, h = (bottom - top) * scale;
    std::vector<uint8_t> cover(size_t(w) * size_t(h));
    // heavier letters than those of our font: drawn a little smaller, then widened
    const bool heavy = line.logo || !line.stroke;
    const float capital = float(line.capital * scale), more = (float(line.stroke * scale) / 4 - letters::stroke(capital, heavy)) / 2;
    // the letters of a badge ("GK", "MF") are as wide as they are tall: ours widen too, instead of standing apart
    const bool badge = float(line.stroke) > 1.2f * float(line.capital);
    const float widest = badge ? 1.5f : 1.0f;
    const float reach = !line.stroke ? capital / 43 : more > 0.04f * float(scale) ? std::min(more, capital / (line.logo ? 24 : badge ? 13 : 8)) : 0;
    for (const Word &word : texts) {
        const float from = float((word.start - left) * scale), to = float((word.end - left) * scale), foot = float((line.foot - top) * scale);
        if (!heavy) letters::draw_spaced(word.text, capital - 2 * reach, from + reach, to - reach, foot - reach, cover, w, h, widest);
        else letters::draw_word(word.text, capital - 2 * reach, from + reach, to - reach, foot - reach, cover, w, h, true, line.logo);
    }
    if (reach > 0) cover = letters::widened(cover, w, h, reach);
    if (!line.soft) shorten_tails(cover, w, h, (line.foot - top) * scale, (line.bottom - top) * scale);
    if (line.lean) lean(cover, w, h, float((line.foot - top) * scale), float(line.lean) / 4 / float(line.capital));

    const std::vector<uint8_t> behind = parts & kLetters ? around(cover, w, h, scale, line.around, line.reach) : std::vector<uint8_t>();
    const std::vector<uint8_t> second = line.rim_reach && parts & kRim ? around(cover, w, h, scale, 0xFF, line.reach + line.rim_reach) : std::vector<uint8_t>();
    std::vector<uint8_t> shadow(line.drop ? behind.size() : 0);
    if (line.drop && !behind.empty()) raise(shadow, behind, w, h, -scale, -scale);
    const auto rgb = [](uint32_t c) { return std::array{float(c >> 16 & 255), float(c >> 8 & 255), float(c & 255)}; };
    const std::array<float, 3> edge = rgb(line.edge), drop = rgb(line.drop), rim = rgb(line.rim);
    for (int y = 0; y < h; y++) {
        // between the middles of two of the game's rows
        const float in = std::clamp((float(y) + 0.5f) / float(scale) + float(top - line.top) - 0.5f, 0.0f, float(rows - 1));
        const int first = std::min(int(in), std::max(0, rows - 2));
        const uint8_t *above = row[size_t(first)], *below = row[size_t(std::min(first + 1, rows - 1))];
        std::array<float, 3> mix;
        for (int c = 0; c < 3; c++) mix[size_t(c)] = float(above[c]) + (float(below[c]) - float(above[c])) * (in - float(first));
        // what hides all that is under it: most of the pixels of a letter, and of what is around it
        const std::array<uint8_t, 4> letter_only{rounded(mix[0]), rounded(mix[1]), rounded(mix[2]), 255};
        const std::array<uint8_t, 4> edge_only{uint8_t(line.edge >> 16), uint8_t(line.edge >> 8), uint8_t(line.edge), 255};
        const size_t of_row = size_t(y) * size_t(w);
        const uint8_t *covers = parts & kLetters ? &cover[of_row] : nullptr, *backs = parts & kLetters ? &behind[of_row] : nullptr;
        const uint8_t *fars = second.empty() ? nullptr : &second[of_row], *darks = covers && line.drop ? &shadow[of_row] : nullptr;
        uint8_t *p = large + 4 * (size_t(top * scale + y) * size_t(width * scale) + size_t(left * scale));
        for (int x = 0; x < w; x++, p += 4) {
            const int letter = covers ? covers[x] : 0, back = backs ? backs[x] : 0;
            const int far = fars ? fars[x] : 0, dark = darks ? darks[x] : 0;
            if (letter == 255) {
                std::memcpy(p, letter_only.data(), 4);
                continue;
            }
            const auto over = [&](const std::array<float, 3> &with, float part) {
                const float below_it = float(p[3]) / 255 * (1 - part), all = part + below_it;
                for (int c = 0; c < 3; c++) p[c] = rounded((with[size_t(c)] * part + float(p[c]) * below_it) / all);
                p[3] = rounded(all * 255);
            };
            if (back == 255) {
                std::memcpy(p, edge_only.data(), 4);
            } else {
                if (dark) over(drop, float(dark) / 255);
                if (far) over(rim, float(far) / 255);
                if (back) over(edge, float(back) / 255);
            }
            if (letter) over(mix, float(letter) / 255);
        }
    }
}

void write(std::span<const Line> lines, const uint8_t *rgba, uint8_t *large, int width, int height, int scale) {
    // the outer outline of a logo goes under all its letters, which may be a line each
    for (const Line &line : lines) if (line.rim_reach) write_line(line, rgba, large, width, height, scale, kRim);
    for (const Line &line : lines) write_line(line, rgba, large, width, height, scale, kLetters);
}

} // namespace picture_labels
