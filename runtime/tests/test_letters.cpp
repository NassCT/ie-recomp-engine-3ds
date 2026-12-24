// The game's letters written again (video/letters.h), on a made-up font.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/letters.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const char *what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    failures++;
}

void put16(std::vector<uint8_t> &b, size_t at, uint32_t v) { b[at] = uint8_t(v), b[at + 1] = uint8_t(v >> 8); }
void put32(std::vector<uint8_t> &b, size_t at, uint32_t v) { put16(b, at, v), put16(b, at + 2, v >> 16); }

constexpr uint32_t kW = 32, kH = 128, kSheetBytes = 2048;

// Two sheets of 2 x 7 cells of 14 x 17 pixels; the letters 'A'..'Z' from the first cell, and two by the other tables.
std::vector<uint8_t> font() {
    const size_t sheets = 0x80 + 2 * kSheetBytes, tables = 24 + 24 + 32;
    std::vector<uint8_t> b(sheets + tables);
    std::memcpy(b.data(), "CFNT", 4);
    put16(b, 6, 0x14), put32(b, 12, uint32_t(b.size())), put16(b, 16, 5);
    std::memcpy(&b[0x14], "FINF", 4), put32(b, 0x18, 32);
    std::memcpy(&b[0x34], "TGLP", 4), put32(b, 0x38, uint32_t(sheets - 0x34));
    b[0x3C] = 14, b[0x3D] = 17;
    put32(b, 0x40, kSheetBytes), put16(b, 0x44, 2), put16(b, 0x46, 11), put16(b, 0x48, 2), put16(b, 0x4A, 7);
    put16(b, 0x4C, kW), put16(b, 0x4E, kH), put32(b, 0x50, 0x80);
    size_t at = sheets;
    const auto map = [&](uint32_t size, uint32_t from, uint32_t to, uint32_t kind) {
        std::memcpy(&b[at], "CMAP", 4), put32(b, at + 4, size), put16(b, at + 8, from), put16(b, at + 10, to), put16(b, at + 12, kind);
        at += size;
    };
    map(24, 'A', 'Z' - 2, 0), put16(b, at - 4, 0);
    map(24, 0xFF7A, 0xFF7B, 1), put16(b, at - 4, 24), put16(b, at - 2, 0xFFFF); // é
    map(32, 0, 0xFFFF, 2), put16(b, at - 12, 1), put16(b, at - 10, 0x3042), put16(b, at - 8, 25); // hiragana
    return b;
}

// A sheet with a block of ink of w x h pixels in a cell
std::vector<uint8_t> ink(int cell, int x, int y, int w, int h) {
    std::vector<uint8_t> p(size_t(kW) * kH * 4);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) p[(size_t(cell / 2 * 18 + 1 + y + j) * kW + size_t(cell % 2 * 15 + 1 + x + i)) * 4 + 3] = 255;
    return p;
}

} // namespace

int main() {
    const std::vector<uint8_t> f = font();
    check(letters::may_be_sheet(11, kW, kH) && !letters::may_be_sheet(12, kW, kH) && !letters::may_be_sheet(11, 64, 64), "shape");
    check(letters::font_size(f.data()) == f.size(), "size of the font");
    std::vector<uint8_t> other = f;
    other[0] = 'X';
    check(letters::font_size(other.data()) == 0, "not a font");
    letters::Sheet s;
    check(!letters::read_sheet(f.data(), f.size(), 2, kW, kH, s) && !letters::read_sheet(f.data(), f.size(), 0, 256, 32, s), "not a sheet");
    check(letters::read_sheet(f.data(), f.size(), 1, kW, kH, s) && s.codes.size() == 14, "second sheet");
    check(s.codes[0] == 'O' && s.codes[9] == 'X' && s.codes[10] == 0xFF7A && s.codes[11] == 0x3042 && s.codes[12] == 0, "letters of the second sheet");
    check(letters::read_sheet(f.data(), f.size(), 0, kW, kH, s) && s.codes[0] == 'A' && s.codes[8] == 'I', "first sheet");

    // An I that is two pixels wide and ten high: the new one fills the same place, and only it changes.
    const std::vector<uint8_t> small = ink(8, 5, 3, 2, 10);
    std::vector<uint8_t> big(size_t(kW) * kH * 16 * 4, 7);
    letters::write(s, small.data(), kW, kH, 4, big.data());
    const auto alpha = [&](int x, int y) { return int(big[(size_t(y) * kW * 4 + size_t(x)) * 4 + 3]); };
    const int cx = 1 * 4, cy = (8 / 2 * 18 + 1) * 4; // of the cell
    check(alpha(cx + 5 * 4 + 1, cy + 5 * 4) == 255 && alpha(cx + 7 * 4 - 2, cy + 12 * 4) == 255, "ink where the ink was");
    check(alpha(cx + 5 * 4 - 2, cy + 5 * 4) == 0 && alpha(cx + 7 * 4 + 1, cy + 5 * 4) == 0, "nothing beside");
    check(alpha(cx + 6 * 4, cy + 3 * 4 - 2) == 0 && alpha(cx + 6 * 4, cy + 13 * 4 + 1) == 0, "nothing above and below");
    check(alpha(1, 1) == 7 && alpha(cx + 15 * 4, cy) == 7, "the other cells stay");

    // a font cut short is refused or read without leaving it
    for (size_t n = 0; n < f.size(); n += 7) {
        const std::vector<uint8_t> part(f.begin(), f.begin() + std::ptrdiff_t(n));
        letters::read_sheet(part.data(), part.size(), 1, kW, kH, s);
    }
    if (!failures) std::printf("test_letters: all checks passed\n");
    return failures ? 1 : 0;
}
