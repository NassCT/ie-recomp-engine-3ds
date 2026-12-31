// The rules of the port's own page for the game's "Friends" screen (team_page.cpp): the places of the players, who may
// change place with whom, how the reserve is sorted and filtered, and what the buttons and the mouse do. No memory of the
// game here, so that they are tested alone (test_team_rules). The same page as in the DS games' engine, whose rules IE3
// shares; what it adds is the shirt's number.
//
// Two of the match's team change their spots in the formation, as on the game's "Formation" screen. The rest is what its
// "Friends" screen does, its oddities included: who may come from the reserve, and the order of the team's list, whose
// first four walk with the hero.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <string>
#include <utility>

#include "team_view.h"

#include "team_pitch.h"

namespace game::team {

constexpr int kPlaces = kTeamPlaces, kTeamSize = kTeamPlayers, kReserve = kPlaces - kTeamSize;
constexpr int kNumbers = kTeamNumbers;  // of the shirts
constexpr int kElevenAndSubs = 12;  // under 12 players, one of the match's team cannot leave the club

// What a player's own flags forbid (the roster's, as the game keeps them).
constexpr uint16_t kNoPick = 0x20, kNoTeam = 0x80, kNoTeam2 = 0x100, kNoMoveReserve = 0x40, kNoMoveTeam = 0x400, kStory = 0x1000;

// A player at a place of the page. A free place has uid 0.
struct Player {
    uint16_t uid = 0, flags = 0;
    uint8_t spot = 0;      // the place in the match's formation, 1 the goalkeeper's; 0 in the reserve
    uint8_t walk = 0;      // the same in the formation of the four who walk with the hero
    uint8_t walking = 0;   // one of the four
    uint8_t captain = 0;
    uint8_t number = 0;    // on the shirt, 1 to kNumbers
    int16_t stats[8] = {};  // the level, then the seven stats: what the sorts look at
};

// Where the page goes when it closes; the other screens in the options' order, by the game's own numbers there.
enum class Leave : uint8_t { No, Menu, Excluded, Equipment, Techniques, Items };

// The page.
struct Page {
    uint8_t mode = 0;
    uint8_t under = 0;     // the mode the panel and the search go back to
    uint8_t place = 0;     // the chosen one
    uint8_t carried = 0;   // while carrying
    uint8_t dragged = 0;   // by the mouse
    uint8_t option = 0, line = 0, yes = 0;
    uint8_t sort = 0, reversed = 0, position = 0, element = 0;  // of the reserve (TeamSort; 0: no filter)
    uint8_t scroll = 0;    // the first row of the reserve shown
    uint8_t shown = 0;     // players in `order`
    uint8_t walkers = 0;
    uint8_t look = 0;      // of the page: which of kTeamGrids
    uint8_t leave = 0;     // where it goes when it closes
    uint8_t swapped[2] = {};
    uint8_t formation = 0;
    uint8_t role[kEleven] = {};         // of the formation's spots
    int16_t spot_x[kEleven] = {}, spot_y[kEleven] = {};  // where they are, for the arrows
    int16_t count = 0;     // players of the team and the reserve
    int16_t gaps = 0;      // free places at the end of the team
    int16_t frames = 0;    // since it opened, up to 100
    int16_t leaving = 0;   // frames left before it closes
    int16_t moved = 0;     // frames left to show two players who have changed places
    uint16_t search[kTeamSearchMost] = {};
    uint16_t undo[kTeamSize] = {};  // the team before the last line-up put in place
    uint16_t start[kPlaces] = {};  // who was where when it opened
    Player at[kPlaces];
    uint8_t order[kReserve] = {};  // the places of the reserve as they are shown
};

inline const Player& chosen(const Page& p) { return p.at[p.place % kPlaces]; }

// The players in their places: the four who walk first, the rest of the team, then the reserve from the 17th place.
// `uids`: the team (`team` of them), then the reserve, `count` in all; `walkers`: up to four.
inline void lay_out(Page& p, const uint16_t* uids, int team, int count, const uint16_t* walkers, int walker_count) {
    std::array<uint16_t, kPlaces + kTeamSize> list{};
    count = std::clamp(count, 0, kPlaces);
    walker_count = std::clamp(walker_count, 0, 4);
    int n = 0;
    for (int i = 0; i < walker_count; i++) list[size_t(n++)] = walkers[i];
    for (int i = 0; i < kTeamSize; i++) {
        const uint16_t uid = i < count ? uids[i] : uint16_t(0);
        if (std::find(walkers, walkers + walker_count, uid) == walkers + walker_count) list[size_t(n++)] = uid;
    }
    for (int i = kTeamSize; i < count; i++) list[size_t(i)] = uids[i];
    p.count = int16_t(count);
    p.walkers = uint8_t(walker_count);
    p.gaps = 0;
    if (team < kTeamSize) {  // the reserve starts after the 16 places
        p.gaps = int16_t(kTeamSize - team);
        std::copy_backward(list.begin() + team, list.begin() + kPlaces - p.gaps, list.begin() + kPlaces);
        std::fill(list.begin() + team, list.begin() + kTeamSize, uint16_t(0));
    }
    for (int i = 0; i < kPlaces; i++) {
        p.start[i] = list[size_t(i)];
        p.at[i] = {};
        p.at[i].uid = list[size_t(i)];
    }
}

inline bool in_team(int place) { return place < kTeamSize; }

// In the team's list and with the reserve: the cartridge's "Players" screen.
inline bool can_leave(const Page& p, int place) {
    const Player& who = p.at[place];
    if (!who.uid || (who.flags & kNoPick)) return false;
    return !(who.flags & (in_team(place) ? kNoMoveTeam : kNoMoveReserve));
}

inline bool can_order(const Page& p, int from_place, int to_place) {
    const Player &to = p.at[to_place], &from = p.at[from_place];
    const bool from_team = in_team(from_place);
    if (!can_leave(p, from_place) || from_place == to_place) return false;
    if (!to.uid && (from_team || !in_team(to_place))) return false;  // a free place: only the team's, from the reserve
    if (in_team(to_place)) {
        if (to.flags & kNoMoveTeam) return false;
        if (!from_team && (to.flags & (kNoPick | kNoTeam | kNoTeam2))) return false;
    } else {
        if (to.flags & kNoMoveReserve) return false;
        if (from_team && (from.flags & (kNoPick | kNoMoveReserve | kNoTeam | kNoTeam2))) return false;
    }
    return !(to.flags & kNoPick);
}

// On the page: two of the match's team change spots, whoever they are; the others as above.
int position_of(const Page& p, int place);
inline bool can_swap(const Page& p, int from_place, int to_place) {
    if (!in_team(from_place) || !in_team(to_place)) return can_order(p, from_place, to_place);
    if (!p.at[from_place].uid || from_place == to_place) return false;
    return p.at[to_place].uid || (position_of(p, to_place) >= 0 && position_of(p, to_place) < kEleven);  // a spot left free on the pitch
}

inline bool can_carry(const Page& p, int place) { return in_team(place) ? p.at[place].uid != 0 : can_leave(p, place); }

// Two places change players. The spot in the formation goes with the player between two of the match's team, and stays
// with the place when the other one has none; the same for the four who walk.
inline void swap(Player& a, Player& b) {
    std::swap(a, b);
    // (a and b have changed: what belongs to the place goes back)
    if (a.walking != b.walking) {
        std::swap(a.walking, b.walking);
        std::swap(a.walk, b.walk);
        const Player& reserve = a.walking ? a : b;  // the player who comes to walk
        if (!reserve.spot) std::swap(a.spot, b.spot);
    } else if (!a.walking && !a.spot != !b.spot) {
        std::swap(a.spot, b.spot);
    }
}

// The spots of the match's team: the players who have none get the first free ones, as when the game puts them back.
inline void settle(Page& p) {
    for (Player* who = p.at; who != p.at + kTeamSize; who++) {
        if (!who->uid || who->spot) continue;
        uint8_t spot = 1;
        while (std::any_of(p.at, p.at + kTeamSize, [&](const Player& other) { return other.uid && other.spot == spot; })) spot++;
        who->spot = spot;
    }
}

// Who is where: the eleven spots of the formation, then the bench, its free places last. Places of the team; a spot of the
// pitch that nobody has gets a free place, so that someone can be put there. -1: nothing.
inline std::array<int8_t, kTeamSize> slots(const Page& p) {
    std::array<int8_t, kTeamSize> out;
    out.fill(-1);
    Page now = p;
    settle(now);
    for (int place = 0; place < kTeamSize; place++)
        if (now.at[place].uid && now.at[place].spot >= 1 && now.at[place].spot <= kTeamSize) out[size_t(now.at[place].spot - 1)] = int8_t(place);
    std::stable_partition(out.begin() + kEleven, out.end(), [](int8_t place) { return place >= 0; });
    int free = 0;
    for (size_t i = 0; i < out.size(); i++) {
        if (out[i] >= 0) continue;
        while (free < kTeamSize && p.at[free].uid) free++;
        if (free < kTeamSize) out[i] = int8_t(free++);
    }
    return out;
}

// --- The reserve as it is shown ----------------------------------------------------------------------------------

// What the sorts and the filters look at beside the stats. The names are ready to compare: see plain().
struct Info {
    uint8_t position = 0, element = 0;
    int fp = 0, tp = 0;
    std::string name, whole;  // the nickname, the full name
};

// A letter without its accent, in lower case; 0 for what a search does not look at (spaces, dots).
inline char32_t plain(char32_t c) {
    static constexpr char kLatin[] = "aaaaaaaceeeeiiiidnooooo*ouuuuypsaaaaaaaceeeeiiiidnooooo/ouuuuypy";  // from U+00C0
    if (c >= 0xC0 && c <= 0xFF) c = char32_t(kLatin[c - 0xC0]);
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c <= ' ' || c == '.' || c == '-' || c == '\'' || c == '*' || c == '/' ? 0 : c;
}

inline void put(std::string& out, char32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
    else out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
}

inline std::string plain(const std::string& text) {  // UTF-8
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const uint8_t b = uint8_t(text[i]);
        const int more = b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
        char32_t c = more == 2 ? b & 0x0F : more == 1 ? b & 0x1F : b;
        for (int k = 1; k <= more && i + size_t(k) < text.size(); k++) c = c << 6 | (uint8_t(text[i + size_t(k)]) & 0x3F);
        i += size_t(more) + 1;
        if (c == U'\u0153' || c == U'\u0152') out += "oe";
        else if (const char32_t kept = plain(c)) put(out, kept);
    }
    return out;
}

inline std::string search_text(const Page& p) {
    std::string out;
    for (const uint16_t c : p.search)
        if (c) put(out, c);
    return out;
}

inline int sort_value(const Player& who, const Info& info, int sort) {
    switch (sort) {
        case kTeamByLevel: return who.stats[0];
        case kTeamByPosition: return info.position;
        case kTeamByElement: return info.element;
        case kTeamByFp: return info.fp;
        case kTeamByTp: return info.tp;
        default: return sort >= kTeamByStat && sort < kTeamSorts ? who.stats[1 + sort - kTeamByStat] : 0;
    }
}

inline const TeamGrid& grid(const Page& p) { return kTeamGrids[p.look % std::size(kTeamGrids)]; }
inline int rows(const Page& p) { return (p.shown + grid(p).columns - 1) / grid(p).columns; }
inline int last_scroll(const Page& p) { return std::max(0, rows(p) - grid(p).rows); }

// Where a place is on the page: the 16 slots of the team, then the reserve as it is shown; -1 when it is not there.
inline int position_of(const Page& p, int place) {
    if (in_team(place)) {
        const std::array<int8_t, kTeamSize> all = slots(p);
        const auto at = std::find(all.begin(), all.end(), int8_t(place));
        return at == all.end() ? -1 : int(at - all.begin());
    }
    const uint8_t* const at = std::find(p.order, p.order + p.shown, uint8_t(place));
    return at == p.order + p.shown ? -1 : kTeamSize + int(at - p.order);
}

inline void show_place(Page& p) {  // the row of the chosen place is one of those shown
    p.scroll = uint8_t(std::min<int>(p.scroll, last_scroll(p)));
    const int at = position_of(p, p.place) - kTeamSize;
    if (at < 0) return;
    const int row = at / grid(p).columns;
    p.scroll = uint8_t(std::clamp<int>(p.scroll, std::max(0, row - grid(p).rows + 1), row));
}

// The reserve, filtered and sorted. `info(uid)`: an Info. Numbers go from the highest, names and kinds from the first;
// equal ones keep the usual order.
template <class Look>
void arrange(Page& p, Look&& info) {
    struct Line {
        uint8_t place;
        int value;
        std::string name;
    };
    std::array<Line, kReserve> list;
    const std::string wanted = plain(search_text(p));
    int n = 0;
    for (int place = kTeamSize; place < kPlaces; place++) {
        const Player& who = p.at[place];
        if (!who.uid) continue;
        Info about = info(who.uid);
        if (p.position && about.position != p.position) continue;
        if (p.element && about.element != p.element) continue;
        if (!wanted.empty() && about.name.find(wanted) == std::string::npos && about.whole.find(wanted) == std::string::npos) continue;
        const bool kinds = p.sort == kTeamByPosition || p.sort == kTeamByElement;
        const int value = sort_value(who, about, p.sort);
        list[size_t(n++)] = {uint8_t(place), kinds ? value : -value, p.sort == kTeamByName ? std::move(about.name) : std::string()};
    }
    std::stable_sort(list.begin(), list.begin() + n, [&](const Line& a, const Line& b) {
        const Line &x = p.reversed ? b : a, &y = p.reversed ? a : b;
        return x.value != y.value ? x.value < y.value : x.name < y.name;
    });
    for (int i = 0; i < kReserve; i++) p.order[i] = i < n ? list[size_t(i)].place : uint8_t(0);
    p.shown = uint8_t(n);
    p.scroll = uint8_t(std::min<int>(p.scroll, last_scroll(p)));
}

inline bool can_exclude(const Page& p) { return chosen(p).uid && !(chosen(p).flags & kStory); }

inline int team_size(const Page& p) {
    return int(std::count_if(p.at, p.at + kTeamSize, [](const Player& who) { return who.uid != 0; }));
}

// --- The buttons and the mouse -----------------------------------------------------------------------------------

enum Key : uint16_t { kA = 1, kB = 2, kSelect = 4, kRight = 0x10, kLeft = 0x20, kUp = 0x40, kDown = 0x80, kR = 0x100, kL = 0x200, kX = 0x400, kY = 0x800 };

// The game's sounds, by its numbers.
enum class Sound : uint8_t { None = 0, Ok = 1, Back = 4, Move = 8, No = 9 };

struct Result {
    Sound sound = Sound::None;
    Leave leave = Leave::No;
    bool swapped = false;  // the places p.swapped
    bool all = false;      // many players have changed places
    bool numbers = false;  // shirts have changed numbers: those of p.swapped
    int8_t use = -1, keep = -1;  // the kept line-up to put in place, the one that the team becomes (0 to 2)
};

constexpr int kSwapFrames = 20;

inline TeamMode mode_of(const Page& p) { return TeamMode(p.mode); }
inline void set(Page& p, TeamMode mode) { p.mode = uint8_t(mode); }
inline bool browsing(const Page& p) { return mode_of(p) == TeamMode::List || mode_of(p) == TeamMode::Carry; }

inline bool carrying(const Page& p) {  // the panel or the search may be open over it
    const TeamMode mode = mode_of(p);
    return mode == TeamMode::Carry || ((mode == TeamMode::Arrange || mode == TeamMode::Typing) && TeamMode(p.under) == TeamMode::Carry);
}

inline Result refused(Page& p, int place) {  // the game says why only for the team
    const Player& who = p.at[place];
    if (who.uid && in_team(place) && (who.flags & kNoMoveTeam)) {
        p.place = uint8_t(place);
        set(p, TeamMode::CannotMove);
    }
    return {Sound::No};
}

inline Result carry(Page& p, bool dragged) {
    if (!can_carry(p, p.place)) return refused(p, p.place);
    p.carried = p.place;
    p.dragged = dragged;
    set(p, TeamMode::Carry);
    return {Sound::Ok};
}

inline Result let_go(Page& p) {
    p.place = p.carried;
    set(p, TeamMode::List);
    show_place(p);
    return {Sound::Back};
}

// What can_swap() allows, done.
inline void trade(Page& p, int from, int to) {
    Player &a = p.at[from], &b = p.at[to];
    const int free = in_team(to) && !b.uid ? position_of(p, to) : kTeamSize;  // the spot nobody has
    if (in_team(from) && in_team(to)) {
        settle(p);
        if (free < kEleven) a.spot = uint8_t(free + 1);
        else std::swap(a.spot, b.spot);
        return;
    }
    swap(a, b);
    if (free < kEleven) b.spot = uint8_t(free + 1);
}

template <class Look>
Result put_down(Page& p, Look&& info) {
    if (p.place == p.carried) return let_go(p);
    if (!can_swap(p, p.carried, p.place)) return refused(p, p.place);
    p.swapped[0] = p.carried, p.swapped[1] = p.place;
    trade(p, p.carried, p.place);
    if (in_team(p.carried) && in_team(p.place)) p.place = p.carried;  // still the one who was carried
    p.moved = kSwapFrames;
    set(p, TeamMode::List);
    arrange(p, info);  // who comes to the reserve takes their place in the sort
    if (position_of(p, p.place) >= 0) show_place(p);
    return {Sound::Ok, Leave::No, true};
}

// The carried player changes place in the team's list, or with the reserve, the way of the cartridge's screen.
template <class Look>
Result put_in_order(Page& p, int place, Look&& info) {
    if (mode_of(p) != TeamMode::Carry) return {};
    if (!can_order(p, p.carried, place)) {
        const Result r = in_team(p.carried) && !can_leave(p, p.carried) ? refused(p, p.carried) : refused(p, place);
        if (mode_of(p) == TeamMode::Carry) let_go(p);
        return r;
    }
    swap(p.at[p.carried], p.at[place]);
    p.swapped[0] = p.carried, p.swapped[1] = p.place = uint8_t(place);
    p.moved = kSwapFrames;
    set(p, TeamMode::List);
    arrange(p, info);
    show_place(p);
    return {Sound::Ok, Leave::No, true};
}

// The chosen player of the team may walk with the hero, in the place of one of the four.
inline bool can_replace(const Page& p, int walker) {
    return walker < p.walkers && p.at[walker].walking && in_team(p.place) && !chosen(p).walking && can_order(p, p.place, walker);
}
inline bool can_walk(const Page& p) {
    return can_replace(p, 0) || can_replace(p, 1) || can_replace(p, 2) || can_replace(p, 3);
}

template <class Look>
Result walk_instead(Page& p, int walker, Look&& info) {
    if (!can_replace(p, walker)) return {Sound::No};
    const uint8_t from = p.place;
    p.carried = from;
    set(p, TeamMode::Carry);
    return put_in_order(p, walker, info);
}

// --- Line-ups: the best team, and the ones the player keeps ------------------------------------------------------

using Lineup = std::array<uint16_t, kTeamSize>;  // uids, in the order of slots()

inline Lineup lineup_of(const Page& p) {
    Lineup out{};
    const std::array<int8_t, kTeamSize> all = slots(p);
    for (size_t i = 0; i < all.size(); i++) out[i] = all[i] >= 0 ? p.at[all[i]].uid : uint16_t(0);
    return out;
}

inline bool empty(const Lineup& l) { return std::all_of(l.begin(), l.end(), [](uint16_t uid) { return !uid; }); }

// A line-up put back, as far as the rules allow it. Returns how many of its players are not where it wants them.
inline int put_lineup(Page& p, const Lineup& wanted) {
    const auto place_of = [&](uint16_t uid) {
        return int(std::find_if(p.at, p.at + kPlaces, [&](const Player& who) { return who.uid == uid; }) - p.at);
    };
    settle(p);
    for (int slot = 0; slot < kEleven; slot++) {  // a spot it left free: who is there goes to the bench
        const int here = slots(p)[size_t(slot)];
        if (wanted[size_t(slot)] || here < 0 || !p.at[here].uid) continue;
        for (int spot = kEleven + 1; spot <= kTeamSize; spot++)
            if (std::none_of(p.at, p.at + kTeamSize, [&](const Player& who) { return who.uid && who.spot == spot; })) {
                p.at[here].spot = uint8_t(spot);
                break;
            }
    }
    for (int slot = 0; slot < kTeamSize; slot++) {
        const uint16_t uid = wanted[size_t(slot)];
        const int from = uid ? place_of(uid) : kPlaces, to = slots(p)[size_t(slot)];
        if (from < kPlaces && to >= 0 && from != to && can_swap(p, from, to)) trade(p, from, to);
    }
    int missing = 0;
    const Lineup now = lineup_of(p);
    for (int slot = 0; slot < kTeamSize; slot++) {
        const uint16_t uid = wanted[size_t(slot)];
        if (!uid) continue;
        const auto at = std::find(now.begin(), now.end(), uid);
        missing += slot < kEleven ? now[size_t(slot)] != uid : at - now.begin() < kEleven || at == now.end();
    }
    return missing;
}

// How good a player is at a role for the kind of team wanted: the reckoning of team_pitch.h, less for one whose
// position is another; in a team that attacks or defends first, the midfielders lean to it and its line counts more.
constexpr float kOtherRole = 10;
inline float fitness(const Player& who, int position, int role, int kind) {
    if (!who.uid || !role) return who.uid ? 0.0f : -60.0f;
    float out = rating(who.stats + 1, role);
    if (role == 3 && kind != kTeamBalanced) out = out * 0.5f + rating(who.stats + 1, kind == kTeamAttacking ? 4 : 2) * 0.5f;
    if ((role == 4 && kind == kTeamAttacking) || (role == 2 && kind == kTeamDefending)) return (position == role ? out : out - kOtherRole) * 1.5f;
    return position == role ? out : out - kOtherRole;
}

// The best eleven out of who may move, one swap after the other, the most useful first. Whoever keeps goal and is a
// goalkeeper stays, the captain stays on the pitch, and a swap that wins next to nothing is not made.
template <class Look>
void best_team(Page& p, int kind, Look&& info) {
    std::array<uint8_t, kPlaces> position{};
    std::array<float, kPlaces * 5> fit{};
    const auto look = [&](int place) {
        position[size_t(place)] = p.at[place].uid ? info(p.at[place].uid).position : uint8_t(0);
        for (int role = 0; role < 5; role++) fit[size_t(place * 5 + role)] = fitness(p.at[place], position[size_t(place)], role, kind) - (position[size_t(place)] == 1 && role > 1 ? 40 : 0);  // a goalkeeper does not leave the goal for the field
    };
    for (int place = 0; place < kPlaces; place++) look(place);
    const auto good = [&](int place, int role) { return fit[size_t(place * 5 + role)]; };
    for (int turn = 0; turn < 48; turn++) {
        const std::array<int8_t, kTeamSize> all = slots(p);
        std::array<int8_t, kPlaces> slot;
        slot.fill(int8_t(kTeamSize));
        for (int i = 0; i < kTeamSize; i++)
            if (all[size_t(i)] >= 0) slot[size_t(all[size_t(i)])] = int8_t(i);
        float most = 2;
        int from = -1, to = -1;
        for (int i = 0; i < kEleven; i++) {
            const int a = all[size_t(i)], role = p.role[i];
            if (a < 0 || !role || (role == 1 && position[size_t(a)] == 1)) continue;
            for (int b = 0; b < kPlaces; b++) {
                const int j = slot[size_t(b)], other = j < kEleven ? p.role[j] : 0;
                if (a == b || !p.at[b].uid || (j < kEleven && j < i && p.at[a].uid)) continue;
                if ((other == 1 && position[size_t(b)] == 1) || (p.at[a].captain && j >= kEleven)) continue;
                float gain = good(b, role) - good(a, role);
                if (other) gain += good(a, other) - good(b, other);
                if (gain > most && can_swap(p, b, a)) most = gain, from = b, to = a;
            }
        }
        if (from < 0) return;
        trade(p, from, to);
        look(from), look(to);
    }
}

// What a line of the panel makes of the team, on the page itself. Returns how many players are missing.
template <class Look>
int try_lineup(Page& p, int line, const Lineup (&kept)[3], Look&& info) {
    if (line < kTeamKept) return best_team(p, line, info), 0;
    Lineup wanted;
    if (line == kTeamUndo) std::copy(std::begin(p.undo), std::end(p.undo), wanted.begin());
    else wanted = kept[line - kTeamKept];
    return empty(wanted) ? 0 : put_lineup(p, wanted);
}

template <class Look>
Result use_lineup(Page& p, int line, const Lineup (&kept)[3], Look&& info) {
    const Lineup before = lineup_of(p);
    try_lineup(p, line, kept, info);
    set(p, TeamMode::List);
    arrange(p, info);
    if (position_of(p, p.place) < 0) p.place = uint8_t(std::max<int>(slots(p)[0], 0));
    show_place(p);
    if (lineup_of(p) == before) return {Sound::Ok};
    std::copy(before.begin(), before.end(), p.undo);
    Result r{Sound::Ok};
    r.all = true;
    return r;
}

inline Result lineup_line(Page& p, int line) {  // A on a line: the page has the kept ones, see team_page.cpp
    if (mode_of(p) != TeamMode::Lineups || line < 0 || line >= kTeamLineups) return {};
    p.line = uint8_t(line);
    Result r{Sound::Ok};
    r.use = int8_t(line);
    return r;
}

inline Result lineup_keep(Page& p, int which) {
    if (mode_of(p) != TeamMode::Lineups || which < 0 || which >= 3) return {};
    p.line = uint8_t(kTeamKept + which);
    Result r{Sound::Ok};
    r.keep = int8_t(which);
    return r;
}

inline Result open_lineups(Page& p) {
    if (mode_of(p) != TeamMode::List) return {};
    p.line = 0;
    set(p, TeamMode::Lineups);
    return {Sound::Ok};
}

inline Result options(Page& p) {
    if (mode_of(p) != TeamMode::List || !chosen(p).uid) return {Sound::No};
    p.option = 0;
    set(p, TeamMode::Options);
    return {Sound::Ok};
}

inline Result open_over(Page& p, TeamMode mode) {  // the panel or the search, over the list or a player carried
    if (!browsing(p)) return {};
    p.under = p.mode;
    p.dragged = 0;
    set(p, mode);
    return {Sound::Ok};
}

inline void keep_target(Page& p) {  // never put down on a place that does not show
    if (carrying(p) && position_of(p, p.place) < 0) p.place = p.carried;
}

template <class Look>
Result choose_arrange(Page& p, int item, Look&& info) {
    auto toggle = [&](uint8_t& filter, int value) { filter = uint8_t(filter == value ? 0 : value); };
    if (item < kTeamSorts) {
        p.reversed = item && item == p.sort ? !p.reversed : 0;
        p.sort = uint8_t(item);
    } else if (item < kTeamArrangeElement) {
        toggle(p.position, item - kTeamArrangePosition + 1);
    } else if (item < kTeamArrangeAll) {
        toggle(p.element, item - kTeamArrangeElement + 1);
    } else {
        p.position = p.element = p.sort = p.reversed = 0;
        std::fill(std::begin(p.search), std::end(p.search), uint16_t(0));
    }
    p.scroll = 0;
    arrange(p, info);
    keep_target(p);
    return {Sound::Ok};
}

template <class Look>
Result type(Page& p, int letter, Look&& info) {  // 0: the last one goes; -1: all of them
    uint16_t* const end = std::end(p.search);
    uint16_t* const free = std::find(p.search, end, uint16_t(0));
    if (letter < 0) std::fill(p.search, end, uint16_t(0));
    else if (letter == 0 && free != p.search) free[-1] = 0;
    else if (letter >= ' ' && letter <= 0xFFFF && free != end && (letter < 0xD800 || letter > 0xDFFF)) *free = uint16_t(letter);
    else return {};
    p.scroll = 0;
    arrange(p, info);
    keep_target(p);
    return {};
}

inline Result end_typing(Page& p) {  // to the first one found
    p.mode = p.under;
    if (p.search[0] && p.shown) p.place = p.order[0], p.scroll = 0;
    return {Sound::Ok};
}

// The chosen player takes a shirt's number; whoever has it in the team takes theirs.
inline int wears(const Page& p, int number) {  // their place, -1: nobody of the team
    const auto* const who = std::find_if(p.at, p.at + kTeamSize, [&](const Player& at) { return at.uid && at.number == number; });
    return who == p.at + kTeamSize ? -1 : int(who - p.at);
}

// The number for who has just come into the team: their own, or the lowest that nobody wears.
inline int number_for(const Page& p, int place) {
    const auto taken = [&](int number) {
        for (int i = 0; i < kTeamSize; i++)
            if (i != place && p.at[i].uid && p.at[i].number == number) return true;
        return false;
    };
    const int own = p.at[place].number;
    if (own >= 1 && own <= kNumbers && !taken(own)) return own;
    int free = 1;
    while (taken(free)) free++;
    return free;
}

inline Result wear_number(Page& p, int number) {
    if (mode_of(p) != TeamMode::Number || number < 1 || number > kNumbers) return {};
    Result r{Sound::Ok};
    Player& who = p.at[p.place];
    set(p, TeamMode::List);
    if (who.number == number) return r;
    const int other = wears(p, number);
    p.swapped[0] = p.place, p.swapped[1] = other >= 0 ? uint8_t(other) : p.place;
    if (other >= 0) p.at[other].number = who.number;
    who.number = uint8_t(number);
    p.moved = kSwapFrames;
    r.numbers = true;
    return r;
}

template <class Look>
Result confirm(Page& p, Look&& info) {
    Result r{Sound::Ok};
    switch (mode_of(p)) {
        case TeamMode::List: return carry(p, false);
        case TeamMode::Carry: return put_down(p, info);
        case TeamMode::Options:
            switch (p.option) {
                case kTeamEquipment: r.leave = Leave::Equipment; return r;
                case kTeamTechniques: r.leave = Leave::Techniques; return r;
                case kTeamItems: r.leave = Leave::Items; return r;
                case kTeamWalk:
                    if (!can_walk(p)) return {Sound::No};
                    set(p, TeamMode::Walk);
                    p.line = 0;
                    while (!can_replace(p, p.line)) p.line++;
                    return r;
                case kTeamNumber:
                    if (!chosen(p).number) return {Sound::No};
                    set(p, TeamMode::Number);
                    p.line = uint8_t(std::min(chosen(p).number - 1, kNumbers - 1));
                    return r;
                default:
                    if (!can_exclude(p)) return {Sound::No};
                    set(p, team_size(p) < kElevenAndSubs && chosen(p).spot ? TeamMode::TooFew : TeamMode::Confirm);
                    p.yes = 0;
                    return r;
            }
        case TeamMode::Arrange: return choose_arrange(p, p.line, info);
        case TeamMode::Typing: return end_typing(p);
        case TeamMode::Confirm:
            if (p.yes) r.leave = Leave::Excluded;
            else r.sound = Sound::Back;
            set(p, TeamMode::List);
            return r;
        case TeamMode::CannotMove: set(p, TeamMode::List); return r;
        case TeamMode::TooFew: set(p, TeamMode::Options); return r;
        case TeamMode::Walk: return walk_instead(p, p.line, info);
        case TeamMode::Lineups: return lineup_line(p, p.line);
        case TeamMode::Number: return wear_number(p, p.line + 1);
    }
    return {};
}

inline Result back(Page& p) {
    Result r{Sound::Back};
    switch (mode_of(p)) {
        case TeamMode::List: r.leave = Leave::Menu; return r;
        case TeamMode::Carry: return let_go(p);
        case TeamMode::Options: case TeamMode::Confirm: case TeamMode::CannotMove: case TeamMode::Lineups: set(p, TeamMode::List); return r;
        case TeamMode::TooFew: case TeamMode::Walk: case TeamMode::Number: set(p, TeamMode::Options); return r;
        case TeamMode::Arrange: case TeamMode::Typing: p.mode = p.under; return r;
    }
    return {};
}

struct Dot {
    int x = 0, y = 0;
};
inline Dot dot_of(const Page& p, int at) {
    if (at < kEleven) return {p.spot_x[at], p.spot_y[at]};
    if (at < kTeamSize) return {1180, 180 + (at - kEleven) * 53};
    at -= kTeamSize;
    return {60 + at % kTeamColumns * 76, 525 + (at / kTeamColumns - p.scroll) * 74};
}

inline void go_to(Page& p, int at) {
    at = std::clamp(at, 0, kTeamSize + p.shown - 1);
    p.place = at < kTeamSize ? uint8_t(std::max<int>(slots(p)[size_t(at)], 0)) : p.order[at - kTeamSize];
    show_place(p);
}

// The nearest one that way among the team's: straight ahead first, then more to the side. -1: nobody.
inline int nearest_slot(const Page& p, Dot from, int across, int down, int skip, bool wide) {
    const std::array<int8_t, kTeamSize> all = slots(p);
    int best = -1, best_cost = 0;
    for (int at = 0; at < kTeamSize; at++) {
        if (all[size_t(at)] < 0 || at == skip) continue;
        const Dot to = dot_of(p, at);
        const int ahead = (to.x - from.x) * across + (to.y - from.y) * down;
        const int aside = std::abs((to.x - from.x) * down) + std::abs((to.y - from.y) * across);
        if (ahead <= 4 || (!wide && aside > (across ? ahead : ahead * 3 / 2 + 30))) continue;
        const int cost = ahead + (across ? 3 : 1) * aside;
        if (best < 0 || cost < best_cost) best = at, best_cost = cost;
    }
    return best;
}

// Between the two lists, on the page of the themes: from one to the other at the same height.
inline int beside(const Page& p, int at, int across, int down) {
    const TeamGrid& l = grid(p);
    const int lines = kTeamSize / l.across;
    const auto place_at = [&](int row, int column) { return l.down ? column * lines + row : row * l.across + column; };
    if (at < kTeamSize) {
        const int row = l.down ? at % lines : at / l.across, column = l.down ? at / lines : at % l.across;
        if (across > 0 && column == l.across - 1) return p.shown ? kTeamSize + std::min((p.scroll + row * l.rows / lines) * l.columns, (rows(p) - 1) * l.columns) : at;
        if (across) return column + across < 0 ? at : place_at(row, column + across);
        return row + down >= 0 && row + down < lines ? place_at(row + down, column) : at;
    }
    const int i = at - kTeamSize, row = i / l.columns, column = i % l.columns;
    if (across < 0 && !column) return place_at(std::clamp(row - p.scroll, 0, l.rows - 1) * lines / l.rows, l.across - 1);
    if (across) return column + across < l.columns && i + across < p.shown ? at + across : at;
    return row + down >= 0 && row + down < rows(p) ? kTeamSize + std::min(i + down * l.columns, p.shown - 1) : at;
}

inline Result move(Page& p, int across, int down) {
    const int at = position_of(p, p.place);
    if (at < 0) {  // hidden by a filter: to the first one shown
        go_to(p, p.shown ? kTeamSize : 0);
        return {Sound::Move};
    }
    if (grid(p).across) {
        const int to = beside(p, at, across, down);
        if (to == at) return {};
        go_to(p, to);
        return {Sound::Move};
    }
    if (at >= kTeamSize) {
        const int i = at - kTeamSize, row = i / kTeamColumns, column = i % kTeamColumns;
        if (across) go_to(p, kTeamSize + (i + across + p.shown) % p.shown);
        else if (down < 0 && !row) go_to(p, std::max(0, nearest_slot(p, dot_of(p, at), 0, -1, -1, true)));
        else if (down > 0 && row == rows(p) - 1) return {};
        else go_to(p, kTeamSize + std::min((row + down) * kTeamColumns + column, p.shown - 1));
        return {Sound::Move};
    }
    const Dot from = dot_of(p, at);
    int to = nearest_slot(p, from, across, down, at, false);
    if (to < 0 && across) to = nearest_slot(p, from, across, down, at, true);
    if (to < 0 && down > 0 && p.shown) {
        const int column = std::clamp((from.x - 60 + 38) / 76, 0, kTeamColumns - 1);
        to = kTeamSize + std::min(p.scroll * kTeamColumns + column, p.shown - 1);
    }
    if (to < 0) return {};
    go_to(p, to);
    return {Sound::Move};
}

inline Result turn(Page& p, int by) {  // L and R: the rows of the reserve before or after; the team is before the first ones
    if (!browsing(p)) return {};
    const int at = position_of(p, p.place);
    if (at < kTeamSize) {
        if (!p.shown) return {Sound::No};
        go_to(p, by > 0 ? kTeamSize + p.scroll * grid(p).columns : kTeamSize + (rows(p) - 1) * grid(p).columns);
    } else if (by < 0 && at < kTeamSize + grid(p).columns) {
        go_to(p, 0);
    } else {
        const TeamGrid& l = grid(p);
        p.scroll = uint8_t(std::clamp(p.scroll + by * l.rows, 0, last_scroll(p)));
        go_to(p, std::max(kTeamSize + (at - kTeamSize) % l.columns, at + by * l.columns * l.rows));
    }
    return {Sound::Ok};
}

inline Result scroll_to(Page& p, int row) {
    if (browsing(p) || mode_of(p) == TeamMode::Typing) p.scroll = uint8_t(std::clamp(row, 0, last_scroll(p)));
    return {};
}

// Every number that is used as a place or a line, in its range.
inline void keep_in_range(Page& p) {
    for (uint8_t* place : {&p.place, &p.carried, &p.swapped[0], &p.swapped[1]}) *place %= kPlaces;
    for (uint8_t& place : p.order) place %= kPlaces;
    auto most = [](uint8_t& n, int max) { n = uint8_t(std::min<int>(n, max)); };
    most(p.mode, int(TeamMode::Number)), most(p.leave, int(Leave::Items));
    p.leaving = std::clamp<int16_t>(p.leaving, 0, 100), p.moved = std::clamp<int16_t>(p.moved, 0, kSwapFrames);
    if (mode_of(p) == TeamMode::Lineups) most(p.line, kTeamLineups - 1);
    if (TeamMode(p.under) != TeamMode::Carry) p.under = uint8_t(TeamMode::List);
    for (uint8_t& role : p.role) most(role, 4);
    most(p.option, kTeamOptions - 1), most(p.line, kTeamArranges - 1), most(p.sort, kTeamSorts - 1);
    most(p.position, 4), most(p.element, 4);
    most(p.shown, kReserve), most(p.walkers, 4);
    most(p.scroll, last_scroll(p));
}

// The panel's lines: where each starts, then the end.
constexpr int kPanel[] = {0, 4, 8, 12, kTeamArrangePosition, kTeamArrangeElement, kTeamArrangeAll, kTeamArranges};
static_assert(kTeamArrangePosition > 12 && kTeamArrangePosition <= 16);

inline Result panel_move(Page& p, int across, int down) {
    constexpr int count = int(std::size(kPanel)) - 1;
    int line = 0;
    while (p.line >= kPanel[line + 1]) line++;
    const int column = p.line - kPanel[line];
    line = (line + down + count) % count;
    const int wide = kPanel[line + 1] - kPanel[line];
    p.line = uint8_t(kPanel[line] + (across ? (column + across + wide) % wide : std::min(column, wide - 1)));
    return {Sound::Move};
}

inline Result arrow(Page& p, int across, int down) {
    switch (mode_of(p)) {
        case TeamMode::List: case TeamMode::Carry: return move(p, across, down);
        case TeamMode::Options:
            if (!down) return {};
            p.option = uint8_t((p.option + kTeamOptions + down) % kTeamOptions);
            return {Sound::Move};
        case TeamMode::Arrange: return panel_move(p, across, down);
        case TeamMode::Walk:
            for (int i = 0; down && i < 4; i++) {
                p.line = uint8_t((p.line + 4 + down) % 4);
                if (can_replace(p, p.line)) return {Sound::Move};
            }
            return {};
        case TeamMode::Lineups: {  // the best teams and "undo" on the left, the kept ones on the right
            constexpr uint8_t kLeftLines[4] = {kTeamBalanced, kTeamAttacking, kTeamDefending, kTeamUndo};
            const bool right = p.line >= kTeamKept && p.line < kTeamUndo;
            int row = p.line == kTeamUndo ? 3 : p.line % 3;
            if (across) p.line = right ? kLeftLines[row] : uint8_t(kTeamKept + std::min(row, 2));
            else if (right) p.line = uint8_t(kTeamKept + (row + 3 + down) % 3);
            else p.line = kLeftLines[(row + 4 + down) % 4];
            return {Sound::Move};
        }
        case TeamMode::Number: {
            const int column = p.line % kTeamNumberColumns, row = p.line / kTeamNumberColumns, rows = kNumbers / kTeamNumberColumns;
            p.line = uint8_t((row + rows + down) % rows * kTeamNumberColumns + (column + kTeamNumberColumns + across) % kTeamNumberColumns);
            return {Sound::Move};
        }
        case TeamMode::Confirm:
            if (across) p.yes = across < 0;
            return {};
        default: return {};
    }
}

// The buttons just pressed, and the arrows that repeat; one of them counts.
template <class Look>
Result press(Page& p, uint16_t pressed, uint16_t repeated, Look&& info) {
    repeated |= pressed;
    if (pressed & kA) return confirm(p, info);
    if (pressed & kB) return back(p);
    if (pressed & kY) return browsing(p) ? options(p) : Result{};
    if (pressed & kSelect) return mode_of(p) == TeamMode::Lineups ? back(p) : open_lineups(p);
    if ((pressed & kX) && mode_of(p) == TeamMode::Lineups) return lineup_keep(p, p.line - kTeamKept);
    if (pressed & kX) return mode_of(p) == TeamMode::Arrange ? back(p) : open_over(p, TeamMode::Arrange);
    if (pressed & kL) return turn(p, -1);
    if (pressed & kR) return turn(p, 1);
    if (repeated & kLeft) return arrow(p, -1, 0);
    if (repeated & kRight) return arrow(p, 1, 0);
    if (repeated & (kUp | kDown)) return arrow(p, 0, repeated & kDown ? 1 : -1);
    return {};
}

// The mouse on one of the page's areas (TeamArea), and the letters typed in the search.
template <class Look>
Result click(Page& p, int area, Look&& info) {
    if (area >= kTeamType) return mode_of(p) == TeamMode::Typing ? type(p, area - kTeamType, info) : Result{};
    if (area >= kTeamPick) {
        const int what = area & ~0xFF, place = area & 0xFF;
        if (what == kTeamWalker) return mode_of(p) == TeamMode::Walk && place < 4 ? walk_instead(p, place, info) : Result{};
        if (mode_of(p) == TeamMode::Typing) p.mode = p.under;
        if (place >= kPlaces || !browsing(p)) return {};
        if (!in_team(place) && !p.at[place].uid) return {};
        const bool held = mode_of(p) == TeamMode::Carry;
        switch (what) {
            case kTeamPick:
                p.place = uint8_t(place);
                return held ? put_down(p, info) : Result{Sound::Move};
            case kTeamMenu:
                if (held) return let_go(p);
                p.place = uint8_t(place);
                return options(p);
            case kTeamDrag:
                if (held) return {};
                p.place = uint8_t(place);
                return carry(p, true);
            case kTeamOrder: return put_in_order(p, place, info);
            case kTeamOver:
                if (held) p.place = uint8_t(place);
                return {};
            case kTeamDrop:
                if (!held) return {};
                p.place = uint8_t(place);
                if (const Result r = put_down(p, info); r.swapped || mode_of(p) != TeamMode::Carry) return r;
                let_go(p);
                return {Sound::No};
            default: return {};
        }
    }
    if (area >= kTeamScroll) return scroll_to(p, area - kTeamScroll);
    if (area == kTeamPrevious || area == kTeamNext) return scroll_to(p, p.scroll + (area == kTeamNext ? 1 : -1));
    if (mode_of(p) == TeamMode::Typing) {
        if (area == kTeamErase) return type(p, 0, info);
        if (area == kTeamSearchClear) return type(p, -1, info);
        if (area == kTeamSearchEnd) return end_typing(p);
        if (area == kTeamSearch) return {};
        p.mode = p.under;  // the mouse went elsewhere
    }
    if (area >= kTeamArrangeItem && area < kTeamArrangeItem + int(kTeamArranges)) {
        if (!browsing(p) && mode_of(p) != TeamMode::Arrange) return {};
        if (mode_of(p) == TeamMode::Arrange) p.line = uint8_t(area - kTeamArrangeItem);
        return choose_arrange(p, area - kTeamArrangeItem, info);
    }
    if (area >= kTeamOption && area < kTeamOption + int(kTeamOptions)) {
        if (mode_of(p) != TeamMode::Options) return {};
        p.option = uint8_t(area - kTeamOption);
        return confirm(p, info);
    }
    if (area >= kTeamWear && area < kTeamWear + kNumbers) return wear_number(p, area - kTeamWear + 1);
    if (area >= kTeamLineup && area < kTeamLineup + int(kTeamLineups)) return lineup_line(p, area - kTeamLineup);
    if (area >= kTeamLineupSave && area < kTeamLineupSave + 3) return lineup_keep(p, area - kTeamLineupSave);
    if (area >= kTeamLineupOver && area < kTeamLineupOver + int(kTeamLineups)) {
        if (mode_of(p) == TeamMode::Lineups) p.line = uint8_t(area - kTeamLineupOver);
        return {};
    }
    switch (area) {
        case kTeamLineupsOpen: return open_lineups(p);
        case kTeamArrangeOpen: return open_over(p, TeamMode::Arrange);
        case kTeamSearch: return open_over(p, TeamMode::Typing);
        case kTeamSearchClear: return browsing(p) ? type(p, -1, info) : Result{};
        case kTeamCarry: return mode_of(p) == TeamMode::List ? carry(p, false) : Result{};
        case kTeamLetGo: return mode_of(p) == TeamMode::Carry ? let_go(p) : Result{};
        case kTeamBack: return back(p);
        case kTeamYes: case kTeamNo:
            if (mode_of(p) != TeamMode::Confirm) return {};
            p.yes = area == kTeamYes;
            return confirm(p, info);
        case kTeamOk: return mode_of(p) == TeamMode::CannotMove || mode_of(p) == TeamMode::TooFew ? confirm(p, info) : Result{};
        default: return {};
    }
}

}  // namespace game::team
