// The page of the "Friends" screen (team_page.h): the places read from the game's screen and written back there, and what
// the page shows. Its rules are team_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "team_page.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

#include "call_game.h"
#include "cartridge_files.h"
#include "frontend/frontend.h"
#include "game_memory.h"
#include "kernel/kernel.h"
#include "log.h"
#include "platform.h"
#include "portrait.h"
#include "roster.h"
#include "team_rules.h"

namespace game::team_page {
namespace {

using namespace roster;

// --- The game's screen -------------------------------------------------------------------------------------------

constexpr uint32_t kModule = 0x00C6B000u;
constexpr uint32_t kClass = 0x00F3D5E4u;
constexpr uint32_t kOpening = kModule + 0x999C8u, kFrame = kModule + 0x99CB0u, kClosing = kModule + 0x9A304u; // (screen)
constexpr uint32_t kKeys = kModule + 0x9975Cu; // (screen, buttons just pressed)
constexpr uint32_t kTouch = kModule + 0x9A71Cu; // (screen, the stylus)
constexpr uint32_t kStart = 8;
constexpr uint32_t kRepeated = 0x08B1E388u; // the buttons pressed, those that repeat while held too

// The screen: where it is (kReady once its lists are filled), then its list of players, a hundred bytes each: the
// team's 16 places, those who walk with the hero first, then the reserve.
constexpr uint32_t kState = 0x10, kSubState = 0x14, kReady = 7;
constexpr uint32_t kList = 0x84, kLine = 100;
constexpr uint32_t kUid = 0, kForm = 2, kNumber = 8, kSpot = 9, kWalk = 0xA, kHere = 0xC, kWalking = 0xD, kFlags = 0x10, kStats = 0x44;
constexpr uint32_t kSorted = 0x8A60, kPageOf16 = 0x8A5C, kInPage = 0x8ABC, kExcluding = 0x8B98; // the screen's sort, and who is chosen
constexpr uint32_t kTeamLines = 0x887C; // how many of the list's first lines the closing puts back in the team
constexpr uint32_t kInSort = 0x8894; // a sort is on: the list as it was is kept aside, and the closing brings it back
constexpr uint32_t kSize = kExcluding + 4;

// How the screen was asked for: by the field's menu, or for another use (a player to choose...), which keeps the game's
// screen. While kNoScreens is not 0, the game opens none of the player's screens from it.
constexpr uint32_t kAsked = 0x08B41D18u, kNoScreens = kAsked + 279, kOtherUse = kAsked + 289, kComingBack = kAsked + 290;
constexpr uint32_t kExcluded = 0x08B40A60u + 148; // who has just left the club

constexpr uint32_t kSounds = 0x08B269CCu;
constexpr uint32_t kCharacters = 0x08B1E260u, kLooks = 0x08B1E280u; // pointers: who stands on the field, their pictures

namespace code {
constexpr uint32_t kLeave = kModule + 0x94A40u; // (screen, the next two screens, 0: back to the menu)
constexpr uint32_t kSortList = kModule + 0x154FDCu; // (screen, the sort, the other way); 0: the list as it was
constexpr uint32_t kPlaySound = kModule + 0x17D404u, kSetNumber = kModule + 0x1888D8u;
constexpr uint32_t kTechniqueId = kModule + 0x193604u, kKnownTechnique = kModule + 0x16CFB4u;
constexpr uint32_t kForgetWalker = kModule + 0x188824u, kForgetMember = kModule + 0x1887BCu, kLeaveClub = kModule + 0x16C784u;
constexpr uint32_t kCharacterOf = kModule + 0x183E14u, kStopCharacter = kModule + 0x183D34u, kRemoveCharacter = kModule + 0x183CE4u;
constexpr uint32_t kLookOf = kModule + 0x183C88u, kDropLook = kModule + 0x183B44u, kLooksDone = kModule + 0x186840u;
} // namespace code

constexpr int kFadeFrames = 6;

const GameMemory memory;

void write16(uint32_t at, uint32_t v) {
    const uint16_t half = uint16_t(v);
    std::memcpy(mem::ptr(at), &half, 2);
}
void write8(uint32_t at, uint32_t v) { *mem::ptr(at) = uint8_t(v); }
uint32_t line_of(uint32_t screen, int place) { return screen + kList + uint32_t(place) * kLine; }

// --- What the page keeps, on the game's thread -------------------------------------------------------------------

std::atomic<bool> on{false};
bool usable = true; // NTR_NATIVE_SCREENS=0 keeps the game's screens

struct {
    uint32_t screen = 0; // 0: closed
    bool open = false; // `page` is this screen's
    bool back = false; // the game's screen comes back from one of the player's
    team::Page page;
    uint32_t pressed = 0;
} g_page;

// How the reserve was shown when one of the player's screens was opened: found again on coming back from it.
struct Shown {
    uint8_t sort = 0, reversed = 0, position = 0, element = 0, scroll = 0;
    uint16_t search[kTeamSearchMost] = {};
    uint16_t uid = 0; // the player it was opened for
} g_shown;

// Read again at each frame.
std::unordered_map<uint16_t, uint32_t> g_entries;
std::unordered_map<uint16_t, std::pair<std::string, std::string>> g_names; // ready to compare, since the page opened

uint32_t entry_by_uid(uint32_t uid) {
    const auto at = g_entries.find(uint16_t(uid));
    return uid && at != g_entries.end() ? at->second : 0;
}

team::Info info(uint32_t uid) { // what the sorts, the filters and the search look at
    const uint32_t entry = entry_by_uid(uid);
    const std::optional<Person> who = person(memory, entry);
    if (!who) return {};
    const auto [names, fresh] = g_names.try_emplace(uint16_t(uid));
    if (fresh) names->second = {team::plain(nickname(memory, entry)), team::plain(name(memory, entry))};
    return {who->position, who->element, who->fp_max, who->tp_max, names->second.first, names->second.second};
}

// The line-ups the player keeps, in a file beside the save: one a line, "number formation uid...", 16 of these.
struct {
    bool read = false, readable = true;
    team::Lineup kept[3];
    int formation[3] = {};
    int version = 0; // goes up when one changes
} g_lineups;

std::filesystem::path lineups_path() { return platform::data_dir() / "ie3-lineups.txt"; }

void read_lineups() {
    g_lineups.read = true;
    g_lineups.version++;
    for (int i = 0; i < 3; i++) g_lineups.kept[i] = {}, g_lineups.formation[i] = 0;
    std::ifstream file(lineups_path());
    std::error_code error;
    g_lineups.readable = file || !std::filesystem::exists(lineups_path(), error);
    for (std::string line; std::getline(file, line);) {
        std::istringstream in(line);
        int which = 0, number = 0;
        if (!(in >> which >> number) || which < 1 || which > 3) continue;
        team::Lineup read{};
        for (uint16_t &uid : read)
            if (!(in >> uid)) uid = 0;
        g_lineups.kept[which - 1] = read, g_lineups.formation[which - 1] = number;
    }
}

bool write_lineups() {
    if (!g_lineups.readable) return false; // never over a file that could not be read
    std::ostringstream out;
    for (int i = 0; i < 3; i++) {
        if (team::empty(g_lineups.kept[i])) continue;
        out << i + 1 << ' ' << g_lineups.formation[i];
        for (const uint16_t uid : g_lineups.kept[i]) out << ' ' << uid;
        out << '\n';
    }
    const std::filesystem::path path = lineups_path();
    std::filesystem::path fresh = path;
    fresh += ".new";
    std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
    file << out.str();
    file.close();
    std::error_code error;
    if (file) std::filesystem::rename(fresh, path, error);
    return file && !error;
}

// --- The places --------------------------------------------------------------------------------------------------

void read_places(uint32_t screen, team::Page &p) {
    const uint16_t captain = memory.u16(kTeams + kTeamCaptain);
    p.walkers = 0;
    p.count = p.gaps = 0;
    for (int i = 0; i < team::kPlaces; i++) {
        const uint32_t line = line_of(screen, i);
        team::Player &who = p.at[i];
        who = {};
        if (i < 4 && memory.u8(line + kWalking)) p.walkers = uint8_t(i + 1);
        const uint16_t uid = memory.u16(line + kUid);
        p.start[i] = uid;
        if (!uid) {
            p.gaps += i < team::kTeamSize;
            continue;
        }
        p.count++;
        who.uid = uid;
        who.flags = uint16_t(memory.u32(line + kFlags));
        who.number = memory.u8(line + kNumber);
        who.spot = i < team::kTeamSize ? memory.u8(line + kSpot) : uint8_t(0);
        who.walk = memory.u8(line + kWalk);
        who.walking = memory.u8(line + kWalking) != 0;
        who.captain = uid == captain;
        for (uint32_t k = 0; k < 8; k++) who.stats[k] = int16_t(memory.u32(line + kStats + 4 * k));
    }
}

// Whether the screen's list is still the one the page left there: not after a savestate or a rewind.
bool same_places(uint32_t screen, const team::Page &p) {
    for (int i = 0; i < team::kPlaces; i++) {
        const uint32_t line = line_of(screen, i);
        const team::Player &who = p.at[i];
        if (memory.u16(line + kUid) != who.uid) return false;
        if (who.uid && (memory.u8(line + kNumber) != who.number || (i < team::kTeamSize && memory.u8(line + kSpot) != who.spot))) return false;
    }
    return true;
}

// The players in the places of the page. What a line says of the place itself (who walks, in which order) stays there.
void write_places(uint32_t screen, const team::Page &before, const team::Page &p) {
    std::array<uint8_t, kLine> lines[team::kPlaces];
    bool read = false;
    for (int i = 0; i < team::kPlaces; i++) {
        const uint32_t line = line_of(screen, i);
        const team::Player &who = p.at[i], &was = before.at[i];
        if (who.uid != was.uid) {
            if (!read) std::memcpy(lines, mem::ptr(line_of(screen, 0)), sizeof lines);
            read = true;
            const auto *const from = std::find_if(before.at, before.at + team::kPlaces, [&](const team::Player &at) { return at.uid == who.uid; });
            const uint8_t walk = memory.u8(line + kWalk), walking = memory.u8(line + kWalking);
            if (who.uid && from != before.at + team::kPlaces) std::memcpy(mem::ptr(line), lines[from - before.at].data(), kLine);
            else std::memset(mem::ptr(line), 0, kLine);
            write8(line + kWalk, walk), write8(line + kWalking, walking), write8(line + kHere, who.uid != 0);
        }
        if (who.uid) write8(line + kSpot, i < team::kTeamSize ? who.spot : 0);
        if (who.uid && i < team::kTeamSize && memory.u32(screen + kTeamLines) <= uint32_t(i)) mem::write32(screen + kTeamLines, uint32_t(i) + 1);
    }
}

// What is kept of the places changes with them.
void settle_walkers(uint32_t screen, team::Page &p) {
    for (int i = 0; i < team::kPlaces; i++) {
        p.at[i].walk = memory.u8(line_of(screen, i) + kWalk);
        p.at[i].walking = p.at[i].uid && memory.u8(line_of(screen, i) + kWalking) != 0;
    }
}

void open_page(uint32_t screen, team::Page &p) {
    if (!g_lineups.read) read_lineups();
    g_names.clear();
    p = {};
    read_places(screen, p);
    const uint32_t place = memory.u32(screen + kPageOf16) * 16u + memory.u32(screen + kInPage);
    if (place < uint32_t(team::kPlaces)) p.place = uint8_t(place);
    if (g_shown.uid && g_page.back) { // back from one of the player's screens
        for (int i = 0; i < team::kPlaces; i++) // the reserve has closed up since, if someone left it
            if (p.at[i].uid == g_shown.uid) p.place = uint8_t(i);
        p.sort = g_shown.sort, p.reversed = g_shown.reversed, p.position = g_shown.position, p.element = g_shown.element;
        p.scroll = g_shown.scroll;
        std::copy(std::begin(g_shown.search), std::end(g_shown.search), p.search);
    }
    g_shown = {};
    p.formation = uint8_t(memory.u16(kTeams + kTeamFormation));
    if (const std::optional<team::Formation> f = formation(p.formation)) {
        const auto spots = team::lay_pitch(*f, team::kArrowBox);
        for (size_t i = 0; i < spots.size(); i++) p.role[i] = spots[i].role, p.spot_x[i] = int16_t(spots[i].x), p.spot_y[i] = int16_t(spots[i].y);
    }
    team::arrange(p, info);
    if (!team::in_team(p.place) && !team::chosen(p).uid) p.place = 0;
    team::show_place(p);
}

// --- What the page does ------------------------------------------------------------------------------------------

struct Game {
    Ctx *ctx;
    uint32_t operator()(uint32_t address, std::initializer_list<uint32_t> args) const { return call_game(ctx, address, args); }
};

void sound(const Game &game, team::Sound number) {
    if (number != team::Sound::None) game(code::kPlaySound, {kSounds, uint32_t(number)});
}

// Who has come into the team since the page opened gets a number that nobody wears there. The game would look at the
// numbers of before the page, and could give one twice.
void number_newcomers(const Game &game, uint32_t screen, team::Page &p) {
    for (int i = 0; i < team::kTeamSize; i++) {
        team::Player &who = p.at[i];
        if (!who.uid || std::find(p.start, p.start + team::kTeamSize, who.uid) != p.start + team::kTeamSize) continue;
        const int number = team::number_for(p, i);
        const uint32_t entry = entry_by_uid(who.uid);
        if (number == who.number || !entry) continue;
        who.number = uint8_t(number);
        game(code::kSetNumber, {entry, who.number, 0});
        write8(line_of(screen, i) + kNumber, who.number);
    }
}

void write_numbers(const Game &game, uint32_t screen, const team::Page &p) {
    for (const uint8_t place : p.swapped) {
        const team::Player &who = p.at[place];
        const uint32_t entry = who.uid ? entry_by_uid(who.uid) : 0;
        if (!entry) continue;
        game(code::kSetNumber, {entry, who.number, 1});
        write8(line_of(screen, place) + kNumber, who.number);
    }
}

// The chosen player leaves the club, as from the game's own screen.
void exclude(const Game &game, uint32_t screen, team::Page &p) {
    const team::Player who = team::chosen(p);
    const uint32_t entry = entry_by_uid(who.uid), field = memory.u32(kCharacters), looks = memory.u32(kLooks);
    if (!entry) return;
    const uint32_t character = game(code::kCharacterOf, {field, who.uid, 0});
    for (uint32_t i = 0; i < 6; i++) game(code::kKnownTechnique, {kMatch, game(code::kTechniqueId, {entry, i})}); // still known to the club
    if (who.walking) {
        game(code::kForgetWalker, {kMatch, 0, who.uid});
        game(code::kStopCharacter, {field, character, 1});
        game(code::kRemoveCharacter, {field, character});
        game(code::kDropLook, {looks, game(code::kLookOf, {looks, who.uid, 0}), 1});
        game(code::kLooksDone, {looks, 1});
    }
    game(code::kForgetMember, {kMatch, 0, who.uid});
    game(code::kLeaveClub, {kMatch, 0, who.uid});
    const uint32_t line = line_of(screen, p.place);
    write16(line + kUid, 0), write16(line + kForm, 0), write8(line + kSpot, 0), write8(line + kWalk, 0);
    p.at[p.place] = {};
    write16(kExcluded, who.uid);
    mem::write32(screen + kExcluding, 1);
}

// The page closes: the game's screen does, on the player chosen here, and puts the team in its places.
void close_page(const Game &game, uint32_t screen, team::Page &p) {
    const team::Leave to = team::Leave(p.leave);
    const bool away = to >= team::Leave::Equipment;
    if (to == team::Leave::Excluded) exclude(game, screen, p);
    if (away) {
        g_shown = {p.sort, p.reversed, p.position, p.element, p.scroll, {}, team::chosen(p).uid};
        std::copy(std::begin(p.search), std::end(p.search), g_shown.search);
        mem::write32(screen + kPageOf16, p.place / 16);
        mem::write32(screen + kInPage, p.place % 16);
    }
    constexpr uint32_t kOthers[3] = {0x5D, 0x5C, 0x5B}; // the screens of the player's menu, in its order
    const uint32_t next = away ? kOthers[uint32_t(to) - uint32_t(team::Leave::Equipment)] : 0;
    game(code::kLeave, {screen, next, next});
}

struct Input {
    uint16_t pressed = 0, repeated = 0;
    int area = -1;
};

void step(const Game &game, uint32_t screen, team::Page &p, const Input &in) {
    p.frames = int16_t(std::min(p.frames + 1, 100));
    if (p.leaving) {
        if (--p.leaving == 0) close_page(game, screen, p);
        return;
    }
    if (p.moved) --p.moved;
    if (p.frames < kFadeFrames) return;
    const team::Page was = p;
    team::Result r = in.area >= 0 ? team::click(p, in.area, info) : team::press(p, in.pressed, in.repeated, info);
    if (r.keep >= 0) {
        g_lineups.kept[r.keep] = team::lineup_of(p), g_lineups.formation[r.keep] = p.formation, g_lineups.version++;
        if (!write_lineups()) r.sound = team::Sound::No;
    }
    if (r.use >= 0) {
        if (r.use >= kTeamKept && r.use < kTeamUndo && team::empty(g_lineups.kept[r.use - kTeamKept]))
            r.sound = team::Sound::No; // nothing kept there yet: X keeps the team
        else r.sound = team::use_lineup(p, r.use, g_lineups.kept, info).sound;
    }
    team::settle(p); // the closing puts back nobody without a spot, but on the pitch
    write_places(screen, was, p);
    settle_walkers(screen, p);
    number_newcomers(game, screen, p);
    if (r.numbers) write_numbers(game, screen, p);
    if (r.leave != team::Leave::No && r.leave != team::Leave::Menu && memory.u8(kNoScreens)) r = {team::Sound::No};
    sound(game, r.sound);
    if (r.leave == team::Leave::No) return;
    p.leave = uint8_t(r.leave);
    p.leaving = kFadeFrames;
}

// --- What it shows -----------------------------------------------------------------------------------------------

float darkness(const team::Page &p) {
    if (p.leaving) return 1 - float(p.leaving) / float(kFadeFrames);
    return p.frames >= kFadeFrames ? 0.0f : 1 - float(p.frames) / float(kFadeFrames);
}

// The page with the panel's line-up in place: worked out once, not for every picture.
int try_on(team::Page &p) {
    static struct {
        team::Page from, to;
        int line = -1, version = 0, missing = 0;
    } last;
    if (last.line != p.line || last.version != g_lineups.version || std::memcmp(last.from.at, p.at, sizeof p.at) ||
        std::memcmp(last.from.undo, p.undo, sizeof p.undo) || std::memcmp(last.from.role, p.role, sizeof p.role)) {
        last.from = last.to = p, last.line = p.line, last.version = g_lineups.version;
        last.missing = team::try_lineup(last.to, p.line, g_lineups.kept, info);
    }
    std::copy(std::begin(last.to.at), std::end(last.to.at), p.at);
    return last.missing;
}

// Everything of a player's sheet but the stats.
void read_sheet(uint32_t entry, TeamView &v) {
    const std::optional<Person> who = person(memory, entry);
    if (!who) return;
    v.full_name = name(memory, entry);
    v.girl = who->girl;
    v.element = who->element;
    v.number = who->number;
    v.experience = who->xp;
    v.fp_max = who->fp_max, v.tp_max = who->tp_max;
    v.fp = std::min<int>(who->fp, v.fp_max), v.tp = std::min<int>(who->tp, v.tp_max);
    v.boots = item_name(who->boots);
    for (int i = 0; i < 2; i++) v.accessories[i] = item_name(who->accessories[i]);
    constexpr size_t kProfile = 256;
    v.profile = file_text(translated_file("logic/unitbase.STR"), who->profile * kProfile, kProfile);
    for (int i = 0; i < 6; i++) {
        const std::optional<Technique> known = technique(memory, who->techniques[i]);
        if (!known) {
            v.unknown += i < 4;
            continue;
        }
        TeamTechnique t;
        t.name = technique_name(*known);
        t.kind = known->kind;
        t.cost = known->cost;
        t.blocks = known->blocks;
        if (known->growth <= 3) t.level = technique_level(*known, who->uses[i]);
        v.techniques.push_back(std::move(t));
    }
}

void describe(const team::Page &kept, TeamView &v) {
    v = {};
    v.ready = true;
    v.dark = darkness(kept);
    team::Page p = kept;
    v.mode = TeamMode(p.mode);
    v.place = p.place;
    if (team::carrying(p)) v.carried = p.carried;
    v.dragged = v.carried >= 0 && p.dragged;
    v.option = p.option, v.line = p.line;
    v.yes = p.yes != 0;
    v.sort = p.sort, v.position = p.position, v.element_shown = p.element, v.reversed = p.reversed != 0;
    v.search = team::search_text(p);
    if (v.mode == TeamMode::Lineups) {
        for (int i = 0; i < kTeamLineups; i++) v.lineups[i].on = i < kTeamKept;
        for (int i = 0; i < 3; i++) {
            v.lineups[kTeamKept + i].on = !team::empty(g_lineups.kept[i]);
            if (const std::optional<team::Formation> f = formation(uint32_t(g_lineups.formation[i]))) v.lineups[kTeamKept + i].formation = f->name;
        }
        v.lineups[kTeamUndo].on = std::any_of(std::begin(p.undo), std::end(p.undo), [](uint16_t uid) { return uid != 0; });
        v.missing = try_on(p);
    }
    const team::Lineup lineup = team::lineup_of(kept);
    v.can_exclude = team::can_exclude(p);
    v.can_move = team::can_carry(p, p.place);
    v.can_walk = team::can_walk(p);
    for (int i = 0; i < p.walkers; i++) {
        v.can_replace[i] = team::can_replace(p, i);
        v.walkers[i] = nickname(memory, entry_by_uid(p.at[i].uid));
    }
    for (int i = 0; i < kTeamNumbers; i++) v.wearer[i] = team::wears(p, i + 1);
    const std::array<int8_t, team::kTeamSize> slots = team::slots(p);
    std::copy(slots.begin(), slots.end(), v.slot);
    v.formation = p.formation;
    v.team_name = team_name(memory);
    if (v.team_name.find_first_not_of('?') == std::string::npos) v.team_name.clear(); // "???": not chosen yet
    if (const std::optional<team::Formation> f = formation(p.formation)) {
        v.formation_name = f->name;
        std::copy(f->role.begin(), f->role.end(), v.role), std::copy(f->x.begin(), f->x.end(), v.across), std::copy(f->y.begin(), f->y.end(), v.back);
    }
    // What the team wins or loses when the carried player goes there.
    const int carried_slot = v.carried >= 0 ? team::position_of(p, v.carried) : -1;
    const auto role_at = [&](int slot) { return slot >= 0 && slot < kTeamEleven ? int(p.role[slot]) : 0; };
    std::array<int8_t, team::kPlaces> position; // of who is there, looked for once
    position.fill(-1);
    const auto rated = [&](int place, int role) {
        int8_t &known = position[size_t(place)];
        if (known < 0) known = int8_t(info(p.at[place].uid).position);
        return p.at[place].uid ? team::fitness(p.at[place], known, role, kTeamBalanced) : 0.0f;
    };
    const auto gain = [&](int place, TeamPlayer &out) {
        if (v.carried < 0 || place == v.carried || out.refuses || !out.uid) return;
        const int there = role_at(team::position_of(p, place)), here = role_at(carried_slot);
        if (!there && !here) return;
        out.rated = true;
        out.gain = int(std::lround(rated(v.carried, there) - rated(place, there) + rated(place, here) - rated(v.carried, here)));
    };
    const auto strengths = [&](int(&out)[3], int from, int to) {
        const std::array<int8_t, team::kTeamSize> all = team::slots(p);
        float sum[3] = {};
        int count[3] = {};
        for (int i = 0; i < kTeamEleven; i++) {
            int place = all[size_t(i)];
            if (from >= 0) place = place == from ? to : place == to ? from : place;
            if (place < 0 || !p.at[place].uid || !p.role[i]) continue;
            const int line = std::max(0, p.role[i] - 2); // the goalkeeper defends
            sum[line] += rated(place, p.role[i]), count[line]++;
        }
        for (int i = 0; i < 3; i++) out[i] = count[i] ? int(std::lround(sum[i] / float(count[i]))) : 0;
    };
    strengths(v.strength, -1, -1);
    const bool over = v.carried >= 0 && team::can_swap(p, v.carried, p.place);
    strengths(v.strength_after, over ? v.carried : -1, over ? p.place : -1);
    if (v.mode == TeamMode::Lineups) { // p is the team tried on: before it, the real one
        std::copy(std::begin(kept.at), std::end(kept.at), p.at), position.fill(-1);
        strengths(v.strength, -1, -1);
        try_on(p), position.fill(-1);
    }
    if (p.moved) v.swapped[0] = p.swapped[0], v.swapped[1] = p.swapped[1], v.fresh = float(p.moved) / team::kSwapFrames;
    for (int i = team::kTeamSize; i < team::kPlaces; i++) v.reserve += p.at[i].uid != 0;
    v.found = p.shown, v.scroll = p.scroll, v.rows = team::rows(p);

    const Shirt worn = shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture, so that scrolling never waits
    const auto show = [&](int place, TeamPlayer &out) {
        const team::Player &who = p.at[place];
        const uint32_t entry = entry_by_uid(who.uid);
        std::optional<Person> about = person(memory, entry);
        if (!about) return;
        out.uid = who.uid;
        out.name = nickname(memory, entry);
        out.position = about->position;
        out.element = about->element;
        out.level = who.stats[0];
        out.number = who.number;
        out.captain = who.captain != 0;
        out.walking = who.walking != 0;
        out.key = (who.flags & team::kStory) != 0;
        out.locked = !team::can_leave(p, place);
        out.refuses = v.carried >= 0 && place != v.carried && !team::can_swap(p, v.carried, place);
        gain(place, out);
        if (!team::in_team(place) && p.sort >= kTeamByFp)
            out.value = p.sort == kTeamByFp ? about->fp_max : p.sort == kTeamByTp ? about->tp_max : who.stats[1 + p.sort - kTeamByStat];
        // The goalkeeper's shirt is that of who keeps the goal here: the game changes it as its screen closes.
        if (team::in_team(place)) about->keeps_goal = who.spot == 1;
        Portrait face;
        unpacked += portrait(memory, *about, worn, unpacked < 3, face);
        out.picture_id = face.id;
        out.picture = std::move(face.picture);
    };
    show(p.place, v.chosen);
    for (int i = 0; i < kTeamPlayers; i++) {
        show(i, v.team[i]);
        if (!v.team[i].uid) v.team[i].refuses = v.carried >= 0 && !team::can_swap(p, v.carried, i);
    }
    for (int i = 0; i < kTeamPlayers && v.mode == TeamMode::Lineups; i++) {
        const int place = slots[size_t(i)];
        if (place < 0 || !v.team[place].uid) continue;
        const uint16_t uid = p.at[place].uid;
        v.team[place].arriving =
            i < kTeamEleven ? lineup[size_t(i)] != uid : std::find(lineup.begin() + kTeamEleven, lineup.end(), uid) == lineup.end();
    }
    for (int i = 0; i < kTeamShown; i++) {
        const int at = p.scroll * kTeamColumns + i;
        if (at >= p.shown) break;
        v.shown_place[i] = p.order[at];
        show(p.order[at], v.shown[i]);
    }
    if (v.carried >= 0) v.carried_name = nickname(memory, entry_by_uid(p.at[p.carried].uid));
    const team::Player &who = team::chosen(p);
    if (!who.uid) return;
    for (int i = 0; i < 7; i++) v.stats[i] = who.stats[i + 1];
    read_sheet(entry_by_uid(who.uid), v);
    if (v.carried < 0 || v.carried == p.place) return;
    const team::Player &other = p.at[v.carried];
    v.compared = true;
    for (int i = 0; i < 7; i++) v.other[i] = other.stats[i + 1];
    show(v.carried, v.carried_player);
    TeamView sheet;
    read_sheet(entry_by_uid(other.uid), sheet);
    v.other_fp = sheet.fp_max, v.other_tp = sheet.tp_max;
    v.other_techniques = std::move(sheet.techniques);
}

// --- The hooks ---------------------------------------------------------------------------------------------------

std::mutex lock;
TeamView view;
bool view_open = false;
int view_frame = 0;
std::atomic<bool> loaded{false}; // another state of the game was
std::deque<int> areas; // the mouse's and the keyboard's, for the page's next frames

void publish(bool open, TeamView &now) {
    std::lock_guard lk(lock);
    view_open = open;
    view_frame = frontend::game_frame_count();
    if (open) std::swap(view, now);
    else areas.clear();
}

int next_area() {
    std::lock_guard lk(lock);
    if (areas.empty()) return -1;
    const int area = areas.front();
    areas.pop_front();
    return area;
}

bool screen_asks(uint32_t screen) { return screen && memory.readable(screen, kSize) && memory.u32(screen) == kClass && !memory.u8(kOtherUse); }

// Once a frame of the game, before its screen's: the page's own.
void on_frame(Ctx *ctx, uint32_t screen, bool opening) {
    static TeamView now; // its room is kept from one picture to the next
    if (opening) { // on, or not, for as long as it is open
        g_page = {};
        g_page.screen = on.load(std::memory_order_relaxed) && screen_asks(screen) ? screen : 0;
        g_page.back = g_page.screen && memory.u8(kComingBack); // the opening sets it, for the screens after
        std::lock_guard lk(lock);
        areas.clear();
    } else if (g_page.screen != screen) { // a savestate or a rewind has brought it, or the page has just been asked for
        g_page = {};
        if (on.load(std::memory_order_relaxed) && screen_asks(screen)) g_page.screen = screen;
    }
    const bool reload = loaded.exchange(false, std::memory_order_acq_rel);
    if (reload) g_shown = {};
    if (!g_page.screen) return;
    const uint32_t state = memory.u32(screen + kState);
    if (state == kReady && memory.u32(screen + kSubState)) { // in one of the game's own menus: it ends there first
        g_page = {};
        publish(false, now);
        return;
    }
    if (state != kReady) { // opening, or closed: black, as before and after
        g_page.open = false;
        now = {};
        now.dark = 1;
        publish(true, now);
        return;
    }
    g_entries.clear();
    for (const auto &[uid, entry] : entries(memory)) g_entries.emplace(uid, entry);
    team::Page &p = g_page.page;
    if (memory.u8(screen + kInSort) || memory.u32(screen + kSorted)) call_game(ctx, code::kSortList, {screen, 0, 0});
    if (!g_page.open || reload || !same_places(screen, p)) {
        const int16_t frames = g_page.open ? p.frames : int16_t(0); // not dark again
        open_page(screen, p);
        p.frames = frames;
        g_page.open = true;
    }
    step({ctx}, screen, p, {uint16_t(std::exchange(g_page.pressed, 0)), memory.u16(kRepeated), next_area()});
    if (memory.u32(screen + kState) == kReady) {
        describe(p, now);
    } else {
        now = {};
        now.dark = 1;
    }
    publish(true, now);
}

bool on_call(Ctx *ctx, uint32_t address, RecompFn) {
    const uint32_t screen = ctx->r[0];
    switch (address) {
        case kOpening: on_frame(ctx, screen, true); return false;
        case kFrame: on_frame(ctx, screen, false); return false;
        case kClosing: {
            static TeamView none;
            if (g_page.screen == screen) publish(false, none);
            g_page = {};
            if (!g_shown.uid) forget_portraits(); // not for one of the player's screens, which comes back here
            return false;
        }
        case kKeys:
            if (g_page.screen != screen) return false;
            g_page.pressed |= ctx->r[1];
            if (ctx->r[1] & kStart) g_page.pressed |= team::kSelect; // this game reads SELECT as START
            return true;
        default: return g_page.screen == screen; // the stylus
    }
}

} // namespace

void install() {
    if (const char *asked = std::getenv("NTR_NATIVE_SCREENS")) usable = std::strcmp(asked, "0") != 0;
    if (usable) kernel::add_call_hook({kOpening, kFrame, kClosing, kKeys, kTouch}, on_call);
}

void set_on(bool value) { on.store(value, std::memory_order_relaxed); }

bool shown(TeamView &out) {
    std::lock_guard lk(lock);
    if (!view_open || frontend::game_frame_count() - view_frame > 8) return false;
    out = view;
    return true;
}

void press(int area) {
    std::lock_guard lk(lock);
    if (areas.size() < 64) areas.push_back(area);
}

void forget() {
    loaded.store(true, std::memory_order_release);
    std::lock_guard lk(lock);
    areas.clear();
}

} // namespace game::team_page
