// The maps to travel by as one page of the window (docs/NATIVE-PAGES.md): Japan, Liocott Island, their regions, and the
// places that are open. What the page shows and what a click on it is; map_page.cpp has the game's side. The same page
// as in the DS games' engine, whose maps are others.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>

#include "team_view.h"

namespace game {

// The game's numbers. Of the maps: the two large ones, and the regions, which come after the one they are on.
constexpr int kMapJapan = 0, kMapIsland = 10, kMapFuji = 24, kMaps = 25;
// Of the places of a map: the last two are the larger map (of a large one: the other) and the caravan.
constexpr int kMapAbove = 19, kMapCaravan = 20, kMapPlaces = 21;
constexpr bool large_map(int region) { return region == kMapJapan || region == kMapIsland; }
// Water all around: what is beside it is the sea.
constexpr bool map_in_sea(int region) { return large_map(region) || (region >= 18 && region <= 22); }
constexpr int map_above(int region) { return region == kMapIsland || region == kMapFuji || (region > 0 && region < kMapIsland) ? kMapJapan : kMapIsland; }

enum MapArea : int { kMapBack = 1, kMapGo = 2, kMapPlace = 0x10 }; // + the number of the place

struct MapView {
    bool ready = false;
    float dark = 0;
    int region = 0;
    struct Place {
        bool open = false;
        float x = 0, y = 0, w = 0, h = 0; // in parts of the picture
    } places[kMapPlaces];
    int cursor = 0, here = 0; // the chosen place; where the team is
    std::string objective; // of the story, as under the game's map of the field
    uint32_t picture_id = 0;
    TeamPicture picture; // width x height, RGBA; none: not in this cartridge
    int width = 0, height = 0;
};

} // namespace game
