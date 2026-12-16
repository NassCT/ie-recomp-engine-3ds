// Clean-room 3DS BCFNT (CFNU) shared font synthesizer and pointer relocator.
// Rasterizes the project's embedded SIL OFL 1.1 font (Barlow Semi Condensed)
// with stb_truetype into a PICA200 8x8 Morton-tiled A4 glyph sheet wrapped in a
// standard 0x80 shared-font header + CFNU/FINF/TGLP/CWDH/CMAP container.
#include "shared_font.h"

#include "frontend/ui/fonts_embedded.h"
#include "video/color.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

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

namespace hle {
namespace {

constexpr uint32_t SHARED_HEADER_SIZE = 0x80;
constexpr uint16_t CFNU_HEADER_SIZE = 0x14;
constexpr uint32_t BCFNT_VERSION = 0x03000000;
constexpr uint32_t FINF_SIZE = 0x20;

// Standard 3DS shared font metrics (matches the console's 30 px system font scale).
constexpr uint8_t CELL_WIDTH = 24;
constexpr uint8_t CELL_HEIGHT = 30;
constexpr uint8_t BASELINE_POS = 24;
constexpr uint8_t LINE_FEED = 32;
constexpr float FONT_PIXEL_HEIGHT = 26.0f;

constexpr uint16_t SHEET_WIDTH = 512;
constexpr uint16_t SHEET_HEIGHT = 512;
// 1 px empty border before and between every cell, as expected by 3DS BCFNT readers.
constexpr uint16_t CELLS_PER_ROW = (SHEET_WIDTH - 1) / (CELL_WIDTH + 1);    // 20
constexpr uint16_t ROWS_PER_SHEET = (SHEET_HEIGHT - 1) / (CELL_HEIGHT + 1); // 16
constexpr uint32_t GLYPHS_PER_SHEET = uint32_t(CELLS_PER_ROW) * ROWS_PER_SHEET; // 320

// BCFNT TGLP sheet format: 0x0008 = A4 (4-bit alpha, 2 pixels/byte, PICA200 8x8 Morton-tiled).
constexpr uint16_t TGLP_FORMAT_A4 = 0x0008;
constexpr uint32_t SHEET_DATA_ALIGN = 0x80;

constexpr uint16_t CMAP_TYPE_DIRECT = 0;
constexpr uint16_t CMAP_TYPE_SCAN = 2;

struct CharWidthInfo {
    int8_t left = 0;
    uint8_t glyph_width = 0;
    uint8_t char_width = 0;
};

struct GlyphSpec {
    uint16_t codepoint = 0;
    bool star_filled = false;
    bool star_outline = false;
};

// Extra European typography & UI symbols beyond ASCII (0x20..0x7E) and Latin-1 (0xA0..0xFF).
// Kept sorted ascending by UTF-16 codepoint for binary search in CMAP_TYPE_SCAN.
constexpr uint16_t EXTRA_CODEPOINTS[] = {
    0x0152, // Œ
    0x0153, // œ
    0x0160, // Š
    0x0161, // š
    0x0178, // Ÿ
    0x017D, // Ž
    0x017E, // ž
    0x0192, // ƒ
    0x2010, // ‐
    0x2013, // –
    0x2014, // —
    0x2018, // ‘
    0x2019, // ’
    0x201A, // ‚
    0x201C, // “
    0x201D, // ”
    0x201E, // „
    0x2020, // †
    0x2021, // ‡
    0x2022, // •
    0x2026, // …
    0x2030, // ‰
    0x2032, // ′
    0x2033, // ″
    0x2039, // ‹
    0x203A, // ›
    0x20AC, // €
    0x2122, // ™
    0x2212, // −
    0x25CA, // ◊
    0x2605, // ★
    0x2606, // ☆
    0x3000, // ideographic space
};

void write_u8(std::vector<uint8_t> &buf, size_t at, uint8_t v) { buf[at] = v; }
void write_u16(std::vector<uint8_t> &buf, size_t at, uint16_t v) { std::memcpy(&buf[at], &v, 2); }
void write_u32(std::vector<uint8_t> &buf, size_t at, uint32_t v) { std::memcpy(&buf[at], &v, 4); }

uint32_t read_u32(const std::vector<uint8_t> &buf, size_t at) {
    uint32_t v = 0;
    if (at <= buf.size() && buf.size() - at >= 4) std::memcpy(&v, &buf[at], 4);
    return v;
}

size_t align_up(size_t value, size_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

// Writes one 4-bit alpha texel into a PICA200 8x8 Morton-tiled A4 sheet.
// Matches pica::texel(T_A4): even Morton index -> low nibble, odd index -> high nibble.
void set_a4_texel(uint8_t *sheet, uint32_t x, uint32_t y, uint8_t alpha4) {
    const uint32_t idx = pica::tiled_index(x, y, SHEET_WIDTH);
    uint8_t &byte = sheet[idx >> 1];
    if (idx & 1u) {
        byte = uint8_t((byte & 0x0Fu) | ((alpha4 & 0x0Fu) << 4));
    } else {
        byte = uint8_t((byte & 0xF0u) | (alpha4 & 0x0Fu));
    }
}

uint8_t quantize_a4(uint8_t alpha8) { return uint8_t((uint32_t(alpha8) * 15u + 127u) / 255u); }

// Tests whether point (px, py) lies inside a 5-point star centered at (cx, cy).
bool point_in_star(float px, float py, float cx, float cy, float r_outer, float r_inner) {
    constexpr float PI = 3.14159265358979323846f;
    float vx[10], vy[10];
    for (int i = 0; i < 10; ++i) {
        float angle = -PI * 0.5f + float(i) * (PI / 5.0f);
        float r = (i & 1) ? r_inner : r_outer;
        vx[i] = cx + std::cos(angle) * r;
        vy[i] = cy + std::sin(angle) * r;
    }
    bool inside = false;
    for (int i = 0, j = 9; i < 10; j = i++) {
        bool cross = ((vy[i] > py) != (vy[j] > py)) &&
                     (px < (vx[j] - vx[i]) * (py - vy[i]) / (vy[j] - vy[i]) + vx[i]);
        if (cross) inside = !inside;
    }
    return inside;
}

void rasterize_star(uint8_t *sheet, uint32_t cell_x, uint32_t cell_y, bool outline, CharWidthInfo &cwi) {
    constexpr int W = 18;
    constexpr float CX = 9.0f;
    constexpr float CY = float(BASELINE_POS) - 9.0f;
    constexpr float R_OUT = 8.4f;
    constexpr float R_IN = 3.5f;
    constexpr float INNER_SCALE = 0.58f;

    for (int y = 0; y < int(CELL_HEIGHT); ++y) {
        for (int x = 0; x < W; ++x) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    float px = float(x) + (float(sx) + 0.5f) * 0.25f;
                    float py = float(y) + (float(sy) + 0.5f) * 0.25f;
                    bool in_outer = point_in_star(px, py, CX, CY, R_OUT, R_IN);
                    bool lit = outline ? (in_outer && !point_in_star(px, py, CX, CY, R_OUT * INNER_SCALE, R_IN * INNER_SCALE))
                                       : in_outer;
                    if (lit) ++hits;
                }
            }
            if (hits > 0) {
                uint8_t a8 = uint8_t((hits * 255 + 8) / 16);
                set_a4_texel(sheet, cell_x + uint32_t(x), cell_y + uint32_t(y), quantize_a4(a8));
            }
        }
    }
    cwi.left = 1;
    cwi.glyph_width = uint8_t(W);
    cwi.char_width = uint8_t(W + 2);
}

void rasterize_ttf_glyph(const stbtt_fontinfo &info, float scale, int glyph_id, uint8_t *sheet, uint32_t cell_x,
                         uint32_t cell_y, CharWidthInfo &cwi) {
    int adv_raw = 0, lsb_raw = 0;
    stbtt_GetGlyphHMetrics(&info, glyph_id, &adv_raw, &lsb_raw);
    int advance = std::clamp(int(std::lround(float(adv_raw) * scale)), 0, 255);

    int ix0 = 0, iy0 = 0, ix1 = 0, iy1 = 0;
    stbtt_GetGlyphBitmapBox(&info, glyph_id, scale, scale, &ix0, &iy0, &ix1, &iy1);
    int bw = ix1 - ix0;
    int bh = iy1 - iy0;

    if (bw <= 0 || bh <= 0) {
        cwi.left = 0;
        cwi.glyph_width = 0;
        cwi.char_width = uint8_t(advance);
        return;
    }

    std::vector<uint8_t> bitmap(size_t(bw) * size_t(bh), 0);
    stbtt_MakeGlyphBitmap(&info, bitmap.data(), bw, bh, bw, scale, scale, glyph_id);

    const int draw_w = std::min(bw, int(CELL_WIDTH));
    const int dst_y0 = int(BASELINE_POS) + iy0;
    for (int y = 0; y < bh; ++y) {
        int cy = dst_y0 + y;
        if (cy < 0 || cy >= int(CELL_HEIGHT)) continue;
        for (int x = 0; x < draw_w; ++x) {
            uint8_t a8 = bitmap[size_t(y) * size_t(bw) + size_t(x)];
            if (a8 == 0) continue;
            uint8_t a4 = quantize_a4(a8);
            if (a4 > 0) set_a4_texel(sheet, cell_x + uint32_t(x), cell_y + uint32_t(cy), a4);
        }
    }

    cwi.left = int8_t(std::clamp(ix0, -128, 127));
    cwi.glyph_width = uint8_t(draw_w);
    cwi.char_width = uint8_t(std::clamp(std::max(advance, draw_w + std::max(0, ix0)), 1, 255));
}

} // namespace

bool is_valid_shared_font(const std::vector<uint8_t> &font) {
    return font.size() >= SHARED_HEADER_SIZE + CFNU_HEADER_SIZE && font.size() <= SHARED_FONT_MAX_SIZE &&
           (!std::memcmp(&font[SHARED_HEADER_SIZE], "CFNU", 4) || !std::memcmp(&font[SHARED_HEADER_SIZE], "CFNT", 4));
}

bool relocate_shared_font(std::vector<uint8_t> &font, uint32_t address) {
    if (!is_valid_shared_font(font)) return false;

    auto get = [&](size_t at) { return read_u32(font, at); };
    auto put = [&](size_t at, uint32_t v) {
        if (at <= font.size() && font.size() - at >= 4) std::memcpy(&font[at], &v, 4);
    };

    put(0, 2); // status: loaded
    uint16_t header_size = 0;
    std::memcpy(&header_size, &font[SHARED_HEADER_SIZE + 6], 2);
    if (header_size < CFNU_HEADER_SIZE || size_t(SHARED_HEADER_SIZE) + size_t(header_size) > font.size())
        return false;

    size_t finf = 0, tglp = 0;
    const uint32_t block_count = std::min(get(SHARED_HEADER_SIZE + 16), 16u);
    for (size_t at = size_t(SHARED_HEADER_SIZE) + size_t(header_size), n = 0;
         n < block_count && at <= font.size() && font.size() - at >= 8; ++n) {
        if (!std::memcmp(&font[at], "FINF", 4) && !finf) finf = at;
        if (!std::memcmp(&font[at], "TGLP", 4) && !tglp) tglp = at;
        const uint32_t sz = get(at + 4);
        if (sz < 8 || sz > font.size() - at || (finf && tglp)) break;
        at += sz;
    }
    if (!finf || !tglp) return false;
    if (font.size() - finf < 28 || font.size() - tglp < 32) return false;

    const uint32_t delta = address - (get(finf + 16) - uint32_t(tglp + 8));
    auto moved = [&](size_t at) {
        put(at, get(at) + delta);
        return get(at);
    };
    for (size_t f : {size_t(16), size_t(20), size_t(24)}) moved(finf + f);
    moved(tglp + 28);
    for (auto [first, link] : {std::pair{finf + 20, size_t(4)}, std::pair{finf + 24, size_t(8)}}) {
        uint32_t body = get(first);
        for (int i = 0; i < 256 && body >= address; ++i) {
            const uint64_t off64 = uint64_t(body - address) + uint64_t(link);
            if (off64 > font.size() || font.size() - off64 < 4) break;
            const size_t off = size_t(off64);
            if (!get(off)) break;
            body = moved(off);
        }
    }
    return true;
}

std::vector<uint8_t> synthesize_shared_font() {
    stbtt_fontinfo info{};
    const int font_offset = stbtt_GetFontOffsetForIndex(kTextFont, 0);
    if (font_offset < 0 || !stbtt_InitFont(&info, kTextFont, font_offset)) return {};

    const float scale = stbtt_ScaleForPixelHeight(&info, FONT_PIXEL_HEIGHT);
    const int qmark_ttf = stbtt_FindGlyphIndex(&info, '?');
    const int space_ttf = stbtt_FindGlyphIndex(&info, ' ');

    // Build ordered glyph list:
    //   [0]        : fallback glyph ('?')
    //   [1..95]    : ASCII U+0020..U+007E (CMAP #0, DIRECT)
    //   [96..191]  : Latin-1 U+00A0..U+00FF (CMAP #1, DIRECT)
    //   [192..end] : Extra punctuation & European/UI symbols (CMAP #2, SCAN)
    std::vector<GlyphSpec> glyphs;
    glyphs.reserve(256);
    glyphs.push_back({'?', false, false}); // index 0: fallback

    const uint16_t ascii_first_glyph = uint16_t(glyphs.size());
    for (uint16_t cp = 0x0020; cp <= 0x007E; ++cp) glyphs.push_back({cp, false, false});

    const uint16_t latin1_first_glyph = uint16_t(glyphs.size());
    for (uint16_t cp = 0x00A0; cp <= 0x00FF; ++cp) glyphs.push_back({cp, false, false});

    std::vector<std::pair<uint16_t, uint16_t>> scan_entries;
    for (uint16_t cp : EXTRA_CODEPOINTS) {
        uint16_t idx = uint16_t(glyphs.size());
        glyphs.push_back({cp, cp == 0x2605, cp == 0x2606});
        scan_entries.push_back({cp, idx});
    }

    const uint16_t num_glyphs = uint16_t(glyphs.size());
    const uint16_t alter_char_index = uint16_t(ascii_first_glyph + ('?' - 0x0020));
    const uint16_t num_sheets = uint16_t((num_glyphs + GLYPHS_PER_SHEET - 1) / GLYPHS_PER_SHEET);
    const uint32_t sheet_size = uint32_t(SHEET_WIDTH) * uint32_t(SHEET_HEIGHT) / 2u; // A4: 4 bpp

    // Rasterize all glyphs into A4 sheets and collect per-glyph width metrics.
    std::vector<uint8_t> sheet_bytes(size_t(num_sheets) * size_t(sheet_size), 0);
    std::vector<CharWidthInfo> widths(num_glyphs);
    uint8_t max_char_width = 1;

    for (uint16_t gi = 0; gi < num_glyphs; ++gi) {
        const uint32_t sheet_idx = gi / GLYPHS_PER_SHEET;
        const uint32_t local_idx = gi % GLYPHS_PER_SHEET;
        const uint32_t col = local_idx % CELLS_PER_ROW;
        const uint32_t row = local_idx / CELLS_PER_ROW;
        const uint32_t cell_x = 1u + col * (CELL_WIDTH + 1u);
        const uint32_t cell_y = 1u + row * (CELL_HEIGHT + 1u);
        uint8_t *sheet = sheet_bytes.data() + size_t(sheet_idx) * size_t(sheet_size);

        const GlyphSpec &spec = glyphs[gi];
        if (spec.star_filled || spec.star_outline) {
            rasterize_star(sheet, cell_x, cell_y, spec.star_outline, widths[gi]);
        } else if (spec.codepoint == 0x00AD) {
            // Soft hyphen: invisible zero-width character.
            widths[gi] = {0, 0, 0};
        } else if (spec.codepoint == 0x3000) {
            // Ideographic full-width space.
            widths[gi] = {0, 0, 16};
        } else {
            int g = stbtt_FindGlyphIndex(&info, spec.codepoint);
            if (g == 0 && spec.codepoint == 0x00A0) g = space_ttf;
            if (g == 0) g = qmark_ttf;
            rasterize_ttf_glyph(info, scale, g, sheet, cell_x, cell_y, widths[gi]);
        }
        max_char_width = std::max(max_char_width, widths[gi].char_width);
    }

    // Compute section offsets (all relative to start of the 0x80 shared font block).
    const size_t cfnu_off = SHARED_HEADER_SIZE;                                  // 0x0080
    const size_t finf_off = cfnu_off + CFNU_HEADER_SIZE;                         // 0x0094
    const size_t tglp_off = finf_off + FINF_SIZE;                                // 0x00B4
    const size_t sheet_data_off = align_up(tglp_off + 0x20, SHEET_DATA_ALIGN);   // 0x0100
    const size_t tglp_size = (sheet_data_off - tglp_off) + sheet_bytes.size();

    const size_t cwdh_off = align_up(tglp_off + tglp_size, 4);
    const size_t cwdh_size = align_up(16u + size_t(num_glyphs) * 3u, 4);

    const size_t cmap0_off = cwdh_off + cwdh_size;
    const size_t cmap0_size = 0x18; // DIRECT: 20-byte header/body + u16 indexOffset + u16 pad

    const size_t cmap1_off = cmap0_off + cmap0_size;
    const size_t cmap1_size = 0x18; // DIRECT

    const size_t cmap2_off = cmap1_off + cmap1_size;
    const size_t cmap2_size = align_up(22u + scan_entries.size() * 4u, 4); // SCAN

    const size_t total_size = cmap2_off + cmap2_size;
    const uint32_t cfnu_file_size = uint32_t(total_size - SHARED_HEADER_SIZE);

    std::vector<uint8_t> out(total_size, 0);

    // 1. 0x80-byte shared font header.
    write_u32(out, 0x00, 2);              // status: loaded
    write_u32(out, 0x04, 1);              // region: standard (JPN/USA/EUR/AUS)
    write_u32(out, 0x08, cfnu_file_size); // uncompressed BCFNT size

    // 2. CFNU header (0x14 bytes).
    std::memcpy(&out[cfnu_off + 0x00], "CFNU", 4);
    write_u16(out, cfnu_off + 0x04, 0xFEFF);
    write_u16(out, cfnu_off + 0x06, CFNU_HEADER_SIZE);
    write_u32(out, cfnu_off + 0x08, BCFNT_VERSION);
    write_u32(out, cfnu_off + 0x0C, cfnu_file_size);
    write_u16(out, cfnu_off + 0x10, 6); // FINF + TGLP + CWDH + 3 CMAPs
    write_u16(out, cfnu_off + 0x12, 0);

    // 3. FINF block (0x20 bytes).
    const CharWidthInfo def_w = widths[alter_char_index];
    std::memcpy(&out[finf_off + 0x00], "FINF", 4);
    write_u32(out, finf_off + 0x04, FINF_SIZE);
    write_u8(out, finf_off + 0x08, 1); // fontType: texture glyph (TGLP)
    write_u8(out, finf_off + 0x09, LINE_FEED);
    write_u16(out, finf_off + 0x0A, alter_char_index);
    write_u8(out, finf_off + 0x0C, uint8_t(def_w.left));
    write_u8(out, finf_off + 0x0D, def_w.glyph_width);
    write_u8(out, finf_off + 0x0E, def_w.char_width);
    write_u8(out, finf_off + 0x0F, 1); // encoding: UTF-16
    write_u32(out, finf_off + 0x10, uint32_t(tglp_off + 8));
    write_u32(out, finf_off + 0x14, uint32_t(cwdh_off + 8));
    write_u32(out, finf_off + 0x18, uint32_t(cmap0_off + 8));
    write_u8(out, finf_off + 0x1C, CELL_HEIGHT);
    write_u8(out, finf_off + 0x1D, def_w.char_width ? def_w.char_width : 12);
    write_u8(out, finf_off + 0x1E, BASELINE_POS);
    write_u8(out, finf_off + 0x1F, 0);

    // 4. TGLP block.
    std::memcpy(&out[tglp_off + 0x00], "TGLP", 4);
    write_u32(out, tglp_off + 0x04, uint32_t(tglp_size));
    write_u8(out, tglp_off + 0x08, CELL_WIDTH);
    write_u8(out, tglp_off + 0x09, CELL_HEIGHT);
    write_u8(out, tglp_off + 0x0A, BASELINE_POS);
    write_u8(out, tglp_off + 0x0B, max_char_width);
    write_u32(out, tglp_off + 0x0C, sheet_size);
    write_u16(out, tglp_off + 0x10, num_sheets);
    write_u16(out, tglp_off + 0x12, TGLP_FORMAT_A4);
    write_u16(out, tglp_off + 0x14, CELLS_PER_ROW);
    write_u16(out, tglp_off + 0x16, ROWS_PER_SHEET);
    write_u16(out, tglp_off + 0x18, SHEET_WIDTH);
    write_u16(out, tglp_off + 0x1A, SHEET_HEIGHT);
    write_u32(out, tglp_off + 0x1C, uint32_t(sheet_data_off));
    std::memcpy(&out[sheet_data_off], sheet_bytes.data(), sheet_bytes.size());

    // 5. CWDH block.
    std::memcpy(&out[cwdh_off + 0x00], "CWDH", 4);
    write_u32(out, cwdh_off + 0x04, uint32_t(cwdh_size));
    write_u16(out, cwdh_off + 0x08, 0);
    write_u16(out, cwdh_off + 0x0A, uint16_t(num_glyphs - 1));
    write_u32(out, cwdh_off + 0x0C, 0); // next CWDH: none
    for (uint16_t gi = 0; gi < num_glyphs; ++gi) {
        const size_t at = cwdh_off + 0x10 + size_t(gi) * 3u;
        write_u8(out, at + 0, uint8_t(widths[gi].left));
        write_u8(out, at + 1, widths[gi].glyph_width);
        write_u8(out, at + 2, widths[gi].char_width);
    }

    // 6. CMAP #0: Printable ASCII (0x0020..0x007E), DIRECT.
    std::memcpy(&out[cmap0_off + 0x00], "CMAP", 4);
    write_u32(out, cmap0_off + 0x04, uint32_t(cmap0_size));
    write_u16(out, cmap0_off + 0x08, 0x0020);
    write_u16(out, cmap0_off + 0x0A, 0x007E);
    write_u16(out, cmap0_off + 0x0C, CMAP_TYPE_DIRECT);
    write_u16(out, cmap0_off + 0x0E, 0);
    write_u32(out, cmap0_off + 0x10, uint32_t(cmap1_off + 8));
    write_u16(out, cmap0_off + 0x14, ascii_first_glyph);

    // 7. CMAP #1: Latin-1 Supplement (0x00A0..0x00FF), DIRECT.
    std::memcpy(&out[cmap1_off + 0x00], "CMAP", 4);
    write_u32(out, cmap1_off + 0x04, uint32_t(cmap1_size));
    write_u16(out, cmap1_off + 0x08, 0x00A0);
    write_u16(out, cmap1_off + 0x0A, 0x00FF);
    write_u16(out, cmap1_off + 0x0C, CMAP_TYPE_DIRECT);
    write_u16(out, cmap1_off + 0x0E, 0);
    write_u32(out, cmap1_off + 0x10, uint32_t(cmap2_off + 8));
    write_u16(out, cmap1_off + 0x14, latin1_first_glyph);

    // 8. CMAP #2: Extra typography & symbols, SCAN (sorted by codepoint).
    std::memcpy(&out[cmap2_off + 0x00], "CMAP", 4);
    write_u32(out, cmap2_off + 0x04, uint32_t(cmap2_size));
    write_u16(out, cmap2_off + 0x08, scan_entries.front().first);
    write_u16(out, cmap2_off + 0x0A, scan_entries.back().first);
    write_u16(out, cmap2_off + 0x0C, CMAP_TYPE_SCAN);
    write_u16(out, cmap2_off + 0x0E, 0);
    write_u32(out, cmap2_off + 0x10, 0); // next CMAP: none
    write_u16(out, cmap2_off + 0x14, uint16_t(scan_entries.size()));
    for (size_t i = 0; i < scan_entries.size(); ++i) {
        const size_t at = cmap2_off + 0x16 + i * 4u;
        write_u16(out, at + 0, scan_entries[i].first);
        write_u16(out, at + 2, scan_entries[i].second);
    }

    return out;
}

} // namespace hle
