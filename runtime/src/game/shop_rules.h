// The rules of the port's own page for the game's shops (shop_page.cpp): how many can be bought or sold, and what the
// buttons and the mouse do. No memory of the game here, so that they are tested alone (test_shop_rules). The same page as
// in the DS games' engine.
//
// What is sold, for how much, at most 99 of a thing and 999 999 points are what the game allows; the rest is ours.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>
#include <vector>

#include "shop_view.h"
#include "team_rules.h"

namespace game::shop {

using enum game::team::Key;

constexpr int kMostOfOne = 99, kMostMoney = 999999;
constexpr int kFreshFrames = 90;       // the last deal is told
constexpr int kHurried = 20;           // after a deal or a question: a second click is not for what is under it
constexpr int kManyAtOnce = 10;        // L and R

struct Line {
    uint16_t item = 0;
    uint8_t kind = 0, count = 0;       // in the bag
    uint8_t owned = 0;                 // with those the players wear
    int price = 0;                     // of one: what is paid, or got
};

// What the game has now.
struct Facts {
    bool selling = false;
    std::vector<Line> lines;
    int money = 0;
    uint16_t players[kShopPlayers] = {};  // 0: nobody
    bool can_wear[kShopPlayers] = {};     // the chosen thing, from the bag
};

struct Page {
    uint8_t mode = 0;
    uint8_t yes = 0, fresh = 0, player = 0, quiet = 0;  // quiet: frames during which a line or a player takes no click
    int16_t line = 0, scroll = 0, amount = 1;
    uint16_t item = 0;                 // the one `amount` is for
    uint16_t done = 0, done_count = 0; // the last deal
    uint16_t asked = 0;                // the item `can` and `has` are for: the game's answers about a manual, a bit for each player
    uint16_t can = 0, has = 0;
};

struct Result {
    int sound = 0;       // the game's number
    bool leave = false;
    int deal = 0;        // this many of the chosen thing bought or sold
    uint16_t wear = 0;   // the chosen thing on this player
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9, kSoundWear = 0x19, kSoundDeal = 0x40A6 };

inline ShopMode mode_of(const Page& p) { return ShopMode(p.mode); }
inline void set(Page& p, ShopMode mode) { p.mode = uint8_t(mode); }

inline const Line* chosen(const Page& p, const Facts& f) { return p.line >= 0 && p.line < int(f.lines.size()) ? &f.lines[size_t(p.line)] : nullptr; }

// How many of a thing at most; 0: not one.
inline int most(const Line& l, const Facts& f) {
    if (l.price <= 0) return f.selling ? l.count : 0;
    if (f.selling) return std::min<int>(l.count, kMostMoney / l.price);
    return std::clamp(std::min(f.money / l.price, kMostOfOne - l.owned), 0, kMostOfOne);
}
inline ShopWhy why(const Line& l, const Facts& f) {
    if (most(l, f)) return ShopWhy::Fine;
    return l.owned >= kMostOfOne ? ShopWhy::Full : ShopWhy::Money;
}

inline int people(const Facts& f) {
    return int(std::count_if(std::begin(f.players), std::end(f.players), [](uint16_t uid) { return uid != 0; }));
}
inline bool can_wear(const Facts& f) { return std::any_of(std::begin(f.can_wear), std::end(f.can_wear), [](bool can) { return can; }); }

// The page against what the game has now.
inline void keep_in_range(Page& p, const Facts& f) {
    auto within = [](auto& n, int low, int high) { n = std::remove_reference_t<decltype(n)>(std::clamp<int>(n, low, std::max(high, low))); };
    const int count = int(f.lines.size());
    within(p.mode, 0, int(ShopMode::Who));
    within(p.line, 0, count - 1);
    within(p.scroll, 0, count - kShopLines);
    if (p.line < p.scroll) p.scroll = p.line;
    if (p.line >= p.scroll + kShopLines) p.scroll = int16_t(p.line - kShopLines + 1);
    const Line* const l = chosen(p, f);
    const uint16_t item = l ? l->item : uint16_t(0);
    if (p.item != item) p.item = item, p.amount = 1, set(p, ShopMode::List);
    within(p.amount, 1, l ? most(*l, f) : 1);
    within(p.player, 0, kShopPlayers - 1);
    if (p.quiet > kHurried) p.quiet = kHurried;
    if (mode_of(p) == ShopMode::Sure && (!l || !most(*l, f))) set(p, ShopMode::List);
    if (mode_of(p) == ShopMode::Who && !can_wear(f)) set(p, ShopMode::List);
}

inline Result move_line(Page& p, const Facts& f, int by, bool around) {
    const int count = int(f.lines.size()), to = p.line + by;
    if (!count) return {};
    p.line = int16_t(around && (to < 0 || to >= count) ? (to + count) % count : std::clamp(to, 0, count - 1));
    return {kSoundMove};
}

// One by one it turns, as on the DS: from one to the most and back.
inline Result change_amount(Page& p, const Facts& f, int by) {
    const Line* const l = chosen(p, f);
    const int all = l ? most(*l, f) : 0;
    if (all < 1) return {kSoundNo};
    const int to = p.amount + by;
    if (by == 1 || by == -1) p.amount = int16_t(to < 1 ? all : to > all ? 1 : to);
    else p.amount = int16_t(std::clamp(to, 1, all));
    return {kSoundMove};
}

inline Result ask(Page& p, const Facts& f) {
    const Line* const l = chosen(p, f);
    if (!l || !most(*l, f)) return {kSoundNo};
    p.yes = 1;
    set(p, ShopMode::Sure);
    return {kSoundOk};
}

inline Result to_players(Page& p, const Facts& f) {
    if (mode_of(p) != ShopMode::List) return {};
    if (!can_wear(f)) return {kSoundNo};
    p.player = uint8_t(std::find(std::begin(f.can_wear), std::end(f.can_wear), true) - std::begin(f.can_wear));
    set(p, ShopMode::Who);
    return {kSoundOk};
}

inline Result wear(Page& p, const Facts& f, int player) {
    if (player < 0 || player >= kShopPlayers || !f.can_wear[player]) return {kSoundNo};
    p.player = uint8_t(player);
    p.quiet = kHurried;
    set(p, ShopMode::List);
    return {.sound = kSoundWear, .wear = f.players[player]};
}

inline Result confirm(Page& p, const Facts& f) {
    switch (mode_of(p)) {
        case ShopMode::List: return ask(p, f);
        case ShopMode::Sure:
            set(p, ShopMode::List);
            p.quiet = kHurried;
            if (!p.yes) return {kSoundBack};
            return {.sound = kSoundDeal, .deal = p.amount};
        case ShopMode::Who: return wear(p, f, p.player);
    }
    return {};
}

inline Result back(Page& p) {
    if (mode_of(p) == ShopMode::List) return {.sound = kSoundBack, .leave = true};
    set(p, ShopMode::List);
    p.quiet = kHurried;
    return {kSoundBack};
}

inline Result move_player(Page& p, const Facts& f, int across, int down) {
    const int column = p.player % kShopColumns + across, to = p.player + across + down * kShopColumns;
    if (column < 0 || column >= kShopColumns || to < 0 || to >= people(f)) return {};
    p.player = uint8_t(to);
    return {kSoundMove};
}

inline Result press(Page& p, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    if (pressed & kY) return to_players(p, f);
    const uint16_t keys = pressed | repeated;
    const int across = keys & kRight ? 1 : keys & kLeft ? -1 : 0, down = keys & kDown ? 1 : keys & kUp ? -1 : 0;
    switch (mode_of(p)) {
        case ShopMode::List:
            if (down) return move_line(p, f, down, (pressed & (kUp | kDown)) != 0);
            if (across) return change_amount(p, f, across);
            if (keys & (kL | kR)) return change_amount(p, f, keys & kR ? kManyAtOnce : -kManyAtOnce);
            return {};
        case ShopMode::Sure:
            if (!across || bool(p.yes) == (across < 0)) return {};
            p.yes = across < 0;
            return {kSoundMove};
        case ShopMode::Who: return across || down ? move_player(p, f, down ? 0 : across, down) : Result{};
    }
    return {};
}

// The mouse on one of the page's areas (ShopArea).
inline Result click(Page& p, const Facts& f, int area) {
    const ShopMode mode = mode_of(p);
    if (area >= kShopPick && area < kShopPick + int(f.lines.size())) {
        if (mode == ShopMode::Sure || p.quiet) return {};
        const int line = area - kShopPick;
        if (line == p.line && mode == ShopMode::List) return ask(p, f);
        p.line = int16_t(line);
        set(p, ShopMode::List);
        return {kSoundMove};
    }
    if (area >= kShopPlayer && area < kShopPlayer + kShopPlayers) {
        if (mode == ShopMode::Sure || p.quiet) return {};
        return wear(p, f, area - kShopPlayer);
    }
    switch (area) {
        case kShopPrevious: case kShopNext:
            return mode == ShopMode::List ? move_line(p, f, area == kShopNext ? 1 : -1, false) : Result{};
        case kShopLess: case kShopMore: return mode == ShopMode::List ? change_amount(p, f, area == kShopMore ? 1 : -1) : Result{};
        case kShopOk: return mode == ShopMode::Sure ? Result{} : confirm(p, f);
        case kShopBack: return back(p);
        case kShopWear: return to_players(p, f);
        case kShopYes: case kShopNo:
            if (mode != ShopMode::Sure) return {};
            p.yes = area == kShopYes;
            return confirm(p, f);
        default: return {};
    }
}

}  // namespace game::shop
