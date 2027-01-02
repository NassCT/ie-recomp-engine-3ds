// The page of the knock-out tournaments (cup_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "cup_page.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "cartridge_files.h"
#include "emblem.h"
#include "native_page.h"
#include "roster.h"
#include "team_rules.h"

namespace game::cup_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kCup = {
    .cls = 0x00F41188u,
    .opening = kModule + 0x252D3Cu,
    .frame = kModule + 0x25338Cu,
    .closing = kModule + 0x253680u,
    .keys = kModule + 0x252C84u,
    .touch = kModule + 0x253B20u,
    .size = 0xB90,
    .ready = 5, // it waits; 6 and 7: it leaves
    .state = 0x160,
    .state_size = 1,
    .plain = ~0u,
    .passing = 1u << 4, // it puts up what comes next
    .live = true,
};
constexpr uint8_t kWaits = 5;

// What it does while it waits.
constexpr uint32_t kDoes = 0x161;
enum Does : uint8_t {
    kMenu = 0,
    kTable = 4, // before the first match
    kSecond = 6, kLast = 8, // before the two others
    kCupWon = 10, kPrizes = 12, // from one to the other by itself
    kSlots = 13,
    kStored = 14,
    kAsking = 15,
};

// What it asks or says then, its answers (1: yes) and the game's words for it.
constexpr uint32_t kAsk = 0x2F4;
enum Ask : uint8_t { kFirstMatch = 1, kFirstOver, kSecondMatch, kSecondOver, kLastMatch, kLost, kGiveUp, kSave, kLeaveUnsaved, kWriteOver, kSure = 12 };
constexpr uint16_t kAskWords = 773; // + what it asks
constexpr uint32_t answer_to(uint8_t ask) {
    switch (ask) {
        case kGiveUp: return 0x2D4;
        case kSave: return 0x2D8;
        case kLeaveUnsaved: return 0x2DC;
        case kWriteOver: return 0x2E4;
        case kSure: return 0x2F0;
        default: return 0;
    }
}

// Of the screen.
constexpr uint32_t kUse = 0x08, kSaves = 0x10; // -> what opened it; -> the saved ones
constexpr uint32_t kMenuLine = 0x2D0, kSlot = 0x2E0;
constexpr uint32_t kTeamIds = 0x30C, kLevels = 0x31C, kNames = 0x33C, kNameSize = 32; // of the eight teams
constexpr uint32_t kFirstWon = 0x43C, kSecondWon = 0x45C; // a word a team
constexpr uint32_t kName = 0x494, kCupName = 25, kRound = 0x4D0;
constexpr uint32_t kPrize = 0x4EC, kPrizeSize = 12, kAmount = 4, kWhat = 6, kGiven = 0x510; // a word a prize
constexpr uint32_t kPointsGiven = 0x52C; // not 0: experience was won, its screen comes next
constexpr uint32_t kRead = 0x534, kReadSize = 396, kReadName = 0x170; // the saved ones, once read
constexpr uint32_t kSaveSize = 28;
constexpr uint32_t kNew = 0x08B1E06Au; // not 0: a new tournament, which can be saved; 0: one of the saved ones

constexpr uint16_t kMenuNotes = 845, kPoints = 784; // + what is given: experience, motivation, friendship
constexpr uint8_t kSendOne = 27, kKeepOne = 29; // of kUse: a tournament to go with a team, or one received

// A saved one, as the game checks it.
bool is_saved(const uint8_t *s) {
    bool good = s[0] >> 3 >= 1 && s[0] >> 3 <= 16 && (s[0] >> 1 & 3) < 3;
    for (int i = 1; i <= 10; i++) good = good && s[i] < 16;
    return good;
}

class CupScreen final : public PageScreen<CupView> {
public:
    CupScreen() : PageScreen(kCup) {}

private:
    uint32_t at(uint32_t field) const { return memory.u32(from_ + field); }
    uint8_t byte(uint32_t field) const { return memory.u8(from_ + field); }
    void put(uint32_t field, uint32_t value) const { std::memcpy(mem::ptr(from_ + field), &value, sizeof value); }
    bool saved(int slot) const {
        const uint32_t all = at(kSaves);
        return memory.readable(all, kSaveSize * kCupSlots) && is_saved(mem::ptr(all + kSaveSize * uint32_t(slot)));
    }
    int slot() const { return int(std::min<uint32_t>(at(kSlot), kCupSlots - 1)); }

    // With another console, or for it: the game's own.
    bool wanted(uint32_t screen) const override {
        const uint32_t use = memory.u32(screen + kUse);
        const uint8_t what = memory.readable(use, 12) ? memory.u8(use + 8) : 0;
        return what != kSendOne && what != kKeepOne;
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &) override {
        from_ = screen;
        if (news != News::None) {
            want_ = -1, said_ = 0;
            for (int i = 0; i < 2; i++) notes_[i] = text(game, uint16_t(kMenuNotes + i));
            for (int i = 0; i < 3; i++) points_[i] = text(game, uint16_t(kPoints + 1 + i));
        }
        const uint8_t does = byte(kDoes), ask = does == kAsking ? byte(kAsk) : does == kTable ? uint8_t(kFirstMatch) : uint8_t(0);
        if (ask != said_) words_ = ask ? text(game, uint16_t(ask == kSure ? 784 : kAskWords + ask)) : std::string(), said_ = ask;
    }

    bool waits() const { return byte(kCup.state) == kWaits && !moving(); }

    uint32_t gives(uint32_t, const Input &in) override {
        if (!waits()) return 0;
        const bool ok = in.area == kCupOk || in.pressed & team::kA, back = in.area == kCupBack || in.pressed & team::kB;
        const uint8_t does = byte(kDoes);
        if (does != kAsking && does != kTable) play_ = false;
        switch (does) {
            case kMenu: { // two cards side by side on the page, two lines for the game
                const int card = int(at(kMenuLine) != 0);
                if (const uint32_t key = line_keys(in, card, 2, true)) return key;
                return !card && in.repeated & team::kRight ? team::kDown : card && in.repeated & team::kLeft ? team::kUp : 0;
            }
            case kTable: // its question only asks again
                if (ok) play_ = true;
                return ok ? team::kA : back ? team::kB : 0;
            case kSecond: case kLast: return team::kA; // to the next match
            case kPrizes: // with nothing to come next, the game takes B only
                return !ok && !back ? 0 : memory.u8(kNew) || at(kPointsGiven) ? team::kA : team::kB;
            case kSlots: return line_keys(in, slot(), kCupSlots, false);
            case kAsking: break;
            default: return 0;
        }
        const uint8_t ask = byte(kAsk);
        if (const uint32_t answer = answer_to(ask)) {
            if (in.area == kCupYes || in.area == kCupNo || back) return put(answer, in.area == kCupYes), uint32_t(team::kA);
            if (ok) return team::kA;
            return in.repeated & team::kLeft ? team::kLeft : in.repeated & team::kRight ? team::kRight : 0;
        }
        if (ask == kFirstOver || ask == kSecondOver || ask == kLost) return ok || back ? team::kA : 0;
        if (ok || std::exchange(play_, false)) return team::kA;
        return back ? team::kB : 0;
    }

    // A click on a line goes to it; in the menu it opens it too.
    uint32_t line_keys(const Input &in, int now, int lines, bool opens) {
        if (in.area >= kCupLine && in.area < kCupLine + lines) {
            if (in.area - kCupLine == now) return want_ = -1, uint32_t(team::kA);
            want_ = in.area - kCupLine;
        } else if (in.area >= 0 || in.pressed) {
            want_ = -1;
        }
        if (want_ >= 0) {
            if (want_ != now) return want_ > now ? team::kDown : team::kUp;
            want_ = -1;
            return opens ? team::kA : 0;
        }
        if (in.area == kCupOk || in.pressed & team::kA) return team::kA;
        if (in.area == kCupBack || in.pressed & team::kB) return team::kB;
        return in.repeated & team::kUp ? team::kUp : in.repeated & team::kDown ? team::kDown : 0;
    }

    void describe(CupView &v) override {
        const uint8_t state = byte(kCup.state), does = byte(kDoes), ask = does == kAsking ? byte(kAsk) : uint8_t(0);
        // While it reads the teams, and once it leaves, what was there stays.
        const bool between = state > kWaits || (does > kMenu && does < kTable) || does == kStored || does > kAsking;
        if (between && last_.ready) {
            v = last_;
            v.free = false, v.dark = 1 - light();
            return;
        }
        v = {};
        v.ready = true;
        v.dark = 1 - light();
        v.free = waits();
        const bool over_slots = does == kSlots || ask == kWriteOver || ask == kSure || (ask == kLeaveUnsaved && last_.step == CupStep::Saved);
        v.step = does == kMenu ? CupStep::Menu : over_slots ? CupStep::Saved : CupStep::Table;
        v.saving = memory.u8(kNew) != 0;
        if (v.step == CupStep::Menu) {
            v.line = at(kMenuLine) != 0;
            for (int i = 0; i < 2; i++) v.notes[i] = notes_[i];
            last_ = v;
            return;
        }
        if (v.step == CupStep::Saved) {
            v.line = slot();
            for (int i = 0; i < kCupSlots; i++) {
                v.used[i] = saved(i);
                if (v.used[i]) v.saved[i] = letters(memory, from_ + kRead + kReadSize * uint32_t(i) + kReadName, kCupName);
            }
        }
        v.known = v.step == CupStep::Table || v.saving || v.used[v.line];
        if (v.known) describe_teams(v, does, ask);
        if (ask && ask != kFirstMatch && ask != kSecondMatch && ask != kLastMatch) {
            v.question = words_;
            v.asks = answer_to(ask) != 0, v.yes = v.asks && at(answer_to(ask)) != 0;
        }
        last_ = v;
    }

    void describe_teams(CupView &v, uint8_t does, uint8_t ask) {
        v.name = letters(memory, from_ + kName, kCupName);
        while (!v.name.empty() && v.name.back() == ' ') v.name.pop_back();
        const bool table = v.step == CupStep::Table;
        v.won = table && (does == kCupWon || does == kCupWon + 1 || does == kPrizes || ask == kSave || ask == kLeaveUnsaved);
        const auto first = [&](int i) { return table && at(kFirstWon + 4 * uint32_t(i)) != 0; };
        const auto second = [&](int i) { return table && at(kSecondWon + 4 * uint32_t(i)) != 0; };
        int drawn = 0;
        for (int i = 0; i < kCupTeams; i++) {
            CupTeam &t = v.teams[i];
            t.name = letters(memory, from_ + kNames + kNameSize * uint32_t(i), kNameSize);
            t.level = byte(kLevels + uint32_t(i));
            t.wins = second(i) ? 2 : first(i) ? 1 : 0;
            const int half = i / 4 * 4;
            const bool beaten = first(i ^ 1), other = second(half) || second(half + 1) || second(half + 2) || second(half + 3);
            t.out = (!first(i) && beaten) || (!second(i) && other) || (v.won && i) || (!i && ask == kLost);
            if (v.won && !i) t.wins = kCupRounds;
            const uint16_t id = memory.u16(from_ + kTeamIds + 2 * uint32_t(i));
            Drawn &d = emblems_[i];
            if ((!d.read || d.id != id) && drawn < 4) { // it takes time
                d = {true, id, team_emblem(emblem_of(id, i == 0))};
                drawn++;
            }
            if (d.id == id) t.emblem = d.emblem;
        }
        if (!table) return;
        if (does == kTable || ask == kFirstMatch || ask == kSecondMatch || ask == kLastMatch || ask == kGiveUp) {
            const uint32_t round = at(kRound);
            if (ask != kGiveUp) v.words = words_;
            if (round == 0) v.next = 1;
            else if (round == 1) v.next = first(2) ? 2 : 3;
            else
                for (int i = 4; i < kCupTeams; i++)
                    if (second(i)) v.next = i;
        }
        if (!v.won) return;
        for (uint32_t i = 0; i < uint32_t(kCupPrizes); i++) {
            if (!at(kGiven + 4 * i)) continue;
            const uint32_t p = from_ + kPrize + kPrizeSize * i;
            const uint8_t what = memory.u8(p + kWhat);
            if (!what) v.prizes[i] = item_name(memory.u16(p));
            else if (what <= 3) v.prizes[i] = points_[what - 1] + "  +" + std::to_string(memory.u16(p + kAmount));
        }
    }

    // Ours is the emblem's own number; the others' is in their record, when it is not that of the record.
    static int emblem_of(uint16_t id, bool ours) {
        if (ours) return id;
        constexpr size_t kEmblem = 42;
        const std::vector<uint8_t> record = packed_entry(translated_file("logic/team.pkh"), translated_file("logic/team.pkb"), id);
        const int own = record.size() >= kEmblem + 2 ? record[kEmblem] | record[kEmblem + 1] << 8 : 0;
        return own ? own : id;
    }

    void loaded() override { last_ = {}, play_ = false; }

    void closed() override {
        loaded();
        for (Drawn &d : emblems_) d = {};
    }

    struct Drawn {
        bool read = false;
        uint16_t id = 0;
        Emblem emblem;
    };
    uint32_t from_ = 0;
    int want_ = -1; // the line clicked, on its way
    bool play_ = false; // the match was asked for before the game's question
    uint8_t said_ = 0;
    std::string words_, notes_[2], points_[3];
    Drawn emblems_[kCupTeams];
    CupView last_;
} screen;

} // namespace

void install() { screen.install(); }
bool shown(CupView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::cup_page
