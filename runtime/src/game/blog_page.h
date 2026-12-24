// The page in the place of the game's "Blog" screen (blog_view.h): the posts the story has given, who writes, what was read.
// The game's screen runs behind it (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "blog_view.h"

namespace game::blog_page {

void install(); // before the game starts

// From the window's thread. False: the page is not open.
bool shown(BlogView &out);
void press(int area);

} // namespace game::blog_page
