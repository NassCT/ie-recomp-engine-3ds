#include "hle/shared_font.h"
#include "video/color.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

uint16_t rd16(const std::vector<uint8_t> &b, size_t at) {
    CHECK(at + 2 <= b.size());
    uint16_t v = 0;
    std::memcpy(&v, &b[at], 2);
    return v;
}

uint32_t rd32(const std::vector<uint8_t> &b, size_t at) {
    CHECK(at + 4 <= b.size());
    uint32_t v = 0;
    std::memcpy(&v, &b[at], 4);
    return v;
}

uint8_t read_a4_texel(const uint8_t *sheet, uint32_t width, uint32_t x, uint32_t y) {
    uint32_t idx = pica::tiled_index(x, y, width);
    uint8_t byte = sheet[idx >> 1];
    return uint8_t((idx & 1u) ? (byte >> 4) : (byte & 0x0Fu));
}

// Simulates 3DS nn::font / libctru CMAP linked-list lookup on a relocated shared font buffer.
uint16_t lookup_glyph(const std::vector<uint8_t> &font, uint32_t base, uint32_t cmap_body_addr, uint16_t alter_idx,
                      uint16_t cp) {
    uint32_t cur = cmap_body_addr;
    for (int guard = 0; guard < 64 && cur != 0; ++guard) {
        CHECK(cur >= base);
        size_t off = size_t(cur - base);
        CHECK(off + 12 <= font.size());
        uint16_t code_begin = rd16(font, off + 0);
        uint16_t code_end = rd16(font, off + 2);
        uint16_t method = rd16(font, off + 4);
        uint32_t next = rd32(font, off + 8);
        if (cp >= code_begin && cp <= code_end) {
            if (method == 0) { // DIRECT
                uint16_t idx_off = rd16(font, off + 12);
                return uint16_t(idx_off + (cp - code_begin));
            }
            if (method == 2) { // SCAN (binary search)
                uint16_t count = rd16(font, off + 12);
                uint16_t lo = 0, hi = count;
                while (lo < hi) {
                    uint16_t mid = uint16_t(lo + (hi - lo) / 2);
                    uint16_t c = rd16(font, off + 14 + size_t(mid) * 4);
                    if (c == cp) return rd16(font, off + 14 + size_t(mid) * 4 + 2);
                    if (c < cp) lo = uint16_t(mid + 1);
                    else hi = mid;
                }
            }
        }
        cur = next;
    }
    return alter_idx;
}

uint32_t count_glyph_pixels(const std::vector<uint8_t> &font, uint32_t base, uint32_t tglp_body_addr,
                            uint16_t glyph_idx) {
    size_t tb = size_t(tglp_body_addr - base);
    uint8_t cell_w = font[tb + 0];
    uint8_t cell_h = font[tb + 1];
    uint32_t sheet_size = rd32(font, tb + 4);
    uint16_t n_sheets = rd16(font, tb + 8);
    uint16_t cells_per_row = rd16(font, tb + 12);
    uint16_t rows_per_sheet = rd16(font, tb + 14);
    uint16_t sheet_w = rd16(font, tb + 16);
    uint32_t sheet_data_addr = rd32(font, tb + 20);
    CHECK(sheet_data_addr >= base);

    uint32_t per_sheet = uint32_t(cells_per_row) * rows_per_sheet;
    uint32_t sheet_idx = glyph_idx / per_sheet;
    CHECK(sheet_idx < n_sheets);
    uint32_t local = glyph_idx % per_sheet;
    uint32_t col = local % cells_per_row;
    uint32_t row = local / cells_per_row;
    uint32_t cx = 1u + col * (uint32_t(cell_w) + 1u);
    uint32_t cy = 1u + row * (uint32_t(cell_h) + 1u);

    const uint8_t *sheet = &font[size_t(sheet_data_addr - base) + size_t(sheet_idx) * sheet_size];
    uint32_t lit = 0;
    for (uint32_t y = 0; y < cell_h; ++y)
        for (uint32_t x = 0; x < cell_w; ++x)
            if (read_a4_texel(sheet, sheet_w, cx + x, cy + y) > 0) ++lit;
    return lit;
}

void test_structure_and_relocation() {
    std::vector<uint8_t> font = hle::synthesize_shared_font();
    CHECK(hle::is_valid_shared_font(font));
    CHECK(font.size() > 0x20100);

    // 0x80 shared font header
    CHECK(rd32(font, 0x00) == 2); // loaded
    CHECK(rd32(font, 0x04) == 1); // standard region
    CHECK(rd32(font, 0x08) == font.size() - 0x80);

    // CFNU header
    CHECK(std::memcmp(&font[0x80], "CFNU", 4) == 0);
    CHECK(rd16(font, 0x84) == 0xFEFF);
    CHECK(rd16(font, 0x86) == 0x0014);
    CHECK(rd32(font, 0x88) == 0x03000000);
    CHECK(rd32(font, 0x8C) == font.size() - 0x80);
    const uint32_t num_blocks = rd32(font, 0x90);
    CHECK(num_blocks == 6);

    // Walk block chain and verify exact section boundaries
    std::vector<std::string> tags;
    std::vector<size_t> offsets;
    size_t pos = 0x80 + rd16(font, 0x86);
    for (uint32_t i = 0; i < num_blocks; ++i) {
        CHECK(pos + 8 <= font.size());
        tags.emplace_back(reinterpret_cast<const char *>(&font[pos]), 4);
        offsets.push_back(pos);
        uint32_t sz = rd32(font, pos + 4);
        CHECK(sz >= 8 && pos + sz <= font.size());
        pos += sz;
    }
    CHECK(pos == font.size());
    CHECK(tags.size() == 6);
    CHECK(tags[0] == "FINF");
    CHECK(tags[1] == "TGLP");
    CHECK(tags[2] == "CWDH");
    CHECK(tags[3] == "CMAP");
    CHECK(tags[4] == "CMAP");
    CHECK(tags[5] == "CMAP");

    // Relocate to 0x18000000 and verify every pointer
    constexpr uint32_t ADDR = hle::SHARED_FONT_ADDRESS;
    CHECK(hle::relocate_shared_font(font, ADDR));
    CHECK(rd32(font, 0x00) == 2);

    const size_t finf = offsets[0];
    const size_t tglp = offsets[1];
    const size_t cwdh = offsets[2];
    const size_t cmap0 = offsets[3];
    const size_t cmap1 = offsets[4];
    const size_t cmap2 = offsets[5];

    const uint32_t tglp_body = rd32(font, finf + 16);
    const uint32_t cwdh_body = rd32(font, finf + 20);
    const uint32_t cmap_body = rd32(font, finf + 24);
    CHECK(tglp_body == ADDR + tglp + 8);
    CHECK(cwdh_body == ADDR + cwdh + 8);
    CHECK(cmap_body == ADDR + cmap0 + 8);

    // TGLP fields and 0x80-byte aligned sheet data
    const uint32_t sheet_size = rd32(font, tglp + 12);
    const uint16_t n_sheets = rd16(font, tglp + 16);
    const uint16_t sheet_w = rd16(font, tglp + 24);
    const uint16_t sheet_h = rd16(font, tglp + 26);
    const uint32_t sheet_data = rd32(font, tglp + 28);
    CHECK(n_sheets >= 1);
    CHECK(sheet_w == 512 && sheet_h == 512);
    CHECK(sheet_size == uint32_t(sheet_w) * sheet_h / 2u);
    CHECK((sheet_data & 0x7Fu) == 0);
    CHECK(sheet_data >= ADDR + tglp + 0x20);
    CHECK((sheet_data - ADDR) + size_t(sheet_size) * n_sheets == tglp + rd32(font, tglp + 4));

    // CWDH and CMAP linked lists
    CHECK(rd32(font, cwdh + 12) == 0);
    CHECK(rd32(font, cmap0 + 16) == ADDR + cmap1 + 8);
    CHECK(rd32(font, cmap1 + 16) == ADDR + cmap2 + 8);
    CHECK(rd32(font, cmap2 + 16) == 0);

    // CMAP lookups + rasterized pixel checks
    const uint16_t alter_idx = rd16(font, finf + 10);
    const uint16_t g_space = lookup_glyph(font, ADDR, cmap_body, alter_idx, ' ');
    const uint16_t g_A = lookup_glyph(font, ADDR, cmap_body, alter_idx, 'A');
    const uint16_t g_q = lookup_glyph(font, ADDR, cmap_body, alter_idx, '?');
    const uint16_t g_e_acute = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x00E9);   // é
    const uint16_t g_c_cedilla = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x00E7); // ç
    const uint16_t g_u_umlaut = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x00FC);  // ü
    const uint16_t g_sharp_s = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x00DF);   // ß
    const uint16_t g_n_tilde = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x00F1);   // ñ
    const uint16_t g_oe = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x0153);        // œ
    const uint16_t g_ellipsis = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x2026);  // …
    const uint16_t g_euro = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x20AC);      // €
    const uint16_t g_star = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x2605);      // ★
    const uint16_t g_star_out = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x2606);  // ☆
    const uint16_t g_unknown = lookup_glyph(font, ADDR, cmap_body, alter_idx, 0x4E00);

    CHECK(g_unknown == alter_idx);
    CHECK(alter_idx == g_q);
    CHECK(g_A != alter_idx && g_e_acute != alter_idx && g_euro != alter_idx && g_star != alter_idx);

    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_space) == 0);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_A) > 20);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_e_acute) > 20);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_c_cedilla) > 15);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_u_umlaut) > 15);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_sharp_s) > 15);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_n_tilde) > 15);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_oe) > 20);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_ellipsis) > 5);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_euro) > 20);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_star) > 40);
    CHECK(count_glyph_pixels(font, ADDR, tglp_body, g_star_out) > 20);

    // Verify CWDH entries for space and 'A'
    uint16_t cwdh_end = rd16(font, cwdh + 10);
    CHECK(g_star_out <= cwdh_end);
    CHECK(font[cwdh + 16 + size_t(g_space) * 3 + 1] == 0); // glyph_width == 0
    CHECK(font[cwdh + 16 + size_t(g_space) * 3 + 2] > 0);  // char_width > 0
    CHECK(font[cwdh + 16 + size_t(g_A) * 3 + 1] > 0);      // glyph_width > 0
    CHECK(font[cwdh + 16 + size_t(g_A) * 3 + 2] > 0);      // char_width > 0

    // Verify 1 px top border row (y = 0) and left border col (x = 0) stay transparent
    const uint8_t *sheet0 = &font[size_t(sheet_data - ADDR)];
    for (uint32_t x = 0; x < sheet_w; ++x) CHECK(read_a4_texel(sheet0, sheet_w, x, 0) == 0);
    for (uint32_t y = 0; y < sheet_h; ++y) CHECK(read_a4_texel(sheet0, sheet_w, 0, y) == 0);

    // Re-relocating to another address and back must be exact and idempotent
    constexpr uint32_t ALT_ADDR = 0x19000000;
    CHECK(hle::relocate_shared_font(font, ALT_ADDR));
    CHECK(rd32(font, finf + 16) == ALT_ADDR + tglp + 8);
    CHECK(rd32(font, cmap0 + 16) == ALT_ADDR + cmap1 + 8);
    CHECK(rd32(font, cmap1 + 16) == ALT_ADDR + cmap2 + 8);
    CHECK(rd32(font, cmap2 + 16) == 0);
    CHECK(hle::relocate_shared_font(font, ADDR));
    CHECK(rd32(font, finf + 16) == ADDR + tglp + 8);
    CHECK(rd32(font, tglp + 28) == sheet_data);
}

void test_invalid_inputs() {
    std::vector<uint8_t> empty;
    CHECK(!hle::is_valid_shared_font(empty));
    CHECK(!hle::relocate_shared_font(empty, hle::SHARED_FONT_ADDRESS));

    std::vector<uint8_t> bad(0x100, 0);
    CHECK(!hle::is_valid_shared_font(bad));
    CHECK(!hle::relocate_shared_font(bad, hle::SHARED_FONT_ADDRESS));

    // Truncated CFNU header (< 0x80 + 0x14) must be rejected before reading header_size
    std::vector<uint8_t> short_cfnu(0x88, 0);
    std::memcpy(&short_cfnu[0x80], "CFNU", 4);
    CHECK(!hle::is_valid_shared_font(short_cfnu));
    CHECK(!hle::relocate_shared_font(short_cfnu, hle::SHARED_FONT_ADDRESS));

    // Corrupt block size (wraparound) and body < address / uint32 wraparound in CMAP chain
    std::vector<uint8_t> crafted = hle::synthesize_shared_font();
    const size_t finf = 0x80 + rd16(crafted, 0x86);
    // Point FINF CMAP pointer below relocation address: must stop safely without OOB
    uint32_t below = hle::SHARED_FONT_ADDRESS - 0x100u;
    std::memcpy(&crafted[finf + 24], &below, 4);
    CHECK(hle::relocate_shared_font(crafted, hle::SHARED_FONT_ADDRESS));

    // Point CMAP next link to 0xFFFFFFFF (would overflow body - address + 8 in 32-bit math)
    std::vector<uint8_t> crafted2 = hle::synthesize_shared_font();
    uint32_t wrap_ptr = 0xFFFFFFFFu;
    std::memcpy(&crafted2[finf + 24], &wrap_ptr, 4);
    CHECK(hle::relocate_shared_font(crafted2, 0u));

    // Block size wraparound in CFNU block walk
    std::vector<uint8_t> bad_blk(0x100, 0);
    std::memcpy(&bad_blk[0x80], "CFNU", 4);
    uint16_t hsz = 0x14;
    uint32_t bcnt = 2, huge_sz = 0xFFFFFFFCu;
    std::memcpy(&bad_blk[0x86], &hsz, 2);
    std::memcpy(&bad_blk[0x90], &bcnt, 4);
    std::memcpy(&bad_blk[0x94], "XXXX", 4);
    std::memcpy(&bad_blk[0x98], &huge_sz, 4);
    CHECK(hle::is_valid_shared_font(bad_blk));
    CHECK(!hle::relocate_shared_font(bad_blk, hle::SHARED_FONT_ADDRESS));
}

} // namespace

int main() {
    test_structure_and_relocation();
    test_invalid_inputs();
    std::printf("test_shared_font: ok\n");
    return 0;
}
