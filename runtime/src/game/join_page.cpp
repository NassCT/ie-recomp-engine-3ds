// The page of a new member (join_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "join_page.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "team_page.h"
#include "team_rules.h"
#include "units.h"

namespace game::join_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kJoin = {
    .cls = 0x00F3FFE4u,
    .opening = kModule + 0x1F2DFCu,
    .frame = kModule + 0x1F3090u,
    .closing = kModule + 0x1F34D8u,
    .keys = kModule + 0x1F2AFCu,
    .touch = kModule + 0x1F3B88u,
    .size = 0x3080,
    .ready = 5, // it puts up its list or a question, then waits; 7 and 8: it leaves
    .state = 0x10,
    .state_size = 4,
    .plain = ~0u,
    .live = true,
};
constexpr uint32_t kWaits = 6;

// What it does while it waits.
constexpr uint32_t kDoes = 0x14;
enum Does : uint32_t { kList, kReplace, kRefuse, kFirstWords = 5 }; // between: of an exchange with another console

// Of the screen.
constexpr uint32_t kMember = 0x84, kMemberSize = 0x38, kLevel = 0x20, kUid = 0x24, kFlags = 0x30, kInTeam = 0x35; // a member
constexpr uint32_t kMembers = 0x2E04, kNewLevel = 0x2E3C, kNew = 0x2E08, kMustJoin = 0x2E10, kPage = 0x2E74;
constexpr uint32_t kLine = 0x2F48, kYesReplace = 0x2F6C, kYesRefuse = 0x2F90; // of the page; the answers, 1: yes
constexpr uint32_t kOnNew = 0x3024; // the cursor is on the one who joins
constexpr uint32_t kBusy[] = { // not 0 while something moves, or for a moment after the cursor did
    0x2E6C, 0x3028, 0x3078, 0x2F64, 0x2F88, 0x2FAC, 0x2FD0, 0x2FF4, 0x2FFC, 0x3004, 0x300C, 0x3014, 0x301C,
};
constexpr uint32_t kStays = 0x14A0; // of a member's flags: cannot leave the club
constexpr int kMost = 100, kOnPage = 8;

// Of an exchange with another console, where the same screen does something else: one of these is not 0.
constexpr uint32_t kExchange = 0x08B40A60u, kExchanges[] = {116, 118, 119};

constexpr uint16_t kReplaceWords = 165, kRefuseWords = 166; // "%s": the member who leaves, the one who came
constexpr uint32_t kSoundMove = 8;
constexpr uint32_t kStats = 0x74; // of a player's entry, a byte each

class JoinScreen final : public PageScreen<JoinView> {
public:
    JoinScreen() : PageScreen(kJoin) {}

private:
    uint32_t at(uint32_t field) const { return memory.u32(from_ + field); }
    void put(uint32_t field, uint32_t value) const { std::memcpy(mem::ptr(from_ + field), &value, sizeof value); }
    uint32_t member(int i) const { return from_ + kMember + kMemberSize * uint32_t(i); }
    uint32_t uid(int i) const { return memory.u16(member(i) + kUid); }
    int members() const { return int(std::min<uint32_t>(at(kMembers), kMost)); }
    bool room() const { return members() < kMost; }
    int places() const { return members() + room(); } // the free one first, then the members in the game's order
    int place() const {
        const int line = int(at(kPage) * kOnPage + at(kLine)), all = members();
        if (room()) return line >= 0 && line < all ? line + 1 : 0;
        return std::clamp(line, 0, all - 1);
    }
    void put_cursor(int to) const { // the game's free places come after the members
        const int line = !room() ? to : to ? to - 1 : members();
        put(kPage, uint32_t(line / kOnPage)), put(kLine, uint32_t(line % kOnPage)), put(kOnNew, 0);
    }
    bool waits() const {
        return at(kJoin.state) == kWaits && std::none_of(std::begin(kBusy), std::end(kBusy), [&](uint32_t one) { return at(one) != 0; });
    }

    bool wanted(uint32_t) const override {
        return std::none_of(std::begin(kExchanges), std::end(kExchanges), [](uint32_t one) { return memory.u8(kExchange + one) != 0; });
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &) override {
        from_ = screen;
        if (news == News::None) return;
        replace_ = text(game, kReplaceWords), refuse_ = text(game, kRefuseWords);
        game_ = game.ctx;
        ended_ = false;
        if (news != News::Opened || at(kDoes) != kFirstWords) return;
        first_row_ = 0;
        int to = place(); // the last one: who cannot leave is often there
        while (!room() && to > 0 && memory.u32(member(to) + kFlags) & kStays) to--;
        put_cursor(to);
    }

    void choose(int to) const {
        to = std::clamp(to, 0, std::max(places() - 1, 0));
        if (to == place()) return;
        put_cursor(to);
        sound({game_}, kSoundMove);
    }

    uint32_t list_keys(const Input &in) const {
        const int now = place(), last = places() - 1;
        switch (in.area) {
            case -1: break;
            case kJoinBack: return team::kB;
            case kJoinOk: return put_cursor(now), uint32_t(team::kA);
            case kJoinPrevious: return up(now), 0;
            case kJoinNext: return down(now), 0;
            default:
                if (in.area < kJoinPlace || in.area - kJoinPlace > last) return 0;
                if (in.area - kJoinPlace == now) return put_cursor(now), uint32_t(team::kA);
                return choose(in.area - kJoinPlace), 0;
        }
        if (in.pressed & team::kA) return put_cursor(now), uint32_t(team::kA);
        if (in.pressed & team::kB) return team::kB;
        const uint32_t moves = in.repeated;
        if (moves & team::kLeft) choose(now - 1);
        else if (moves & team::kRight) choose(now + 1);
        else if (moves & team::kUp) up(now);
        else if (moves & team::kDown) down(now);
        else if (moves & team::kL) choose(now - kJoinColumns * kJoinRows);
        else if (moves & team::kR) choose(now + kJoinColumns * kJoinRows);
        return 0;
    }
    void up(int now) const {
        if (now >= kJoinColumns) choose(now - kJoinColumns);
    }
    void down(int now) const {
        if (now / kJoinColumns < (places() - 1) / kJoinColumns) choose(now + kJoinColumns);
    }

    uint32_t question_keys(uint32_t answer, const Input &in) const {
        if (in.area == kJoinYes || in.area == kJoinNo || in.area == kJoinBack || in.pressed & team::kB) return put(answer, in.area == kJoinYes), uint32_t(team::kA);
        if (in.pressed & team::kA) return team::kA;
        if (!(in.repeated & (team::kLeft | team::kRight))) return 0;
        const uint32_t yes = in.repeated & team::kLeft ? 1 : 0;
        if (at(answer) != yes) sound({game_}, kSoundMove);
        return put(answer, yes), 0;
    }

    uint32_t gives(uint32_t, const Input &in) override {
        if (!waits() || moving()) return 0;
        const uint32_t does = at(kDoes), answer = does == kReplace ? kYesReplace : kYesRefuse;
        if (does == kFirstWords) return team::kA; // the page says it by itself
        ended_ = false;
        const uint32_t key = does == kList ? list_keys(in) : question_keys(answer, in);
        ended_ = key & team::kA && (does == kList ? room() && !place() : at(answer) != 0);
        return key;
    }

    // Who comes and who leaves are done as the game's button goes down: the page stays as it was until the screen closes.
    void describe(JoinView &v) override {
        if (ended_ && last_.ready) {
            v = last_;
            v.question.clear();
            v.dark = 1 - light();
            return;
        }
        v = {};
        v.ready = true;
        v.dark = 1 - light();
        v.members = members(), v.most = kMost, v.room = room(), v.can_refuse = !memory.u8(from_ + kMustJoin);
        v.place = place();
        const int rows = (places() + kJoinColumns - 1) / kJoinColumns, row = v.place / kJoinColumns;
        v.first_row = first_row_ = std::clamp(std::clamp(first_row_, row - kJoinRows + 1, row), 0, std::max(rows - kJoinRows, 0));

        const Shirt worn = shirt(memory);
        int drawn = 0;
        const auto face = [&](const Person &who, bool now, TeamPlayer &out) {
            constexpr int kDrawn = 2; // in a frame: each takes a moment
            Portrait picture;
            drawn += portrait(memory, who, worn, now || drawn < kDrawn, picture);
            out.picture_id = picture.id, out.picture = std::move(picture.picture);
        };
        const auto read = [&](const Person &who, TeamPlayer &out) {
            out.uid = who.uid, out.name = nickname(memory, who.entry);
            out.position = who.position, out.element = who.element, out.level = who.level;
        };
        const uint16_t comes = uint16_t(at(kNew)); // not in the roster yet: what the game's tables say
        if (const uint16_t line = unit_line(comes)) {
            team_page::read_sheet(comes, int(at(kNewLevel)), v.sheet);
            drawn += show_unit(memory, unit_at(line), worn, true, v.sheet.chosen);
            v.sheet.chosen.level = int(at(kNewLevel));
            v.known = true;
        }
        v.places.resize(size_t(places()));
        for (int i = 0; i < v.members; i++) {
            const int shown = i + v.room;
            TeamPlayer &out = v.places[size_t(shown)];
            const std::optional<Person> who = person(memory, entry_of(memory, uid(i)));
            if (!who) continue;
            read(*who, out);
            out.level = int(memory.u32(member(i) + kLevel));
            out.locked = memory.u32(member(i) + kFlags) & kStays;
            if (shown / kJoinColumns >= v.first_row && shown / kJoinColumns < v.first_row + kJoinRows) face(*who, false, out);
            if (shown != v.place) continue;
            v.playing = memory.u8(member(i) + kInTeam) != 0;
            v.sheet.compared = true, v.sheet.carried_name = out.name;
            v.sheet.other_fp = who->fp_max, v.sheet.other_tp = who->tp_max;
            for (uint32_t k = 0; k < 7; k++) v.sheet.other[k] = memory.u8(who->entry + kStats + k);
        }
        const uint32_t does = at(kJoin.state) <= kWaits ? at(kDoes) : uint32_t(kList);
        if (does == kReplace || does == kRefuse) {
            v.question = does == kReplace ? replace_ : refuse_;
            const std::string &who = does == kReplace ? v.places[size_t(v.place)].name : v.sheet.chosen.name;
            if (const size_t hole = v.question.find("%s"); hole != std::string::npos) v.question.replace(hole, 2, who);
            v.yes = at(does == kReplace ? kYesReplace : kYesRefuse) != 0;
        }
        last_ = v;
    }
    void closed() override { last_ = {}, ended_ = false, forget_portraits(); }

    uint32_t from_ = 0;
    Ctx *game_ = nullptr; // of the last frame
    int first_row_ = 0;
    bool ended_ = false; // the button just given ends it
    std::string replace_, refuse_;
    JoinView last_;
} screen;

} // namespace

void install() { screen.install(); }
bool shown(JoinView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::join_page
