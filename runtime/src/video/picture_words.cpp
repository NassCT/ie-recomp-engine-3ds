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
constexpr int kOutline = 2;  // pixels of outline, at most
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
    // two whites that only differ by a hair, in the same name: the most common one
    for (auto a = count.begin(); a != count.end();) {
        const auto same = std::find_if(count.begin(), count.end(), [&](const auto &b) {
            bool close = b.first != a->first && (b.second > a->second || (b.second == a->second && b.first > a->first));
            for (int c = 0; c < 32; c += 8) close &= std::abs(int(a->first >> c & 255) - int(b.first >> c & 255)) <= 8;
            return close;
        });
        if (same == count.end()) {
            ++a;
            continue;
        }
        std::replace(pixels.begin(), pixels.end(), a->first, same->first);
        same->second += a->second, a = count.erase(a);
    }
    if (count.size() < 2) return false;
    // the colour whose shapes are letters
    std::vector<Shape> best;
    uint32_t ink = 0;
    size_t most_letters = 0;
    for (const auto &[c, n] : count) {
        std::vector<Shape> found = shapes(pixels, width, height, c);
        const size_t letters = size_t(std::count_if(found.begin(), found.end(), [](const Shape &s) { return !std::strchr(".-'", s.text[0]); }));
        if (letters > most_letters) best = std::move(found), most_letters = letters, ink = c;
    }
    int written = 0;
    for (const Shape &s : best)
        for (const char *p = s.text; *p; p++) written += (*p & 0xC0) != 0x80;
    if (written < 3) return false;
    std::map<uint32_t, int> below, around, beside;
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
    for (int y = 0; y < height; y++)
        for (int x = first - 1; x <= last; x++)
            if (const uint32_t c = at(x, y); c && c != ink)
                for (int k = 0; k < 9; k++)
                    if (at(x + k % 3 - 1, y + k / 3 - 1) == ink) {
                        beside[c]++;
                        break;
                    }
    // The name of a technique has an outline, what touches the empty part, and a shadow one pixel right and down of the
    // letters. The one of a team has only an outline, that may have a shadow itself: the one colour not beside a letter.
    const bool team = beside.size() == 1;
    const uint32_t outline = most(team ? beside : around);
    uint32_t drop = 0;
    if (team && count.size() > 2) {
        for (const auto &[c, n] : count)
            if (c != ink && c != outline) drop = c;
        if (count.size() > 3) return false;
    }
    // letters on a plate, or beside a drawing: not such a name
    for (int y = 0; y < height && team; y++)
        for (int x = 0; x < width; x++) {
            const uint32_t c = at(x, y);
            if (c && c == drop && !at(x - 1, y - 1) && !at(x - 1, y) && !at(x, y - 1)) return false;
            if (c != outline) continue;
            bool near = false;
            for (int k = 0; k < 81 && !near; k++) near = at(x + k % 9 - 4, y + k / 9 - 4) == ink; // also in a corner between two letters
            if (!near) return false;
        }
    for (int y = 0; y < height && !team; y++)
        for (int x = first; x < last; x++)
            if (const uint32_t c = at(x + 1, y + 1); at(x, y) == ink && c && c != ink && c != outline) below[c]++;
    const uint32_t shadow = team ? outline : most(below);
    if (!shadow || !outline || (shadow == outline && !team)) return false;
    // nothing else there
    out = {};
    out.left = std::max(0, first - kOutline - 1), out.right = std::min(width, last + kOutline + 1 + (drop != 0));
    for (int x = last + 1; x < out.right; x++) // up to a badge
        for (int y = 0; y < height; y++)
            if (const uint32_t c = at(x, y); c && c != outline && c != shadow && c != drop) out.right = std::min(out.right, x - 1);
    for (int y = 0; y < height; y++)
        for (int x = out.left; x < out.right; x++)
            if (const uint32_t c = at(x, y); c && c != ink && c != shadow && c != outline && c != drop) return false;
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
    const int highest = std::min_element(best.begin(), best.end(), [](const auto &a, const auto &b) { return a.top < b.top; })->top;
    out.foot = common(feet), out.top = !tops.empty() ? common(tops) : team ? highest : out.foot - 7;
    const int capital = out.foot - out.top;
    if (capital < 5 || capital > (team ? 20 : 12)) return false;
    out.reach = kOutline;
    if (team) // how far the outline goes: above the letters, or left of them where the picture ends
        for (int y = 0; y <= highest; y++) {
            bool any = false;
            for (int x = 0; x < width; x++) any |= at(x, y) != 0;
            if (!any) continue;
            int side = 0;
            while (side < first && [&] { for (int k = 0; k < height; k++) if (at(first - side - 1, k)) return true; return false; }()) side++;
            out.reach = std::clamp(std::max(highest - y, side), 1, kOutline);
            break;
        }
    int ink_wide = 0;
    for (const Shape &s : best) ink_wide += s.end - s.start;
    const int apart = team ? (capital < 9 ? 3 : capital < 13 ? 4 : 5) : 2 * ink_wide < 9 * written ? kNewWord - 1 : kNewWord;
    const int middle = (out.top + out.foot) / 2;
    for (size_t i = 0; i < best.size(); i++) {
        const Shape &s = best[i];
        const bool wide = 2 * (s.end - s.start) > 3 * (s.bottom - s.top);
        const bool dot = std::strchr(".-'", s.text[0]) && !s.text[1] && !(team && wide); // the same dot, at three heights
        const std::string text = !dot ? s.text : s.bottom >= out.foot - (capital > 12) ? "." : s.bottom >= middle ? "-" : "'";
        const int gap = i ? s.start - best[i - 1].end : 0;
        const std::string before = i ? out.words.back().text : "";
        // a narrow space before a capital, but none after « d' » nor before a full stop
        const bool letter_i = text == "l" && i + 2 < best.size() && best[i + 1].text == std::string("l") && best[i + 2].text == std::string("l"); // Illusoria
        const bool capital_next = i && ((text[0] >= 'A' && text[0] <= 'Z') || letter_i) && before.back() >= 'a' && before.back() <= 'z';
        const bool spanish = best.front().text == std::string("i") && best.back().text == std::string("!"); // « ¡Vamos! », whose mark reads as an i
        const bool joined = i && (text == "." || (before.back() == '\'' && before.size() > 1 && before[before.size() - 2] != 's') || (spanish && (i == 1 || text == "!")));
        const int space = capital_next ? 1 + (before.size() < 4) : before == "Colpo" ? 2 : apart + (before == "l"); // Colpo delle Sette Spade, squeezed
        if (!i || (!joined && gap >= space)) out.words.push_back({"", s.start, s.end});
        out.words.back().text += text, out.words.back().end = s.end;
    }
    // the same strokes, two letters: a capital I and an l, a capital O and a zero
    for (Word &w : out.words) {
        std::string &t = w.text;
        if (t == "\xC3\x81ngei") t = "\xC3\x81ngel"; // two slips of the drawings of the Spanish game
        if (t == "Megalodo\xC5\x84") t = "Megalod\xC3\xB3n";
        if (t == "ll" && (&w == &out.words.front() || (&w)[-1].text == "Schema") && &w != &out.words.back() && (&w)[1].text[0] >= 'A' && (&w)[1].text[0] <= 'Z') t = "Il"; // Il Regno, Schema Il Regno, but Raimon II Formation
        if (t[0] == 'i' && (t.size() == 1 ? out.words.back().text.back() == '!' : t[1] >= 'A' && t[1] <= 'Z')) t.replace(0, 1, "\xC2\xA1"); // ¡Vamos!
        if (t.find_first_not_of('l') == std::string::npos) std::fill(t.begin(), t.end(), 'I'); // II, III
        if (t.size() > 2 && t.back() == 'l' && std::all_of(t.begin(), t.end() - 1, [](char c) { return c >= 'A' && c <= 'Z'; })) t.back() = 'I'; // FFI
        for (size_t k = 0; k + 1 < t.size(); k++) {
            const bool first_one = !k || t[k - 1] == '\'' || t[k - 1] == '-';
            const char next = t[k + 1], after = next == '\'' && k + 2 < t.size() ? t[k + 2] : 'a'; // l'Alliance, but I'm
            if (next == 'l' && k + 2 < t.size() && std::strchr("aeiou", t[k + 2])) continue; // llamas
            if (t[k] == 'l' && first_one && (!std::strchr("aeiouy'\xC3", next) || std::strchr("mv", after))) t[k] = 'I';
            if (t[k] == '0' && next >= 'a' && next <= 'z') t[k] = 'O';
        }
        if ((t[0] >= '0' && t[0] <= '9') || (t[0] == 'O' && t.size() > 1 && t[1] >= '0' && t[1] <= '9')) std::replace(t.begin(), t.end(), 'O', '0');
    }
    const uint32_t below_it = team ? 0 : shadow;
    std::memcpy(out.ink, &ink, 4), std::memcpy(out.shadow, &below_it, 4), std::memcpy(out.outline, &outline, 4), std::memcpy(out.drop, &drop, 4);
    return true;
}

void write(const Name &name, uint8_t *large, int width, int height, int scale) {
    const int w = width * scale, h = height * scale;
    std::vector<uint8_t> cover(size_t(w) * size_t(h));
    for (const Word &word : name.words)
        letters::draw_word(word.text, float(name.foot - name.top) * float(scale), float(word.start * scale), float(word.end * scale),
                           float(name.foot * scale), cover, w, h);
    const int s = scale; // the shadow, one pixel of the picture right and down
    const auto shade = [&](int x, int y) { return x < s || y < s || !name.shadow[3] ? 0 : int(cover[size_t(y - s) * size_t(w) + size_t(x - s)]); };
    std::vector<float> far(size_t(w) * size_t(h));
    for (size_t i = 0; i < far.size(); i++) far[i] = cover[i] > 127 ? 0 : 1e6f;
    nearest(far, w, h);
    const float reach = (float(name.reach) - (name.shadow[3] ? 0.25f : 0.0f)) * float(scale);
    for (int y = 0; y < h; y++)
        for (int x = name.left * scale; x < name.right * scale; x++) {
            const size_t i = size_t(y) * size_t(w) + size_t(x);
            uint8_t *p = large + 4 * i;
            const int in = cover[i], under = shade(x, y);
            const auto edge_at = [&](size_t k) { return std::clamp(reach + 0.5f - std::sqrt(far[k]), 0.0f, 1.0f); };
            const float edge = edge_at(i);
            for (int c = 0; c < 3; c++) {
                const int back = (name.outline[c] * (255 - under) + name.shadow[c] * under + 127) / 255;
                p[c] = uint8_t((back * (255 - in) + name.ink[c] * in + 127) / 255);
            }
            const int solid = std::max({int(std::lround(edge * 255)), in, under});
            p[3] = uint8_t(solid * name.outline[3] / 255);
            if (!name.drop[3] || solid == 255 || x < s || y < s) continue;
            // the shadow of the outline, one pixel right and down of it, behind
            const float back = edge_at(i - size_t(s) * size_t(w) - size_t(s)) * float(255 - solid) / 255, front = float(solid) / 255;
            if (back <= 0) continue;
            for (int c = 0; c < 3; c++) p[c] = uint8_t(std::lround((float(p[c]) * front + float(name.drop[c]) * back) / (front + back)));
            p[3] = uint8_t(std::lround((front + back) * 255));
        }
}

} // namespace picture_words
