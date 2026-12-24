// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "letters.h"

#include "game/european_letters.h"
#include "letters_font.h"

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

constexpr uint32_t kRgba4 = 4, kA4 = 11;
constexpr size_t kFinf = 0x14, kTglp = 0x34; // the font's own sections, always at these places
constexpr float kInk = 40.0f / 255.0f;       // fainter than that is the edge of a letter, not a part of it

uint32_t le16(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

const stbtt_fontinfo &our_font() {
    static const stbtt_fontinfo font = [] {
        stbtt_fontinfo f{};
        stbtt_InitFont(&f, kLettersFont, 0);
        return f;
    }();
    return font;
}

// The letter that a code of the game's font shows: the narrow katakana are the European letters, and the wide forms
// are drawn as the plain ones.
uint32_t shown(uint32_t code) {
    if (code >= 0xFF61 && code <= 0xFF9F) {
        const char *s = game::kEuCharsetHigh[code - 0xFF61];
        if (!s) return 0;
        const auto *p = reinterpret_cast<const uint8_t *>(s);
        return p[0] < 0xE0 ? (p[0] & 0x1Fu) << 6 | (p[1] & 0x3Fu) : (p[0] & 0xFu) << 12 | (p[1] & 0x3Fu) << 6 | (p[2] & 0x3Fu);
    }
    if (code >= 0xFF01 && code <= 0xFF5E) return code - 0xFF01 + 0x21;
    return code;
}

struct Box {
    float left, top, right, bottom;
    float width() const { return right - left; }
    float height() const { return bottom - top; }
};

// Where the ink of a cell is, to a part of a pixel: the lighter a border column or row, the less of it is covered.
bool ink_box(const std::vector<float> &ink, int w, int h, Box &out) {
    std::vector<float> column(size_t(w), 0.0f), row(size_t(h), 0.0f);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const float v = ink[size_t(y * w + x)];
            column[size_t(x)] = std::max(column[size_t(x)], v), row[size_t(y)] = std::max(row[size_t(y)], v);
        }
    const auto ends = [](const std::vector<float> &v, float &from, float &to) {
        const int n = int(v.size());
        int a = 0, b = n - 1;
        while (a < n && v[size_t(a)] < kInk) a++;
        while (b >= 0 && v[size_t(b)] < kInk) b--;
        if (a > b) return false;
        from = float(a) + 1.0f - v[size_t(a)], to = float(b) + v[size_t(b)];
        if (a == b) from = float(a) + (1.0f - v[size_t(a)]) / 2.0f, to = float(a) + (1.0f + v[size_t(a)]) / 2.0f;
        return true;
    };
    return ends(column, out.left, out.right) && ends(row, out.top, out.bottom);
}

} // namespace

bool may_be_sheet(uint32_t format, uint32_t width, uint32_t height) {
    return (format == kA4 && width * height == 4096 && (width == 32 || width == 256)) ||
           ((format == kA4 || format == kRgba4) && width * height == 8192 && width == 256) ||
           (format == kRgba4 && width == 256 && height == 64);
}

size_t font_size(const uint8_t *h) {
    if (std::memcmp(h, "CFN", 3) != 0 || (h[3] != 'T' && h[3] != 'U') || le16(h + 6) != kFinf) return 0;
    if (std::memcmp(h + kFinf, "FINF", 4) != 0 || std::memcmp(h + kTglp, "TGLP", 4) != 0) return 0;
    const uint32_t size = le32(h + 12);
    return size > kHeaderSize && size < 0x200000 ? size : 0;
}

bool read_sheet(const uint8_t *font, size_t size, int index, uint32_t width, uint32_t height, Sheet &out) {
    if (size < kHeaderSize || font_size(font) == 0 || index < 0) return false;
    const uint8_t *t = font + kTglp + 8;
    const uint32_t sheets = le16(t + 8), format = le16(t + 10), columns = le16(t + 12), rows = le16(t + 14);
    if (uint32_t(index) >= sheets || le16(t + 16) != width || le16(t + 18) != height) return false;
    out = {};
    out.cell_w = t[0], out.cell_h = t[1], out.columns = int(columns), out.rows = int(rows);
    out.outlined = format == kRgba4;
    if (!out.cell_w || !out.cell_h || !columns || !rows || columns * (t[0] + 1u) > width || rows * (t[1] + 1u) > height) return false;
    const uint32_t cells = columns * rows, first = uint32_t(index) * cells;
    out.codes.assign(cells, 0);
    // the tables come after the sheets; the game turns the links between them into addresses, so they are walked
    uint32_t visited = 0; // a damaged font could go over the same letters without end
    const auto put = [&](uint32_t glyph, uint32_t code) {
        visited++;
        if (glyph >= first && glyph < first + cells && !out.codes[glyph - first]) out.codes[glyph - first] = code;
    };
    size_t at = kTglp;
    while (at + 8 <= size && visited < 0x40000) {
        const uint8_t *s = font + at;
        const uint32_t length = le32(s + 4);
        if (length < 8 || length > size - at) break;
        if (std::memcmp(s, "CMAP", 4) == 0 && length >= 24) {
            const uint32_t from = le16(s + 8), to = le16(s + 10), kind = le16(s + 12);
            if (kind == 0) {
                for (uint32_t c = from; c <= to; c++) put(c - from + le16(s + 20), c);
            } else if (kind == 1) {
                for (uint32_t c = from; c <= to && 20 + (c - from) * 2 + 2 <= length; c++) put(le16(s + 20 + (c - from) * 2), c);
            } else if (kind == 2) {
                const uint32_t n = le16(s + 20);
                for (uint32_t i = 0; i < n && 22 + i * 4 + 4 <= length; i++) put(le16(s + 24 + i * 4), le16(s + 22 + i * 4));
            }
        }
        at += length;
    }
    return true;
}

void write(const Sheet &sheet, const uint8_t *original, uint32_t width, uint32_t height, int scale, uint8_t *picture) {
    const stbtt_fontinfo &font = our_font();
    int hx0, hy0, hx1, hy1;
    if (!stbtt_GetCodepointBox(&font, 'H', &hx0, &hy0, &hx1, &hy1)) return;
    const int cw = sheet.cell_w, ch = sheet.cell_h;
    const auto cell_ink = [&](size_t cell, std::vector<float> &ink) {
        const int x0 = int(cell) % sheet.columns * (cw + 1) + 1, y0 = int(cell) / sheet.columns * (ch + 1) + 1;
        ink.assign(size_t(cw * ch), 0.0f);
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) {
                if (uint32_t(x0 + x) >= width || uint32_t(y0 + y) >= height) continue;
                const uint8_t *p = original + (size_t(y0 + y) * width + size_t(x0 + x)) * 4;
                ink[size_t(y * cw + x)] = float(p[3]) / 255.0f * (sheet.outlined ? float(p[1]) / 255.0f : 1.0f);
            }
    };
    std::vector<float> ink;
    std::vector<uint8_t> shape, around;
    for (size_t cell = 0; cell < sheet.codes.size(); cell++) {
        const uint32_t code = shown(sheet.codes[cell]);
        const int glyph = code > ' ' ? stbtt_FindGlyphIndex(&font, int(code)) : 0;
        int gx0, gy0, gx1, gy1;
        Box box;
        if (!glyph || !stbtt_GetGlyphBox(&font, glyph, &gx0, &gy0, &gx1, &gy1) || gx1 <= gx0 || gy1 <= gy0) continue;
        cell_ink(cell, ink);
        if (!ink_box(ink, cw, ch, box)) continue;
        // the place and the size of the game's letter
        const float s = float(scale), sx = box.width() * s / float(gx1 - gx0), sy = box.height() * s / float(gy1 - gy0);
        const int w = cw * scale, h = ch * scale;
        int bx0, by0, bx1, by1;
        const float fx = box.left * s - float(gx0) * sx, fy = box.bottom * s + float(gy0) * sy; // of the letter's origin
        const float shift_x = fx - std::floor(fx), shift_y = fy - std::floor(fy);
        stbtt_GetGlyphBitmapBoxSubpixel(&font, glyph, sx, sy, shift_x, shift_y, &bx0, &by0, &bx1, &by1);
        const int gw = bx1 - bx0, gh = by1 - by0;
        if (gw <= 0 || gh <= 0) continue;
        std::vector<uint8_t> drawn(size_t(gw * gh));
        stbtt_MakeGlyphBitmapSubpixel(&font, drawn.data(), gw, gh, gw, sx, sy, shift_x, shift_y, glyph);
        shape.assign(size_t(w * h), 0);
        const int ox = int(std::floor(fx)) + bx0, oy = int(std::floor(fy)) + by0;
        for (int y = 0; y < gh; y++)
            for (int x = 0; x < gw; x++)
                if (ox + x >= 0 && ox + x < w && oy + y >= 0 && oy + y < h) shape[size_t((oy + y) * w + ox + x)] = drawn[size_t(y * gw + x)];
        around = shape;
        if (sheet.outlined) // one of the game's pixels, all around
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    for (int j = -scale; j <= scale; j++)
                        for (int i = -scale; i <= scale; i++)
                            if (i * i + j * j <= scale * scale + 1 && x + i >= 0 && x + i < w && y + j >= 0 && y + j < h)
                                around[size_t(y * w + x)] = std::max(around[size_t(y * w + x)], shape[size_t((y + j) * w + x + i)]);
        const size_t x0 = size_t(int(cell) % sheet.columns * (cw + 1) + 1) * size_t(scale);
        const size_t y0 = size_t(int(cell) / sheet.columns * (ch + 1) + 1) * size_t(scale);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                if (x0 + size_t(x) >= size_t(width) * size_t(scale) || y0 + size_t(y) >= size_t(height) * size_t(scale)) continue;
                uint8_t *p = picture + ((y0 + size_t(y)) * width * size_t(scale) + x0 + size_t(x)) * 4;
                const uint8_t a = around[size_t(y * w + x)];
                if (sheet.outlined) p[0] = p[1] = p[2] = a ? uint8_t(shape[size_t(y * w + x)] * 255 / a) : 0;
                p[3] = a; // without an outline, the colour is the one of the whole sheet
            }
    }
}

} // namespace letters
