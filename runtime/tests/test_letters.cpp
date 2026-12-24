// The game's letters written again in our font (video/letters.h) and the names kept as pictures (video/picture_words.h),
// on a made-up font and made-up pictures.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/letters.h"
#include "video/picture_lines.h"
#include "video/picture_words.h"

#include <cmath>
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
void put32(std::vector<uint8_t> &b, size_t at, uint32_t v) { put16(b, at, v & 0xFFFF), put16(b, at + 2, v >> 16); }

// Cells of 10 x 12 on a sheet of 64 x 64, 5 a row and 4 rows. Every letter is a block 4 wide, from row 2 to row 9.
// The letters of `codes` in order, and at last one the font maps but ours lacks. `base`: 0 as on the cartridge.
constexpr uint32_t kPixels = 0x80, kSheet = 64 * 64 / 2;
std::vector<uint8_t> make_font(const std::vector<uint32_t> &codes, uint32_t base) {
    const uint32_t map = kPixels + kSheet;
    std::vector<uint8_t> b(map + 22 + 4 * codes.size());
    std::memcpy(&b[0], "CFNT", 4), put16(b, 6, 0x14);
    std::memcpy(&b[0x14], "FINF", 4), put32(b, 0x18, 0x20);
    put32(b, 0x24, base + 0x34 + 8), put32(b, 0x2C, base + map + 8);
    std::memcpy(&b[0x34], "TGLP", 4);
    b[0x3C] = 10, b[0x3D] = 12;
    put32(b, 0x40, kSheet), put16(b, 0x44, 1), put16(b, 0x46, 11);
    put16(b, 0x48, 5), put16(b, 0x4A, 4), put16(b, 0x4C, 64), put16(b, 0x4E, 64), put32(b, 0x50, base + kPixels);
    std::memcpy(&b[map], "CMAP", 4), put16(b, map + 10, 0xFFFF), put16(b, map + 12, 2), put16(b, map + 20, uint32_t(codes.size()));
    for (size_t i = 0; i < codes.size(); i++) {
        put16(b, map + 22 + 4 * i, codes[i]), put16(b, map + 24 + 4 * i, uint32_t(i));
        for (int y = 2; y < 9; y++)
            for (int x = 1; x < 5; x++) {
                const int sx = int(i % 5) * 11 + 1 + x, sy = int(i / 5) * 13 + 1 + y;
                int morton = 0;
                for (int k = 0; k < 3; k++) morton |= (sx >> k & 1) << (2 * k) | (sy >> k & 1) << (2 * k + 1);
                const int texel = (sy / 8 * 8 + sx / 8) * 64 + morton;
                b[kPixels + size_t(texel / 2)] |= uint8_t(texel & 1 ? 0xF0 : 0x0F);
            }
    }
    return b;
}

letters::Letter place(const letters::Font &font, int glyph, float x, float y, float size) {
    letters::Letter l;
    l.font = &font, l.glyph = glyph;
    l.at[0] = x, l.at[1] = y, l.across[0] = size, l.down[1] = size;
    return l;
}

void test_font() {
    check(letters::plain(0xFF7A) == 0xE9 && letters::plain('{') == 0xDF && letters::plain(0xFF21) == 'A' && letters::plain('a') == 'a',
          "the game's bytes are read as its European letters");
    const std::vector<uint32_t> codes = {'H', 'o', 'n', 0xFF7A, 0x3042};
    for (const uint32_t base : {0u, 0x14001000u}) {
        const std::vector<uint8_t> file = make_font(codes, base);
        const auto font = letters::read_font(file.data(), file.size());
        check(font != nullptr, "a font is read, from its file or from memory");
        if (!font) return;
        check(font->glyphs[0].code == 'H' && font->glyphs[3].code == 0xE9 && font->glyphs[4].code == 0, "its letters are known, the Japanese ones stay");
        check(font->capital == 7 && font->baseline == 9 && font->glyphs[1].left == 1 && font->glyphs[1].right == 5, "their size and their place too");
        for (size_t cut = 0; cut < file.size(); cut += 7) letters::read_font(file.data(), cut); // cut short: no crash
    }
    std::vector<uint8_t> other = make_font(codes, 0);
    other[0] = 'X';
    check(!letters::read_font(other.data(), other.size()), "another file is not a font");
}

void test_words() {
    const std::vector<uint8_t> file = make_font({'H', 'o', 'n', 0xFF7A, 0x3042}, 0);
    const auto font = letters::read_font(file.data(), file.size());
    if (!font) return;
    constexpr float kSize = 5;
    letters::Atlas atlas;
    // « Hon on », not in order: a letter of 4 pixels and 1 between two; then a Japanese letter
    const std::vector<letters::Letter> text = {place(*font, 2, 60, 10, kSize), place(*font, 0, 10, 10, kSize), place(*font, 1, 35, 10, kSize),
                                               place(*font, 1, 120, 10, kSize), place(*font, 2, 145, 10, kSize), place(*font, 4, 200, 10, kSize)};
    const std::vector<letters::Placed> out = letters::write(text, atlas, letters::Look::Sharp);
    check(out.size() == text.size(), "a place for each letter");
    for (size_t i = 0; i < 5; i++) check(out[i].ours, "each letter is written");
    check(!out[5].ours, "one our font lacks stays the game's");
    check(atlas.uploads.size() >= 3, "their pictures are drawn");
    // the capital goes from row 2 to row 9 of its cell, and starts where the game's does (its picture has a border of 1)
    check(std::fabs(out[1].at[1] + 1 - (10 + 2 * kSize)) <= 1.5f && std::fabs(out[1].at[1] + out[1].down[1] - 1 - (10 + 9 * kSize)) <= 1.5f, "a capital keeps its height");
    check(std::fabs(out[1].at[0] + 1 - (10 + 1 * kSize)) <= 1.5f, "the word starts at the same place");
    check(out[1].at[0] < out[2].at[0] && out[2].at[0] < out[0].at[0] && out[3].at[0] < out[4].at[0], "its letters follow each other");
    for (const letters::Placed &p : out) check(!p.ours || (p.at[0] == std::floor(p.at[0]) && p.at[1] == std::floor(p.at[1])), "on whole pixels");
    // the same text a second time draws nothing new
    atlas.uploads.clear();
    letters::write(text, atlas, letters::Look::Sharp);
    check(atlas.uploads.empty(), "a picture is drawn once");
    // the large screen is turned: the text goes up the target, its foot to the right
    letters::Letter up = place(*font, 0, 0, 0, 1);
    up.at[0] = 10, up.at[1] = 300, up.across[0] = 0, up.across[1] = -kSize, up.down[0] = kSize, up.down[1] = 0;
    const letters::Placed turned = letters::write({up}, atlas, letters::Look::Sharp)[0];
    check(turned.ours && turned.across[1] < 0 && turned.down[0] > 0 && std::fabs(turned.at[0] + 1 - 20) <= 1.5f, "a turned text is written turned");
    up.across[0] = 3; // leaning
    check(!letters::write({up}, atlas, letters::Look::Sharp)[0].ours, "a leaning letter stays the game's");
    // a full atlas starts again
    for (int i = 0; i < 400; i++) letters::write({place(*font, 0, 0, 0, 5 + float(i % 40) * 0.4f), place(*font, 3, 0, 100, 5 + float(i) * 0.04f)}, atlas, letters::Look::Sharp), atlas.begin();
    check(letters::write({place(*font, 0, 0, 0, kSize)}, atlas, letters::Look::Sharp)[0].ours, "a full atlas starts again");
}

void test_pictures() {
    picture_words::Name name;
    std::vector<uint8_t> empty(128 * 16 * 4);
    check(!picture_words::read(empty.data(), 128, 16, name), "an empty picture is not a name");
    std::vector<uint8_t> noise(128 * 16 * 4);
    for (size_t i = 0; i < noise.size() / 4; i++) noise[4 * i] = uint8_t(i * 7 % 5 * 50), noise[4 * i + 3] = 255;
    check(!picture_words::read(noise.data(), 128, 16, name), "nor is a drawing");

    picture_words::Name made;
    made.words = {{"Tir", 6, 30}, {"\xC3\xA9", 40, 48}};
    made.top = 4, made.foot = 12, made.left = 3, made.right = 52;
    const uint8_t ink[4] = {40, 60, 180, 255}, shadow[4] = {165, 165, 165, 255}, outline[4] = {255, 255, 255, 255};
    std::memcpy(made.ink, ink, 4), std::memcpy(made.shadow, shadow, 4), std::memcpy(made.outline, outline, 4);
    constexpr int kScale = 8;
    std::vector<uint8_t> large(size_t(128 * 16 * kScale * kScale) * 4);
    picture_words::write(made, large.data(), 128, 16, kScale);
    const auto at = [&](int x, int y) { return &large[(size_t(y) * 128 * kScale + size_t(x)) * 4]; };
    int inked = 0, first = 128 * kScale, white = 0;
    for (int y = 0; y < 16 * kScale; y++)
        for (int x = 0; x < 128 * kScale; x++) {
            const uint8_t *p = at(x, y);
            if (p[3] == 255 && !std::memcmp(p, ink, 3)) inked++, first = std::min(first, x);
            if (p[3] == 255 && !std::memcmp(p, outline, 3)) white++;
            if (x >= made.right * kScale) check(!p[3], "nothing is written after the name");
        }
    check(inked > 1000 && white > 1000, "the name is written, with its outline");
    check(std::abs(first - 6 * kScale) <= kScale, "where the game's starts");
}

void test_lines() {
    check(!picture_lines::find(1), "most pictures have no line of ours");
    static const char *const text[] = {"Tir", "Non", nullptr};
    const picture_lines::Sheet sheet{16, 4, 13, true, text};
    constexpr int kWidth = 64, kHeight = 48, kScale = 4;
    std::vector<uint8_t> game(size_t(kWidth * kHeight) * 4); // a light block with a dark edge; the second line has nothing
    for (int y = 3; y < 14; y++)
        for (int x = 9; x < 41; x++) {
            uint8_t *p = &game[size_t(y * kWidth + x) * 4];
            const bool edge = y == 3 || y == 13 || x == 9 || x == 40;
            p[0] = p[1] = p[2] = edge ? 33 : y < 8 ? 255 : 165, p[3] = 255;
        }
    std::vector<uint8_t> large(size_t(kWidth * kHeight * kScale * kScale) * 4);
    picture_lines::write(sheet, game.data(), large.data(), kWidth, kHeight, kScale);
    int high = 0, low = 0, dark = 0, after = 0, first = kWidth * kScale, last = 0;
    for (int y = 0; y < kHeight * kScale; y++)
        for (int x = 0; x < kWidth * kScale; x++) {
            const uint8_t *p = &large[size_t(y * kWidth * kScale + x) * 4];
            if (y >= 16 * kScale) after += p[3] != 0;
            if (p[3] != 255) continue;
            high += p[0] == 255, low += p[0] == 165, dark += p[0] == 33;
            if (p[0] > 160) first = std::min(first, x), last = std::max(last, x + 1);
        }
    check(high > 50 && low > 50 && dark > 200, "a line is written with the game's shading and its outline");
    check(!after, "an empty line stays empty");
    check(std::abs((first + last) / 2 - 25 * kScale) <= 2, "in the middle of the game's");
}

} // namespace

int main() {
    test_font();
    test_words();
    test_pictures();
    test_lines();
    if (!failures) std::printf("letters: ok\n");
    return failures != 0;
}
