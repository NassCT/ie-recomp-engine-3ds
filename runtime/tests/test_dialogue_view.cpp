// The story's dialogue box read from the game's memory (game/dialogue_view.h), over a made-up memory laid out as the
// game's: the name, the rows and the letters shown, the face, the answers, and when the game's own box stays.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "game/dialogue_view.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

using namespace game::dialogue_view;

namespace {

int failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++;                                      \
    } while (0)

constexpr uint32_t kList = 0x14000000, kTextures = 0x14010000, kSprites = 0x14020000, kParts = 0x14030000, kFiles = 0x14100000;
constexpr uint32_t kVideo = 0x14200000;

struct Fake final : game::button_play::Memory {
    std::map<uint32_t, uint8_t> bytes;
    bool readable(uint32_t a, uint32_t) const override { return a >= 0x08000000; }
    uint8_t u8(uint32_t a) const override {
        const auto it = bytes.find(a);
        return it == bytes.end() ? 0 : it->second;
    }
    uint16_t u16(uint32_t a) const override { return uint16_t(u8(a) | u8(a + 1) << 8); }
    uint32_t u32(uint32_t a) const override { return u16(a) | uint32_t(u16(a + 2)) << 16; }
    void w8(uint32_t a, uint32_t v) { bytes[a] = uint8_t(v); }
    void w16(uint32_t a, uint32_t v) { w8(a, v), w8(a + 1, v >> 8); }
    void w32(uint32_t a, uint32_t v) { w16(a, v), w16(a + 2, v >> 16); }

    uint32_t part(int sprite, int number) const { return kParts + uint32_t(sprite) * 0x1000 + 0xAC * uint32_t(number - 1); }
    void sprite(int id, int parts) {
        const uint32_t at = kSprites + 0x20 * uint32_t(id - 1);
        w32(at, part(id, 1));
        w8(at + 4, 3);
        w16(at + 0x16, uint32_t(parts));
        for (int i = 1; i <= parts; i++) w8(part(id, i) + 4, 31), w16(part(id, i) + 6, 0x7FFF);
    }
    uint32_t texture(int id, int size, uint32_t place) { // size x size, 16 colours; where its file goes
        const uint32_t t = kTextures + 60 * uint32_t(id - 1);
        w8(t + 0x1C, size == 64 ? 3 : 0), w8(t + 0x1D, size == 64 ? 3 : 0), w8(t + 0x1E, 3);
        w16(t + 0x24, place / 8);
        return kFiles + uint32_t(id) * 0x2000;
    }
    void face(int number, int picture, uint32_t colour) { // a part of the main sprite, a whole picture
        const uint32_t p = part(2, number);
        w8(p, uint32_t(picture)), w8(p + 1, uint32_t(picture)), w16(p + 2, 3), w16(p + 6, colour), w16(p + 8, 64), w16(p + 0xA, 64);
    }
    void picture(int id, uint8_t two_pixels, uint32_t colour1, uint32_t colour2) {
        const uint32_t file = texture(id, 64, 0), t = kTextures + 60 * uint32_t(id - 1);
        w32(t + 4, file), w32(t + 8, 0x840);
        w32(file, 2), w32(file + 4, 0x20), w32(file + 8, 0x800), w32(file + 0xC, 0x820), w32(file + 0x10, 0x20);
        w8(file + 0x20, two_pixels);
        w16(file + 0x820 + 2, colour1), w16(file + 0x820 + 4, colour2);
    }
    void letters(uint32_t place, const std::string &text) { // one byte a letter; \n: the next row
        uint32_t at = kVideo + place;
        int y = 0;
        for (const char c : text) {
            if (c == '\n') {
                y += 17;
                continue;
            }
            w32(at, 0x48535447u);
            w16(at + 6, uint32_t(y));
            w32(at + 0x10, uint8_t(c));
            w32(at + 0x14, 0xFF332211);
            at += 32;
        }
        w32(at, 0);
    }
    Fake() { // the box open, a page of two rows, "Mark" speaks
        w32(kEvents, kEventsClass);
        w32(kWindow + 8, 3);
        w32(0x08B1E220, kList);
        w32(kList + 8, kTextures), w16(kList + 0xC, 40), w32(kList + 0x20, kSprites);
        w32(kWindow + 0x24, 7);
        w16(kWindow + 0x2E, 2), w16(kWindow + 0x30, 4), w16(kWindow + 0x32, 9);
        w16(kWindow + 0x34F8, 3), w16(kWindow + 0x34FC, 5), w16(kWindow + 0x3500, 10);
        sprite(2, 15), sprite(3, 1), sprite(4, 1), sprite(5, 1);
        texture(9, 8, 0x800), texture(10, 8, 0x1000);
        w16(part(2, 1) + 2, 3);
        letters(0x800, "Mark");
        letters(0x1000, "Hi you!\nCome");
        w8(kWindow + 0x370D, 3);
        w16(kWindow + 0x3712, 11), w16(kWindow + 0x3714, 5);
    }
};

std::string row(const View &v, size_t i) {
    std::string out;
    for (const Letter &l : v.rows[i]) out += l.text;
    return out;
}

void page() {
    Fake m;
    View v;
    CHECK(read(m, kVideo, kEnglish, v));
    CHECK(v.name == "Mark" && v.rows.size() == 2 && v.shown == 5 && !v.waiting && v.answers.empty() && v.face.rgba.empty());
    CHECK(v.rows.size() == 2 && row(v, 0) == "Hi you!" && row(v, 1) == "Come");
    CHECK(!v.rows.empty() && v.rows[0][0].rgb == 0x112233);

    m.w8(kWindow + 0x370D, 4), m.w16(kWindow + 0x3714, 11); // all shown: the arrow
    CHECK(read(m, kVideo, kEnglish, v) && !v.waiting);      // which does not show yet
    m.w16(m.part(2, 3) + 2, 3);
    CHECK(read(m, kVideo, kEnglish, v) && v.waiting && v.shown == 11 && v.beat == 1);
    m.w16(m.part(2, 3) + 6, 16 | 16 << 5 | 16 << 10);
    CHECK(read(m, kVideo, kEnglish, v) && v.beat == 0);

    m.w16(m.part(2, 1) + 2, 1); // nobody
    CHECK(read(m, kVideo, kEnglish, v) && v.name.empty());

    m.w8(kWindow + 0x370D, 1); // the next line is not ready: the letters are those of before
    CHECK(read(m, kVideo, kEnglish, v) && v.rows.empty() && v.shown == 0);

    m = Fake(); // the European letters, as the game's conversion leaves them
    const uint32_t name = kVideo + 0x800;
    m.w32(name + 0x10, 0x89BEEF), m.w32(name + 32 + 0x10, '{'), m.w32(name + 64 + 0x10, 0x81BCEF), m.w32(name + 96 + 0x10, 0x9980E2);
    CHECK(read(m, kVideo, kFrench, v) && v.name == "\xC3\xB9\xC3\x9F!\xE2\x80\x99"); // ù, sharp s, !, apostrophe

    std::vector<int> hidden;
    sprites(m, hidden);
    CHECK((hidden == std::vector<int>{2, 4, 3, 5}));
}

void not_ours() {
    Fake m;
    View v;
    std::vector<int> hidden;
    CHECK(!read(m, 0, kEnglish, v)); // where the letters are is not known
    m.w32(kVideo + 0x1000 + 3 * 32, 0); // a letter is missing
    CHECK(!read(m, kVideo, kEnglish, v));
    m = Fake();
    m.w32(kWindow + 8, 0); // closed
    CHECK(!read(m, kVideo, kEnglish, v));
    sprites(m, hidden);
    CHECK(hidden.empty());
    m = Fake();
    m.w8(kSprites + 0x20 * 3 + 4, 1); // open, but the box does not show yet
    CHECK(!read(m, kVideo, kEnglish, v));
    m = Fake();
    m.w32(kWindow + 8, 0x13), m.w8(kWindow + 0x370D, 1); // its face is still to come
    CHECK(read(m, kVideo, kEnglish, v) && v.name.empty());
    m = Fake();
    m.w32(kEvents, 0); // another part of the game
    CHECK(!read(m, kVideo, kEnglish, v));
    m = Fake();
    m.face(8, 22, 0x7FFF); // a face whose file the game has not
    CHECK(!read(m, kVideo, kEnglish, v));
}

void faces() {
    Fake m;
    View v;
    m.picture(20, 0x21, 31, 31 << 5);  // red, green, then nothing
    m.picture(21, 0x10, 31 << 10, 0);  // over it: nothing, blue
    m.face(8, 20, 0x7FFF), m.face(9, 21, 0x7FFF);
    CHECK(read(m, kVideo, kEnglish, v) && v.face.w == 64 && v.face.h == 64 && v.face.id != 0);
    const auto pixel = [&](size_t i) {
        return v.face.rgba.size() >= i * 4 + 4 ? uint32_t(v.face.rgba[i * 4] << 24 | v.face.rgba[i * 4 + 1] << 16 | v.face.rgba[i * 4 + 2] << 8 | v.face.rgba[i * 4 + 3]) : 1u;
    };
    CHECK(pixel(0) == 0xFF0000FFu && pixel(1) == 0x0000FFFFu && pixel(2) == 0);
    const uint64_t one = v.face.id;
    CHECK(v.face_in == 1);
    m.w32(m.part(2, 8) + 0x1C, uint32_t(-32 * 4096)), m.w32(m.part(2, 9) + 0x1C, uint32_t(-32 * 4096));
    CHECK(read(m, kVideo, kEnglish, v) && v.face_in == 0.5f && v.face.id == one);

    const uint32_t colours = kTextures + 60 * 23; // the second picture with colours that are a texture of their own
    m.w8(m.part(2, 9) + 1, 24);
    CHECK(!read(m, kVideo, kEnglish, v));
    m.w32(colours + 4, kFiles + 24 * 0x2000), m.w32(colours + 8, 0x20), m.w32(colours + 0xC, 0x02030020);
    m.w16(kFiles + 24 * 0x2000 + 2, 31 << 5);
    CHECK(read(m, kVideo, kEnglish, v) && pixel(0) == 0xFF0000FFu && pixel(1) == 0x00FF00FFu);
    m.w8(m.part(2, 9) + 1, 21);

    m.picture(23, 0x11, 31 << 5, 0);
    m.face(12, 23, 0x3DEF); // the other one, dimmed: he listens
    CHECK(read(m, kVideo, kEnglish, v) && v.face.id == one);
    m.face(8, 20, 0x3DEF), m.face(9, 21, 0x3DEF), m.face(12, 23, 0x7FFF); // then he speaks
    CHECK(read(m, kVideo, kEnglish, v) && v.face.id != one && pixel(0) == 0x00FF00FFu);
}

void answers() {
    Fake m;
    View v;
    m.w32(kWindow + 8, 0x103);
    m.w16(m.part(2, 14) + 8, 104), m.w16(m.part(2, 14) + 0xA, 48);
    m.w32(m.part(2, 14) + 0x1C, 248 * 4096), m.w32(m.part(2, 14) + 0x20, 104 * 4096);
    m.w32(kWindow + 0x6724, 7), m.w8(kWindow + 0x6728, 2), m.w8(kWindow + 0x6729, 1);
    CHECK(read(m, kVideo, kFrench, v) && v.answers.size() == 2 && v.answers[0].text == "Oui" && v.answers[1].text == "Non" && v.chosen == 1 && !v.waiting);
    CHECK(v.answers[0].touch_x == 245 && v.answers[0].touch_y == 85 && v.answers[1].touch_y == 115);
    CHECK(read(m, kVideo, kGerman, v) && v.answers[0].text == "Ja");
    CHECK(read(m, kVideo, 0, v) && v.answers[0].text == "Yes");
    m.w8(kWindow + 0x6728, 3); // more answers than the picture has
    CHECK(!read(m, kVideo, kFrench, v));
    m.w8(kWindow + 0x6728, 2), m.w32(kWindow + 0x6724, 20); // a picture that is not known: the game's box
    m.picture(20, 0x21, 31, 31 << 5);
    CHECK(!read(m, kVideo, kFrench, v));
}

// The game's own box never shows for the picture or two in which something of it cannot be read.
void turns() {
    using Draw = Turn::Draw;
    Turn t;
    CHECK(t.next(Box::Closed) == Draw::Game && t.next(Box::Away) == Draw::Nothing && t.next(Box::Unknown) == Draw::Nothing);
    CHECK(t.next(Box::Read) == Draw::Now && t.next(Box::Unknown) == Draw::Last && t.next(Box::Read) == Draw::Now);
    CHECK(t.next(Box::Away) == Draw::Nothing && t.next(Box::Unknown) == Draw::Nothing && t.next(Box::Closed) == Draw::Game);
    t.next(Box::Read);
    int kept = 0;
    while (kept < 1000 && t.next(Box::Unknown) == Draw::Last) kept++;
    CHECK(kept == 30);                                                              // not read for long: the game's own box,
    CHECK(t.next(Box::Read) == Draw::Game && t.next(Box::Away) == Draw::Game);      // until the window closes
    CHECK(t.next(Box::Closed) == Draw::Game && t.next(Box::Read) == Draw::Now);
    Fake m;
    View v;
    CHECK(look(m, 0, kEnglish, v) == Box::Unknown);
    m.w32(kWindow + 8, 0);
    CHECK(look(m, kVideo, kEnglish, v) == Box::Closed);
}

} // namespace

int main() {
    page();
    not_ours();
    faces();
    answers();
    turns();
    if (failures) std::printf("%d failure(s)\n", failures);
    else std::printf("dialogue view: OK\n");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
