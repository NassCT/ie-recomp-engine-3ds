// The page in front of the game's "new member" screen (join_view.h), in the themes only: the story, a capsule machine or a
// transfer opens it when a player joins and the club is full. The game's own screen goes on behind it: who comes, who leaves
// and what the story learns of it are its own (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "join_view.h"

namespace game::join_page {

void install(); // before the game starts

bool shown(JoinView &out);
void press(int area);

} // namespace game::join_page
