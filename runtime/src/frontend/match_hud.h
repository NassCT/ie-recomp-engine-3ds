// Our own display of a match over the field ([video] native_screens), drawn at the window's resolution from
// game/match_view.h: the score and the clock, a map of the pitch and the player being moved while the ball is in play;
// the placement, the time-out and the
// substitutions; the figures at half-time and at the end; in a duel or a shot, the two players face to face with their FP and TP, the totals the game gives, and every command
// with its cost or the reason it cannot be taken. docs/IE3-MATCH.md, "The match shown by the port".
//
// The look is kStyle alone (match_hud.cpp): its colours, sizes and roundings are changed there, never in the drawing.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "game/match_view.h"

#include <functional>
#include <vector>

struct ImDrawList;
struct ImFont;

namespace frontend::match_hud {

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
};

// What is shown, and what the window alone knows.
struct Scene {
    game::match_view::Match match;
    int line = 0;  // the command chosen, in Choice::commands
    int mover = -1; // the player the buttons move, a roster id
    Box touch;        // the touch screen's 320x240 in the window (w is 0: not shown): our buttons stand on the game's
    float view_w = 0; // width of the field on screen, world units: the frame on the map (0: none)
    bool shown() const { return match.on; }
};

struct Pen {
    ImDrawList *list = nullptr;
    ImFont *text = nullptr, *bold = nullptr, *label = nullptr, *heavy = nullptr;
    // an icon of ui/icons_embedded.h, in the menu's drawing
    std::function<void(const char *name, float x, float y, float size, unsigned main, unsigned cut)> icon;
    // the portrait of a player in a square, false when there is none yet
    std::function<bool(const game::match_view::Player &who, float x, float y, float side)> face;
    // the button that takes a command, or that lets a shot go, as the device used last writes it, centred there
    std::function<void(float x, float y, float height, bool let_go)> take_button;
};

// Where the parts go in a window of w x h; `scale`: the interface's size, 1 by default. Pure.
struct Plan {
    float fit = 1; // window pixels for one of the 1280x720 design
    float score_fit = 1; // the same for the score, which stays as it is during a choice
    Box score, map, card, band, bar;
    Box side[2];                // ours, the rival's
    std::vector<Box> commands;  // as Choice::commands
};
Plan plan(float w, float h, float scale, size_t commands);

// The command under a point of the window, -1 for none.
int command_at(const Plan &p, float x, float y);

void draw(const Pen &pen, const Scene &scene, float w, float h, float scale);

} // namespace frontend::match_hud
