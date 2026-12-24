// An emblem as the window gets it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "team_view.h"

namespace game {

constexpr uint32_t kEmblemId = 0x50000000u; // apart from the faces' and the help's

struct Emblem {
    uint32_t id = 0;
    TeamPicture picture; // width x height, RGBA; none: not in this cartridge
    int width = 0, height = 0;
};

} // namespace game
