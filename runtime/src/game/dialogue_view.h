// The story's dialogue box, read from the game's memory for the port to draw its own (docs/DIALOGUE-BOX.md). The game
// always runs its box: only what is drawn changes.
//
// This part is the logic alone, through a small interface to the memory, so that the unit tests drive it without the
// game. dialogue_view_hook.cpp runs it from the game's own functions and leaves the game's box out of its picture.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "button_play.h"

namespace game::dialogue_view {

// A picture of the game: RGBA, with what is not drawn transparent. `id` changes with the picture.
struct Picture {
    uint64_t id = 0;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

struct Letter {
    std::string text; // UTF-8
    uint32_t rgb = 0xFFFFFF;
};

// What the box says now. The rows are cut by the game: a page is what the player turns with a button.
struct View {
    std::string name;                      // who speaks, "" for nobody
    std::vector<std::vector<Letter>> rows; // the whole page, also the letters still to come
    int shown = 0;                         // letters shown so far, spaces included
    bool waiting = false;                  // a button goes on: the game shows its little arrow
    float beat = 0;                        // and how bright the arrow is as it blinks, 0 to 1
    Picture face;                          // who speaks
    float face_in = 1;                     // how much of it is on the screen, as it slides in from the side
    struct Answer {
        std::string text;
        int touch_x = 0, touch_y = 0; // its place on the game's touch screen (320 x 240), for a click on ours
    };
    std::vector<Answer> answers; // empty: nothing to choose
    int chosen = 0;
};

// The text of the game's pictures of answers, in the languages of the console's settings. Any other: English, as
// the game does.
enum Language : int { kEnglish = 1, kFrench = 2, kGerman = 3, kItalian = 4, kSpanish = 5 };

// The window's object: in the manager of the events (button_play_hook.cpp).
constexpr uint32_t kEvents = 0x08B2BC0Cu, kEventsClass = 0x00F3CE30u, kWindow = kEvents + 0x26B4u;

// The box as it is; false when it is closed, or when something in it is not known (the game's own is then shown).
// `letters`: where the video memory's letters are (hook), 0 when it is not known yet.
bool read(const button_play::Memory &memory, uint32_t letters, int language, View &out);

// The sprites the box is made of, none when it is closed.
void sprites(const button_play::Memory &memory, std::vector<int> &out);

} // namespace game::dialogue_view
