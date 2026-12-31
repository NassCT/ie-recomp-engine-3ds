// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "letters.h"

#include "frontend/ui/fonts_embedded.h"
#include "game/european_letters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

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

constexpr unsigned char kGameFont[] = {
#include "game_font.inc"
};

struct Outlines {
    stbtt_fontinfo info{};
    bool ok = false;
    float unit = 0; // of the em
    explicit Outlines(const unsigned char *file) {
        const int at = stbtt_GetFontOffsetForIndex(file, 0);
        ok = at >= 0 && stbtt_InitFont(&info, file, at);
        if (ok) unit = stbtt_ScaleForMappingEmToPixels(&info, 1);
    }
};
const Outlines &face(Face which) {
    static const Outlines medium(kTextFont), heavy(kBoldFont), game(kGameFont);
    return which == Face::Bold ? heavy : which == Face::Game ? game : medium;
}
constexpr float kCapital = 0.7f;               // the height of its capitals, of the em
constexpr float kGameCapital = 1490.0f / 2048; // the same of kGameFont

int ours(uint32_t code) {
    const bool ok = face(Face::Text).ok && face(Face::Bold).ok && face(Face::Game).ok;
    return ok ? stbtt_FindGlyphIndex(&face(Face::Text).info, int(code)) : 0;
}

struct Shape {
    float advance = 0, left = 0, right = 0; // of the em, from the pen
};
Shape shape(uint32_t code, Face which) {
    const Outlines &f = face(which);
    int advance = 0, side = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointHMetrics(&f.info, int(code), &advance, &side);
    stbtt_GetCodepointBox(&f.info, int(code), &x0, &y0, &x1, &y1);
    return {float(advance) * f.unit, float(x0) * f.unit, float(x1) * f.unit};
}
float kern(uint32_t a, uint32_t b, Face which) {
    const Outlines &f = face(which);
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
constexpr uint16_t kFourBits = 11, kColours = 4; // the formats read: 4 bits of alpha, or 4 of each colour (an outlined font)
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

// Finds how to draw our outline so that it gives the picture of the cartridge again: the game's letters were outlines
// once, turned into these pixels. `ink`: how much of each pixel of the cell is covered. The size and the foot are the
// same for all the letters, so that a line stays straight; only a sign can have its own.
class Tracer {
public:
    Tracer(int cell_w, int cell_h, float capital, float baseline) : w_(cell_w), h_(cell_h), capital_(capital), baseline_(baseline) {}

    void trace(const std::vector<float> &ink, Glyph &g) {
        const Outlines &f = face(Face::Game);
        const int glyph = stbtt_FindGlyphIndex(&f.info, int(g.code));
        if (!glyph) return;
        const float scale = capital_ * kFine / kGameCapital * f.unit;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBox(&f.info, glyph, scale, scale, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0 || gw > 64 * kFine || gh > 64 * kFine) return;
        std::vector<uint8_t> drawn(size_t(gw) * size_t(gh));
        stbtt_MakeGlyphBitmap(&f.info, drawn.data(), gw, gh, gw, scale, scale, glyph);
        // the sum of all that is above and to the left of a point: what a pixel covers is four of them
        sums_.assign(size_t(gw + 1) * size_t(gh + 1), 0.0f);
        sw_ = gw + 1, sh_ = gh + 1, left_ = float(x0), top_ = float(y0);
        for (int y = 0; y < gh; y++) {
            float row = 0;
            for (int x = 0; x < gw; x++) {
                row += float(drawn[size_t(y) * size_t(gw) + size_t(x)]) / 255.0f;
                sums_[size_t(y + 1) * size_t(sw_) + size_t(x + 1)] = sums_[size_t(y) * size_t(sw_) + size_t(x + 1)] + row;
            }
        }
        float all = 0;
        for (float v : ink) all += v * v;
        if (all <= 0) return;
        const bool letter = (g.code >= '0' && g.code <= '9') || (g.code | 32) - 'a' < 26u ||
                            (g.code >= 0xC0 && g.code <= 0x178 && g.code != 0xD7 && g.code != 0xF7);
        const bool small = (g.code >= 'a' && g.code <= 'z') || (g.code >= 0xDF && g.code <= 0xFF) || g.code == 0x153;
        float at[4] = {0, -0.1f, 1, small ? 0.975f : 1.01f}; // pen, foot, wide, tall
        float best = 1e9f;
        for (float pen = -3; pen <= (letter ? 4.0f : 9.0f); pen += 0.5f)
            for (float foot = letter ? 0.0f : -7.0f; foot <= (letter ? 0.0f : 4.0f); foot += 0.5f) {
                const float to[4] = {pen, at[1] + foot, 1, at[3]};
                if (const float e = far(ink, to); e < best) best = e, start_[0] = pen, start_[1] = to[1];
            }
        at[0] = start_[0], at[1] = start_[1];
        float step[4] = {0.25f, letter ? 0 : 0.25f, 0.08f, letter ? 0 : 0.08f};
        for (int turn = 0; turn < 6; turn++) {
            for (bool better = true; better;) {
                better = false;
                for (int i = 0; i < 4; i++)
                    for (float way : {step[i], -step[i]}) {
                        if (way == 0) continue;
                        float to[4] = {at[0], at[1], at[2], at[3]};
                        to[i] += way;
                        if (to[2] < (letter ? 0.85f : 0.6f) || to[2] > (letter ? 1.2f : 1.6f) || to[3] < 0.75f || to[3] > 1.25f) continue;
                        if (const float e = far(ink, to); e < best - 1e-5f) best = e, at[i] = to[i], better = true;
                    }
            }
            for (float &s : step) s /= 2;
        }
        g.pen = at[0], g.foot = at[1], g.wide = at[2], g.tall = at[3];
        g.traced = best < (letter && g.code < 0x80 ? 0.3f : 0.5f) * all; // else it is not the same letter: it stays the game's
    }

private:
    static constexpr int kFine = 8;       // our outline is drawn so many times finer
    int w_, h_, sw_ = 0, sh_ = 0;
    float capital_, baseline_, left_ = 0, top_ = 0, start_[2] = {};
    std::vector<float> sums_;

    float sum(float x, float y) const {
        x = std::clamp(x, 0.0f, float(sw_ - 1)), y = std::clamp(y, 0.0f, float(sh_ - 1));
        const int i = std::min(int(x), sw_ - 2), j = std::min(int(y), sh_ - 2);
        const float a = x - float(i), b = y - float(j);
        const float *p = &sums_[size_t(j) * size_t(sw_) + size_t(i)], *q = p + sw_;
        return (p[0] * (1 - a) + p[1] * a) * (1 - b) + (q[0] * (1 - a) + q[1] * a) * b;
    }
    float far(const std::vector<float> &ink, const float *to) const {
        const float each = to[2] * to[3] / float(kFine * kFine);
        const auto gx = [&](int x) { return (float(x) - to[0]) / to[2] * kFine - left_; };
        const auto gy = [&](int y) { return (float(y) - baseline_ - to[1]) / to[3] * kFine - top_; };
        float e = 0;
        for (int y = 0; y < h_; y++) {
            const float y0 = gy(y), y1 = gy(y + 1);
            float last = sum(gx(0), y1) - sum(gx(0), y0);
            for (int x = 0; x < w_; x++) {
                const float next = sum(gx(x + 1), y1) - sum(gx(x + 1), y0);
                const float d = (next - last) * each - ink[size_t(y) * size_t(w_) + size_t(x)];
                e += d * d, last = next;
            }
        }
        return e;
    }
};

constexpr int kInk = 6; // of 15: less is only the smoothed side of a stroke

void read_ink(const File &f, const Font &font, size_t sheet_at, int glyph, Glyph &out, std::vector<float> &cover) {
    cover.assign(size_t(font.cell_w) * size_t(font.cell_h), 0.0f);
    const int place = glyph % (font.columns * font.rows);
    const int x0 = place % font.columns * (font.cell_w + 1) + 1, y0 = place / font.columns * (font.cell_h + 1) + 1;
    int left = font.cell_w, right = 0, top = font.cell_h, bottom = 0;
    for (int y = 0; y < font.cell_h; y++)
        for (int x = 0; x < font.cell_w; x++) {
            const int sx = x0 + x, sy = y0 + y;
            if (sx >= font.sheet_w || sy >= font.sheet_h) continue;
            const size_t texel = size_t(sy / 8 * (font.sheet_w / 8) + sx / 8) * 64 + size_t(morton(sx & 7, sy & 7));
            int ink;
            if (font.outlined) { // white on black: the letter is what is light
                const int rgba = f.u16(sheet_at + 2 * texel);
                ink = ((rgba >> 8 & 15) * (rgba & 15) + 7) / 15;
            } else {
                const int two = f.u8(sheet_at + texel / 2);
                ink = texel & 1 ? two >> 4 : two & 15;
            }
            cover[size_t(y) * size_t(font.cell_w) + size_t(x)] = float(ink) / 15.0f;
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

const unsigned char *game_font(size_t &size) {
    size = sizeof kGameFont;
    return kGameFont;
}

uint32_t plain(uint32_t code) {
    if (code == '{') return 0xDF;
    if (code == '|') return 0x178;
    if (code == '}') return 0xAA;
    if (code == '~') return 0xBA;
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

// How far the pen goes after an outline, in pixels of the font.
static float moves(const Font &font, const Glyph &g) { return shape(g.code, Face::Game).advance * font.capital / kGameCapital * g.wide; }

std::shared_ptr<const Font> read_font(const uint8_t *file, size_t size) {
    const File f{file, size};
    Places p;
    uint32_t pixels = 0, sheet_bytes = 0, count = 0;
    if (!places(f, p) || !sheets_of(file, size, pixels, sheet_bytes, count)) return nullptr;
    const uint16_t format = f.u16(p.sheets + 18);
    if (format != kFourBits && format != kColours) return nullptr;
    auto font = std::make_shared<Font>();
    font->outlined = format == kColours;
    font->cell_w = f.u8(p.sheets + 8), font->cell_h = f.u8(p.sheets + 9);
    font->columns = f.u16(p.sheets + 20), font->rows = f.u16(p.sheets + 22);
    font->sheet_w = f.u16(p.sheets + 24), font->sheet_h = f.u16(p.sheets + 26), font->sheets = int(count);
    const int each = font->columns * font->rows;
    if (each <= 0 || each > 4096 || count > 256 || font->cell_w < 4 || font->cell_h < 4 || (font->sheet_w | font->sheet_h) & 7) return nullptr;
    if (uint64_t(font->sheet_w) * uint32_t(font->sheet_h) * (font->outlined ? 4 : 1) / 2 > sheet_bytes || !f.has(pixels, size_t(sheet_bytes) * count)) return nullptr;
    font->glyphs.resize(size_t(each) * count);

    // which letter each picture is
    size_t at = f.u32(p.info + 0x18) - p.base - 8;
    size_t codes = 0; // seen so far: a broken file must not take long
    for (int guard = 0; guard < 256 && f.is(at, "CMAP"); guard++) {
        const uint32_t first = f.u16(at + 8), last = f.u16(at + 10), how = f.u16(at + 12), next = f.u32(at + 16);
        const size_t list = at + 20;
        if (last < first || !f.has(list, how == 1 ? 2 * size_t(last - first + 1) : 2)) break;
        if (how != 2 && (codes += last - first + 1) > 0x10000) break; // there are no more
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
    std::vector<float> cover;
    for (size_t i = 0; i < font->glyphs.size(); i++) {
        Glyph &g = font->glyphs[i];
        if (g.code) read_ink(f, *font, pixels + i / size_t(each) * sheet_bytes, int(i), g, cover);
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
    if (font->capital < 4) return nullptr;
    // a hundred milliseconds of work, shared out: the game waits for it once for each font
    const size_t hands = std::clamp<size_t>(std::thread::hardware_concurrency(), 1, 8);
    face(Face::Game); // read before they start
    const auto trace = [&](size_t hand) {
        Tracer tracer(font->cell_w, font->cell_h, font->capital, font->baseline);
        std::vector<float> ink;
        for (size_t i = hand; i < font->glyphs.size(); i += hands) {
            Glyph &g = font->glyphs[i];
            if (!g.code) continue;
            Glyph same = g;
            read_ink(f, *font, pixels + i / size_t(each) * sheet_bytes, int(i), same, ink);
            tracer.trace(ink, g);
        }
    };
    std::vector<std::thread> others;
    for (size_t hand = 1; hand < hands; hand++) others.emplace_back(trace, hand);
    trace(0);
    for (std::thread &t : others) t.join();
    // how far the game moves its pen, in whole pixels: over the small letters, a little more or less than the outlines do
    const size_t widths = f.u32(p.info + 0x14) - p.base - 8;
    float more = 0;
    int counted = 0;
    if (f.is(widths, "CWDH")) {
        const uint32_t first = f.u16(widths + 8), last = f.u16(widths + 10);
        for (uint32_t i = first; i <= last && i < font->glyphs.size(); i++) {
            Glyph &g = font->glyphs[i];
            const size_t of = widths + 16 + 3 * size_t(i - first);
            if (!f.has(of, 3)) break;
            g.before = float(int8_t(f.u8(of))), g.advance = float(f.u8(of + 2));
            if (g.code < 'a' || g.code > 'z' || !g.traced) continue;
            more += g.advance - moves(*font, g), counted++;
        }
    }
    if (counted) font->apart = std::clamp(more / float(counted), -1.0f, 2.0f);
    return font;
}

// --- The pictures -------------------------------------------------------------------------------------------------

namespace {
constexpr float kEmStep = 4, kStretchStep = 64; // sizes that close share a picture
constexpr int kPhases = 4;                      // places inside a pixel
constexpr float kLargest = 160;                 // pixels of the em: a letter larger than that is a drawing
} // namespace

std::vector<uint8_t> widened(const std::vector<uint8_t> &ink, int w, int h, float reach) {
    struct Step {
        int x, y;
        float part;
    };
    std::vector<Step> ring;
    const int r = int(std::ceil(reach));
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (const float part = std::clamp(reach + 0.5f - std::sqrt(float(x * x + y * y)), 0.0f, 1.0f); part > 0) ring.push_back({x, y, part});
    std::vector<float> out(ink.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t v = ink[size_t(y) * size_t(w) + size_t(x)];
            if (!v) continue;
            // in the middle of the ink, a pixel next to it is closer to all that is around
            const uint8_t *p = &ink[size_t(y) * size_t(w) + size_t(x)];
            if (v == 255 && x > 0 && y > 0 && x + 1 < w && y + 1 < h && p[-1] == 255 && p[1] == 255 && p[-w] == 255 && p[w] == 255) continue;
            for (const Step &s : ring) {
                const int tx = x + s.x, ty = y + s.y;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                float &to = out[size_t(ty) * size_t(w) + size_t(tx)];
                to = std::max(to, float(v) * s.part);
            }
        }
    std::vector<uint8_t> alpha(ink.size());
    for (size_t i = 0; i < alpha.size(); i++) alpha[i] = uint8_t(std::lround(std::max(out[i], float(ink[i]))));
    return alpha;
}

void Atlas::clear() {
    pictures_.clear();
    uploads.clear();
    x_ = y_ = row_ = 0;
    full_ = false;
}

void Atlas::begin() {
    if (full_) clear();
}

const Atlas::Picture *Atlas::picture(uint32_t code, Face which, float em, float stretch, int phase, float rim) {
    const Key key{code, which, int(std::lround(em * kEmStep)), int(std::lround(stretch * kStretchStep)), phase, int(std::lround(rim * kEmStep))};
    if (const auto it = pictures_.find(key); it != pictures_.end()) return &it->second;
    if (full_) return nullptr;
    const Outlines &f = face(which);
    const float down = float(std::get<2>(key)) / kEmStep * f.unit, across = down * float(std::get<3>(key)) / kStretchStep;
    const float shift = float(phase) / float(kPhases);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    const int glyph = stbtt_FindGlyphIndex(&f.info, int(code));
    stbtt_GetGlyphBitmapBoxSubpixel(&f.info, glyph, across, down, shift, 0, &x0, &y0, &x1, &y1);
    Picture p;
    const float reach = float(std::get<5>(key)) / kEmStep;
    const int edge = 1 + int(std::ceil(reach)); // the transparent pixel, and the outline
    p.w = x1 - x0 + 2 * edge, p.h = y1 - y0 + 2 * edge, p.left = x0 - edge, p.top = y0 - edge;
    if (p.w > kSide || p.h > kSide) return nullptr;
    if (x_ + p.w > kSide) x_ = 0, y_ += row_, row_ = 0;
    if (y_ + p.h > kSide) {
        full_ = true;
        return nullptr;
    }
    p.x = x_, p.y = y_;
    x_ += p.w, row_ = std::max(row_, p.h);
    Upload u{p.x, p.y, p.w, p.h, std::vector<uint8_t>(size_t(p.w) * size_t(p.h)), {}};
    if (x1 > x0 && y1 > y0)
        stbtt_MakeGlyphBitmapSubpixel(&f.info, &u.alpha[(size_t(p.w) + 1) * size_t(edge)], x1 - x0, y1 - y0, p.w, across, down, shift, 0, glyph);
    if (reach > 0) u.white = u.alpha, u.alpha = widened(u.white, p.w, p.h, reach);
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

constexpr float kEven = 0.8f;                      // of a pixel of the font
constexpr float kGap = 0.34f;                      // of a capital: farther apart, another word
constexpr float kTightest = 0.8f, kWidest = 1.12f; // how much a word is squeezed or stretched to keep its place

} // namespace

std::vector<Placed> write(const std::vector<Letter> &letters, Atlas &atlas, Look look) {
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
    const auto place = [&](size_t letter, const Word &w, Face which, float em, float stretch, float at, float line, float rim) {
        const float quarter = std::round(at * kPhases) / kPhases, whole = std::floor(quarter);
        const uint32_t code = letters[letter].font->glyphs[size_t(letters[letter].glyph)].code;
        const Atlas::Picture *p = atlas.picture(code, which, em, stretch, int(std::lround((quarter - whole) * kPhases)), rim);
        if (!p) return;
        Placed &o = out[letter];
        const float a = whole + float(p->left), b = line + float(p->top);
        o.ours = true;
        for (int c = 0; c < 2; c++) {
            o.at[c] = w.along[c] * a + w.foot[c] * b;
            o.across[c] = w.along[c] * float(p->w), o.down[c] = w.foot[c] * float(p->h);
        }
        o.u0 = float(p->x) / Atlas::kSide, o.u1 = float(p->x + p->w) / Atlas::kSide;
        o.v0 = float(p->y) / Atlas::kSide, o.v1 = float(p->y + p->h) / Atlas::kSide;
    };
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
            if (last.target != l.target || last.font != l.font) continue;
            if (std::fabs(b.wide - w.wide) > 0.02f * w.wide || std::fabs(b.tall - w.tall) > 0.02f * w.tall) continue;
            if (b.along[0] != w.along[0] || b.along[1] != w.along[1] || std::fabs(b.line - w.line) > 0.05f * w.tall) continue;
            on = &b;
        }
        if (on) on->letters.push_back(f.letter), on->end = w.end;
        else words.push_back(std::move(w));
    }
    if (look == Look::Game) { // each letter where it is
        for (const Word &w : words) {
            const Font &font = *letters[w.letters[0]].font;
            float off = 0; // how far the last letter was moved from the game's place, in pixels of the font
            const Glyph *last = nullptr;
            float was = 0;
            for (size_t k = 0; k < w.letters.size(); k++) {
                const Letter &l = letters[w.letters[k]];
                const Glyph &g = font.glyphs[size_t(l.glyph)];
                const float cell = dot(l.at, w.along) / w.wide;
                if (!g.traced) {
                    last = nullptr;
                    continue;
                }
                // The game moves its pen by whole pixels, which leaves uneven holes in a word: here they are even, and a
                // letter less than a pixel away. Only what comes before counts: nothing moves while a text appears.
                if (last && last->advance > 0) {
                    const float added = (cell - g.before) - (was - last->before) - last->advance; // by the text, to all of them
                    const float even = was + last->pen + off + moves(font, *last) + font.apart + added;
                    off = std::clamp(even - (cell + g.pen), -kEven, kEven);
                } else off = 0;
                last = &g, was = cell;
                const float pen = (cell + g.pen + off) * w.wide;
                const float em = font.capital * w.tall * g.tall / kGameCapital, stretch = g.wide * w.wide / (g.tall * w.tall);
                place(w.letters[k], w, Face::Game, em, stretch, pen, std::round(w.line + g.foot * w.tall), font.outlined ? w.tall : 0);
            }
        }
        return out;
    }
    constexpr Face kFace = Face::Text;
    for (const Word &w : words) {
        const Font &font = *letters[w.letters[0]].font;
        const float em = std::round(font.capital * w.tall / kCapital * kEmStep) / kEmStep;
        // the word as our font spaces it
        std::vector<float> pen;
        float x = 0, first = 0, last = 0;
        uint32_t before = 0;
        for (size_t i : w.letters) {
            const uint32_t code = font.glyphs[size_t(letters[i].glyph)].code;
            const Shape s = shape(code, kFace);
            if (before) x += kern(before, code, kFace);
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
            place(w.letters[k], w, kFace, em, stretch, from + pen[k] * em * stretch, line, font.outlined ? w.tall : 0);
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
Pen pen_of(const std::string &text, Face which) {
    Pen pen;
    float x = 0;
    for (size_t i = 0; i < text.size();) {
        const auto b = [&](size_t k) { return i + k < text.size() ? uint32_t(uint8_t(text[i + k])) : 0u; };
        const size_t n = b(0) < 0x80 ? 1 : b(0) < 0xE0 ? 2 : 3;
        const uint32_t code = n == 1 ? b(0) : n == 2 ? (b(0) & 31) << 6 | (b(1) & 63) : (b(0) & 15) << 12 | (b(1) & 63) << 6 | (b(2) & 63);
        i += n;
        const Shape s = shape(code, which);
        if (pen.at.empty()) pen.first = s.left;
        else x += kern(pen.at.back().first, code, which);
        pen.at.emplace_back(code, x);
        pen.last = x + s.right, x += s.advance;
    }
    return pen;
}

void draw(const std::string &text, Face which, float em, float start, float stretch, float apart, float foot, std::vector<uint8_t> &cover, int width, int height) {
    const Outlines &f = face(which);
    const Pen pen = pen_of(text, which);
    for (size_t i = 0; i < pen.at.size(); i++) {
        const auto [code, at] = pen.at[i];
        const float px = start + (at - pen.first) * em * stretch + float(i) * apart, whole = std::floor(px);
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
} // namespace

bool can_write(const std::string &text) {
    const Pen pen = pen_of(text, Face::Game);
    return std::all_of(pen.at.begin(), pen.at.end(), [](const auto &letter) { return stbtt_FindGlyphIndex(&face(Face::Game).info, int(letter.first)) != 0; });
}

float stroke(float capital, bool heavy) {
    const Shape l = shape('l', heavy ? Face::Bold : Face::Game);
    return (l.right - l.left) * capital / (heavy ? kCapital : kGameCapital);
}

float word_width(const std::string &text, float capital) {
    if (!face(Face::Bold).ok) return 0;
    const Pen pen = pen_of(text, Face::Bold);
    return std::max(0.0f, pen.last - pen.first) * capital / kCapital;
}

void draw_word(const std::string &text, float capital, float start, float end, float foot, std::vector<uint8_t> &cover, int width, int height, bool fill, bool title) {
    if (!face(Face::Bold).ok) return;
    const float em = capital / kCapital, natural = word_width(text, capital);
    if (natural <= 0) return;
    const float stretch = std::clamp((end - start) / natural, title ? 0.35f : 0.55f, title ? 1.45f : fill ? 1.35f : 1.25f), left = end - start - natural * stretch;
    const size_t letters = pen_of(text, Face::Bold).at.size();
    const float apart = fill && left > 0 && letters > 1 ? std::min(left / float(letters - 1), (title ? 0.5f : 0.1f) * capital) : 0;
    if (fill) start += std::max(0.0f, left - apart * float(letters - 1)) / 2;
    draw(text, Face::Bold, em, start, stretch, apart, foot, cover, width, height);
}

void draw_spaced(const std::string &text, float capital, float start, float end, float foot, std::vector<uint8_t> &cover, int width, int height, float widest) {
    if (!face(Face::Game).ok) return;
    const Pen pen = pen_of(text, Face::Game);
    const float em = capital / kGameCapital, natural = (pen.last - pen.first) * em;
    if (natural <= 0) return;
    const float apart = pen.at.size() > 1 ? std::max(0.0f, end - start - natural * widest) / float(pen.at.size() - 1) : 0;
    // thin letters alone (an "I" or "il" is one pixel wide a letter in the game) keep their shape
    const float least = natural < 0.35f * capital * float(pen.at.size()) ? 0.9f : 0.42f;
    const float stretch = std::clamp((end - start) / natural, least, widest), left = start + std::min(0.0f, (end - start - natural * stretch) / 2);
    draw(text, Face::Game, em, left, stretch, apart, foot, cover, width, height);
}

} // namespace letters
