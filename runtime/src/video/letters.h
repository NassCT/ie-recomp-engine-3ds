// The game's letters written again in a real font ("Original HD" interface): the same words at the same place, but drawn
// as curves for the size they have on the screen, instead of a picture of 14 pixels enlarged.
//
// A game writes a text as one small rectangle for each letter, cut out of a sheet of its font (BCFNT, the console's own
// format). From the sheet and the place in it we know which letter it is; from the rectangle, where it goes. The letters
// of a word are put together, written with the font's own spacing, and the word starts and ends where the game's does:
// nothing of the layout changes. A letter our font lacks (Japanese, the drawings of buttons) stays the game's.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace letters {

// Which letters: the game's own, drawn as clean outlines (each one placed, sized and spaced as on the cartridge), or
// those of the menus.
enum class Look { Game, Sharp };
enum class Face { Text, Bold, Game };

// The game's letter as Unicode has it: its European letters are narrow katakana, its sharp s is {, its Ÿ is |, some are in wide form.
uint32_t plain(uint32_t code);

// A letter of the game's font: what it is, and its ink inside its cell, in pixels.
struct Glyph {
    uint32_t code = 0; // 0: not one we can write
    float left = 0, right = 0, top = 0, bottom = 0;
    // The outline that gives this picture when it is drawn on the cell's pixels: its pen from the cell's left side, its
    // foot from the baseline, its width and height for one of the font's size.
    float pen = 0, foot = 0, wide = 1, tall = 1;
    bool traced = false;
    float before = 0, advance = 0; // the game's: from the pen to its cell, and to the next letter
};

struct Font {
    int cell_w = 0, cell_h = 0, columns = 0, rows = 0;
    int sheet_w = 0, sheet_h = 0, sheets = 0;
    float capital = 0;  // the height of a capital, in pixels
    float baseline = 0; // from the top of a cell
    float apart = 0;    // how much farther the game moves its pen than our outlines do, in pixels
    bool outlined = false; // white letters, black for one pixel around
    std::vector<Glyph> glyphs;
};

// The font of Look::Game (a TrueType file), the nearest to the game's letters.
const unsigned char *game_font(size_t &size);

// Reads the font whose file starts at `file` (at most `size` bytes); null when it is not one we can write again.
std::shared_ptr<const Font> read_font(const uint8_t *file, size_t size);
// Where the pixels of the first sheet are in that file, and the size of a sheet; false when it is not a font.
bool sheets_of(const uint8_t *file, size_t size, uint32_t &pixels, uint32_t &sheet_bytes, uint32_t &count);

// A sheet a draw reads.
struct Sheet {
    std::shared_ptr<const Font> font;
    int number = 0;
};

// One letter of the game on the screen. `at` is where the top left corner of its cell goes; `across` and `down`, how far
// one pixel of the font goes, along the text and towards its foot. All in pixels of the target.
struct Letter {
    const Font *font = nullptr;
    int glyph = 0;
    const void *target = nullptr; // what it is drawn on
    float at[2] = {}, across[2] = {}, down[2] = {};
};

// Ours in its place: its corners from the top left one (along the text, then down), and its picture in the atlas.
struct Placed {
    bool ours = false;
    float at[2] = {}, across[2] = {}, down[2] = {}; // the whole width and height
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
};

// The pictures of our letters, for each size they were written at.
class Atlas {
public:
    static constexpr int kSide = 1024;
    struct Picture {
        int x = 0, y = 0, w = 0, h = 0; // in the atlas, with a transparent pixel around
        int left = 0, top = 0;          // from the pen, on the baseline
    };
    struct Upload {
        int x, y, w, h;
        std::vector<uint8_t> alpha;
        std::vector<uint8_t> white; // an outlined letter: its own part; empty for the others
    };

    // Null when the atlas is full: it starts again empty at the next begin().
    const Picture *picture(uint32_t code, Face face, float em, float stretch, int phase, float rim = 0); // rim: of the outline, in pixels
    void begin();
    void clear();
    bool full() const { return full_; }
    std::vector<Upload> uploads; // the new ones: the caller takes them

private:
    using Key = std::tuple<uint32_t, Face, int, int, int, int>;
    std::map<Key, Picture> pictures_;
    int x_ = 0, y_ = 0, row_ = 0;
    bool full_ = false;
};

// The letters of a frame, in any order.
std::vector<Placed> write(const std::vector<Letter> &letters, Atlas &atlas, Look look);

// How wide the ink of a word in the heavy one is, with capitals that high.
float word_width(const std::string &text, float capital);

// A word in the heavy one, its ink from `start` to `end` when the letters can be squeezed or stretched that much, on the
// line `foot`: how much of each pixel of `cover` (width x height) it covers. `fill`: a word too short for it is stretched
// a little more, its letters spread, and it is kept in the middle; `title`: squeezed, stretched and spread as much as it takes.
void draw_word(const std::string &text, float capital, float start, float end, float foot, std::vector<uint8_t> &cover, int width, int height,
               bool fill = false, bool title = false);
// The same in the game's own letters, widened up to `widest` times then moved apart to fill the place.
void draw_spaced(const std::string &text, float capital, float start, float end, float foot, std::vector<uint8_t> &cover, int width, int height, float widest = 1);
// Whether the font of these has every letter of a text.
bool can_write(const std::string &text);
// How wide a stroke of these is, with capitals that high; `heavy`: of the heavy one.
float stroke(float capital, bool heavy = false);
// Letters and what is around them up to `reach`, with a smooth edge.
std::vector<uint8_t> widened(const std::vector<uint8_t> &cover, int width, int height, float reach);

} // namespace letters
