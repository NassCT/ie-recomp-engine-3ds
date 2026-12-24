// The tournament of the story as its table shows it, by the number of that table (tournament_page.cpp). The game has
// each table as a finished picture and none of its figures: what they say was read on the pictures, the points and the
// totals are counted from the matches (runtime/tests/test_tournament_rules.cpp has those of the pictures). No game here.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <iterator>

namespace game::tournament {

enum Team : int8_t {
    kJapan, kAustralia, kThailand, kQatar, kKorea, kUzbekistan, kChina, kSaudiArabia, // Asia
    kItaly, kUnitedStates, kEngland, kArgentina, kBrazil, kSpain, kFrance, kGermany, kCotarl, // with Japan, the world
    kTeams, kNoTeam = -1
};

enum class Stage : uint8_t { Asia, Groups, Finals };

// The first half of the teams is on the left. `wins`: how many matches each has won; `next`: whom Japan plays.
struct Bracket {
    int number;
    int8_t wins[8];
    Team next;
};
constexpr Team kAsia[8] = {kJapan, kAustralia, kThailand, kQatar, kKorea, kUzbekistan, kChina, kSaudiArabia};
constexpr Team kFinals[4] = {kJapan, kBrazil, kCotarl, kItaly};
constexpr int kFirstGroups = 20, kFirstFinals = 50;
constexpr Bracket kAsiaTables[] = {
    {0, {}, kAustralia},
    {2, {1, 0, 0, 1, 1, 0, 0, 1}, kQatar},
    {4, {2, 0, 0, 1, 1, 0, 0, 1}, kNoTeam},
    {6, {2, 0, 0, 1, 2, 0, 0, 1}, kKorea},
    {8, {3, 0, 0, 1, 2, 0, 0, 1}, kNoTeam},
};
constexpr Bracket kFinalsTables[] = {
    {50, {}, kBrazil},
    {52, {0, 0, 1, 0}, kBrazil},
    {54, {1, 0, 1, 0}, kCotarl},
};

constexpr int kInGroup = 5;
constexpr Team kGroups[2][kInGroup] = {{kJapan, kItaly, kUnitedStates, kEngland, kArgentina}, {kBrazil, kSpain, kFrance, kGermany, kCotarl}};
// `a` has beaten `b`, or a draw: in the tables from `from` on, and marked as new up to `until`.
struct Match {
    int8_t from, until;
    Team a, b;
    bool draw = false;
};
constexpr Match kMatches[] = {
    {22, 22, kJapan, kEngland},     {22, 22, kItaly, kArgentina},   {22, 22, kBrazil, kGermany},      {22, 22, kSpain, kFrance},
    {24, 24, kArgentina, kJapan},   {24, 24, kUnitedStates, kEngland}, {24, 24, kBrazil, kCotarl},    {24, 24, kFrance, kGermany},
    {26, 26, kJapan, kUnitedStates}, {26, 26, kBrazil, kSpain},     {26, 26, kGermany, kCotarl, true},
    {28, 30, kItaly, kEngland},     {28, 28, kBrazil, kFrance},     {28, 28, kSpain, kCotarl, true},
    {30, 30, kGermany, kSpain},     {30, 30, kCotarl, kFrance},
    {32, 34, kItaly, kUnitedStates}, {32, 32, kEngland, kArgentina},
    {34, 34, kJapan, kItaly},       {34, 34, kArgentina, kUnitedStates},
};

enum class Result : uint8_t { None, Won, Lost, Drawn };
struct Standing {
    Team team = kNoTeam;
    Result against[kInGroup] = {}; // each of its group
    bool fresh[kInGroup] = {};
    int points = 0, won = 0, lost = 0, drawn = 0;
};

constexpr Stage stage(int number) { return number < kFirstGroups ? Stage::Asia : number < kFirstFinals ? Stage::Groups : Stage::Finals; }

// The last table up to this number.
constexpr const Bracket &bracket(int number) {
    const Bracket *found = stage(number) == Stage::Asia ? kAsiaTables : kFinalsTables;
    const Bracket *const end = stage(number) == Stage::Asia ? std::end(kAsiaTables) : std::end(kFinalsTables);
    for (const Bracket *b = found; b != end && b->number <= number; b++) found = b;
    return *found;
}
constexpr int teams(Stage s) { return s == Stage::Asia ? 8 : 4; } // of a bracket
constexpr Team team(Stage s, int place) { return s == Stage::Asia ? kAsia[place] : kFinals[place]; }
constexpr int rounds(Stage s) { return s == Stage::Asia ? 3 : 2; }

// Beaten: the one of the same half of its round who has won more. The two halves meet in the last round.
constexpr bool out(const Bracket &b, Stage s, int place) {
    const int wins = b.wins[place], size = 1 << wins; // of the group it has come out of
    if (wins >= rounds(s)) return false;
    const int first = (place / size ^ 1) * size;
    for (int i = first; i < first + size; i++)
        if (b.wins[i] > wins) return true;
    return false;
}

constexpr Standing standing(int number, int group, int line) {
    Standing s;
    s.team = kGroups[group][line];
    for (const Match &m : kMatches) {
        if (m.from > number || (m.a != s.team && m.b != s.team)) continue;
        const Team other = m.a == s.team ? m.b : m.a;
        const Result r = m.draw ? Result::Drawn : m.a == s.team ? Result::Won : Result::Lost;
        for (int i = 0; i < kInGroup; i++)
            if (kGroups[group][i] == other) s.against[i] = r, s.fresh[i] = number <= m.until;
        s.won += r == Result::Won, s.lost += r == Result::Lost, s.drawn += r == Result::Drawn;
    }
    s.points = 3 * s.won + s.drawn;
    return s;
}

} // namespace game::tournament
