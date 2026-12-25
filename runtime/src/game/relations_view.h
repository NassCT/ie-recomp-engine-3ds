// The game's "Relations" screen as one page of the window (docs/NATIVE-PAGES.md): the whole map of who knows whom, who can
// join now, and what the others wait for. What the page shows and what a click on it is; relations_page.cpp keeps it, by
// the rules of relations_rules.h. The same page as in the DS games' engine, with what this game adds: the chests, and the
// players along the edges.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_view.h"

namespace game {

constexpr int kRelationsWide = 768, kRelationsHigh = 576; // the cartridge's map: nine of its screens
constexpr float kRelationsNear = 2.1f; // how much larger than the whole map the near view is

// The page's areas.
enum RelationsArea {
    kRelationsPart = 0x0B, kRelationsWhole = 0x0C, // the wheel: nearer, farther
    kRelationsYes = 0x1A, kRelationsNo = 0x1B,
    kRelationsBack = 0x34, kRelationsAsk = 0x36,
    kRelationsZoom = 0x40, kRelationsBefore, kRelationsAfter, // the whole map or a part; the last or next who can join
    kRelationsNode = 0x100, // + its number
};

struct RelationsNode {
    enum class State : uint8_t {
        Far, // no open link leads there: only its place is shown
        Waiting, // something is asked first
        Free, // a player who can join, a gate gone through, a chest to open
        Member, // in the club; a chest already opened
    } state = State::Far;
    enum class Kind : uint8_t { Player, Gate, Chest } kind = Kind::Player;
    int x = 0, y = 0;
    bool back = false; // joined once, and left
    bool edge = false; // one of those along the edges
    TeamPlayer who; // near view: of a player who is reached
};

struct RelationsLink {
    int a = 0, b = 0;
    bool open = false;
};

struct RelationsView {
    bool ready = false;
    float dark = 0;
    bool whole = false; // the whole map is shown
    std::vector<RelationsNode> nodes;
    std::vector<RelationsLink> links;
    int node = 0, free = 0; // the chosen one; how many who never joined can now
    int friendship = 0, cost = 0;
    enum class Note : uint8_t { None, Friendship, Coming, Full } note = Note::None; // why the last "Recruit" was refused
    bool asking = false, yes = false;
    bool can = false; // the chosen one can be asked to join, or opened
    std::string says; // what the game says of the chosen one
    std::string got; // what the chest just opened held
    TeamView sheet; // of the chosen player, when `known`
    bool known = false;
};

} // namespace game
