// The player's controls in the game's words and pictures (game/control_words.h, frontend/control_raster.h):
// the tables are whole, a sentence is filled, encoded and cut, the renderer and the window exchange a
// picture, and a draw list becomes pixels.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "frontend/control_raster.h"
#include "game/control_words.h"

#include <cstdio>
#include <set>

using namespace game::control_words;

namespace {

int failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++;                                      \
    } while (0)

void tables() {
    uint64_t before = 0;
    std::set<int> seen;
    for (const Picture &p : pictures()) {
        CHECK(p.hash > before); // sorted: they are searched by halves
        before = p.hash;
        CHECK(spots(p.hash).size() == p.count && p.count > 0);
        for (const Spot &s : spots(p.hash)) {
            CHECK(s.w > 0 && s.h > 0 && s.x + s.w <= 1024 && s.y + s.h <= 1024);
            CHECK(!is_card(s.what) || (s.w == 320 && s.h == 240));
            CHECK(s.page <= s.pages);
            seen.insert(int(s.what));
        }
    }
    CHECK(seen.size() == size_t(What::Burst) + 1); // each kind has a picture
    CHECK(spots(1).empty());
    // the labels of the save file ("Team Level", "Play Time"; English, French, German) are the game's own: they
    // once were taken for the "Loading..." message
    for (const uint64_t labels : {0x8DCF4AD62A60C62Eull, 0x69BEA82D246B2FACull, 0xCA1B3F807E11BF2Full})
        CHECK(spots(labels).empty());
    CHECK(!sentence_for(1));
}

void sentences() {
    // the rows do not count, the letters do
    CHECK(text_fingerprint("Touch the\nscreen") == text_fingerprint("Touch the screen"));
    CHECK(text_fingerprint("Touch the screen") != text_fingerprint("Touch the screem"));
    const Words w{"A", "Espace", "S", "Q", "", "3", "Entrée", "Maj", "Z Q S D"};
    CHECK(fill("Hold {B}, then {MOVE}.", w) == "Hold Espace, then Z Q S D.");
    CHECK(fill("Hold {L}.", w).empty());    // bound to nothing: the original stays
    CHECK(fill("Hold {OTHER}.", w).empty());
    CHECK(game_bytes("Entrée") == "Entr\xBA" "e");
    CHECK(game_bytes("¿Qué? ¡Sí!") == "\xA5Qu\xBA? \xDFS\xBE!");
    CHECK(game_bytes("ÑÒÌ") == "\xA9\xAA\xDC"); // the keys of the Spanish and Italian keyboards
    CHECK(game_bytes("\u3042").empty());
    // ten pixels a letter, rows of less than 100, two rows a page
    const auto ten = [](const char *) { return 10; };
    CHECK(cut_rows("one two three four five six", 100, 2, ten) == "one two\nthree\ffour five\nsix");
    CHECK(cut_rows("a\fb", 100, 2, ten) == "a\fb");
    CHECK(cut_rows("\x81\x66\x81\x66", 100, 2, ten) == "\x81\x66\x81\x66"); // a letter of two bytes is not cut
}

void exchange() {
    reset();
    const uint64_t hash = pictures().front().hash;
    int decoded = 0;
    const auto decode = [&](uint8_t *to) { decoded++, to[0] = 7; };
    std::array<Words, kLanguages> names;
    CHECK(!drawn(hash, 2, 2, 1, Style::Squares, decode) && take_requests().empty()); // the stylus: the original
    names[0][kA] = "Space";
    set_words(true, names, "en");
    Words now;
    CHECK(words(Language::English, now) && now[kA] == "Space");
    CHECK(!drawn(1, 2, 2, 1, Style::Squares, decode)); // not a picture of the table
    CHECK(!drawn(hash, 2, 2, 1, Style::Squares, decode));
    CHECK(!drawn(hash, 2, 2, 1, Style::Squares, decode));
    auto asked = take_requests();
    CHECK(asked.size() == 1 && decoded == 1 && asked[0].original[0] == 7);
    const uint32_t v = version();
    finish(asked[0], {2, 2, 1, std::vector<uint8_t>(16, 9)});
    CHECK(version() != v);
    const auto image = drawn(hash, 2, 2, 1, Style::Squares, decode);
    CHECK(image && image->rgba[0] == 9);
    CHECK(drawn(hash, 2, 2, 1, Style::Texts, decode) == image); // drawn the other way: this one until it is ready
    CHECK(take_requests().size() == 1);
    // another key: the old picture until the new one, and an answer for the old words is thrown away
    names[0][kA] = "E";
    set_words(true, names, "en");
    CHECK(drawn(hash, 2, 2, 1, Style::Squares, decode) == image);
    finish(asked[0], {2, 2, 1, std::vector<uint8_t>(16, 1)});
    CHECK(drawn(hash, 2, 2, 1, Style::Squares, decode) == image);
    CHECK(take_requests().size() == 1);
    set_words(false, names, "en"); // a click
    CHECK(!drawn(hash, 2, 2, 1, Style::Squares, decode));
    reset();
}

void raster() {
    using namespace frontend::control_raster;
    const uint8_t white[4] = {255, 255, 255, 255};
    const Atlas atlas{white, 1, 1, 4};
    std::vector<uint8_t> px(8 * 8 * 4, 0);
    const Target t{px.data(), 8, 8};
    const auto at = [&](int x, int y) { return &px[size_t(y * 8 + x) * 4]; };
    const auto vertex = [](float x, float y, ImU32 c) { return ImDrawVert{{x, y}, {0, 0}, c}; };
    const ImU32 half = IM_COL32(200, 100, 50, 128);
    const ImVec4 all(0, 0, 8, 8);
    // a square of two triangles, one each way round: its diagonal is drawn once
    triangle(t, atlas, all, vertex(1, 1, half), vertex(5, 1, half), vertex(5, 5, half));
    triangle(t, atlas, all, vertex(1, 1, half), vertex(1, 5, half), vertex(5, 5, half));
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            const bool in = x >= 1 && x < 5 && y >= 1 && y < 5;
            CHECK(at(x, y)[3] == (in ? 128 : 0));
            if (in) CHECK(at(x, y)[0] == 200 && at(x, y)[2] == 50);
        }
    // cut by the clip rectangle
    triangle(t, atlas, {6, 6, 7, 7}, vertex(0, 0, IM_COL32_WHITE), vertex(16, 0, IM_COL32_WHITE), vertex(0, 16, IM_COL32_WHITE));
    CHECK(at(6, 6)[3] == 255 && at(7, 6)[3] == 0 && at(6, 7)[3] == 0);
}

// A picture drawn before ImGui's first frame, as when a game loads a savestate at once.
void before_first_frame() {
    ImGui::CreateContext();
    CHECK(ImGui::GetFrameCount() == 0);
    ImGui::GetIO().Fonts->TexUvWhitePixel = {0.25f, 0.5f}; // where the fonts' picture is white
    {
        ImDrawList dl(frontend::control_raster::draw_list_data());
        dl._ResetForNewFrame();
        dl.PushClipRect({0, 0}, {64, 64});
        dl.AddRectFilled({2, 2}, {40, 30}, IM_COL32_WHITE, 6);
        dl.AddRect({2, 2}, {40, 30}, IM_COL32_WHITE, 6);
        dl.AddCircleFilled({20, 20}, 9, IM_COL32_WHITE);
        CHECK(dl.VtxBuffer.Size > 24);
        CHECK(dl.VtxBuffer[0].uv.x == 0.25f && dl.VtxBuffer[0].uv.y == 0.5f); // or the ground of a key is transparent
        dl.PopClipRect();
    }
    ImGui::DestroyContext();
}

} // namespace

int main() {
    tables();
    sentences();
    exchange();
    raster();
    before_first_frame();
    std::printf("%s\n", failures ? "test_control_words: some checks do not hold" : "test_control_words: ok");
    return failures != 0;
}
