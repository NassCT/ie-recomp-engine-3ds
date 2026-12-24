// The rules of the port's own page for the game's "Items" screen (items_page.cpp): which items a tab shows, who they can
// be given to, in what order, and what the buttons and the mouse do. No memory of the game here, so that they are tested
// alone (test_items_rules). The same page as in the DS games' engine; what IE3 adds is the maps and tickets one uses.
//
// What an item does, who refuses it and what can be thrown away is what the game's screen allows; the rest is ours.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>

#include "items_view.h"
#include "team_rules.h"

namespace game::items {

using enum game::team::Key;

constexpr int kMostLines = 256;  // the cartridge has far fewer of these kinds
constexpr int kGiftFrames = 90;   // frames the gift is shown
constexpr int kHurried = 45;      // after the last of an item, unless another line is chosen

// The kinds of the cartridge's list of items that this screen shows.
enum Kind : uint8_t { kDrink = 1, kFood = 2, kMeal = 3, kTicket = 9, kStoryThing = 11, kKeyThing = 12 };

inline int tab_of(int kind) {  // -1: another screen's
    if (kind >= kDrink && kind <= kMeal) return kItemsToUse;
    return kind == kTicket || kind == kStoryThing || kind == kKeyThing ? kItemsKept : -1;
}
inline bool can_use(int kind) { return kind == kTicket; }  // a map, a ticket, a notebook: it opens something
inline bool gives_fp(int kind) { return kind == kDrink || kind == kMeal; }
inline bool gives_tp(int kind) { return kind == kFood || kind == kMeal; }

struct Line {
    uint16_t item = 0;
    uint8_t kind = 0, count = 0;
    int16_t points = 0;      // given back
    uint8_t has_price = 0;   // what has none cannot be thrown away
};

struct Player {
    uint16_t uid = 0;
    int16_t fp = 0, fp_max = 0, tp = 0, tp_max = 0;
};

// What the game has now: the items of the open tab, in the cartridge's order, and the team.
struct Facts {
    Line lines[kMostLines];
    int count = 0;
    Player team[kItemsPlayers];
};

enum class Leave : uint8_t { No, Back, Equipment, Techniques, Formation };

struct Page {
    uint8_t mode = 0, tab = 0;
    uint8_t player = 0;      // the line chosen in `order`
    uint8_t option = 0, yes = 0, leave = 0;
    uint8_t fresh = 0;       // frames left to show the last gift
    uint8_t sorted = 0;      // `order` is made
    int16_t line = 0, scroll = 0;
    int16_t frames = 0, leaving = 0;
    uint16_t item = 0;       // the one `order` was made for
    uint16_t given_to = 0;
    int16_t given_fp = 0, given_tp = 0;
    int16_t kept_line = 0;   // of the other tab
    uint8_t order[kItemsPlayers] = {};
};

struct Result {
    int sound = 0;  // the game's number
    Leave leave = Leave::No;
    uint16_t give = 0, to = 0;  // this item to that player
    uint16_t discard = 0;       // one of these thrown away
    uint16_t use = 0;           // this one opens something
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9, kSoundUse = 0x15 };

inline ItemsMode mode_of(const Page& p) { return ItemsMode(p.mode); }
inline void set(Page& p, ItemsMode mode) { p.mode = uint8_t(mode); }

inline const Line* chosen(const Page& p, const Facts& f) { return p.line >= 0 && p.line < f.count ? &f.lines[p.line] : nullptr; }

// What the player would really get: never over the gauge.
inline int gain_fp(const Line& item, const Player& who) {
    return gives_fp(item.kind) ? std::clamp<int>(who.fp_max - who.fp, 0, std::max<int>(item.points, 0)) : 0;
}
inline int gain_tp(const Line& item, const Player& who) {
    return gives_tp(item.kind) ? std::clamp<int>(who.tp_max - who.tp, 0, std::max<int>(item.points, 0)) : 0;
}
// The game takes the item only for a gauge that is not full.
inline bool can_give(const Line& item, const Player& who) { return who.uid && item.count && (gain_fp(item, who) || gain_tp(item, who)); }
inline bool can_discard(const Line& item) { return item.has_price && item.count; }

// The most tired first, by the gauges the item fills, those who cannot take it last. Places without a player go to the
// end. The order stays while the item does, so that nobody moves under the hand that gives.
inline void arrange(Page& p, const Facts& f) {
    const Line* const item = chosen(p, f);
    auto rest = [&](int place) {  // in thousandths of the gauge
        const Player& who = f.team[place];
        if (!who.uid) return 3000;
        auto part = [](int now, int most) { return most > 0 ? now * 1000 / most : 1000; };
        const int fp = part(who.fp, who.fp_max), tp = part(who.tp, who.tp_max);
        if (!item || tab_of(item->kind) != kItemsToUse) return 0;  // the team's own order
        const int least = !gives_tp(item->kind) ? fp : !gives_fp(item->kind) ? tp : std::min(fp, tp);
        return can_give(*item, who) ? least : 2000;
    };
    for (int i = 0; i < kItemsPlayers; i++) p.order[i] = uint8_t(i);
    std::stable_sort(std::begin(p.order), std::end(p.order), [&](uint8_t a, uint8_t b) { return rest(a) < rest(b); });
    p.item = item ? item->item : uint16_t(0);
    p.sorted = 1;
    p.player = 0;
}

inline int people(const Facts& f) {
    return int(std::count_if(std::begin(f.team), std::end(f.team), [](const Player& who) { return who.uid != 0; }));
}
inline const Player& target(const Page& p, const Facts& f) { return f.team[p.order[p.player]]; }

// The page against what the game has now: a savestate, the last one of an item given.
inline void keep_in_range(Page& p, const Facts& f) {
    auto most = [](auto& n, int max) { n = std::remove_reference_t<decltype(n)>(std::clamp<int>(n, 0, std::max(max, 0))); };
    most(p.mode, int(ItemsMode::Discard));
    most(p.tab, kItemsTabs - 1);
    most(p.line, f.count - 1);
    most(p.scroll, f.count - kItemsLines);
    if (p.line < p.scroll) p.scroll = p.line;
    if (p.line >= p.scroll + kItemsLines) p.scroll = int16_t(p.line - kItemsLines + 1);
    most(p.option, kItemsOptions - 1);
    for (uint8_t& place : p.order) place %= kItemsPlayers;
    const Line* const item = chosen(p, f);
    if (!p.sorted || p.item != (item ? item->item : 0)) {
        if (mode_of(p) == ItemsMode::Who || mode_of(p) == ItemsMode::Discard) set(p, ItemsMode::List);
        arrange(p, f);
    }
    most(p.player, people(f) - 1);
    if (!item && mode_of(p) != ItemsMode::Options) set(p, ItemsMode::List);
}

inline Result move_line(Page& p, const Facts& f, int by, bool around) {
    if (!f.count) return {};
    const int to = p.line + by;
    p.line = int16_t(around && (to < 0 || to >= f.count) ? (to + f.count) % f.count : std::clamp(to, 0, f.count - 1));
    return {kSoundMove};
}

inline Result open_tab(Page& p, int tab) {
    if (tab == p.tab || mode_of(p) == ItemsMode::Options || mode_of(p) == ItemsMode::Discard) return {};
    p.tab = uint8_t(tab);
    std::swap(p.line, p.kept_line);
    set(p, ItemsMode::List);
    return {kSoundOk};
}

inline Result to_players(Page& p, const Facts& f) {
    const Line* const item = chosen(p, f);
    if (!item || tab_of(item->kind) != kItemsToUse || !people(f)) return {kSoundNo};
    set(p, ItemsMode::Who);
    return {kSoundOk};
}

inline Result give(Page& p, const Facts& f) {
    const Line* const item = chosen(p, f);
    if (!item || !can_give(*item, target(p, f))) return {kSoundNo};
    return {.sound = kSoundUse, .give = item->item, .to = target(p, f).uid};
}

inline Result options(Page& p) {
    if (mode_of(p) != ItemsMode::List && mode_of(p) != ItemsMode::Who) return {};
    p.option = 0;
    set(p, ItemsMode::Options);
    return {kSoundOk};
}

inline Result confirm(Page& p, const Facts& f) {
    const Line* const item = chosen(p, f);
    switch (mode_of(p)) {
        case ItemsMode::List:
            if (item && can_use(item->kind)) return {.sound = kSoundOk, .use = item->item};
            return to_players(p, f);
        case ItemsMode::Who: return give(p, f);
        case ItemsMode::Options:
            switch (p.option) {
                case 0:
                    if (!item || !can_discard(*item)) return {kSoundNo};
                    p.yes = 0;
                    set(p, ItemsMode::Discard);
                    return {kSoundOk};
                case 1: return {kSoundOk, Leave::Equipment};
                case 2: return {kSoundOk, Leave::Techniques};
                default: return {kSoundOk, Leave::Formation};
            }
        case ItemsMode::Discard:
            set(p, ItemsMode::List);
            if (!p.yes || !item) return {kSoundBack};
            return {.sound = kSoundOk, .discard = item->item};
    }
    return {};
}

inline Result back(Page& p) {
    if (mode_of(p) == ItemsMode::List) return {kSoundBack, Leave::Back};
    set(p, ItemsMode::List);
    return {kSoundBack};
}

inline Result arrow(Page& p, const Facts& f, int across, int down, bool fresh) {  // `fresh`: just pressed, not held
    switch (mode_of(p)) {
        case ItemsMode::List:
            if (down) return move_line(p, f, down, fresh);
            return across > 0 && fresh && p.tab == kItemsToUse ? to_players(p, f) : Result{};
        case ItemsMode::Who: {
            const int all = people(f), column = p.player % kItemsColumns;
            if (across < 0 && !column) {
                if (!fresh) return {};
                set(p, ItemsMode::List);
                return {kSoundMove};
            }
            const int to = p.player + (across ? across : down * kItemsColumns);
            if (to < 0 || to >= all || (across > 0 && column == kItemsColumns - 1)) return {};
            p.player = uint8_t(to);
            return {kSoundMove};
        }
        case ItemsMode::Options:
            if (!down) return {};
            p.option = uint8_t((p.option + kItemsOptions + down) % kItemsOptions);
            return {kSoundMove};
        case ItemsMode::Discard:
            if (!across || p.yes == (across < 0)) return {};
            p.yes = across < 0;
            return {kSoundMove};
    }
    return {};
}

inline Result press(Page& p, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    if (pressed & kY) return options(p);
    if (pressed & (kL | kR)) return open_tab(p, (p.tab + 1) % kItemsTabs);
    const uint16_t keys = pressed | repeated;
    if (keys & (kUp | kDown)) return arrow(p, f, 0, keys & kDown ? 1 : -1, (pressed & (kUp | kDown)) != 0);
    if (keys & (kLeft | kRight)) return arrow(p, f, keys & kRight ? 1 : -1, 0, (pressed & (kLeft | kRight)) != 0);
    return {};
}

// The mouse on one of the page's areas (ItemsArea).
inline Result click(Page& p, const Facts& f, int area) {
    const ItemsMode mode = mode_of(p);
    const bool free = mode == ItemsMode::List || mode == ItemsMode::Who;
    if (area >= kItemsGive && area < kItemsGive + kItemsPlayers) {
        const Line* const item = chosen(p, f);
        if (!free || !item || tab_of(item->kind) != kItemsToUse || area - kItemsGive >= people(f)) return {};
        // The last one has just been given: the next click of a hurried hand is not for the item that took its line.
        if (mode == ItemsMode::List && p.fresh > kGiftFrames - kHurried) return {};
        p.player = uint8_t(area - kItemsGive);
        set(p, ItemsMode::Who);
        return give(p, f);
    }
    if ((area >= kItemsPick && area < kItemsPick + kMostLines) || (area >= kItemsMenu && area < kItemsMenu + kMostLines)) {
        const bool menu = area >= kItemsMenu;
        const int line = area - (menu ? int(kItemsMenu) : int(kItemsPick));
        if (!free || line >= f.count) return {};
        p.line = int16_t(line);
        p.fresh = 0;
        set(p, ItemsMode::List);
        return menu ? options(p) : Result{kSoundMove};
    }
    if (area == kItemsPrevious || area == kItemsNext) {
        if (!free || f.count <= kItemsLines) return {};
        return mode == ItemsMode::List ? move_line(p, f, area == kItemsNext ? 1 : -1, false) : Result{};
    }
    if (area >= kItemsTab && area < kItemsTab + kItemsTabs) return open_tab(p, area - kItemsTab);
    if (area >= kItemsOption && area < kItemsOption + kItemsOptions) {
        if (mode != ItemsMode::Options) return {};
        p.option = uint8_t(area - kItemsOption);
        return confirm(p, f);
    }
    switch (area) {
        case kItemsOk: return free ? confirm(p, f) : Result{};
        case kItemsBack: return back(p);
        case kItemsOptionsOpen: return options(p);
        case kItemsYes: case kItemsNo:
            if (mode != ItemsMode::Discard) return {};
            p.yes = area == kItemsYes;
            return confirm(p, f);
        default: return {};
    }
}

}  // namespace game::items
