// The pages of the transfers (transfer_page.h).
//
// What the game's screens do was read in their code and checked on them: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "transfer_page.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "cartridge_files.h"
#include "emblem.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "team_page.h"
#include "team_rules.h"

namespace game::transfer_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kSearch = { // which team
    .cls = 0x00F415ECu,
    .opening = kModule + 0x26C4D4u,
    .frame = kModule + 0x26C6D8u,
    .closing = kModule + 0x26CB68u,
    .keys = kModule + 0x26C064u,
    .touch = kModule + 0x26CC7Cu,
    .size = 0x1310,
    .ready = 4,
    .state = 0xFD8,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};
constexpr Screen::Where kResult = { // which of its players
    .cls = 0x00F41574u,
    .opening = kModule + 0x2693F4u,
    .frame = kModule + 0x269578u,
    .closing = kModule + 0x269CF0u,
    .keys = kModule + 0x268D00u,
    .touch = kModule + 0x269F58u,
    .size = 0x3C0,
    .ready = 6,
    .state = 0x14,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};

// Of the first screen. Its state: 4 as a menu opens, 5 while it waits, then it leaves.
constexpr uint32_t kSearchWaits = 5, kPage = 8, kTeams = 0x6C, kTeamStep = 60, kTeamNumber = 52, kTeamOpen = 58; // the name first
constexpr uint32_t kTeamCount = 0xFA0, kRow = 0xFA4, kSliding = 0xFC0, kSearchDoes = 0xFD9, kSearchNo = 0x129C;
constexpr int kMostTeams = 18;

// Of the second. Its state: 6 as a menu opens, 7 while it waits; 8 and 9 it looks again in the same team, 10 it leaves.
constexpr uint32_t kResultWaits = 7, kResultDoes = 0x15, kCount = 0xAC, kList = 0xB4, kListStep = 8, kListPrice = 4;
constexpr uint32_t kAsked = 0xDC, kLine = 0xE4, kMenuLine = 0x1A4, kPayNo = 0x324, kPrices = 0x388, kRepeating = 0x38C, kTurning = 0x3B8;

constexpr uint32_t kSave = 0x08B40A60u, kFriendship = kSave + 0x4D4, kTeam = kSave + 0x620; // the team that was chosen

// What the game says: its box of text, which these screens have under their lists.
constexpr uint32_t kSaid = 0x08B317C8u, kSaidMost = 256, kSaying = 0x08B2E2C0u + 0x370D; // 1 to 3 as it writes
constexpr uint32_t kBox = 0x08B1E2C0u; // -> the pictures that still move, which the menus wait for

bool moving() {
    const uint32_t box = memory.u32(kBox);
    return memory.u8(kFading) || memory.u8(kFading + 8) || (box && (memory.u32(box + 0x404) || memory.u32(box + 0x40C) || memory.u32(box + 0x414) || memory.u32(box + 0x41C)));
}

// What both have: the mouse chooses a line, which the game's menu goes to with the arrows, and what the game says.
class TransferScreen : public PageScreen<TransferView> {
protected:
    using PageScreen::PageScreen;

    virtual TransferStep step() const = 0;
    virtual bool waits() const = 0;
    virtual int lines_most() const = 0; // the lines a click can be on: other areas are other pages' shortcuts
    virtual int line() const = 0; // the chosen one of the menu that is open
    virtual uint32_t toward(int line) const = 0; // the arrow that goes nearer

    static int answer(bool no) { return no; } // "Yes" is the first of the two

    void frame(const Game &, uint32_t screen, News news, const Input &) override {
        from_ = screen;
        if (news != News::None) want_ = -1, said_ = false, began_ = true, frames_ = 0;
        if (const TransferStep now = step(); now != step_ || began_) step_ = now, said_ = began_, frames_ = 0, began_ = false;
        // The words of the step before stay in the box until the game writes the new ones.
        const uint8_t saying = memory.u8(kSaying);
        said_ = said_ || (saying >= 1 && saying <= 3) || ++frames_ > 40;
    }

    uint32_t gives(uint32_t, const Input &in) override {
        free_ = waits() && !moving();
        if (!free_) return 0;
        if (in.area >= 0) {
            want_ = -1, waited_ = 0;
            const bool asks = step() == TransferStep::TeamSure || step() == TransferStep::Invite || step() == TransferStep::Pay, lines = step() == TransferStep::Teams || step() == TransferStep::Players;
            if (in.area == kTransferOk) return team::kA;
            if (in.area == kTransferBack) return team::kB;
            if (asks && (in.area == kTransferYes || in.area == kTransferNo)) want_ = in.area == kTransferNo, then_ = true;
            if (step() == TransferStep::Again && in.area >= kTransferChoice && in.area < kTransferLine) want_ = in.area - kTransferChoice, then_ = true;
            if (lines && in.area >= kTransferLine && in.area < kTransferLine + lines_most()) want_ = in.area - kTransferLine, then_ = want_ == line();
            wanted_ = step();
        } else if (want_ < 0) {
            for (const uint32_t one : {uint32_t(team::kA), uint32_t(team::kB), uint32_t(team::kUp), uint32_t(team::kDown), uint32_t(team::kLeft), uint32_t(team::kRight)})
                if (in.pressed & one) return one;
            for (const uint32_t one : {uint32_t(team::kL), uint32_t(team::kR)}) // the teams' pages
                if (in.pressed & one && step() == TransferStep::Teams) return one;
            return 0;
        }
        if (want_ < 0) return 0;
        constexpr int kLongest = 90; // frames: the menu went elsewhere
        if (++waited_ > kLongest || step() != wanted_) return want_ = -1, 0;
        if (want_ != line()) return toward(want_);
        want_ = -1;
        return then_ ? uint32_t(team::kA) : 0;
    }

    void begin(TransferView &v) const {
        v = {};
        v.ready = true;
        v.dark = 1 - light();
        v.step = step_, v.free = free_;
        if (said_) v.words = letters(memory, kSaid, kSaidMost);
        v.friendship = int(memory.u32(kFriendship));
    }

    uint32_t from_ = 0;
    bool free_ = false;

private:
    int want_ = -1, waited_ = 0; // the line clicked, on its way
    TransferStep wanted_ = TransferStep::Teams, step_ = TransferStep::Teams;
    bool then_ = false, said_ = false, began_ = false;
    int frames_ = 0;
};

class SearchScreen final : public TransferScreen {
public:
    SearchScreen() : TransferScreen(kSearch) {}

private:
    uint32_t state() const { return memory.u8(from_ + kSearch.state); }
    TransferStep step() const override {
        return state() > kSearchWaits ? TransferStep::Said : memory.u8(from_ + kSearchDoes) ? TransferStep::TeamSure : TransferStep::Teams;
    }
    bool waits() const override { return state() == kSearchWaits && !memory.u32(from_ + kSliding); }
    int lines_most() const override { return int(teams_.size()); }
    int chosen() const { return int(memory.u32(from_ + kPage)) * kTransferRows + int(memory.u32(from_ + kRow)); }
    int line() const override { return step() == TransferStep::TeamSure ? int(memory.u32(from_ + kSearchNo) != 0) : chosen(); }
    uint32_t toward(int line) const override {
        if (step() == TransferStep::TeamSure) return team::kRight;
        const int column = line / kTransferRows, now = int(memory.u32(from_ + kPage));
        if (column != now) return column > now ? team::kRight : team::kLeft;
        return line % kTransferRows > int(memory.u32(from_ + kRow)) ? team::kDown : team::kUp;
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        TransferScreen::frame(game, screen, news, in);
        if (news == News::None) return;
        teams_.clear();
        const int count = std::clamp(int(memory.u32(screen + kTeamCount)), 0, kMostTeams);
        for (int i = 0; i < count; i++) {
            const uint32_t at = screen + kTeams + uint32_t(i) * kTeamStep;
            teams_.push_back({letters(memory, at, kTeamNumber), team_emblem(int(memory.u8(at + kTeamNumber))), memory.u8(at + kTeamOpen) == 1});
        }
    }
    void describe(TransferView &v) override {
        begin(v);
        v.teams = teams_;
        v.line = chosen();
        v.yes = !memory.u32(from_ + kSearchNo);
    }
    void closed() override { teams_.clear(); }

    std::vector<TransferTeam> teams_;
} search;

class ResultScreen final : public TransferScreen {
public:
    ResultScreen() : TransferScreen(kResult) {}

private:
    uint32_t state() const { return memory.u8(from_ + kResult.state); }
    TransferStep step() const override {
        constexpr TransferStep kDoes[] = {TransferStep::Players, TransferStep::Invite, TransferStep::Again, TransferStep::Pay};
        return state() > kResultWaits ? TransferStep::Said : kDoes[memory.u8(from_ + kResultDoes) & 3];
    }
    bool waits() const override { return state() == kResultWaits && !memory.u8(from_ + kTurning) && int(memory.u32(from_ + kRepeating)) <= 0; }
    int count() const { return std::clamp(int(memory.u32(from_ + kCount)), 0, kMost); }
    int lines_most() const override { return count() + 2; } // another search, leave
    int line() const override {
        switch (step()) {
            case TransferStep::Players: return int(memory.u32(from_ + kLine));
            case TransferStep::Pay: return int(memory.u32(from_ + kPayNo) != 0);
            default: return int(memory.u32(from_ + kMenuLine));
        }
    }
    uint32_t toward(int to) const override { return step() == TransferStep::Pay ? team::kRight : to > line() ? team::kDown : team::kUp; }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        TransferScreen::frame(game, screen, news, in);
        if (news != News::None) {
            const int number = memory.u8(kTeam);
            from_team_ = {file_text(packed_entry(translated_file("logic/team.pkh"), translated_file("logic/team.pkb"), uint32_t(number)), 0, 32), team_emblem(number), true};
            who_ = 0, cost_ = 0;
        }
        if (step() == TransferStep::Said) return; // the one who comes is no longer in the list
        const int at = int(memory.u32(screen + kLine));
        who_ = 0;
        if (at < 0 || at >= count()) return;
        const uint32_t entry = screen + kList + uint32_t(at) * kListStep, prices = memory.u32(screen + kPrices), price = memory.u8(entry + kListPrice);
        who_ = memory.u16(entry);
        cost_ = prices && price && memory.readable(prices, price * 4) ? int(memory.u16(prices + price * 4 - 2)) : 0;
    }

    bool read(uint32_t uid, bool draw, TeamPlayer &out) const { // true: their face was drawn, which takes time
        const std::optional<Person> who = person(memory, entry_of(memory, uid));
        if (!who) return false;
        out.uid = who->uid, out.name = nickname(memory, who->entry);
        out.position = who->position, out.element = who->element, out.level = who->level;
        Portrait face;
        const bool drawn = portrait(memory, *who, shirt(memory), draw, face);
        out.picture_id = face.id, out.picture = std::move(face.picture);
        return drawn;
    }

    void describe(TransferView &v) override {
        begin(v);
        v.players = true;
        v.from = from_team_;
        v.line = int(memory.u32(from_ + kLine));
        v.choice = v.step == TransferStep::Again ? int(memory.u32(from_ + kMenuLine)) : 0;
        v.yes = v.step == TransferStep::Pay ? !memory.u32(from_ + kPayNo) : !memory.u32(from_ + kMenuLine);
        v.cost = cost_;
        int drawn = 0;
        for (int i = 0; i < count(); i++) {
            TeamPlayer &out = v.list.emplace_back();
            drawn += read(memory.u16(from_ + kList + uint32_t(i) * kListStep), drawn < 3 || i == v.line, out);
        }
        const uint32_t entry = who_ ? entry_of(memory, who_) : 0;
        if (!entry) return;
        constexpr uint32_t kStats = 0x74;
        team_page::read_sheet(entry, v.sheet);
        for (uint32_t i = 0; i < 7; i++) v.sheet.stats[i] = memory.u8(entry + kStats + i);
        read(who_, true, v.sheet.chosen);
        v.known = true;
    }
    void closed() override { forget_portraits(); }

    static constexpr int kMost = std::min<int>(kTransferPlayers, (kAsked - kList) / kListStep);
    TransferTeam from_team_;
    uint32_t who_ = 0;
    int cost_ = 0;
} result;

} // namespace

void install() { search.install(), result.install(); }
bool shown(TransferView &out) { return search.shown(out) || result.shown(out); }
void press(int area) { search.press(area), result.press(area); } // the closed one forgets it as it opens

} // namespace game::transfer_page
