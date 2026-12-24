// The page of the players index (index_page.h). Its rules are index_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "index_page.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "cartridge_files.h"
#include "index_rules.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"

namespace game::index_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kIndex = {
    .cls = 0x00F3DD0Cu,
    .opening = kModule + 0xB75D0u,
    .frame = kModule + 0xB7B1Cu,
    .closing = kModule + 0xB7DFCu,
    .keys = kModule + 0xB7548u,
    .touch = kModule + 0xB8198u,
    .size = 0x1CD0,
    .ready = 5,
    .state = 0x1C88,
    .plain = ~0u,
};

// Of the screen: the list it shows, the first of all; and of that one what it was asked to do.
constexpr uint32_t kList = 0x1C54, kFirstList = 0x1568, kDone = 0xB4, kDoneLeave = 2;

namespace code {
constexpr uint32_t kFadeOut = kModule + 0x18BE34u; // (which of the two screens, frames)
constexpr uint32_t kNotNew = kModule + 0xAF7BCu;   // (the marks, uid)
} // namespace code

// Of the save, a bit for each line of unitbase.dat: who was met by the club, in a match against their team, who joined,
// who is new; and a bit for each team played against.
constexpr uint32_t kSave = 0x08B40A60u;
constexpr uint32_t kMetByClub = kSave + 0xA46, kMetInTeam = kSave + 0x624, kJoined = kSave + 0x76C, kNew = kSave + 0x8B4;
constexpr uint32_t kTeamsMet = kSave + 0x4F8, kMostTeams = 64;

bool marked(uint32_t bits, uint32_t number) { return memory.u8(bits + number / 8) >> (number % 8) & 1; }

// The lines of the cartridge's files.
constexpr size_t kUnitLine = 104, kProfile = 256, kPlayerLine = 44, kTeamLine = 40, kPlaceLine = 44, kRosterPlaces = 32; // the last four of a roster are not of the team
constexpr int kClub = 1, kUnlisted = 0x449, kElsewhere = 98; // the place of who is found at none

struct Way { // how a player joins the club
    uint8_t number = 0, flags = 0, place = 0;
};
struct Team {
    std::string name;
    uint32_t id = 0;
    uint16_t shirt = 0;
};
struct Place {
    std::string name;
    uint8_t id = 0;
};
constexpr const char *kLetters[] = {"A", "D", "G", "J", "M", "P", "T", "W"}; // where the game's tabs start

struct Cartridge {
    index::Book book;
    std::vector<Way> ways; // of each player of the book
    std::vector<Team> teams;
    std::vector<Place> places;
};

int letter_of(const std::string &name) { // of a name made plain; another sign than a letter: with the first ones
    const char c = name.empty() ? 'a' : name[0];
    static constexpr char kLast[] = {'c', 'f', 'i', 'l', 'o', 's', 'v', 'z'};
    return c < 'a' || c > 'z' ? 0 : int(std::lower_bound(std::begin(kLast), std::end(kLast), c) - std::begin(kLast));
}

const Cartridge &cartridge() {
    static const Cartridge made = [] {
        Cartridge c;
        const std::vector<uint8_t> &units = translated_file("logic/unitbase.dat"), &players = translated_file("logic/usearch.dat");
        const std::vector<uint8_t> &areas = translated_file("logic/BinderData_AREA.dat"), &played = translated_file("logic/BinderData_O.dat");
        std::unordered_map<uint16_t, uint16_t> number; // of a uid, their line of unitbase.dat
        for (size_t i = 1; (i + 1) * kUnitLine <= units.size(); i++) number.try_emplace(le16(&units[i * kUnitLine + 0x4E]), uint16_t(i));
        for (size_t at = 0; at + kPlaceLine <= areas.size(); at += kPlaceLine)
            if (const uint16_t id = le16(&areas[at + 2])) c.places.push_back({file_text(areas, at + 4, 32), uint8_t(id)});

        struct Listed {
            uint16_t uid, unit;
            uint8_t team;
            Way way;
        };
        std::vector<Listed> listed;
        for (size_t at = 0; at + kPlayerLine <= players.size(); at += kPlayerLine) {
            const uint8_t *const l = &players[at];
            const uint16_t uid = le16(l + 0x24);
            const auto unit = number.find(uid);
            if (uid && unit != number.end() && l[0x2B] & 2) listed.push_back({uid, unit->second, l[0x2A], {l[0x26], l[0x2B], l[0x28]}});
        }
        const auto add = [&](const Listed &who) -> index::Entry & {
            const size_t at = who.unit * kUnitLine;
            index::Entry &e = c.book.players.emplace_back();
            c.ways.push_back(who.way);
            e.uid = who.uid, e.unit = who.unit;
            e.name = team::plain(file_text(units, at + 0x1C, 16)), e.whole = team::plain(file_text(units, at, 28));
            return e;
        };
        for (const Listed &who : listed) {
            if (who.team != kClub) continue;
            index::Entry &e = add(who);
            e.group[kIndexClub] = int16_t(letter_of(e.name));
            const uint8_t place = who.way.place ? who.way.place : uint8_t(kElsewhere);
            const auto found = std::find_if(c.places.begin(), c.places.end(), [&](const Place &p) { return p.id == place; });
            if (found != c.places.end()) e.group[kIndexPlaces] = int16_t(found - c.places.begin());
        }
        const std::vector<uint8_t> &heads = translated_file("logic/team.pkh"), &records = translated_file("logic/team.pkb");
        for (size_t at = 0; at + kTeamLine <= played.size(); at += kTeamLine) {
            const uint16_t id = le16(&played[at + 2]);
            if (!id) continue;
            const std::vector<uint8_t> record = packed_entry(heads, records, id);
            if (record.size() < 0x40 + 8 * kRosterPlaces) continue;
            for (const Listed &who : listed) {
                bool plays = false;
                for (size_t i = 0; i < kRosterPlaces; i++) plays |= le16(&record[0x40 + 8 * i]) == who.uid;
                if (plays && who.uid != kUnlisted) add(who).group[kIndexRivals] = int16_t(c.teams.size());
            }
            c.teams.push_back({file_text(played, at + 4, 32), id, le16(&record[0x26])});
        }
        c.book.groups[kIndexClub] = int(std::size(kLetters));
        c.book.groups[kIndexRivals] = int(c.teams.size());
        c.book.groups[kIndexPlaces] = int(c.places.size());
        return c;
    }();
    return made;
}

index::Facts look() {
    const Cartridge &c = cartridge();
    index::Facts f;
    f.known.reserve(c.book.players.size()), f.fresh.reserve(c.book.players.size());
    for (const index::Entry &who : c.book.players) {
        const bool rival = who.group[kIndexRivals] >= 0, joined = marked(kJoined, who.unit);
        const bool met = joined || marked(rival ? kMetInTeam : kMetByClub, who.unit);
        f.known.push_back(uint8_t(joined || (met && rival) ? 2 : met));
        f.fresh.push_back(met && marked(kNew, who.unit));
    }
    f.open[kIndexClub].assign(std::size(kLetters), 1);
    for (const Team &team : c.teams) f.open[kIndexRivals].push_back(uint8_t(team.id < kMostTeams && marked(kTeamsMet, team.id)));
    f.open[kIndexPlaces].assign(c.places.size(), 0); // where someone is known
    for (size_t i = 0; i < f.known.size(); i++)
        if (const int place = c.book.players[i].group[kIndexPlaces]; place >= 0 && f.known[i]) f.open[kIndexPlaces][size_t(place)] = 1;
    return f;
}

// What the game's sheet says of a way to join, and of the capsule machine and its coin when that is the way.
struct Said {
    std::string way, machine, coin;
};
Said say(const Game &game, const Way &way) {
    enum : uint8_t { kMachine = 8 }; // of the ways as the game counts them
    const uint8_t n = way.number;
    const uint8_t kind = way.flags & 4               ? 0
                         : way.flags & 8             ? 1
                         : n >= 0xFC                 ? uint8_t(2 + (0xFF - n))
                         : n == 0xC9                 ? 6
                         : n >= 0xBF && n <= 0xC8    ? 7
                         : n >= 0x0B && n <= 0xBE    ? uint8_t(kMachine)
                         : n == 0x0A                 ? 9
                         : n == 0xFA                 ? 11
                                                     : 10;
    Said out;
    out.way = text(game, uint16_t(kind < 2 ? 0x35F : 0x31A + kind - 2));
    constexpr uint16_t kMachines[] = {0x33C, 0x33D, 0x327, 0x33E, 0x33F, 0x32E, 0x32F, 0x330, 0x331, 0x332, 0x333, 0x334, 0x33A, 0x33B, 0x32D};
    if (const size_t machine = size_t(n - 0x0B) / 10; kind == kMachine && machine < std::size(kMachines)) {
        out.machine = text(game, kMachines[machine]);
        const int coin = (n - 0x0B) % 10;
        out.coin = text(game, uint16_t(0x340 + (coin ? (coin - 1) / 3 : 0)));
    }
    return out;
}

class IndexScreen final : public PageScreen<IndexView> {
public:
    IndexScreen() : PageScreen(kIndex) {}

private:
    bool in_plain(uint32_t screen) const override { return memory.u32(screen + kList) == screen + kFirstList; }
    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        const index::Book &book = cartridge().book;
        facts_ = look();
        if (news != News::None) {
            page_ = {};
            leaving_ = 0, left_ = false, said_of_ = -1;
            if (news == News::Opened) frames_ = 0;
            index::to_first_known(page_, book, facts_);
        }
        index::keep_in_range(page_, book, facts_);
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (leaving_ > 1) leaving_--;
            else left_ = true; // black, until the game's screen closes
        } else if (frames_ >= kFadeFrames) {
            const list::Result r = in.area >= 0 ? index::click(page_, book, facts_, in.area) : index::press(page_, book, facts_, in.pressed, in.repeated);
            sound(game, uint32_t(r.sound));
            if (r.leave) { // as its first list does
                for (const uint32_t which : {0u, 1u}) game(code::kFadeOut, {which, 8});
                const uint32_t list = screen + kFirstList;
                write16(list + kDone, memory.u16(list + kDone) | kDoneLeave);
                leaving_ = kFadeFrames;
            }
            index::keep_in_range(page_, book, facts_);
            // Not while a name is typed: whoever comes first for one letter was not looked at.
            if (const int who = index::chosen(page_, index::list_of(page_, book, facts_));
                who >= 0 && facts_.fresh[size_t(who)] && index::mode_of(page_) != IndexMode::Typing)
                game(code::kNotNew, {kNew, book.players[size_t(who)].uid});
        }
        const int who = index::chosen(page_, index::list_of(page_, book, facts_));
        if (who == said_of_) return;
        said_of_ = who;
        said_ = who >= 0 ? say(game, cartridge().ways[size_t(who)]) : Said{};
    }

    void describe(IndexView &v) override;
    void closed() override { forget_portraits(); }

    index::Page page_;
    index::Facts facts_; // before the last button: the marks it took away show once more
    Said said_; // of the player under the cursor
    int said_of_ = -1;
    int frames_ = 0, leaving_ = 0;
    bool left_ = false;
} screen;

void IndexScreen::describe(IndexView &v) {
    v = {};
    v.ready = true;
    v.dark = left_ ? 1 : darkness(frames_, leaving_);
    const Cartridge &c = cartridge();
    const index::Page &p = page_;
    const index::Facts &f = facts_;
    v.mode = index::mode_of(p), v.tab = p.tab;
    for (int i = 0; i < kIndexTabs; i++) v.tabs[i] = i == kIndexClub || index::tab_open(f, i);
    v.only_new = p.only_new;
    v.search = index::search_text(p);
    index::count(p, c.book, f, v.seen, v.all);
    v.group = p.group, v.group_scroll = p.group_scroll;
    for (size_t i = 0; i < size_t(c.book.groups[p.tab]); i++)
        v.groups.push_back({p.tab == kIndexClub ? kLetters[i] : p.tab == kIndexPlaces ? c.places[i].name : c.teams[i].name, f.open[p.tab][i] != 0, false});
    for (size_t i = 0; i < c.book.players.size(); i++)
        if (f.fresh[i] && index::listed(f, c.book.players[i], p.tab)) v.groups[size_t(c.book.players[i].group[p.tab])].fresh = true;
    const std::vector<int16_t> list = index::list_of(p, c.book, f);
    v.count = int(list.size()), v.line = p.line, v.scroll = p.scroll;

    const std::vector<uint8_t> &units = translated_file("logic/unitbase.dat");
    int unpacked = 0; // faces drawn for the first time: a few in each picture, so that scrolling never waits
    const auto show = [&](size_t number, IndexCell &out) {
        const index::Entry &who = c.book.players[number];
        out.known = IndexCell::Known(f.known[number]);
        if (!f.known[number]) return;
        out.fresh = f.fresh[number] || (p.only_new && index::was_new(p, number));
        const size_t line = who.unit * kUnitLine;
        const uint8_t *const u = &units[line];
        Person person; // the start of an entry of the roster is a line of this file
        person.uid = who.uid;
        person.head = le16(u + 0x50), person.build = u[0x52], person.neck = u[0x5C], person.girl = u[0x5A] == 2;
        out.who.uid = who.uid;
        out.who.name = file_text(units, line + 0x1C, 16);
        out.who.position = u[0x5D] >> 5, out.who.element = std::min<int>(u[0x62], 4);
        person.keeps_goal = out.who.position == 1;
        const int team = who.group[kIndexRivals];
        Portrait face;
        unpacked += portrait(memory, person, team >= 0 ? Shirt{c.teams[size_t(team)].shirt, true} : shirt(memory), unpacked < 3, face);
        out.who.picture_id = face.id;
        out.who.picture = std::move(face.picture);
    };
    if (const int who = index::chosen(p, list); who >= 0) {
        show(size_t(who), v.chosen);
        const size_t line = c.book.players[size_t(who)].unit * kUnitLine;
        if (f.known[size_t(who)]) {
            v.full_name = file_text(units, line, 28);
            v.way = said_.way, v.machine = said_.machine, v.coin = said_.coin;
            for (const Place &place : c.places)
                if (place.id == c.ways[size_t(who)].place) v.place = place.name;
        }
        if (f.known[size_t(who)] == 2) v.about = file_text(translated_file("logic/unitbase.STR"), size_t(le16(&units[line + 0x66])) * kProfile, kProfile);
    }
    for (int i = 0; i < index_columns(p.tab) * kIndexRows; i++)
        if (const size_t at = size_t(p.scroll * index_columns(p.tab) + i); at < list.size()) show(size_t(list[at]), v.shown[i]);
}

} // namespace

void install() { screen.install(); }
bool shown(IndexView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::index_page
