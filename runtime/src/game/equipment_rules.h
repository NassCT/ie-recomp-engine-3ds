// The rules of the port's own page for the game's "Equipment" screen (equipment_page.cpp): what the bag has for a place,
// what comes off, and what the buttons and the mouse do. No memory of the game here, so that they are tested alone
// (test_equipment_rules). The same page as in the DS games' engine.
//
// Who can wear what is what the game's screen allows; the rest is ours.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>

#include "equipment_view.h"
#include "team_rules.h"

namespace game::equipment {

using enum game::team::Key;

constexpr int kMostLines = 160;
constexpr int kFreshFrames = 30;
constexpr int kBoots = 0, kFirst = 1, kSecond = 2, kGloves = 3;  // the places
enum Kind : uint8_t { kBootsKind = 22, kGlovesKind = 23, kBracelet = 24, kPendant = 25 };

struct Thing {
    uint16_t item = 0;
    uint8_t kind = 0, count = 0;
    int16_t gives[kEquipStats] = {};
};

struct Facts {
    uint16_t players[kEquipPlayers] = {};
    int count = 0;
    bool alone = false;      // one of the reserve, from "Players": this player only, and no other screen from here
    bool keeper = false;     // the chosen player
    Thing worn[kEquipSlots];
    Thing lines[kMostLines];  // of the chosen place, in the cartridge's order
    int lines_count = 0;
    // What everyone wears who wears nothing else, the team's own: the lists never show them, and they cannot be taken off.
    uint16_t plain_boots = 0, plain_gloves = 0;
};

enum class Leave : uint8_t { No, Back, Items, Techniques, Formation };

struct Page {
    uint16_t uid = 0;          // the chosen player
    uint8_t mode = 0, slot = 0;
    uint8_t option = 0;
    uint8_t fresh = 0;         // frames since a change, counted down
    int16_t line = 0, scroll = 0;
};

struct Result {
    int sound = 0;  // the game's number
    Leave leave = Leave::No;
    uint16_t wear = 0;       // this thing in the chosen place
    bool take_off = false;   // what is there
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMove = 8, kSoundNo = 9, kSoundWear = 0x19 };

inline EquipMode mode_of(const Page& p) { return EquipMode(p.mode); }
inline void set(Page& p, EquipMode mode) { p.mode = uint8_t(mode); }

// Whether the list of a place shows a thing: the two accessories are never of the same kind.
inline bool fits(int slot, uint16_t item, int kind, const Facts& f) {
    if (item == f.plain_boots || item == f.plain_gloves) return false;
    if (slot == kBoots) return kind == kBootsKind;
    if (slot == kGloves) return kind == kGlovesKind;
    return (kind == kBracelet || kind == kPendant) && f.worn[slot == kFirst ? kSecond : kFirst].kind != kind;
}

inline bool can_take_off(const Page& p, const Facts& f) {
    const uint16_t item = f.worn[p.slot].item;
    return item && item != f.plain_boots && item != f.plain_gloves;
}

inline int places(const Facts& f) { return f.keeper ? kEquipSlots : kEquipSlots - 1; }
inline const Thing* chosen(const Page& p, const Facts& f) { return p.line >= 0 && p.line < f.lines_count ? &f.lines[p.line] : nullptr; }

inline int player_line(const Page& p, const Facts& f) {
    const int at = int(std::find(f.players, f.players + f.count, p.uid) - f.players);
    return at < f.count ? at : 0;
}

// The page against what the game has now. False: the player or the place has changed, the facts are to be read again.
inline bool keep_in_range(Page& p, const Facts& f) {
    auto most = [](auto& n, int max) { n = std::remove_reference_t<decltype(n)>(std::clamp<int>(n, 0, std::max(max, 0))); };
    const uint16_t uid = f.count ? f.players[player_line(p, f)] : uint16_t(0);
    const bool same = uid == p.uid && p.slot < places(f);
    p.uid = uid;
    most(p.slot, places(f) - 1);
    most(p.mode, int(EquipMode::Options));
    most(p.option, kEquipOptions - 1);
    most(p.line, f.lines_count - 1);
    most(p.scroll, f.lines_count - kEquipLines);
    if (p.line < p.scroll) p.scroll = p.line;
    if (p.line >= p.scroll + kEquipLines) p.scroll = int16_t(p.line - kEquipLines + 1);
    if (mode_of(p) == EquipMode::List && !f.lines_count) set(p, EquipMode::Slots);
    return same;
}

inline Result to_player(Page& p, const Facts& f, int line) {
    if (mode_of(p) == EquipMode::Options || line < 0 || line >= f.count || f.players[line] == p.uid) return {};
    p.uid = f.players[line];
    p.line = p.scroll = 0;
    p.fresh = 0;
    set(p, EquipMode::Slots);
    return {kSoundMove};
}
inline Result next_player(Page& p, const Facts& f, int by) {
    if (f.alone) return {kSoundNo};
    return f.count ? to_player(p, f, (player_line(p, f) + by + f.count) % f.count) : Result{};
}

inline Result to_slot(Page& p, const Facts& f, int slot) {
    if (slot < 0 || slot >= places(f)) return {};
    if (slot != p.slot) p.line = p.scroll = 0, p.fresh = 0;
    p.slot = uint8_t(slot);
    set(p, EquipMode::Slots);
    return {kSoundMove};
}

inline Result move_line(Page& p, const Facts& f, int by, bool around) {
    if (!f.lines_count) return {};
    const int to = p.line + by;
    p.line = int16_t(around && (to < 0 || to >= f.lines_count) ? (to + f.lines_count) % f.lines_count : std::clamp(to, 0, f.lines_count - 1));
    return {kSoundMove};
}

inline Result to_list(Page& p, const Facts& f) {
    if (!f.lines_count) return {kSoundNo};
    set(p, EquipMode::List);
    return {kSoundOk};
}

inline Result wear(Page& p, const Facts& f) {
    const Thing* const thing = chosen(p, f);
    if (!thing || !p.uid) return {kSoundNo};
    set(p, EquipMode::Slots);
    return {.sound = kSoundWear, .wear = thing->item};
}

inline Result take_off(Page& p, const Facts& f) {
    if (!can_take_off(p, f)) return {kSoundNo};
    set(p, EquipMode::Slots);
    return {.sound = kSoundBack, .take_off = true};  // the cartridge's own sound for it
}

inline Result options(Page& p) {
    if (mode_of(p) == EquipMode::Options) return {};
    p.option = 0;
    set(p, EquipMode::Options);
    return {kSoundOk};
}

inline Result confirm(Page& p, const Facts& f) {
    switch (mode_of(p)) {
        case EquipMode::Slots: return to_list(p, f);
        case EquipMode::List: return wear(p, f);
        case EquipMode::Options:
            if (p.option && f.alone) return {kSoundNo};
            switch (p.option) {
                case 0: return take_off(p, f);
                case 1: return {kSoundOk, Leave::Items};
                case 2: return {kSoundOk, Leave::Techniques};
                default: return {kSoundOk, Leave::Formation};
            }
    }
    return {};
}

inline Result back(Page& p) {
    if (mode_of(p) == EquipMode::Slots) return {kSoundBack, Leave::Back};
    set(p, EquipMode::Slots);
    return {kSoundBack};
}

inline Result press(Page& p, const Facts& f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    if (pressed & kY) return options(p);
    const uint16_t keys = pressed | repeated;
    if (keys & (kL | kR)) return next_player(p, f, keys & kR ? 1 : -1);
    if (keys & (kUp | kDown)) {
        const int by = keys & kDown ? 1 : -1;
        switch (mode_of(p)) {
            case EquipMode::Slots: return to_slot(p, f, (p.slot + by + places(f)) % places(f));
            case EquipMode::List: return move_line(p, f, by, (pressed & (kUp | kDown)) != 0);
            case EquipMode::Options: p.option = uint8_t((p.option + kEquipOptions + by) % kEquipOptions); return {kSoundMove};
        }
    }
    if (keys & (kLeft | kRight)) {
        const bool right = keys & kRight;
        if (mode_of(p) == EquipMode::Slots) return next_player(p, f, right ? 1 : -1);
        if (mode_of(p) == EquipMode::List && !right && (pressed & kLeft)) return back(p);
    }
    return {};
}

// The mouse has moved over a line, nothing more: the buttons still count.
inline bool only_over(int area) { return area >= kEquipOver && area < kEquipOver + kMostLines; }

// The mouse on one of the page's areas (EquipArea).
inline Result click(Page& p, const Facts& f, int area) {
    const EquipMode mode = mode_of(p);
    const bool free = mode != EquipMode::Options;
    if (area >= kEquipWear && area < kEquipOver + kMostLines) {
        const bool over = area >= kEquipOver;
        const int line = area - (over ? kEquipOver : kEquipWear);
        if (!free || line >= f.lines_count) return {};
        if (!over && p.fresh) return {};  // the list has just changed: a second click is not for what took the line
        p.line = int16_t(line);
        if (!over) return wear(p, f);
        set(p, EquipMode::List);
        return {};
    }
    if (area >= kEquipPlayer && area < kEquipPlayer + kEquipPlayers) return to_player(p, f, area - kEquipPlayer);
    if (area >= kEquipSlot && area < kEquipSlot + kEquipSlots) return free ? to_slot(p, f, area - kEquipSlot) : Result{};
    if (area >= kEquipOption && area < kEquipOption + kEquipOptions) {
        if (free) return {};
        p.option = uint8_t(area - kEquipOption);
        return confirm(p, f);
    }
    switch (area) {
        case kEquipPrevious: case kEquipNext:
            if (!free || f.lines_count <= kEquipLines) return {};
            set(p, EquipMode::List);
            return move_line(p, f, area == kEquipNext ? 1 : -1, false);
        case kEquipPlayerBefore: return next_player(p, f, -1);
        case kEquipPlayerAfter: return next_player(p, f, 1);
        case kEquipOk: return free ? confirm(p, f) : Result{};
        case kEquipBack: return back(p);
        case kEquipOptionsOpen: return options(p);
        default: return {};
    }
}

}  // namespace game::equipment
