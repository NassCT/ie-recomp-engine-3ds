// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "picture_words.h"

#include "letters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>

namespace picture_words {
namespace {

struct Known {
    uint64_t shape;
    const char *text;
};
constexpr Known kLetters[] = {
#include "picture_letters.inc"
};

const char *letters_of(uint64_t shape) {
    static const std::unordered_map<uint64_t, const char *> all = [] {
        std::unordered_map<uint64_t, const char *> out;
        for (const Known &k : kLetters) out.emplace(k.shape, k.text);
        return out;
    }();
    const auto it = all.find(shape);
    return it == all.end() ? nullptr : it->second;
}

constexpr int kHeight = 32;  // rows a column's bits hold
constexpr int kNewWord = 4;  // empty columns between two letters; one less in a name the game squeezed
constexpr int kOutline = 2;  // pixels of outline
constexpr int kColours = 6;

uint32_t colour(const uint8_t *p) {
    uint32_t v = 0;
    if (p[3]) std::memcpy(&v, p, 4);
    return v;
}

struct Shape {
    int start, end, top, bottom;
    const char *text;
};

// The letters of one colour, left to right. The last shape may be none: a badge. None at all when another one is not.
std::vector<Shape> shapes(const std::vector<uint32_t> &pixels, int w, int h, uint32_t ink) {
    std::vector<uint32_t> columns(size_t(w) + 1);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (pixels[size_t(y * w + x)] == ink) columns[size_t(x)] |= 1u << y;
    std::vector<Shape> out;
    for (int x = 0; x < w;) {
        if (!columns[size_t(x)]) {
            x++;
            continue;
        }
        const int start = x;
        uint32_t rows = 0;
        for (; columns[size_t(x)]; x++) rows |= columns[size_t(x)];
        int top = 0, bottom = kHeight;
        while (!(rows >> top & 1)) top++;
        while (!(rows >> (bottom - 1) & 1)) bottom--;
        uint64_t shape = 0xcbf29ce484222325ull;
        for (int k = start; k < x; k++) shape = (shape ^ (columns[size_t(k)] >> top)) * 0x100000001b3ull;
        const char *text = letters_of(shape);
        if (!text) {
            while (x < w && !columns[size_t(x)]) x++;
            return x < w ? std::vector<Shape>{} : out;
        }
        out.push_back({start, x, top, bottom, text});
    }
    return out;
}

// How far each point is from the nearest one that is set, squared (the exact distance transform of Felzenszwalb and
// Huttenlocher, one way then the other).
void nearest(std::vector<float> &f, int w, int h) {
    constexpr float kFar = 1e12f;
    const auto line = [](float *at, int n, int step) {
        std::vector<float> in(static_cast<size_t>(n)), edge(static_cast<size_t>(n) + 1);
        std::vector<int> low(static_cast<size_t>(n));
        for (int i = 0; i < n; i++) in[size_t(i)] = at[i * step];
        int k = 0;
        edge[0] = -kFar, edge[1] = kFar;
        for (int q = 1; q < n; q++) {
            float s;
            for (;; k--) {
                const int p = low[size_t(k)];
                s = ((in[size_t(q)] + float(q) * float(q)) - (in[size_t(p)] + float(p) * float(p))) / float(2 * (q - p));
                if (k == 0 || s > edge[size_t(k)]) break;
            }
            if (s <= edge[size_t(k)]) k = -1; // below the first one: replaces it
            k++;
            low[size_t(k)] = q, edge[size_t(k)] = k ? s : -kFar, edge[size_t(k) + 1] = kFar;
        }
        for (int q = 0, i = 0; q < n; q++) {
            while (edge[size_t(i) + 1] < float(q)) i++;
            const float d = float(q - low[size_t(i)]);
            at[q * step] = d * d + in[size_t(low[size_t(i)])];
        }
    };
    for (int x = 0; x < w; x++) line(&f[size_t(x)], h, w);
    for (int y = 0; y < h; y++) line(&f[size_t(y) * size_t(w)], w, 1);
}

} // namespace

bool read(const uint8_t *rgba, int width, int height, Name &out) {
    if (width < 32 || width > 256 || height < 12 || height > kHeight) return false;
    std::vector<uint32_t> pixels(size_t(width) * size_t(height));
    std::map<uint32_t, int> count;
    for (size_t i = 0; i < pixels.size(); i++) {
        pixels[i] = colour(rgba + 4 * i);
        if (!pixels[i]) continue;
        if (++count[pixels[i]] == 1 && count.size() > kColours) return false;
    }
    if (count.size() < 3) return false;
    // the colour whose shapes are letters
    std::vector<Shape> best;
    uint32_t ink = 0;
    for (const auto &[c, n] : count) {
        std::vector<Shape> found = shapes(pixels, width, height, c);
        if (found.size() > best.size()) best = std::move(found), ink = c;
    }
    int written = 0;
    for (const Shape &s : best)
        for (const char *p = s.text; *p; p++) written += (*p & 0xC0) != 0x80;
    if (written < 3) return false;
    // its outline is what touches the empty part, its shadow is one pixel right and down
    std::map<uint32_t, int> below, around;
    const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= width || y >= height ? 0u : pixels[size_t(y * width + x)]; };
    const int first = best.front().start, last = best.back().end;
    for (int y = 0; y < height; y++)
        for (int x = first; x < last; x++)
            if (const uint32_t c = at(x, y); c && c != ink && (!at(x, y - 1) || !at(x, y + 1))) around[c]++;
    const auto most = [](const std::map<uint32_t, int> &m) {
        uint32_t c = 0;
        int n = 0;
        for (const auto &[k, v] : m)
            if (v > n) c = k, n = v;
        return c;
    };
    const uint32_t outline = most(around);
    for (int y = 0; y < height; y++)
        for (int x = first; x < last; x++)
            if (const uint32_t c = at(x + 1, y + 1); at(x, y) == ink && c && c != ink && c != outline) below[c]++;
    const uint32_t shadow = most(below);
    if (!shadow || !outline || shadow == outline) return false;
    // nothing else there
    out = {};
    out.left = std::max(0, first - kOutline - 1), out.right = std::min(width, last + kOutline + 1);
    for (int x = last + 1; x < out.right; x++) // up to a badge
        for (int y = 0; y < height; y++)
            if (const uint32_t c = at(x, y); c && c != outline && c != shadow) out.right = std::min(out.right, x - 1);
    for (int y = 0; y < height; y++)
        for (int x = out.left; x < out.right; x++)
            if (const uint32_t c = at(x, y); c && c != ink && c != shadow && c != outline) return false;
    // a line of capitals: the most common top and foot of the tall letters
    std::map<int, int> tops, feet;
    for (const Shape &s : best) {
        for (const char *p = s.text; *p; p++) {
            if (s.text[1]) continue;
            if ((*p >= 'A' && *p <= 'Z' && *p != 'Q' && *p != 'J') || std::strchr("bdhkl", *p)) tops[s.top]++;
            if (std::strchr("abcdehiklmnorstuvwxzABCDEFGHIKLMNOPRSTUVWXYZ", *p)) feet[s.bottom]++;
        }
    }
    if (feet.empty()) return false;
    const auto common = [](const std::map<int, int> &m) { return std::max_element(m.begin(), m.end(), [](auto &a, auto &b) { return a.second < b.second; })->first; };
    out.foot = common(feet), out.top = tops.empty() ? out.foot - 7 : common(tops);
    if (out.foot - out.top < 5 || out.foot - out.top > 12) return false;
    int ink_wide = 0;
    for (const Shape &s : best) ink_wide += s.end - s.start;
    const int apart = 2 * ink_wide < 9 * written ? kNewWord - 1 : kNewWord;
    const int middle = (out.top + out.foot) / 2;
    for (size_t i = 0; i < best.size(); i++) {
        const Shape &s = best[i];
        const bool dot = std::strchr(".-'", s.text[0]) && !s.text[1]; // the same dot, at three heights
        const std::string text = !dot ? s.text : s.top > middle ? "." : s.bottom >= middle ? "-" : "'";
        if (!i || s.start - best[i - 1].end >= apart + (out.words.back().text == "l")) out.words.push_back({"", s.start, s.end});
        out.words.back().text += text, out.words.back().end = s.end;
    }
    // the same strokes, two letters: a capital I and an l, a capital O and a zero
    for (Word &w : out.words) {
        std::string &t = w.text;
        if (t.find_first_not_of('l') == std::string::npos) std::fill(t.begin(), t.end(), 'I'); // II, III
        else if (t[0] == 'l' && t.size() > 1 && !std::strchr("aeiouy'\xC3", t[1])) t[0] = 'I';
        if (t[0] >= '0' && t[0] <= '9') std::replace(t.begin(), t.end(), 'O', '0');
    }
    std::memcpy(out.ink, &ink, 4), std::memcpy(out.shadow, &shadow, 4), std::memcpy(out.outline, &outline, 4);
    return true;
}

void write(const Name &name, uint8_t *large, int width, int height, int scale) {
    const int w = width * scale, h = height * scale;
    std::vector<uint8_t> cover(size_t(w) * size_t(h));
    for (const Word &word : name.words)
        letters::draw_word(word.text, float(name.foot - name.top) * float(scale), float(word.start * scale), float(word.end * scale),
                           float(name.foot * scale), cover, w, h);
    const int s = scale; // the shadow, one pixel of the picture right and down
    const auto shade = [&](int x, int y) { return x < s || y < s ? 0 : int(cover[size_t(y - s) * size_t(w) + size_t(x - s)]); };
    std::vector<float> far(size_t(w) * size_t(h));
    for (size_t i = 0; i < far.size(); i++) far[i] = cover[i] > 127 ? 0 : 1e6f;
    nearest(far, w, h);
    const float reach = float(kOutline * scale) - 0.25f * float(scale);
    for (int y = 0; y < h; y++)
        for (int x = name.left * scale; x < name.right * scale; x++) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            uint8_t *p = large + 4 * i;
            const int in = cover[i], under = shade(x, y);
            const float edge = std::clamp(reach + 0.5f - std::sqrt(far[i]), 0.0f, 1.0f);
            for (int c = 0; c < 3; c++) {
                const int back = (name.outline[c] * (255 - under) + name.shadow[c] * under + 127) / 255;
                p[c] = uint8_t((back * (255 - in) + name.ink[c] * in + 127) / 255);
            }
            p[3] = uint8_t(std::max({int(std::lround(edge * 255)), in, under}) * name.outline[3] / 255);
        }
}

} // namespace picture_words
