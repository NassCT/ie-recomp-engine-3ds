// What the port's own drawing of the field's menu shows, and what a click on it is; field_menu.cpp reads it from the
// game. The same as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "emblem_view.h"

namespace game {

// What a line is, whatever the game calls it: for its picture.
enum class MenuItem : uint8_t {
    Friends, Inventory, Formation, Info, System, Save, // the main list
    Items, Equipment, Techniques, // of the inventory
    Match, Battle, Connect, // of the formations
    Blog, Organise, Binder, TechniqueBinder, Status, Kits, ConnectInfo, Standings, // of the infos
    Records, Help, Settings, // of the system
};

struct MenuLine {
    MenuItem item{};
    std::string label; // the game's word for it
    bool available = true; // false: grey, the game refuses it
    std::vector<MenuLine> lines; // the list it opens; none: a screen of the game
};

// The team of the wireless games, its line under the cursor.
struct MenuTeam {
    bool shown = false;
    std::string name, title;
    int level = 0, wins = 0;
    Emblem emblem;
};

// One of the four who walk with the hero.
struct MenuWalker {
    TeamPlayer player;
    int fp = 0, fp_max = 0, tp = 0, tp_max = 0;
};

struct FieldMenuView {
    std::string title;
    std::vector<MenuLine> lines; // the main list, each with its own
    std::vector<int> cursor; // the line chosen in each open list, the main one's first
    std::string points[2]; // the words for the two below: "Prestige", "Friendship"
    uint32_t prestige = 0, friendship = 0;
    MenuTeam team;
    MenuWalker walkers[4]; // drawn with a theme only; nobody: uid 0
    std::string objective; // of the story, as below the map
    float light = 1; // the screen's own fade, over it all
};

// A click on a line: the lines that lead to it, the main list's first. None: back.
inline int menu_area(const std::vector<int> &path) {
    int area = 0;
    for (size_t i = 0; i < path.size() && i < 3; i++) area |= (path[i] + 1) << (4 * i);
    return area;
}
inline std::vector<int> menu_path(int area) {
    std::vector<int> path;
    for (; area & 15; area >>= 4) path.push_back((area & 15) - 1);
    return path;
}

} // namespace game
