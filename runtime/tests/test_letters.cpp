// The game's letters written again in our font (video/letters.h) and the names kept as pictures (video/picture_words.h),
// on a made-up font and made-up pictures.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/letters.h"
#include "video/picture_labels.h"
#include "video/picture_lines.h"
#include "video/picture_words.h"

#include <algorithm>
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
// `ink`: the letters' real pictures instead of blocks, each cell's pixels from 0 to 15, with their widths.
std::vector<uint8_t> make_font(const std::vector<uint32_t> &codes, uint32_t base, const std::vector<std::vector<uint8_t>> *ink = nullptr,
                               int advance = 0) {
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
        for (int y = 0; y < 12; y++)
            for (int x = 0; x < 10; x++) {
                const int full = ink ? (*ink)[i][size_t(y * 10 + x)] : y >= 2 && y < 9 && x >= 1 && x < 5 ? 15 : 0;
                const int sx = int(i % 5) * 11 + 1 + x, sy = int(i / 5) * 13 + 1 + y;
                int morton = 0;
                for (int k = 0; k < 3; k++) morton |= (sx >> k & 1) << (2 * k) | (sy >> k & 1) << (2 * k + 1);
                const int texel = (sy / 8 * 8 + sx / 8) * 64 + morton;
                b[kPixels + size_t(texel / 2)] |= uint8_t(texel & 1 ? full << 4 : full);
            }
    }
    if (advance) {
        const size_t widths = b.size();
        b.resize(widths + 16 + 3 * codes.size());
        put32(b, 0x28, base + uint32_t(widths) + 8);
        std::memcpy(&b[widths], "CWDH", 4), put16(b, widths + 10, uint32_t(codes.size() - 1));
        for (size_t i = 0; i < codes.size(); i++) b[widths + 18 + 3 * i] = uint8_t(advance);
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
    // another font right after, with cells of the same size and more letters: not the same word
    const std::vector<uint8_t> second = make_font({'H', 'o', 'n', 'x', 'y', 'z', 'a', 'b'}, 0);
    const auto more = letters::read_font(second.data(), second.size());
    check(more != nullptr, "a second font is read");
    if (!more) return;
    for (const letters::Look look : {letters::Look::Game, letters::Look::Sharp}) {
        const std::vector<letters::Placed> two = letters::write({place(*font, 0, 10, 10, kSize), place(*more, 7, 35, 10, kSize)}, atlas, look);
        check(look == letters::Look::Game || (two[1].ours && std::fabs(two[1].at[0] - 39) <= 1.5f), "two fonts on a line do not mix");
    }
    // a full atlas starts again
    for (int i = 0; i < 400; i++) letters::write({place(*font, 0, 0, 0, 5 + float(i % 40) * 0.4f), place(*font, 3, 0, 100, 5 + float(i) * 0.04f)}, atlas, letters::Look::Sharp), atlas.begin();
    check(letters::write({place(*font, 0, 0, 0, kSize)}, atlas, letters::Look::Sharp)[0].ours, "a full atlas starts again");
}

// The game's own letters: its font made of the pictures its outlines give, then written from these pictures alone.
void test_game_look() {
    const std::vector<uint32_t> codes = {'H', 'o', 'n', 'x'};
    std::vector<std::vector<uint8_t>> ink(4, std::vector<uint8_t>(120));
    letters::Atlas small;
    for (size_t i = 0; i < 4; i++) {
        const letters::Atlas::Picture *p = small.picture(codes[i], letters::Face::Game, 9.63f, 1, 0);
        check(p != nullptr, "an outline is drawn");
        if (!p) return;
        const std::vector<uint8_t> &alpha = small.uploads.back().alpha;
        for (int y = 0; y < p->h; y++)
            for (int x = 0; x < p->w; x++) {
                const int cx = p->left + x + 1, cy = 9 + p->top + y; // its pen at 1, its foot at 9
                if (cx >= 0 && cx < 10 && cy >= 0 && cy < 12) ink[i][size_t(cy * 10 + cx)] = uint8_t(alpha[size_t(y * p->w + x)] / 17);
            }
    }
    ink[3] = std::vector<uint8_t>(120); // the « x » is another drawing: a frame
    for (int y = 1; y < 11; y++)
        for (int x = 0; x < 10; x++) ink[3][size_t(y * 10 + x)] = y == 1 || y == 10 || !x || x == 9 ? 15 : 0;
    const std::vector<uint8_t> file = make_font(codes, 0x14001000u, &ink, 7);
    const auto font = letters::read_font(file.data(), file.size());
    check(font != nullptr, "a font with widths is read");
    if (!font) return;
    for (size_t i = 0; i < 3; i++) {
        const letters::Glyph &g = font->glyphs[i];
        check(g.traced && std::fabs(g.pen - 1) < 0.3f && std::fabs(g.wide - 1) < 0.1f && g.advance == 7, "the outline of a letter is found, where it was drawn");
    }
    check(!font->glyphs[3].traced, "another drawing is not taken for a letter");

    constexpr float kSize = 5;
    letters::Atlas atlas;
    const auto write = [&](std::vector<letters::Letter> text) { return letters::write(text, atlas, letters::Look::Game); };
    const std::vector<letters::Placed> word = write({place(*font, 0, 10, 10, kSize), place(*font, 1, 45, 10, kSize), place(*font, 2, 80, 10, kSize), place(*font, 3, 115, 10, kSize)});
    check(word[0].ours && word[1].ours && word[2].ours && !word[3].ours, "the letters found are written, the drawing stays the game's");
    for (int i = 0; i < 3; i++) {
        const letters::Glyph &g = font->glyphs[size_t(i)];
        check(std::fabs(word[size_t(i)].at[0] + 1 - (10 + 35 * float(i) + g.left * kSize)) <= kSize * 1.8f, "each where the game's is, less than a pixel of the font away");
        check(std::fabs(word[size_t(i)].at[1] + word[size_t(i)].down[1] - 1 - (10 + 9 * kSize)) <= 2.5f, "on the same line");
    }
    // a text that appears letter by letter: the ones already there do not move
    const std::vector<letters::Placed> start = write({place(*font, 0, 10, 10, kSize), place(*font, 1, 45, 10, kSize)});
    check(start[0].at[0] == word[0].at[0] && start[1].at[0] == word[1].at[0], "nothing moves while a text appears");
    // without the widths of the game, each letter stays exactly where the game's is
    const std::vector<uint8_t> bare = make_font(codes, 0, &ink);
    const auto plain = letters::read_font(bare.data(), bare.size());
    check(plain != nullptr, "a font without widths is read");
    if (!plain) return;
    const std::vector<letters::Placed> kept = write({place(*plain, 1, 10, 10, kSize), place(*plain, 1, 45, 10, kSize)});
    check(kept[1].ours && std::fabs(kept[1].at[0] - kept[0].at[0] - 35) <= 0.5f, "a letter keeps its place when the game's widths are not known");
}

void test_pictures() {
    picture_words::Name name;
    std::vector<uint8_t> empty(128 * 16 * 4);
    check(!picture_words::read(empty.data(), 128, 16, name), "an empty picture is not a name");
    std::vector<uint8_t> noise(128 * 16 * 4);
    for (size_t i = 0; i < noise.size() / 4; i++) noise[4 * i] = uint8_t(i * 7 % 5 * 50), noise[4 * i + 3] = 255;
    check(!picture_words::read(noise.data(), 128, 16, name), "nor is a drawing");

    // a name with only an outline, that has its own shadow: three bars, a word
    std::vector<uint8_t> bars(64 * 32 * 4);
    const auto put = [&](int x0, int y0, int x1, int y1, uint8_t v) {
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) std::fill_n(&bars[size_t(y * 64 + x) * 4], 3, v), bars[size_t(y * 64 + x) * 4 + 3] = 255;
    };
    for (const uint8_t v : {16, 57, 255})
        for (int i = 0; i < 3; i++) {
            const int x = 10 + 5 * i, out = v == 255 ? 0 : 2, drop = v == 16;
            put(x - out + drop, 7 - out + drop, x + 4 + out + drop, 25 + out + drop, v);
        }
    check(picture_words::read(bars.data(), 64, 32, name), "the name of a team is read");
    check(name.words.size() == 1 && name.words[0].text == "III", "its letters");
    check(name.top == 7 && name.foot == 25 && name.reach == 2, "where they are, and how wide their outline is");
    check(name.outline[0] == 57 && name.drop[0] == 16 && !name.shadow[3], "its outline has a shadow, its letters have none");
    std::vector<uint8_t> plate = bars;
    for (size_t i = 0; i < plate.size(); i += 4)
        if (plate[i] != 255) std::fill_n(&plate[i], 3, uint8_t(57)), plate[i + 3] = 255;
    check(!picture_words::read(plate.data(), 64, 32, name), "letters on a plate are left alone");
    put(40, 10, 48, 18, 16);
    check(!picture_words::read(bars.data(), 64, 32, name), "so are letters beside a drawing");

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
    // the game's own letters, moved apart to go from end to end
    std::vector<uint8_t> cover(200 * 60);
    letters::draw_spaced("Oui", 40, 20, 180, 50, cover, 200, 60);
    int from = 200, to = 0;
    for (int i = 0; i < 200 * 60; i++)
        if (cover[size_t(i)] > 60) from = std::min(from, i % 200), to = std::max(to, i % 200 + 1);
    check(std::abs(from - 20) <= 2 && std::abs(to - 180) <= 2, "a spaced word fills its place");
    // widened first when asked to: the strokes too, so the same place holds more ink
    const auto inked = [&] { return std::count_if(cover.begin(), cover.end(), [](uint8_t c) { return c > 60; }); };
    std::fill(cover.begin(), cover.end(), uint8_t(0));
    letters::draw_spaced("MF", 40, 20, 110, 50, cover, 200, 60);
    const auto apart = inked();
    std::fill(cover.begin(), cover.end(), uint8_t(0));
    letters::draw_spaced("MF", 40, 20, 110, 50, cover, 200, 60, 1.5f);
    from = 200, to = 0;
    for (int i = 0; i < 200 * 60; i++)
        if (cover[size_t(i)] > 60) from = std::min(from, i % 200), to = std::max(to, i % 200 + 1);
    check(inked() > apart * 11 / 10 && std::abs(from - 20) <= 2 && std::abs(to - 110) <= 2, "the letters of a badge widen to fill it");

    std::fill(cover.begin(), cover.end(), uint8_t(0));
    letters::draw_word("Card", 40, 30, 150, 50, cover, 200, 60, true);
    from = 200, to = 0;
    for (int i = 0; i < 200 * 60; i++)
        if (cover[size_t(i)] > 60) from = std::min(from, i % 200), to = std::max(to, i % 200 + 1);
    check(std::abs(from - 30) <= 2 && std::abs(to - 150) <= 2, "a heavy word fills its place when asked to");
}

void test_labels() {
    check(picture_labels::find(1).empty(), "most pictures have no word of ours");
    const auto all = picture_labels::all();
    uint64_t before = 0;
    bool sorted = true, found = true, placed = true, written = true;
    const picture_labels::Line *plain = nullptr; // one with an outline and one colour, to be written below
    for (const picture_labels::Picture &p : all) {
        sorted &= p.hash > before, before = p.hash;
        const auto lines = picture_labels::find(p.hash);
        found &= lines.size() == p.lines && !lines.empty();
        for (const picture_labels::Line &l : lines) {
            placed &= l.words > 0 && l.inks > 0 && l.capital > 3 && l.top < l.bottom && l.foot > l.top && (l.logo || l.foot <= l.bottom + 1);
            for (const picture_labels::Word &w : picture_labels::words(l)) {
                placed &= w.start < w.end;
                written &= letters::can_write(w.text);
            }
            if (!plain && !l.logo && l.around == 0xFF && l.reach == 4 && l.inks == 1 && l.words == 1 && l.top > 3 && picture_labels::words(l)[0].start > 3 &&
                std::strlen(picture_labels::words(l)[0].text) > 4)
                plain = &l;
        }
    }
    check(sorted, "the pictures are in the order of their hashes");
    check(found, "each is found by its own");
    check(placed, "each line has words, colours and a place");
    check(written, "our font has every letter of them");
    if (!plain) return check(false, "a word with an outline");

    // a green picture, with stripes of that colour where the word is
    constexpr int kScale = 4;
    const picture_labels::Word word = picture_labels::words(*plain)[0];
    const int width = word.end + 8, height = plain->bottom + 8;
    std::vector<uint8_t> game(size_t(width * height) * 4);
    for (size_t i = 0; i < game.size(); i += 4) game[i + 1] = 90, game[i + 3] = 255;
    const auto fill = [&](std::vector<uint8_t> &to) {
        to.resize(game.size() * kScale * kScale);
        for (size_t i = 0; i < to.size(); i += 4) to[i] = 0, to[i + 1] = 90, to[i + 2] = 0, to[i + 3] = 255;
    };
    std::vector<uint8_t> large;
    fill(large);
    const std::vector<uint8_t> untouched = large;
    picture_labels::write({plain, 1}, game.data(), large.data(), width, height, kScale);
    check(large == untouched, "a picture without the colours of the word is left as it is");
    const uint32_t ink = picture_labels::colours(*plain)[0];
    for (int y = plain->top; y < plain->bottom; y++)
        for (int x = word.start; x < word.end; x += 2) {
            uint8_t *p = &game[size_t(y * width + x) * 4];
            p[0] = uint8_t(ink >> 16), p[1] = uint8_t(ink >> 8), p[2] = uint8_t(ink);
        }
    picture_labels::write({plain, 1}, game.data(), large.data(), width, height, kScale);
    const std::vector<uint8_t> bare = picture_labels::without({plain, 1}, game, width, height);
    bool clean = bare.size() == game.size();
    for (size_t i = 0; i < bare.size() && clean; i += 4) clean = bare[i] == 0 && bare[i + 1] == 90 && bare[i + 2] == 0;
    check(clean, "the game's letters are taken out first");
    int inked = 0, outside = 0, first = width * kScale, last = 0;
    for (int y = 0; y < height * kScale; y++)
        for (int x = 0; x < width * kScale; x++) {
            const uint8_t *p = &large[size_t(y * width * kScale + x) * 4];
            const bool green = p[0] == 0 && p[1] == 90 && p[2] == 0;
            if (!green && (y < (plain->top - 2) * kScale || y >= (plain->bottom + 2) * kScale || x < (word.start - 2) * kScale || x >= (word.end + 2) * kScale))
                outside++;
            if ((uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2]) == ink) inked++, first = std::min(first, x), last = std::max(last, x + 1);
        }
    check(inked > 100, "the word is written in its colour");
    check(!outside, "nothing is written around it");
    check(std::abs(first - word.start * kScale) <= kScale && std::abs(last - word.end * kScale) <= kScale, "from its start to its end");

    // the help: smoothed letters on a ground that changes from left to right
    picture_labels::Line smooth = *plain;
    smooth.around = 0, smooth.soft = true, smooth.ground = 0x005A00;
    std::vector<uint8_t> slope(game.size());
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            uint8_t *p = &slope[size_t(y * width + x) * 4];
            p[1] = uint8_t(70 + 40 * x / width), p[3] = 255;
        }
    std::vector<uint8_t> text = slope;
    for (int y = smooth.top; y < smooth.bottom; y++)
        for (int x = word.start; x < word.end; x++) { // one column in full, the next one half
            uint8_t *p = &text[size_t(y * width + x) * 4];
            const int part = (x - word.start) % 4 == 0 ? 2 : (x - word.start) % 4 == 1 ? 1 : 0;
            for (int c = 0; c < 3; c++) p[c] = uint8_t((p[c] * (2 - part) + int(ink >> (16 - 8 * c) & 255) * part) / 2);
        }
    const std::vector<uint8_t> back = picture_labels::without({&smooth, 1}, text, width, height);
    int off = 0;
    for (size_t i = 0; i < back.size(); i++) off = std::max(off, std::abs(int(back[i]) - int(slope[i])));
    check(text != slope && off <= 6, "smoothed letters leave what was behind them");

    // the big names of the techniques: heavier letters, a wide outline, here with a shadow of its own
    picture_labels::Line big = *plain;
    big.stroke = 0, big.reach = 8, big.drop = 0x0000FF;
    game[size_t(plain->bottom * width + word.start) * 4 + 2] = 255, game[size_t(plain->bottom * width + word.start) * 4 + 1] = 0; // the game's shadow
    fill(large);
    picture_labels::write({&big, 1}, game.data(), large.data(), width, height, kScale);
    int names = 0, shadows = 0, far = 0;
    for (int y = 0; y < height * kScale; y++)
        for (int x = 0; x < width * kScale; x++) {
            const uint8_t *p = &large[size_t(y * width * kScale + x) * 4];
            const uint32_t c = uint32_t(p[0]) << 16 | uint32_t(p[1]) << 8 | p[2];
            names += c == ink, shadows += c == big.drop;
            far += c != 0x005A00 && (y < (plain->top - 3) * kScale || y >= (plain->bottom + 4) * kScale || x < (word.start - 3) * kScale || x >= (word.end + 4) * kScale);
        }
    check(names > 100 && shadows > 20 && !far, "a wide outline and its shadow are drawn around the word only");
    const std::vector<uint8_t> none = picture_labels::without({&big, 1}, game, width, height);
    const uint8_t *shade = &none[size_t(plain->bottom * width + word.start) * 4];
    check(shade[1] == 90 && shade[2] == 0, "the game's shadow is taken out too");

    // a title: nothing of the game's is left in its place, and it has the colours of the table, two outlines, and leans
    picture_labels::Line title = *plain;
    title.logo = true, title.stroke = 0, title.rim_reach = 8, title.rim = 0xFF00FF;
    fill(large);
    std::vector<uint8_t> other = game; // whatever the picture holds
    for (size_t i = 0; i < other.size(); i += 4) other[i] = 12, other[i + 2] = 34;
    picture_labels::write({&title, 1}, other.data(), large.data(), width, height, kScale);
    const auto count = [&](uint32_t colour) {
        int n = 0;
        for (size_t i = 0; i < large.size(); i += 4) n += (uint32_t(large[i]) << 16 | uint32_t(large[i + 1]) << 8 | large[i + 2]) == colour;
        return n;
    };
    check(count(ink) > 100 && count(title.edge) > 20 && count(title.rim) > 20, "a title has its colours and its two outlines");
    const std::vector<uint8_t> straight = large;
    title.lean = 8;
    fill(large);
    picture_labels::write({&title, 1}, other.data(), large.data(), width, height, kScale);
    check(large != straight && count(ink) > 100, "it can lean");
    const auto middle = [&](const std::vector<uint8_t> &of) { return &of[size_t((title.top + title.bottom) / 2 * width + (word.start + word.end) / 2) * 4]; };
    check(middle(picture_labels::without({&title, 1}, other, width, height))[3] == 0, "its place is emptied");
    title.ground = 0x102030;
    const std::vector<uint8_t> painted = picture_labels::without({&title, 1}, other, width, height);
    check(middle(painted)[0] == 0x10 && middle(painted)[2] == 0x30 && middle(painted)[3] == 255, "or painted in the colour behind it");
    check(painted[0] == 12 && painted[3] == 255, "and nothing else");
}

} // namespace

int main() {
    test_font();
    test_words();
    test_game_look();
    test_pictures();
    test_lines();
    test_labels();
    if (!failures) std::printf("letters: ok\n");
    return failures != 0;
}
