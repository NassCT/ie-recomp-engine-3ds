// Inazuma Eleven GO: its screens, its hero's speed. No game data: the pictures are made here.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "frontend/go_screens.h"
#include "frontend/screen_layout.h"
#include "game/go_walk.h"
#include "video/page_columns.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace frontend;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++; \
    } while (0)

struct Picture {
    std::vector<uint8_t> px;
    explicit Picture(uint8_t r, uint8_t g, uint8_t b) : px(320 * 240 * 4) { box(0, 0, 320, 240, r, g, b); }
    void box(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
        for (int j = y; j < y + h; j++)
            for (int i = x; i < x + w; i++) {
                uint8_t *p = px.data() + (j * 320 + i) * 4;
                p[0] = r, p[1] = g, p[2] = b, p[3] = 255;
            }
    }
    go_screens::Look look() const { return go_screens::look(px.data(), 320, 240); }
};

static void test_pictures() {
    Picture film(0, 0, 0); // black, with two lines of words
    CHECK(film.look().behind && film.look().words && film.look().empty); // between two sentences
    film.box(210, 226, 40, 8, 60, 240, 230);   // « START >> Skip » alone is not a sentence
    film.box(284, 226, 28, 8, 255, 255, 255);
    CHECK(film.look().behind && film.look().words && film.look().silent && !film.look().empty);
    film.box(60, 110, 200, 3, 255, 255, 255);
    film.box(60, 130, 160, 3, 255, 255, 255);
    CHECK(film.look().words);
    CHECK(film.look().behind && !film.look().empty && !film.look().silent);
    film.box(32, 60, 256, 120, 16, 60, 130); // the question "Skip this movie?"
    CHECK(!film.look().behind && !film.look().words);

    Picture lesson(4, 16, 60); // the dark blue background, and its lightning bolt
    lesson.box(0, 0, 320, 60, 2, 6, 24);
    CHECK(lesson.look().behind && lesson.look().empty && !lesson.look().words);
    lesson.box(305, 222, 10, 12, 250, 220, 40);
    CHECK(lesson.look().behind && lesson.look().empty);
    lesson.box(20, 40, 280, 30, 220, 220, 220);
    CHECK(!lesson.look().behind && !lesson.look().empty);

    CHECK(!Picture(70, 130, 60).look().behind);   // a map
    CHECK(!Picture(70, 200, 240).look().behind);  // the keyboard of a name
    CHECK(!go_screens::look(nullptr, 320, 240).behind);

    Picture teams(2, 50, 102); // the blue bands under the two teams' names: touch it anywhere, there is nothing else
    for (int y = 0; y < 240; y += 40) teams.box(0, y, 320, 14, 8, 92, 164);
    CHECK(teams.look().behind && teams.look().empty && teams.look().anywhere && !teams.look().words);
    teams.box(100, 100, 60, 20, 230, 230, 230); // a button
    CHECK(!teams.look().behind && !teams.look().anywhere);
    CHECK(!film.look().anywhere && !lesson.look().anywhere && !Picture(2, 50, 102).look().anywhere);
    Picture gradient(2, 50, 102);
    for (int y = 0; y < 240; y++) gradient.box(0, y, 320, 1, 2, 50, uint8_t(90 + y / 3));
    CHECK(!gradient.look().anywhere && !gradient.look().empty);
}

// The players of a match, before it: one pitch over the two screens.
static void test_one_picture() {
    constexpr int kW = go_screens::kAcross, kH = go_screens::kDown;
    std::vector<uint8_t> top(size_t(kW) * kH * 4), bottom(top.size());
    const auto pitch = [&](std::vector<uint8_t> &to, bool is_top) {
        for (int i = 0; i < kW * kH; i++) {
            const int x = is_top ? (2 * (i % kW) + 1) * 400 / (2 * kW) - 40 : (2 * (i % kW) + 1) * 320 / (2 * kW);
            const bool shadow = (x >= 5 && x < 10) || (x >= 310 && x < 315), out = x < 5 || x >= 315;
            uint8_t *px = &to[size_t(i) * 4];
            px[0] = 0, px[1] = shadow ? 8 : out ? 36 : 110, px[2] = shadow ? 30 : out ? 130 : 150, px[3] = 255;
        }
    };
    pitch(top, true), pitch(bottom, false);
    CHECK(go_screens::one_picture(top.data(), bottom.data()));
    for (int i = 20; i < 30; i++) bottom[size_t(i) * 4] = 240; // a head over the edge
    CHECK(go_screens::one_picture(top.data(), bottom.data()));
    CHECK(!go_screens::still_one_picture(bottom.data())); // one row of it is not the page
    for (int y = 0; y < kH; y++)
        for (const int x : {3, kW - 4}) {
            uint8_t *px = &bottom[size_t(y * kW + x) * 4];
            px[0] = 0, px[1] = 88, px[2] = y < 24 ? 150 : 20; // a player flies past the lower half
        }
    CHECK(go_screens::still_one_picture(bottom.data()));
    std::vector<uint8_t> plain(bottom.size(), uint8_t(10)); // two plain backgrounds, and a title on the lower one
    std::fill(plain.begin() + 20 * 4, plain.begin() + 30 * 4, uint8_t(220));
    CHECK(!go_screens::one_picture(std::vector<uint8_t>(plain.size(), uint8_t(10)).data(), plain.data()));
    std::fill(top.begin(), top.end(), uint8_t(200));
    CHECK(!go_screens::one_picture(top.data(), bottom.data()));
    std::fill(bottom.begin(), bottom.end(), uint8_t(200)); // a flash of light, or a plain background
    CHECK(!go_screens::still_one_picture(bottom.data()));
    CHECK(!go_screens::one_picture(top.data(), bottom.data()));

    ScreenLayoutInput in;
    in.action_first = in.one_picture = true;
    for (const char *layout : {"single", "hybrid", "stacked", "side-by-side"})
        for (const char *shape : {"off", "16:9", "21:9"}) {
            in.layout = layout, in.widescreen_shape = shape;
            const ScreenLayoutResult r = compute_screen_layout(in);
            CHECK(r.shown[0] && r.shown[1] && !r.framed && r.rect[0].y == 0.0f && r.rect[1].y == r.rect[0].h);
            CHECK(r.rect[0].x + r.rect[0].w / 2 == r.rect[1].x + r.rect[1].w / 2 && r.rect[0].h == r.rect[1].h);
            CHECK(r.rect[0].w == 400.0f && r.rect[1].w == 320.0f && r.rect[1].y + r.rect[1].h == r.h && r.rect[0].x >= 0.0f);
        }
    in.second_window = true;
    CHECK(!compute_screen_layout(in).shown[0]);
}

// The action takes the same place whichever screen the game draws it on.
static void test_one_place_for_the_action() {
    for (const char *layout : {"stacked", "side-by-side", "second_window", "hybrid", "single"}) {
        ScreenLayoutInput in;
        in.layout = layout;
        in.widescreen_shape = "16:9";
        in.top_width = in.bottom_width = 428.0f;
        in.action_first = true;
        in.top_3d_focus = true;
        const ScreenLayoutResult field = compute_screen_layout(in);
        in.top_3d_focus = false;
        const ScreenLayoutResult match = compute_screen_layout(in);
        const Rect a = field.rect[0], b = match.rect[1];
        CHECK(field.shown[0] && match.shown[1]);
        CHECK(a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h);
        in.swap_screens = true; // the player's choice still changes them over
        const Rect c = compute_screen_layout(in).rect[1];
        CHECK(std::strcmp(layout, "second_window") == 0 || c.x != b.x || c.y != b.y);
    }
}

// A window for each screen: the main one keeps its size, whichever screen it shows.
static void test_two_windows_keep_their_size() {
    ScreenLayoutInput in;
    in.second_window = in.action_first = true;
    in.top_3d_focus = true;
    const ScreenLayoutResult field = compute_screen_layout(in);
    in.top_3d_focus = false;
    const ScreenLayoutResult match = compute_screen_layout(in);
    CHECK(field.w == match.w && field.h == match.h);
    CHECK(field.shown[0] && !field.shown[1] && match.shown[1] && !match.shown[0]);
    CHECK(match.rect[1].x == 40.0f && match.rect[1].w == 320.0f);
    float x = 0, y = 0;
    CHECK(map_touch(match, 40.0f + 160.0f, 120.0f, x, y) && x == 160.0f && y == 120.0f);
}

static void test_small_screen_stays_up() {
    ScreenLayoutInput in;
    in.layout = "single";
    in.widescreen_shape = "16:9";
    in.top_width = in.bottom_width = 428.0f;
    in.action_first = true;
    for (bool top : {true, false}) {
        in.top_3d_focus = top;
        const Rect small = compute_screen_layout(in).rect[top ? 1 : 0];
        CHECK(small.y == 4.0f && small.y + small.h <= kReadingTop);
        CHECK(small.x >= 0.0f && small.x + small.w <= 428.0f);
        CHECK(top ? small.x > 214.0f : small.x + small.w < 54.0f + 282.0f); // a match's buttons: x 282 to 320 of the touch screen
    }
    in.top_3d_focus = in.film_words = true; // subtitles: whole, low, in the middle
    const ScreenLayoutResult film = compute_screen_layout(in);
    CHECK(film.rect[1].y > 150.0f && film.rect[1].y + film.rect[1].h <= 240.0f);
    CHECK(std::fabs(film.rect[1].x + film.rect[1].w / 2 - 214.0f) < 0.1f);
    CHECK(std::fabs(film.rect[1].w / film.rect[1].h - film.src[1].w / film.src[1].h) < 0.01f);
    in.top_3d_focus = in.film_words = false;
    in.pip_spot = "top-left"; // a place the player chose stays
    const Rect chosen = compute_screen_layout(in).rect[0];
    in.action_first = false;
    CHECK(chosen.x == compute_screen_layout(in).rect[0].x);
}

// The game's menu: the page to touch is large, whole, and the figures of the other screen are beside it, not over it.
static void test_pages() {
    CHECK(go_screens::page(2, 0, false));
    CHECK(!go_screens::page(29, 0, false) && !go_screens::page(0, 0, false)); // a place; a film
    CHECK(!go_screens::page(2, 9, false) && !go_screens::page(2, 0, true));   // a match; nothing to touch
    ScreenLayoutInput in;
    in.layout = "single";
    in.action_first = true;
    for (const char *shape : {"16:10", "16:9", "21:9"}) {
        in.widescreen_shape = shape;
        in.top_width = shape_width(shape);
        in.bottom_width = 320.0f;
        const ScreenLayoutResult page = compute_screen_layout(in);
        CHECK(page.first == 1 && page.shown[0] && page.rect[1].w >= 0.84f * 320.0f);
        CHECK(!rects_overlap(page.rect[0], page.rect[1]));
        CHECK(page.rect[0].x + page.rect[0].w <= page.w && page.rect[0].y + page.rect[0].h <= page.h);
        in.action_first = false;
        CHECK(page.rect[0].w > compute_screen_layout(in).rect[0].w || std::strcmp(shape, "16:10") == 0);
        in.action_first = true;
    }
}

// The same page over a match, whose pitch is still drawn: seen by its background and its bar, after the last 3D draw.
static void test_page_over_match() {
    pica::CoveredScene s;
    auto page = [&] { s.add(-1, -0.583f, -1, 1, true), s.add(-1, 1, -1, 1, true), s.add(0.5f, 0.76f, -0.7f, -0.5f, true); };
    s.world(), page();
    CHECK(s.finish() && !s.finish());
    page(), s.world();
    CHECK(!s.finish()); // the pitch came after
    s.world(), s.add(-3, 1, -1, 3, false), s.add(-1, 1, -1, 1, false);
    CHECK(!s.finish()); // a fade
    s.world(), s.add(-0.983f, -0.742f, 0.144f, 0.525f, true), s.add(-1, -0.6f, -1, 1, true);
    CHECK(!s.finish()); // a duel and its buttons
    s.world(), s.add(-1, 1, -1, 1, true, true);
    CHECK(s.finish()); // the teams' names: no bar, but nothing shows through
    s.world(), s.add(-1, 0.5f, -1, 1, true, true);
    CHECK(!s.finish()); // not all of the screen

    std::vector<uint8_t> texels(512 * 256 * 4, 255);
    CHECK(pica::solid_picture(texels.data(), 256, 512, 0) && pica::solid_picture(texels.data(), 512, 256, 0));
    CHECK(!pica::solid_picture(texels.data(), 256, 256, 0) && !pica::solid_picture(nullptr, 256, 512, 0));
    CHECK(pica::solid_picture(nullptr, 64, 64, 1) && !pica::solid_picture(texels.data(), 256, 512, 2));
    std::fill(texels.begin(), texels.end(), uint8_t(128));
    CHECK(!pica::solid_picture(texels.data(), 256, 512, 0) && !pica::solid_picture(texels.data(), 512, 256, 0));
}

// Items at half-time: its background is two bands of a small sheet, drawn in one go.
static void test_bands() {
    pica::Bands b;
    const auto band = [&](float from, float to) { b.add(from, to, -1, 1, {0, 1, 0}, {0, 0, 1}), b.add(from, to, -1, 1, {1, 1, 0}, {0, 1, 1}); };
    band(-1, -0.067f), b.add(-0.5f, 0.5f, -0.8f, 0.8f, {0, 0, 0}, {0, 0, 0}), band(-0.067f, 1);
    CHECK(b.whole() && b.count == 4);
    b.clear(), band(-0.067f, 1), band(-1, -0.067f); // whichever comes first
    CHECK(b.whole());
    b.clear(), band(-1, 0.567f), band(-1, 0.3f); // the Fighting Spirits' menu: the pitch is above it
    CHECK(!b.whole());
    b.clear(), band(-1, -0.2f), band(0.2f, 1);
    CHECK(!b.whole());
    b.clear(), band(-1, 1); // Formation: only one
    CHECK(b.whole() && b.all([](float, float) { return true; }));
    CHECK(!b.all([](float u, float v) { return u + v > 0.5f; })); // a hole in a corner
    b.clear();
    for (int i = 0; i < 100; i++) band(-1, 0);
    CHECK(b.count == pica::Bands::kMost && !b.whole());
}

// A card of help of Inazuma Eleven 3: a picture over the whole screen, after the town, then only veils.
static void test_help_card() {
    pica::HelpCard c;
    auto picture = [&] { c.add(-1, 1, -1, 1, true, 512, 256); };
    c.world(), picture(), c.add(-1, 1, -1, 1, true, 16, 16), c.add(-1, 1, -1, 1, false, 0, 0);
    CHECK(c.finish() && !c.finish());
    picture();
    CHECK(!c.finish()); // a page of the menus: no town under it
    c.world(), picture(), c.world();
    CHECK(!c.finish()); // the town came after
    c.world(), picture(), c.add(-0.9f, -0.5f, -0.9f, 0.9f, true, 256, 32);
    CHECK(!c.finish()); // words over it
    c.world(), c.add(-1, 1, -1, 1, true, 16, 16);
    CHECK(!c.finish()); // a fade
}

static void test_speed() {
    using namespace game::go_walk;
    float run, walk;
    std::memcpy(&run, &kRunSpeed, 4), std::memcpy(&walk, &kGameSpeed, 4);
    CHECK(walk == 3.0f && run > walk && run <= 2 * walk);
    CHECK(speed(0) == kRunSpeed && speed(1) == kRunSpeed);
    CHECK(speed(kSlowButton) == kGameSpeed && speed(kSlowButton | 0x40) == kGameSpeed);
}

int main() {
    test_pictures();
    test_one_place_for_the_action();
    test_two_windows_keep_their_size();
    test_small_screen_stays_up();
    test_pages();
    test_page_over_match();
    test_one_picture();
    test_bands();
    test_help_card();
    test_speed();
    std::printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures != 0;
}
