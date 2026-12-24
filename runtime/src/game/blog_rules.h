// The rules of the port's own page for the blog (blog_page.cpp): where the cursor goes, what the buttons and the mouse do.
// No memory of the game here, so that they are tested alone (test_blog_rules). The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <vector>

#include "blog_view.h"
#include "list_rules.h"
#include "team_rules.h"

namespace game::blog {

using enum game::team::Key;
using list::Result;

struct Page {
    list::Cursor at;
};

inline void keep_in_range(Page& p, int count) { list::keep_in_range(p.at, count, kBlogLines); }

// The next post not read yet, from the start again after the last; -1: all are read.
inline int next_fresh(const std::vector<uint8_t>& fresh, int from) {
    const int n = int(fresh.size());
    for (int i = 1; i <= n; i++)
        if (const int at = (from + i) % n; fresh[size_t(at)]) return at;
    return -1;
}

inline Result unread(Page& p, const std::vector<uint8_t>& fresh) {
    const int next = next_fresh(fresh, p.at.line);
    return next < 0 ? Result{list::kSoundNo} : list::to(p.at, next, int(fresh.size()));
}

inline Result press(Page& p, const std::vector<uint8_t>& fresh, uint16_t pressed, uint16_t repeated) {
    if (pressed & kB) return {list::kSoundBack, true};
    if (pressed & (kA | kY)) return unread(p, fresh);
    return list::arrows(p.at, pressed | repeated, int(fresh.size()), kBlogLines, true);
}

inline Result click(Page& p, const std::vector<uint8_t>& fresh, int area) {
    const int count = int(fresh.size());
    if (area >= kBlogLine && area < kBlogLine + kBlogLines) {
        const int line = p.at.scroll + area - kBlogLine;
        return line < count ? list::to(p.at, line, count) : Result{};
    }
    switch (area) {
        case kBlogBack: return {list::kSoundBack, true};
        case kBlogNext: return unread(p, fresh);
        case kBlogPrevious: case kBlogFollowing: return list::to(p.at, p.at.line + (area == kBlogFollowing ? 1 : -1), count);
        default: return {};
    }
}

}  // namespace game::blog
