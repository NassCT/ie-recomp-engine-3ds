// The club's blog ("Infos" of the field's menu) as one page of the window (docs/NATIVE-PAGES.md): the posts on the left, the
// one under the cursor and its comment on the right. What the page shows and what a click on it is; blog_page.cpp keeps it,
// by the rules of blog_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

#include "team_view.h"

namespace game {

constexpr int kBlogLines = 7;  // shown at once

enum BlogArea : int {
    kBlogBack = 1, kBlogNext,
    kBlogPrevious = 0x0B, kBlogFollowing = 0x0C,  // the wheel
    kBlogLine = 0x100,  // + the place in the list shown
};

struct BlogLine {
    std::string title;
    bool fresh = false;  // the game's "new"
    TeamPlayer who;      // who writes: their face and element
};

struct BlogView {
    bool ready = false;
    float dark = 0;
    int count = 0, fresh = 0, line = 0, scroll = 0;
    BlogLine shown[kBlogLines];
    std::string title, text, comment;  // of the post under the cursor; no comment: empty
    TeamPlayer author, reader;
};

}  // namespace game
