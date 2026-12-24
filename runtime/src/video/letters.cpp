// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "letters.h"

#include "frontend/ui/fonts_embedded.h"
#include "game/european_letters.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "imstb_truetype.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace letters {
namespace {

// --- Our font -----------------------------------------------------------------------------------------------------

struct Face {
    stbtt_fontinfo info{};
    bool ok = false;
    float unit = 0; // of the em
    explicit Face(const unsigned char *file) {
        const int at = stbtt_GetFontOffsetForIndex(file, 0);
        ok = at >= 0 && stbtt_InitFont(&info, file, at);
        if (ok) unit = stbtt_ScaleForMappingEmToPixels(&info, 1);
    }
};
const Face &face(bool bold) {
    static const Face medium(kTextFont), heavy(kBoldFont);
    return bold ? heavy : medium;
}
constexpr float kCapital = 0.7f; // the height of its capitals, of the em

int ours(uint32_t code) { return face(false).ok && face(true).ok ? stbtt_FindGlyphIndex(&face(false).info, int(code)) : 0; }

struct Shape {
    float advance = 0, left = 0, right = 0; // of the em, from the pen
};
Shape shape(uint32_t code, bool bold) {
    const Face &f = face(bold);
    int advance = 0, side = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointHMetrics(&f.info, int(code), &advance, &side);
    stbtt_GetCodepointBox(&f.info, int(code), &x0, &y0, &x1, &y1);
    return {float(advance) * f.unit, float(x0) * f.unit, float(x1) * f.unit};
}
float kern(uint32_t a, uint32_t b, bool bold) {
    const Face &f = face(bold);
    return float(stbtt_GetCodepointKernAdvance(&f.info, int(a), int(b))) * f.unit;
}

// --- The game's font ----------------------------------------------------------------------------------------------

struct File {
    const uint8_t *data;
    size_t size;
    bool has(size_t at, size_t n) const { return at <= size && size - at >= n; }
    uint8_t u8(size_t at) const { return has(at, 1) ? data[at] : 0; }
    uint16_t u16(size_t at) const {
        uint16_t v = 0;
        if (has(at, 2)) std::memcpy(&v, data + at, 2);
        return v;
    }
    uint32_t u32(size_t at) const {
        uint32_t v = 0;
        if (has(at, 4)) std::memcpy(&v, data + at, 4);
        return v;
    }
    bool is(size_t at, const char *mark) const { return has(at, 4) && !std::memcmp(data + at, mark, 4); }
};
constexpr uint16_t kFourBits = 11; // the only format read: 4 bits of alpha
constexpr uint32_t kSheetFields = 32;

struct Places {
    size_t info = 0, sheets = 0; // the FINF and TGLP blocks
    uint32_t base = 0;           // what a pointer of the file counts from: 0 on the cartridge, its address once loaded
};
bool places(const File &f, Places &p) {
    if (!f.is(0, "CFNT") && !f.is(0, "CFNU")) return false;
    p.info = f.u16(6);
    if (!f.is(p.info, "FINF") || !f.has(p.info, 0x1C)) return false;
    p.sheets = p.info + f.u32(p.info + 4);
    if (!f.is(p.sheets, "TGLP") || !f.has(p.sheets, kSheetFields)) return false;
    p.base = f.u32(p.info + 0x10) - 8 - uint32_t(p.sheets);
    return true;
}

int morton(int x, int y) {
    int at = 0;
    for (int i = 0; i < 3; i++) at |= (x >> i & 1) << (2 * i) | (y >> i & 1) << (2 * i + 1);
    return at;
}

constexpr int kInk = 6; // of 15: less is only the smoothed side of a stroke

void read_ink(const File &f, const Font &font, size_t sheet_at, int glyph, Glyph &out) {
    const int place = glyph % (font.columns * font.rows);
    const int x0 = place % font.columns * (font.cell_w + 1) + 1, y0 = place / font.columns * (font.cell_h + 1) + 1;
    int left = font.cell_w, right = 0, top = font.cell_h, bottom = 0;
    for (int y = 0; y < font.cell_h; y++)
        for (int x = 0; x < font.cell_w; x++) {
            const int sx = x0 + x, sy = y0 + y;
            if (sx >= font.sheet_w || sy >= font.sheet_h) continue;
            const size_t texel = size_t(sy / 8 * (font.sheet_w / 8) + sx / 8) * 64 + size_t(morton(sx & 7, sy & 7));
            const int two = f.u8(sheet_at + texel / 2), ink = texel & 1 ? two >> 4 : two & 15;
            if (ink < kInk) continue;
            left = std::min(left, x), right = std::max(right, x + 1), top = std::min(top, y), bottom = std::max(bottom, y + 1);
        }
    if (left >= right) return;
    out.left = float(left), out.right = float(right), out.top = float(top), out.bottom = float(bottom);
}

// Of two letters a font draws the same, the simplest: a capital A is also a Greek one.
void name(Font &font, uint32_t code, uint32_t glyph) {
    if (glyph >= font.glyphs.size()) return;
    const uint32_t letter = plain(code);
    uint32_t &has = font.glyphs[glyph].code;
    if (letter > 0x20 && letter != 0xA0 && letter < 0xFFFF && (!has || letter < has) && ours(letter)) has = letter;
}

} // namespace

uint32_t plain(uint32_t code) {
    if (code == '{') return 0xDF;
    if (code >= 0xFF61 && code <= 0xFF9F) {
        const char *s = game::kEuCharsetHigh[code - 0xFF61];
        if (!s) return code;
        const auto b = [&](int i) { return uint32_t(uint8_t(s[i])); };
        return b(0) >= 0xE0 ? (b(0) & 15) << 12 | (b(1) & 63) << 6 | (b(2) & 63) : (b(0) & 31) << 6 | (b(1) & 63);
    }
    return code >= 0xFF01 && code <= 0xFF5E ? code - 0xFEE0 : code;
}

bool sheets_of(const uint8_t *file, size_t size, uint32_t &pixels, uint32_t &sheet_bytes, uint32_t &count) {
    const File f{file, size};
    Places p;
    if (!places(f, p)) return false;
    sheet_bytes = f.u32(p.sheets + 12), count = f.u16(p.sheets + 16), pixels = f.u32(p.sheets + 28) - p.base;
    return sheet_bytes && count && pixels < 0x01000000u;
}

std::shared_ptr<const Font> read_font(const uint8_t *file, size_t size) {
    const File f{file, size};
    Places p;
    uint32_t pixels = 0, sheet_bytes = 0, count = 0;
    if (!places(f, p) || !sheets_of(file, size, pixels, sheet_bytes, count) || f.u16(p.sheets + 18) != kFourBits) return nullptr;
    auto font = std::make_shared<Font>();
    font->cell_w = f.u8(p.sheets + 8), font->cell_h = f.u8(p.sheets + 9);
    font->columns = f.u16(p.sheets + 20), font->rows = f.u16(p.sheets + 22);
    font->sheet_w = f.u16(p.sheets + 24), font->sheet_h = f.u16(p.sheets + 26), font->sheets = int(count);
    const int each = font->columns * font->rows;
    if (each <= 0 || each > 4096 || count > 256 || font->cell_w < 4 || font->cell_h < 4 || (font->sheet_w | font->sheet_h) & 7) return nullptr;
    if (uint32_t(font->sheet_w) * uint32_t(font->sheet_h) / 2 > sheet_bytes || !f.has(pixels, size_t(sheet_bytes) * count)) return nullptr;
    font->glyphs.resize(size_t(each) * count);

    // which letter each picture is
    size_t at = f.u32(p.info + 0x18) - p.base - 8;
    for (int guard = 0; guard < 256 && f.is(at, "CMAP"); guard++) {
        const uint32_t first = f.u16(at + 8), last = f.u16(at + 10), how = f.u16(at + 12), next = f.u32(at + 16);
        const size_t list = at + 20;
        if (last < first || !f.has(list, how == 1 ? 2 * size_t(last - first + 1) : 2)) break;
        if (how == 0) {
            for (uint32_t c = first; c <= last; c++) name(*font, c, f.u16(list) + c - first);
        } else if (how == 1) {
            for (uint32_t c = first; c <= last; c++) name(*font, c, f.u16(list + 2 * (c - first)));
        } else if (how == 2) {
            const uint32_t n = f.u16(list);
            for (uint32_t i = 0; i < n; i++) name(*font, f.u16(list + 2 + 4 * i), f.u16(list + 4 + 4 * i));
        }
        if (!next || size_t(next - p.base - 8) <= at) break; // they follow each other
        at = next - p.base - 8;
    }
    for (size_t i = 0; i < font->glyphs.size(); i++) {
        Glyph &g = font->glyphs[i];
        if (g.code) read_ink(f, *font, pixels + i / size_t(each) * sheet_bytes, int(i), g);
        if (g.right <= g.left) g.code = 0;
    }
    // the size and the foot of the letters, from capitals that are flat at both ends
    int seen = 0;
    for (const Glyph &g : font->glyphs) {
        if (g.code != 'H' && g.code != 'E' && g.code != 'T' && g.code != 'I') continue;
        font->capital += g.bottom - g.top, font->baseline += g.bottom, seen++;
    }
    if (!seen) return nullptr;
    font->capital /= float(seen), font->baseline /= float(seen);
    return font->capital >= 4 ? font : nullptr;
}

// --- The pictures -------------------------------------------------------------------------------------------------

namespace {
constexpr float kEmStep = 4, kStretchStep = 64; // sizes that close share a picture
constexpr int kPhases = 4;                      // places inside a pixel
constexpr float kLargest = 160;                 // pixels of the em: a letter larger than that is a drawing
} // namespace

void Atlas::clear() {
    pictures_.clear();
    uploads.clear();
    x_ = y_ = row_ = 0;
    full_ = false;
}

void Atlas::begin() {
    if (full_) clear();
}

const Atlas::Picture *Atlas::picture(uint32_t code, bool bold, float em, float stretch, int phase) {
    const Key key{code, bold, int(std::lround(em * kEmStep)), int(std::lround(stretch * kStretchStep)), phase};
    if (const auto it = pictures_.find(key); it != pictures_.end()) return &it->second;
    if (full_) return nullptr;
    const Face &f = face(bold);
    const float down = float(std::get<2>(key)) / kEmStep * f.unit, across = down * float(std::get<3>(key)) / kStretchStep;
    const float shift = float(phase) / float(kPhases);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    const int glyph = stbtt_FindGlyphIndex(&f.info, int(code));
    stbtt_GetGlyphBitmapBoxSubpixel(&f.info, glyph, across, down, shift, 0, &x0, &y0, &x1, &y1);
    Picture p;
    p.w = x1 - x0 + 2, p.h = y1 - y0 + 2, p.left = x0 - 1, p.top = y0 - 1;
    if (p.w > kSide || p.h > kSide) return nullptr;
    if (x_ + p.w > kSide) x_ = 0, y_ += row_, row_ = 0;
    if (y_ + p.h > kSide) {
        full_ = true;
        return nullptr;
    }
    p.x = x_, p.y = y_;
    x_ += p.w, row_ = std::max(row_, p.h);
    Upload u{p.x, p.y, p.w, p.h, std::vector<uint8_t>(size_t(p.w) * size_t(p.h))};
    if (p.w > 2 && p.h > 2)
        stbtt_MakeGlyphBitmapSubpixel(&f.info, &u.alpha[size_t(p.w) + 1], p.w - 2, p.h - 2, p.w, across, down, shift, 0, glyph);
    uploads.push_back(std::move(u));
    return &pictures_.emplace(key, p).first->second;
}

// --- The words ----------------------------------------------------------------------------------------------------

namespace {

float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1]; }

struct Word {
    std::vector<size_t> letters;
    float along[2], foot[2]; // which way the text goes, and its foot: one pixel of the target
    float wide, tall;        // a pixel of the font, in pixels of the target
    float line;              // the baseline, along `foot`
    float start, end;        // of the ink, along `along`
};

constexpr float kGap = 0.34f;                      // of a capital: farther apart, another word
constexpr float kTightest = 0.8f, kWidest = 1.12f; // how much a word is squeezed or stretched to keep its place

} // namespace

std::vector<Placed> write(const std::vector<Letter> &letters, Atlas &atlas) {
    std::vector<Placed> out(letters.size());
    struct Found {
        size_t letter;
        Word word; // it alone
    };
    std::vector<Found> found;
    for (size_t i = 0; i < letters.size(); i++) {
        const Letter &l = letters[i];
        if (!l.font || l.glyph < 0 || size_t(l.glyph) >= l.font->glyphs.size()) continue;
        const Glyph &g = l.font->glyphs[size_t(l.glyph)];
        const float wide = std::sqrt(dot(l.across, l.across)), tall = std::sqrt(dot(l.down, l.down));
        const float em = l.font->capital * tall / kCapital;
        if (!g.code || !(wide > 0) || !(tall > 0) || !(em >= 4 && em <= kLargest)) continue;
        Word w;
        for (int k = 0; k < 2; k++) w.along[k] = l.across[k] / wide, w.foot[k] = l.down[k] / tall;
        // straight along the screen only: a turning letter stays the game's
        const auto straight = [](const float *v) { return std::fabs(v[0]) < 1e-3f || std::fabs(v[1]) < 1e-3f; };
        if (!straight(w.along) || !straight(w.foot) || std::fabs(dot(w.along, w.foot)) > 1e-3f) continue;
        for (int k = 0; k < 2; k++) w.along[k] = std::round(w.along[k]), w.foot[k] = std::round(w.foot[k]);
        w.wide = wide, w.tall = tall;
        const float x = dot(l.at, w.along);
        w.line = dot(l.at, w.foot) + l.font->baseline * tall;
        w.start = x + g.left * wide, w.end = x + g.right * wide;
        w.letters.push_back(i);
        found.push_back({i, std::move(w)});
    }
    // The words, from left to right: the game draws the letters of a sheet together, not in the order of the text.
    std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.word.start < b.word.start; });
    std::vector<Word> words;
    for (Found &f : found) {
        const Letter &l = letters[f.letter];
        Word &w = f.word, *on = nullptr;
        for (Word &b : words) {
            const Letter &last = letters[b.letters.back()];
            const float gap = w.start - b.end;
            if (gap < -0.5f * w.wide || gap > kGap * l.font->capital * w.wide || (on && b.end <= on->end)) continue;
            if (last.target != l.target || last.font->cell_h != l.font->cell_h || last.font->cell_w != l.font->cell_w) continue;
            if (std::fabs(b.wide - w.wide) > 0.02f * w.wide || std::fabs(b.tall - w.tall) > 0.02f * w.tall) continue;
            if (b.along[0] != w.along[0] || b.along[1] != w.along[1] || std::fabs(b.line - w.line) > 0.05f * w.tall) continue;
            on = &b;
        }
        if (on) on->letters.push_back(f.letter), on->end = w.end;
        else words.push_back(std::move(w));
    }
    constexpr bool kBold = false;
    for (const Word &w : words) {
        const Font &font = *letters[w.letters[0]].font;
        const float em = std::round(font.capital * w.tall / kCapital * kEmStep) / kEmStep;
        // the word as our font spaces it
        std::vector<float> pen;
        float x = 0, first = 0, last = 0;
        uint32_t before = 0;
        for (size_t i : w.letters) {
            const uint32_t code = font.glyphs[size_t(letters[i].glyph)].code;
            const Shape s = shape(code, kBold);
            if (before) x += kern(before, code, kBold);
            if (pen.empty()) first = s.left;
            pen.push_back(x);
            last = x + s.right;
            x += s.advance;
            before = code;
        }
        const float wanted = w.end - w.start, natural = std::max((last - first) * em, 0.01f);
        const float ratio = w.wide / w.tall; // the game may draw its font wider than it is tall
        const bool alone = w.letters.size() == 1;
        float stretch = alone ? ratio : std::clamp(wanted / natural, kTightest * ratio, kWidest * ratio);
        stretch = std::round(stretch * kStretchStep) / kStretchStep;
        const float from = w.start + (alone ? (wanted - natural * stretch) / 2 : 0) - first * em * stretch;
        const float line = std::round(w.line);
        for (size_t k = 0; k < w.letters.size(); k++) {
            const float at = from + pen[k] * em * stretch;
            const float quarter = std::round(at * kPhases) / kPhases, whole = std::floor(quarter);
            const int phase = int(std::lround((quarter - whole) * kPhases));
            const Atlas::Picture *p = atlas.picture(font.glyphs[size_t(letters[w.letters[k]].glyph)].code, kBold, em, stretch, phase);
            if (!p) continue;
            Placed &o = out[w.letters[k]];
            const float a = whole + float(p->left), b = line + float(p->top);
            o.ours = true;
            for (int c = 0; c < 2; c++) {
                o.at[c] = w.along[c] * a + w.foot[c] * b;
                o.across[c] = w.along[c] * float(p->w), o.down[c] = w.foot[c] * float(p->h);
            }
            o.u0 = float(p->x) / Atlas::kSide, o.u1 = float(p->x + p->w) / Atlas::kSide;
            o.v0 = float(p->y) / Atlas::kSide, o.v1 = float(p->y + p->h) / Atlas::kSide;
        }
    }
    return out;
}

namespace {
// The pen's place at each letter of a word in the heavy one, for an em of 1, and where its ink starts and ends.
struct Pen {
    std::vector<std::pair<uint32_t, float>> at;
    float first = 0, last = 0;
};
Pen pen_of(const std::string &text) {
    Pen pen;
    float x = 0;
    for (size_t i = 0; i < text.size();) {
        const auto b = [&](size_t k) { return i + k < text.size() ? uint32_t(uint8_t(text[i + k])) : 0u; };
        const size_t n = b(0) < 0x80 ? 1 : b(0) < 0xE0 ? 2 : 3;
        const uint32_t code = n == 1 ? b(0) : n == 2 ? (b(0) & 31) << 6 | (b(1) & 63) : (b(0) & 15) << 12 | (b(1) & 63) << 6 | (b(2) & 63);
        i += n;
        const Shape s = shape(code, true);
        if (pen.at.empty()) pen.first = s.left;
        else x += kern(pen.at.back().first, code, true);
        pen.at.emplace_back(code, x);
        pen.last = x + s.right, x += s.advance;
    }
    return pen;
}
} // namespace

float word_width(const std::string &text, float capital) {
    if (!face(true).ok) return 0;
    const Pen pen = pen_of(text);
    return std::max(0.0f, pen.last - pen.first) * capital / kCapital;
}

void draw_word(const std::string &text, float capital, float start, float end, float foot, std::vector<uint8_t> &cover, int width, int height) {
    const Face &f = face(true);
    if (!f.ok) return;
    const float em = capital / kCapital;
    const auto [pen, first, last] = pen_of(text);
    if (pen.empty() || last <= first) return;
    const float stretch = std::clamp((end - start) / ((last - first) * em), 0.55f, 1.25f);
    for (const auto &[code, at] : pen) {
        const float px = start + (at - first) * em * stretch, whole = std::floor(px);
        const float across = em * f.unit * stretch, down = em * f.unit;
        const int glyph = stbtt_FindGlyphIndex(&f.info, int(code));
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBoxSubpixel(&f.info, glyph, across, down, px - whole, 0, &x0, &y0, &x1, &y1);
        if (x1 <= x0 || y1 <= y0) continue;
        std::vector<uint8_t> ink(size_t(x1 - x0) * size_t(y1 - y0));
        stbtt_MakeGlyphBitmapSubpixel(&f.info, ink.data(), x1 - x0, y1 - y0, x1 - x0, across, down, px - whole, 0, glyph);
        for (int y = y0; y < y1; y++)
            for (int k = x0; k < x1; k++) {
                const int tx = int(whole) + k, ty = int(std::lround(foot)) + y;
                if (tx < 0 || ty < 0 || tx >= width || ty >= height) continue;
                uint8_t &to = cover[size_t(ty) * size_t(width) + size_t(tx)];
                to = std::max(to, ink[size_t(y - y0) * size_t(x1 - x0) + size_t(k - x0)]);
            }
    }
}

} // namespace letters
