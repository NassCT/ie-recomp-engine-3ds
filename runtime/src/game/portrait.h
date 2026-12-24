// The players' portraits, as the game's own screens lay them: the shirt of the team in its colours, the head over it.
// Made out of the cartridge's pictures, six times larger with their outlines redrawn (outlines.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "roster.h"
#include "team_view.h"

namespace game {

struct Portrait {
    uint32_t id = 0; // changes with the picture; 0: none
    TeamPicture picture;
};

// Returns true when the picture had to be made, which takes a moment: with `unpack` off, nothing is made and `out` stays
// as it is. From the game's thread.
bool portrait(const roster::Memory &m, const roster::Person &who, const roster::Shirt &worn, bool unpack, Portrait &out);

// The pictures kept to be shown again are dropped. On the game's thread, as portrait().
void forget_portraits();

} // namespace game
