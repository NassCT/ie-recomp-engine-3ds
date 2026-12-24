// The rules of the port's own page for the help (help_page.cpp): where the cursor goes, which page of a subject shows. No
// memory of the game here, so that they are tested alone (test_help_rules). The same as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "help_view.h"
#include "list_rules.h"
#include "team_rules.h"

namespace game::help {

struct Subject {
    bool known = false;
    int pages = 0;
};
using Tabs = std::vector<Subject>[kHelpTabs];

struct Page {
    int tab = 0, page = 0;
    int line[kHelpTabs] = {};
};

inline void keep_in_range(Page& p, const Tabs& tabs) {
    p.tab = std::clamp(p.tab, 0, kHelpTabs - 1);
    for (int t = 0; t < kHelpTabs; t++) p.line[t] = std::clamp(p.line[t], 0, std::max(int(tabs[t].size()) - 1, 0));
    const std::vector<Subject>& tab = tabs[p.tab];
    p.page = std::clamp(p.page, 0, tab.empty() ? 0 : std::max(tab[size_t(p.line[p.tab])].pages - 1, 0));
}

// What the buttons and the mouse do, the page being in range.
inline list::Result act(Page& p, const Tabs& tabs, uint16_t pressed, uint16_t repeated, int area) {
    using enum team::Key;
    const std::vector<Subject>& tab = tabs[p.tab];
    const int count = int(tab.size());
    const auto open_tab = [&](int to) -> list::Result {
        if (to == p.tab || tabs[to].empty()) return {};
        p.tab = to, p.page = 0;
        return {list::kSoundMove};
    };
    const auto choose = [&](int line) -> list::Result {
        if (line == p.line[p.tab] || line >= count) return {};
        p.line[p.tab] = line, p.page = 0;
        return {list::kSoundMove};
    };
    const auto turn = [&](int by) -> list::Result {
        if (!count || !tab[size_t(p.line[p.tab])].known) return {list::kSoundNo};
        const int pages = tab[size_t(p.line[p.tab])].pages;
        if (pages < 2) return {};
        p.page = (p.page + by + pages) % pages;
        return {list::kSoundOk};
    };
    if (area == kHelpBack || pressed & kB) return {list::kSoundBack, true};
    if (area >= kHelpTab && area < kHelpTab + kHelpTabs) return open_tab(area - kHelpTab);
    if (area >= kHelpSubject && area < kHelpSubject + kHelpSubjects) return choose(area - kHelpSubject);
    if (pressed & (kL | kR)) return open_tab(p.tab ^ 1);
    if (count && (pressed | repeated) & (kUp | kDown)) return choose((p.line[p.tab] + ((pressed | repeated) & kDown ? 1 : count - 1)) % count);
    if (area == kHelpNext || area == kHelpWheelDown || pressed & (kA | kRight)) return turn(1);
    if (area == kHelpBefore || area == kHelpWheelUp || pressed & kLeft) return turn(-1);
    return {};
}

}  // namespace game::help
