// The rules of the port's own page for the techniques index (binder_page.cpp): the lists, where the cursor goes, what the
// buttons and the mouse do. No memory of the game here, so that they are tested alone (test_binder_rules). The same page
// as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "binder_view.h"
#include "list_rules.h"

namespace game::binder {

using enum game::team::Key;
using list::Result;

struct Page {
    list::Cursor at;
    uint8_t tab = 0, sort = 0;
    uint8_t people = 0;  // which page of those who know the technique
};

// A line of the game's index: its place in each sort.
struct Entry {
    uint16_t technique = 0, manual = 0, about = 0;  // the item that teaches it, what the index says of it
    int16_t order[kBinderSorts] = {};
    uint8_t tab = 0;
    bool known = false;
    uint8_t players = 0, manuals = 0;  // who know it, in the bag
};
using Book = std::vector<Entry>;

inline std::vector<int> list_of(const Book& book, int tab, int sort) {  // lines of the book
    std::vector<int> out;
    for (size_t i = 0; i < book.size(); i++)
        if (book[i].tab == tab) out.push_back(int(i));
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) { return book[size_t(a)].order[sort] < book[size_t(b)].order[sort]; });
    return out;
}

inline void keep_in_range(Page& p, const Book& book, int pages) {
    p.tab = std::min<uint8_t>(p.tab, kBinderTabs - 1), p.sort = std::min<uint8_t>(p.sort, kBinderSorts - 1);
    if (p.people >= pages) p.people = 0;
    list::keep_in_range(p.at, int(list_of(book, p.tab, p.sort).size()), kBinderLines);
}

inline Result open_tab(Page& p, int tab) {
    tab = (tab + kBinderTabs) % kBinderTabs;
    if (tab == p.tab) return {};
    p.tab = uint8_t(tab), p.at = {}, p.people = 0;
    return {list::kSoundMove};
}

// The next sort: the cursor stays on its technique.
inline Result sort_next(Page& p, const Book& book) {
    const std::vector<int> now = list_of(book, p.tab, p.sort);
    p.sort = uint8_t((p.sort + 1) % kBinderSorts);
    if (now.empty()) return {list::kSoundOk};
    const std::vector<int> next = list_of(book, p.tab, p.sort);
    p.at.line = int16_t(std::find(next.begin(), next.end(), now[size_t(p.at.line)]) - next.begin());
    return {list::kSoundOk};
}

inline Result more(Page& p, int pages) {
    if (pages < 2) return {list::kSoundNo};
    p.people = uint8_t((p.people + 1) % pages);
    return {list::kSoundMove};
}

inline Result moved(Page& p, Result r) {
    if (r.sound) p.people = 0;
    return r;
}

// `pages`: how many the players who know the technique fill.
inline Result press(Page& p, const Book& book, int pages, uint16_t pressed, uint16_t repeated) {
    if (pressed & kB) return {list::kSoundBack, true};
    if (pressed & (kL | kR)) return open_tab(p, p.tab + (pressed & kR ? 1 : -1));
    if (pressed & kY) return sort_next(p, book);
    if (pressed & (kA | kX)) return more(p, pages);
    return moved(p, list::arrows(p.at, pressed | repeated, int(list_of(book, p.tab, p.sort).size()), kBinderLines, false));
}

inline Result click(Page& p, const Book& book, int pages, int area) {
    const int count = int(list_of(book, p.tab, p.sort).size());
    if (area >= kBinderTab && area < kBinderTab + kBinderTabs) return open_tab(p, area - kBinderTab);
    if (area >= kBinderLine && area < kBinderLine + kBinderLines) {
        const int line = p.at.scroll + area - kBinderLine;
        return line < count ? moved(p, list::to(p.at, line, count)) : Result{};
    }
    switch (area) {
        case kBinderBack: return {list::kSoundBack, true};
        case kBinderSortNext: return sort_next(p, book);
        case kBinderMore: return more(p, pages);
        case kBinderPrevious: case kBinderNext: return moved(p, list::to(p.at, p.at.line + (area == kBinderNext ? 1 : -1), count));
        default: return {};
    }
}

}  // namespace game::binder
