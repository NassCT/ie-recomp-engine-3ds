// The rules of the port's own page for the game's "Special Moves" screen (techniques_page.cpp): the six techniques of a
// player, learning from a manual, choosing partners, and what the buttons and the mouse do. No memory of the game here, so
// that they are tested alone (test_techniques_rules). The same page as in the DS games' engine.
//
// Who can learn what, who can be a partner and where a manual's technique goes (the fifth place, then the sixth, then in
// the place of one of the two) is what the game's screen does; the rest is ours.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>

#include "techniques_view.h"
#include "team_rules.h"

namespace game::techniques {

using enum game::team::Key;

constexpr int kFreshFrames = 30;

struct Known {
    uint16_t id = 0;       // 0: none
    uint8_t needs = 0;     // partners
    bool can_set = false;  // they are chosen by hand
    bool someone = false;  // a place cannot be left to nobody
};

struct Manual {
    uint16_t item = 0, id = 0;
    uint8_t count = 0;
};

struct Facts {
    uint16_t players[kTechPlayers + 1] = {}; // the team, who can be partners
    int count = 0;
    bool alone = false;      // one of the reserve, from "Players": this player only, at players[count], and no other screen from here
    Known known[kTechSlots];
    Manual lines[kTechManuals];
    int lines_count = 0;
    bool no_learning = false; // refused by the game, as in a match against another player
};

enum class Leave : uint8_t { No, Back, Items, Equipment, Formation };

// The page, kept in the game's memory while it is open: plain numbers, no pointer.
struct Page {
    uint32_t mark = 0;
    uint16_t uid = 0;         // the chosen player
    uint8_t mode = 0, slot = 0;
    uint8_t option = 0, leave = 0, fresh = 0, alone = 0;
    uint8_t place = 0, mate = 0, yes = 0;
    uint8_t asked = 0;        // the partners and the manuals were asked of the game: 0, to be asked again
    int16_t line = 0, scroll = 0;
    int16_t frames = 0, leaving = 0;
    uint16_t mates[kTechSlots][kTechMates] = {}; // the partners, 0: nobody; those being chosen are not all kept yet
    uint8_t fits[kTechSlots][kTechMates] = {};
    uint8_t can_mate[kTechPlayers + 1] = {};     // for the place being chosen
    uint8_t mates_asked = 0;                     // the same of `fits` and `can_mate`
    uint8_t unused[2] = {};
    uint8_t can[kTechManuals] = {};              // TechCan, by line
};
static_assert(std::has_unique_object_representations_v<Page>);

struct Result {
    int sound = 0; // the game's number
    Leave leave = Leave::No;
    bool learn = false;  // the chosen manual, in the chosen place
    bool mates = false;  // the chosen technique's partners have changed
};
enum : int { kSoundOk = 1, kSoundBack = 4, kSoundMates = 6, kSoundMove = 8, kSoundNo = 9, kSoundLearn = 0x17 };

inline TechMode mode_of(const Page &p) { return TechMode(p.mode); }
inline void set(Page &p, TechMode mode) { p.mode = uint8_t(mode); }
inline bool choosing_mates(const Page &p) { return mode_of(p) == TechMode::Places || mode_of(p) == TechMode::Mates; }

inline int needs(const Page &p, const Facts &f) { return std::min<int>(f.known[p.slot].needs, kTechMates); }
inline bool can_set(const Page &p, const Facts &f) { return f.known[p.slot].id && needs(p, f) && f.known[p.slot].can_set; }
inline const Manual *chosen(const Page &p, const Facts &f) { return p.line >= 0 && p.line < f.lines_count ? &f.lines[p.line] : nullptr; }

inline int player_line(const Page &p, const Facts &f) {
    const int at = int(std::find(f.players, f.players + f.count, p.uid) - f.players);
    return at < f.count ? at : f.alone ? f.count : 0;
}

// The page against what the game has now. False: the player has changed, the facts are to be read again.
inline bool keep_in_range(Page &p, const Facts &f) {
    auto most = [](auto &n, int max) { n = std::remove_reference_t<decltype(n)>(std::clamp<int>(n, 0, std::max(max, 0))); };
    const uint16_t uid = f.count || f.alone ? f.players[player_line(p, f)] : uint16_t(0);
    const bool same = uid == p.uid;
    p.uid = uid;
    if (!same) p.asked = 0;
    most(p.slot, kTechSlots - 1);
    most(p.mode, int(TechMode::Mates));
    most(p.option, kTechOptions - 1);
    most(p.line, f.lines_count - 1);
    most(p.scroll, f.lines_count - kTechLines);
    most(p.mate, f.count);
    most(p.place, needs(p, f) - 1);
    if (p.line < p.scroll) p.scroll = p.line;
    if (p.line >= p.scroll + kTechLines) p.scroll = int16_t(p.line - kTechLines + 1);
    const TechMode mode = mode_of(p);
    if (choosing_mates(p) && !can_set(p, f)) set(p, TechMode::Slots);
    if ((mode == TechMode::Manuals || mode == TechMode::Forget || mode == TechMode::Sure) && !f.lines_count) set(p, TechMode::Slots);
    if (mode == TechMode::Forget || mode == TechMode::Sure) p.slot = std::max<uint8_t>(p.slot, kTechOwn);
    return same;
}

inline Result to_player(Page &p, const Facts &f, int line) {
    if (f.alone || mode_of(p) == TechMode::Options || mode_of(p) == TechMode::Sure || line < 0 || line >= f.count || f.players[line] == p.uid) return {};
    p.uid = f.players[line];
    p.fresh = p.asked = 0;
    if (mode_of(p) != TechMode::Manuals) set(p, TechMode::Slots); // the manuals stay open: who can learn this one?
    return {kSoundMove};
}
inline Result next_player(Page &p, const Facts &f, int by) {
    if (f.alone) return {kSoundNo};
    return f.count ? to_player(p, f, (player_line(p, f) + by + f.count) % f.count) : Result{};
}

inline Result to_slot(Page &p, int slot) {
    if (slot < 0 || slot >= kTechSlots) return {};
    if (choosing_mates(p)) p.asked = 0; // partners not kept are dropped
    if (slot != p.slot) p.fresh = 0;
    p.slot = uint8_t(slot);
    set(p, TechMode::Slots);
    return {kSoundMove};
}

inline Result move_line(Page &p, const Facts &f, int by, bool around) {
    if (!f.lines_count) return {};
    const int to = p.line + by;
    p.line = int16_t(around && (to < 0 || to >= f.lines_count) ? (to + f.lines_count) % f.lines_count : std::clamp(to, 0, f.lines_count - 1));
    return {kSoundMove};
}

inline Result to_manuals(Page &p, const Facts &f) {
    if (!f.lines_count || !p.uid || f.no_learning) return {kSoundNo};
    set(p, TechMode::Manuals);
    return {kSoundOk};
}

// The chosen manual: in the first free place of the two, else which one goes.
inline Result learn(Page &p, const Facts &f) {
    const Manual *const manual = chosen(p, f);
    if (!manual || !manual->id || !p.uid || f.no_learning || !p.asked || TechCan(p.can[p.line]) != TechCan::Yes) return {kSoundNo};
    for (int i = kTechOwn; i < kTechSlots; i++) {
        if (f.known[i].id) continue;
        p.slot = uint8_t(i), p.yes = 1;
        set(p, TechMode::Sure);
        return {kSoundOk};
    }
    p.slot = kTechOwn;
    set(p, TechMode::Forget);
    return {kSoundOk};
}

inline Result ask_sure(Page &p) { // one is lost for good: the answer is not ready made
    p.yes = 0;
    set(p, TechMode::Sure);
    return {kSoundOk};
}

inline Result answer(Page &p) {
    if (!p.yes) {
        set(p, TechMode::Manuals);
        return {kSoundBack};
    }
    set(p, TechMode::Slots);
    p.asked = 0;
    return {.sound = kSoundLearn, .learn = true};
}

inline Result to_place(Page &p, int place) {
    p.place = uint8_t(place);
    p.mates_asked = 0; // who can take this one
    return {kSoundMove};
}
inline Result to_mates(Page &p, const Facts &f, int place) {
    to_place(p, place);
    const uint16_t now = p.mates[p.slot][place]; // the cursor starts on who has it
    const int at = int(std::find(f.players, f.players + f.count, now) - f.players);
    p.mate = uint8_t(now && at < f.count ? at + 1 : 0);
    set(p, TechMode::Mates);
    return {kSoundOk};
}

inline Result open_mates(Page &p, const Facts &f) {
    if (!can_set(p, f)) return {kSoundNo};
    if (needs(p, f) == 1) return to_mates(p, f, 0);
    to_place(p, 0);
    set(p, TechMode::Places);
    return {kSoundOk};
}

inline Result take_mate(Page &p, const Facts &f) {
    if (p.mate > f.count || !p.can_mate[p.mate]) return {kSoundNo};
    p.mates[p.slot][p.place] = p.mate ? f.players[p.mate - 1] : uint16_t(0);
    p.mates_asked = 0;
    set(p, needs(p, f) == 1 ? TechMode::Slots : TechMode::Places);
    return {.sound = kSoundMates, .mates = true};
}

inline Result options(Page &p) {
    if (mode_of(p) == TechMode::Options) return {};
    if (choosing_mates(p)) p.asked = 0;
    p.option = 0;
    set(p, TechMode::Options);
    return {kSoundOk};
}

inline Result confirm(Page &p, const Facts &f) {
    switch (mode_of(p)) {
        case TechMode::Slots: return p.slot >= kTechOwn && !f.known[p.slot].id ? to_manuals(p, f) : open_mates(p, f);
        case TechMode::Manuals: return learn(p, f);
        case TechMode::Forget: return ask_sure(p);
        case TechMode::Sure: return answer(p);
        case TechMode::Places: return to_mates(p, f, p.place);
        case TechMode::Mates: return take_mate(p, f);
        case TechMode::Options:
            if (p.option && f.alone) return {kSoundNo};
            switch (p.option) {
                case 0: return to_manuals(p, f);
                case 1: return {kSoundOk, Leave::Items};
                case 2: return {kSoundOk, Leave::Equipment};
                default: return {kSoundOk, Leave::Formation};
            }
    }
    return {};
}

inline Result back(Page &p, const Facts &f) {
    switch (mode_of(p)) {
        case TechMode::Slots: return {kSoundBack, Leave::Back};
        case TechMode::Forget: case TechMode::Sure: set(p, TechMode::Manuals); break;
        case TechMode::Mates:
            if (needs(p, f) > 1) {
                set(p, TechMode::Places);
                break;
            }
            [[fallthrough]];
        case TechMode::Places: p.asked = 0; [[fallthrough]];
        default: set(p, TechMode::Slots);
    }
    return {kSoundBack};
}

// Who could take the place: nobody on a line, then the players two by two.
inline Result move_mate(Page &p, const Facts &f, int across, int down) {
    int to = p.mate;
    if (!to) to = down > 0 ? 1 : down < 0 ? f.count : 0;
    else if (down < 0) to = to <= 2 ? 0 : to - 2;
    else if (down > 0) to = to + 2 <= f.count ? to + 2 : (to + 1) / 2 < (f.count + 1) / 2 ? f.count : 0;
    else if (across) to = to % 2 ? to + 1 : to - 1;
    if (to < 0 || to > f.count || to == p.mate) return {};
    p.mate = uint8_t(to);
    return {kSoundMove};
}

inline Result press(Page &p, const Facts &f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p, f);
    if (pressed & kY) return mode_of(p) == TechMode::Sure ? Result{} : options(p);
    const TechMode mode = mode_of(p);
    const uint16_t keys = pressed | repeated;
    if (keys & (kL | kR)) return next_player(p, f, keys & kR ? 1 : -1);
    if (keys & (kUp | kDown)) {
        const int by = keys & kDown ? 1 : -1;
        switch (mode) {
            case TechMode::Slots: return to_slot(p, (p.slot + by + kTechSlots) % kTechSlots);
            case TechMode::Manuals: return move_line(p, f, by, (pressed & (kUp | kDown)) != 0);
            case TechMode::Options: p.option = uint8_t((p.option + kTechOptions + by) % kTechOptions); return {kSoundMove};
            case TechMode::Forget: p.slot = p.slot == kTechOwn ? kTechOwn + 1 : kTechOwn; return {kSoundMove};
            case TechMode::Places: return to_place(p, !p.place);
            case TechMode::Mates: return move_mate(p, f, 0, by);
            case TechMode::Sure: return {};
        }
    }
    if (keys & (kLeft | kRight)) {
        const bool right = keys & kRight;
        switch (mode) {
            case TechMode::Slots: return next_player(p, f, right ? 1 : -1);
            case TechMode::Manuals: return !right && (pressed & kLeft) ? back(p, f) : Result{};
            case TechMode::Sure:
                if (bool(p.yes) == !right) return {};
                p.yes = !right;
                return {kSoundMove};
            case TechMode::Places: return to_place(p, !p.place);
            case TechMode::Mates: return move_mate(p, f, right ? 1 : -1, 0);
            default: return {};
        }
    }
    return {};
}

// The mouse has moved over a line, nothing more: the buttons still count.
inline bool only_over(int area) { return area >= kTechOver && area < kTechOver + kTechManuals; }

// The mouse on one of the page's areas (TechArea).
inline Result click(Page &p, const Facts &f, int area) {
    const TechMode mode = mode_of(p);
    if (area == kTechYes || area == kTechNo) {
        if (mode != TechMode::Sure) return {};
        p.yes = area == kTechYes;
        return answer(p);
    }
    if (area == kTechBack) return back(p, f);
    if (mode == TechMode::Sure) return {};
    if (area >= kTechOption && area < kTechOption + kTechOptions) {
        if (mode != TechMode::Options) return {};
        p.option = uint8_t(area - kTechOption);
        return confirm(p, f);
    }
    if (mode == TechMode::Options) return {};
    if (mode == TechMode::Forget) { // one of the two, or nothing
        if (area == kTechOk) return ask_sure(p);
        if (area < kTechSlot + kTechOwn || area >= kTechSlot + kTechSlots) return {};
        p.slot = uint8_t(area - kTechSlot);
        return ask_sure(p);
    }
    if (area >= kTechLearn && area < kTechOver + kTechManuals) {
        const bool over = area >= kTechOver;
        const int line = area - (over ? kTechOver : kTechLearn);
        if (choosing_mates(p) || line >= f.lines_count) return {};
        if (over && mode != TechMode::Manuals) return {}; // on its way to a button
        if (!over && p.fresh) return {}; // the list has just changed: a second click is not for what took the line
        p.line = int16_t(line);
        set(p, TechMode::Manuals);
        return over ? Result{} : learn(p, f);
    }
    if (area >= kTechMate && area <= kTechMate + f.count) {
        if (!choosing_mates(p)) return {};
        if (!p.mates_asked) return {}; // of another place
        p.mate = uint8_t(area - kTechMate);
        return take_mate(p, f);
    }
    if (area >= kTechPlayer && area < kTechPlayer + kTechPlayers) return to_player(p, f, area - kTechPlayer);
    if (area >= kTechSlot && area < kTechSlot + kTechSlots) {
        const int slot = area - kTechSlot;
        const Result r = to_slot(p, slot);
        return can_set(p, f) ? open_mates(p, f) : r;
    }
    if (area >= kTechPlace && area < kTechPlace + kTechMates) return choosing_mates(p) && area - kTechPlace < needs(p, f) ? to_mates(p, f, area - kTechPlace) : Result{};
    switch (area) {
        case kTechPrevious: case kTechNext:
            if (choosing_mates(p) || f.lines_count <= kTechLines) return {};
            set(p, TechMode::Manuals);
            return move_line(p, f, area == kTechNext ? 1 : -1, false);
        case kTechPlayerBefore: return next_player(p, f, -1);
        case kTechPlayerAfter: return next_player(p, f, 1);
        case kTechOk: return confirm(p, f);
        case kTechOptionsOpen: return options(p);
        default: return {};
    }
}

} // namespace game::techniques
