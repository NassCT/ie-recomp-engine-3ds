// The rules of the port's own page for the players index (index_page.cpp): who is listed, where the cursor goes, what the
// buttons and the mouse do. No memory of the game here, so that they are tested alone (test_index_rules). The same page
// as in the DS games' engine; here a player of several teams is listed once in each.
//
// Who can be listed, what is known of them and when "new" goes away is what the game's screen does; the rest is ours.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

#include "index_view.h"
#include "list_rules.h"
#include "team_rules.h"

namespace game::index {

using enum game::team::Key;
using list::Result;

// A player of the cartridge's index, in its order.
struct Entry {
    uint16_t uid = 0, unit = 0;                // unit: their line of unitbase.dat
    int16_t group[kIndexTabs] = {-1, -1, -1};  // in each tab, -1: not listed there
    std::string name, whole;                   // as a search reads them: the nickname, the full name
};

struct Book {
    std::vector<Entry> players;
    int groups[kIndexTabs] = {};
};

// What the game has now, by player.
struct Facts {
    std::vector<uint8_t> known, fresh;  // known: 0 no, 1 met, 2 everything
    std::vector<uint8_t> open[kIndexTabs];  // the groups that can be shown
};

struct Page {
    uint8_t mode = 0, tab = 0;
    bool only_new = false;
    int16_t group = 0, line = 0, scroll = 0, group_scroll = 0;  // scroll: in rows
    uint16_t search[kIndexSearchMost] = {};
    std::vector<uint8_t> was_new;  // when "new only" was chosen: nobody goes away under the cursor
};

inline IndexMode mode_of(const Page& p) { return IndexMode(p.mode); }
inline void set(Page& p, IndexMode mode) { p.mode = uint8_t(mode); }
inline bool was_new(const Page& p, size_t i) { return i < p.was_new.size() && p.was_new[i]; }
inline bool filtered(const Page& p) { return p.only_new || p.search[0]; }

inline std::string search_text(const Page& p) {
    std::string out;
    for (const uint16_t c : p.search)
        if (c) team::put(out, c);
    return out;
}

inline bool listed(const Facts& f, const Entry& who, int tab) {
    const int group = who.group[tab];
    return group >= 0 && f.open[tab][size_t(group)];
}

// The players shown, by their number in the book. The club is one long list, its letters are where they start in it; the
// teams and the places are shown one at a time, unless a search or "new only" looks in all of them.
inline std::vector<int16_t> list_of(const Page& p, const Book& book, const Facts& f) {
    std::vector<int16_t> out;
    const std::string wanted = team::plain(search_text(p));
    for (size_t i = 0; i < book.players.size(); i++) {
        const Entry& who = book.players[i];
        if (!listed(f, who, p.tab)) continue;
        if (!filtered(p) && p.tab != kIndexClub && who.group[p.tab] != p.group) continue;
        if (p.only_new && !(f.known[i] && was_new(p, i))) continue;
        if (!wanted.empty() && !(f.known[i] && (who.name.find(wanted) != std::string::npos || (f.known[i] == 2 && who.whole.find(wanted) != std::string::npos)))) continue;
        out.push_back(int16_t(i));
    }
    std::stable_sort(out.begin(), out.end(), [&](int16_t a, int16_t b) { return book.players[size_t(a)].group[p.tab] < book.players[size_t(b)].group[p.tab]; });
    return out;
}

inline void count(const Page& p, const Book& book, const Facts& f, int& seen, int& all) {
    seen = all = 0;
    for (size_t i = 0; i < book.players.size(); i++) {
        const Entry& who = book.players[i];
        if (who.group[p.tab] < 0) continue;
        all++, seen += f.known[i] != 0;
    }
}

inline int chosen(const Page& p, const std::vector<int16_t>& shown) {
    return p.line >= 0 && size_t(p.line) < shown.size() ? shown[size_t(p.line)] : -1;
}

// The cursor in the list and in the part of it that is seen.
inline void keep_in_range(Page& p, const Book& book, const std::vector<int16_t>& shown) {
    const int columns = index_columns(p.tab), all = int(shown.size()), rows = (all + columns - 1) / columns;
    p.line = int16_t(std::clamp<int>(p.line, 0, std::max(all - 1, 0)));
    const int row = p.line / columns;
    p.scroll = int16_t(std::clamp<int>(p.scroll, std::max(row - kIndexRows + 1, 0), row));
    p.scroll = int16_t(std::clamp<int>(p.scroll, 0, std::max(rows - kIndexRows, 0)));
    if (const int who = chosen(p, shown); who >= 0) p.group = book.players[size_t(who)].group[p.tab];
    p.group = int16_t(std::clamp<int>(p.group, 0, std::max(book.groups[p.tab] - 1, 0)));
    // One more on each side: a click on the last one seen shows the next.
    p.group_scroll = int16_t(std::clamp<int>(p.group_scroll, std::max(p.group - kIndexGroupsShown + 2, 0), std::max(p.group - 1, 0)));
    p.group_scroll = int16_t(std::clamp<int>(p.group_scroll, 0, std::max(book.groups[p.tab] - kIndexGroupsShown, 0)));
}

inline bool tab_open(const Facts& f, int tab) { return std::any_of(f.open[tab].begin(), f.open[tab].end(), [](uint8_t on) { return on != 0; }); }

// Everything against what the game has now: another of its states may have been loaded.
inline void keep_in_range(Page& p, const Book& book, const Facts& f) {
    if (p.mode > uint8_t(IndexMode::Typing)) p.mode = 0;
    if (p.tab >= kIndexTabs || !tab_open(f, p.tab)) p.tab = 0;
    p.group = int16_t(std::clamp<int>(p.group, 0, std::max(book.groups[p.tab] - 1, 0)));
    keep_in_range(p, book, list_of(p, book, f));
}

// To the first player of a group, its row first.
inline Result to_group(Page& p, const Book& book, const Facts& f, int group) {
    if (group < 0 || group >= book.groups[p.tab] || !f.open[p.tab][size_t(group)]) return {list::kSoundNo};
    p.group = int16_t(group);
    if (!filtered(p) && p.tab != kIndexClub) {
        p.line = p.scroll = 0;
        return {list::kSoundMove};
    }
    const std::vector<int16_t> shown = list_of(p, book, f);
    for (size_t i = 0; i < shown.size(); i++) {
        if (book.players[size_t(shown[i])].group[p.tab] != group) continue;
        p.line = int16_t(i), p.scroll = int16_t(p.line / index_columns(p.tab));
        return {list::kSoundMove};
    }
    return {list::kSoundNo};
}

// The page as it opens: on the first player known.
inline void to_first_known(Page& p, const Book& book, const Facts& f) {
    const std::vector<int16_t> shown = list_of(p, book, f);
    const auto at = std::find_if(shown.begin(), shown.end(), [&](int16_t who) { return f.known[size_t(who)] != 0; });
    if (at != shown.end()) p.line = int16_t(at - shown.begin()), p.scroll = int16_t(p.line / index_columns(p.tab));
}

// The group after (before) the one of the cursor that has someone to show.
inline Result next_group(Page& p, const Book& book, const Facts& f, int by) {
    for (int to = p.group + by; to >= 0 && to < book.groups[p.tab]; to += by) {
        if (!f.open[p.tab][size_t(to)]) continue;
        const Page before = p;
        const Result r = to_group(p, book, f, to);
        if (r.sound != list::kSoundNo) return r;
        p = before;
    }
    return {};
}

inline Result open_tab(Page& p, const Facts& f, int tab) {
    if (tab == p.tab) return {};
    if (tab < 0 || tab >= kIndexTabs || !tab_open(f, tab)) return {list::kSoundNo};
    p.tab = uint8_t(tab);
    p.line = p.scroll = 0, p.group_scroll = 0;
    p.group = int16_t(std::find_if(f.open[tab].begin(), f.open[tab].end(), [](uint8_t on) { return on != 0; }) - f.open[tab].begin());
    set(p, IndexMode::Grid);
    return {list::kSoundMove};
}

inline Result only_new(Page& p, const Book& book, const Facts& f) {
    p.only_new = !p.only_new;
    p.was_new = p.only_new ? f.fresh : std::vector<uint8_t>();
    if (p.only_new && list_of(p, book, f).empty()) {  // nobody new in this tab
        p.only_new = false;
        return {list::kSoundNo};
    }
    p.line = p.scroll = 0;
    set(p, IndexMode::Grid);
    return {list::kSoundOk};
}

inline Result type(Page& p, int letter) {  // 0: the last one goes; -1: all of them
    uint16_t* const end = std::end(p.search);
    uint16_t* const free = std::find(p.search, end, uint16_t(0));
    if (letter < 0) std::fill(p.search, end, uint16_t(0));
    else if (letter == 0 && free != p.search) free[-1] = 0;
    else if (letter >= ' ' && letter <= 0xFFFF && free != end && (letter < 0xD800 || letter > 0xDFFF)) *free = uint16_t(letter);
    else return {};
    p.line = p.scroll = 0;
    return {};
}

inline Result back(Page& p) {
    if (mode_of(p) == IndexMode::Typing) {
        set(p, IndexMode::Grid);
        return {list::kSoundOk};
    }
    if (filtered(p)) {  // what was looked for first
        type(p, -1);
        p.only_new = false;
        set(p, IndexMode::Grid);
        return {list::kSoundBack};
    }
    return {list::kSoundBack, true};
}

inline Result arrow(Page& p, const Book& book, const Facts& f, int across, int down) {
    if (mode_of(p) == IndexMode::Typing) return {};
    if (mode_of(p) == IndexMode::Groups) {
        if (down) return next_group(p, book, f, down);
        if (across < 0) return {};
        set(p, IndexMode::Grid);
        return {list::kSoundMove};
    }
    const int columns = index_columns(p.tab), all = int(list_of(p, book, f).size()), column = p.line % columns;
    if (across < 0 && !column) {
        set(p, IndexMode::Groups);
        return {list::kSoundMove};
    }
    if (across) {
        if (p.line + across >= all || column + across >= columns) return {};
        p.line = int16_t(p.line + across);
        return {list::kSoundMove};
    }
    const int to = p.line + down * columns, last = all - 1;
    if (to >= 0 && to <= last) p.line = int16_t(to);
    else if (down > 0 && p.line / columns < last / columns) p.line = int16_t(last);  // the last row is shorter
    else if (!filtered(p) && p.tab != kIndexClub) {  // the team after, or before
        const Result r = next_group(p, book, f, down);
        if (r.sound != list::kSoundMove) return {};
        const int there = int(list_of(p, book, f).size());
        p.line = int16_t(std::min(down > 0 ? column : (std::max(there - 1, 0) / columns) * columns + column, std::max(there - 1, 0)));
        return r;
    } else return {};
    return {list::kSoundMove};
}

inline Result press(Page& p, const Book& book, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kB) return back(p);
    if (mode_of(p) == IndexMode::Typing) return pressed & kA ? back(p) : Result{};
    if (pressed & kA) {
        if (mode_of(p) != IndexMode::Groups) return {};
        set(p, IndexMode::Grid);
        return {list::kSoundOk};
    }
    if (pressed & kX) {
        set(p, IndexMode::Typing);
        return {list::kSoundOk};
    }
    if (pressed & kY) return only_new(p, book, f);
    if (pressed & (kL | kR)) {
        const int by = pressed & kR ? 1 : kIndexTabs - 1;
        for (int tab = (p.tab + by) % kIndexTabs; tab != p.tab; tab = (tab + by) % kIndexTabs)
            if (tab_open(f, tab)) return open_tab(p, f, tab);
        return {list::kSoundNo};
    }
    const uint16_t keys = pressed | repeated;
    if (keys & (kUp | kDown)) return arrow(p, book, f, 0, keys & kDown ? 1 : -1);
    if (keys & (kLeft | kRight)) return arrow(p, book, f, keys & kRight ? 1 : -1, 0);
    return {};
}

// The mouse on one of the page's areas (IndexArea), and the letters typed in the search.
inline Result click(Page& p, const Book& book, const Facts& f, int area) {
    const bool typing = mode_of(p) == IndexMode::Typing;
    if (area >= kTeamType) return typing ? type(p, area - kTeamType) : Result{};
    if (area >= kIndexCell && area < kIndexCell + kIndexShown) {
        const int to = p.scroll * index_columns(p.tab) + area - kIndexCell;
        if (to >= int(list_of(p, book, f).size())) return {};
        p.line = int16_t(to);
        set(p, IndexMode::Grid);
        return {list::kSoundMove};
    }
    if (area >= kIndexGroup && area < kIndexCell) {
        if (typing) set(p, IndexMode::Grid);
        const Page before = p;
        const Result r = to_group(p, book, f, area - kIndexGroup);
        if (r.sound == list::kSoundNo) p = before;
        return r;
    }
    if (area >= kIndexTab && area < kIndexTab + kIndexTabs) return open_tab(p, f, area - kIndexTab);
    switch (area) {
        case kIndexBack: return back(p);
        case kIndexNew: return only_new(p, book, f);
        case kTeamSearch:
            if (typing) return {};
            set(p, IndexMode::Typing);
            return {list::kSoundOk};
        case kTeamSearchClear: return type(p, -1);
        case kTeamErase: return typing ? type(p, 0) : Result{};
        case kTeamSearchEnd: return typing ? back(p) : Result{};
        case kIndexPrevious: case kIndexNext: {  // the wheel
            if (typing) set(p, IndexMode::Grid);
            if (mode_of(p) == IndexMode::Groups) set(p, IndexMode::Grid);
            return arrow(p, book, f, 0, area == kIndexNext ? 1 : -1);
        }
        default: return {};
    }
}

}  // namespace game::index
