// The player's own controls in the words and the pictures of the game (docs/CONTROL-WORDS.md), as in the
// DS games. Inazuma Eleven 3 speaks of a stylus, a touch screen and the A, B, X, Y, L and R of a 3DS;
// played with a keyboard or a gamepad (button_play.h), these words are wrong. Always on, no setting:
//  - a line of dialogue that names them becomes a sentence of ours as the game starts to write it;
//  - a texture that shows them (a tutorial card, "Get your stylus ready!", the round A B X Y and the L and
//    R of the menus, a few messages) is drawn with ours in their place.
// Both are known by a fingerprint of the original (control_words_data.inc, control_words_pictures.inc: no
// text and no picture of the game), so what a mod or a translation changed is never replaced. While the
// stylus (mouse, touch) is the last device used, the originals show.
//
// This file is free of SDL, of the renderers and of the game's memory (runtime/tests/test_control_words.cpp).
// Three threads meet here: the game's (the dialogues), the renderer's (drawn), the window's (the rest).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace game::control_words {

// ---- What is recognised ----

enum class What : uint8_t {
    A, B, X, Y, L, R,
    // messages: a part of a texture
    Kick, CancelPass, Loading, Saving, RunButton,
    // cards: the 320 x 240 the game shows of a texture
    Announce, Move, Pass, PassAndGo, Plan, Shoot, Force, Sprint, Special, TimeOut, RunSetting, Names, Walk, Run, Talk,
    LongShot, Burst,
};
constexpr bool is_card(What w) { return w >= What::Announce; }

struct Spot {
    What what;
    uint16_t x, y, w, h;        // in the texture's pixels, from the top left
    uint8_t page = 0, pages = 0; // the "1/4" of a tutorial, 0 without
};
struct Picture {
    uint64_t hash; // hash_bytes of the texture's bytes, as for the HD textures
    uint16_t first, count;
};
// The places of a texture that shows a control; none for the others.
std::span<const Spot> spots(uint64_t texture_hash);
std::span<const Picture> pictures(); // all of them, by hash (tests)

// ---- The words ----

enum Button : int { kA, kB, kX, kY, kL, kR, kStart, kSelect, kMove, kButtons };
using Words = std::array<std::string, kButtons>; // in UTF-8, "" when nothing is bound

// A line of dialogue's fingerprint: its letters, whatever the rows (the game cuts them again).
uint64_t text_fingerprint(std::string_view text);
enum class Language : uint8_t { English, French, German, Spanish, Italian }; // the cartridges' (EN/FR/DE, EN/ES/IT)
constexpr size_t kLanguages = 5;
struct Sentence {
    uint64_t fingerprint; // of the original
    Language language;
    const char *text;
};
// Our sentence for this original; nullptr when it is not one.
const Sentence *sentence_for(uint64_t fingerprint);
// The sentence with its {A}, {MOVE}... replaced; "" when one of them has no name.
std::string fill(std::string_view sentence, const Words &words);
// UTF-8 in the bytes of the game's font; "" when it lacks a letter.
std::string game_bytes(std::string_view utf8);
// Cuts it between words in rows of `row` pixels, `rows` a page ('\n', '\f'); width(at): of a letter.
std::string cut_rows(std::string_view bytes, int row, int rows, const std::function<int(const char *)> &width);

// The player's words now. on = false: the stylus was used last, or nobody plays (a replayed input).
// In each language: the game's is not always the menus'. look: what else changes the pictures.
void set_words(bool on, const std::array<Words, kLanguages> &words, const std::string &look);
bool words(Language language, Words &out);

// ---- The pictures ----

struct Image {
    uint32_t w = 0, h = 0, scale = 1;
    std::vector<uint8_t> rgba; // rows from the top
};
// What the player's controls are drawn over: the original's pixels as squares, the same with its lines of text written
// again (video/picture_lines.h), or all of it drawn again (video/redraw.h).
enum class Style : uint8_t { Squares, Texts, Smooth, SmoothPixelWords };
// The renderer: the texture `hash` with the player's controls, `scale` times its size; null while the original
// shows (words off) or ours is being made. `decode` fills w x h x 4 bytes, rows from the top, once.
std::shared_ptr<const Image> drawn(uint64_t hash, uint32_t w, uint32_t h, uint32_t scale, Style style,
                                   const std::function<void(uint8_t *)> &decode);
// Changes each time drawn() may answer something else for a texture of the table.
uint32_t version();
// The window: what the renderer waits for, each with its original; then ours, `scale` times its size.
struct Request {
    uint64_t hash;
    uint32_t w, h, scale, words;
    Style style;
    std::vector<uint8_t> original; // w x h, rows from the top
};
std::vector<Request> take_requests();
void finish(const Request &r, Image image);
void reset(); // tests

} // namespace game::control_words
