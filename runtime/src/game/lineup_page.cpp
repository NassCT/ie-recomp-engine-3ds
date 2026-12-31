// The page of the line-up (lineup_page.h).
//
// What the game's screens do was read in their code and checked on them: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "lineup_page.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "team_page.h"
#include "team_rules.h"

namespace game::lineup_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kSolo = {
    .cls = 0x00F3FF6Cu,
    .opening = kModule + 0x1ED1A0u,
    .frame = kModule + 0x1ED588u,
    .closing = kModule + 0x1EDD98u,
    .keys = kModule + 0x1ECE6Cu,
    .touch = kModule + 0x1EE588u,
    .size = 0x34B0,
    .ready = 5,
    .state = 0x70,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};
constexpr Screen::Where kMulti = { // the three teams for playing with others
    .cls = 0x00F40B70u,
    .opening = kModule + 0x22CC74u,
    .frame = kModule + 0x22D010u,
    .closing = kModule + 0x22D70Cu,
    .keys = kModule + 0x22C9ACu,
    .touch = kModule + 0x22E120u,
    .size = 0x3090,
    .ready = 5,
    .state = 0x70,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};

// Of both: 5 as a menu opens, 6 while it waits, then it leaves; and what it does while it waits.
constexpr uint32_t kWaits = 6, kDoes = 0x71;
enum Does : uint8_t { kChooses, kHolds, kSwaps, kAsks };

// Where each has the same things. Both lists have a line for each player: their name, then the rest from `uid`.
struct Fields {
    uint32_t team, players, line_size; // of the uid of the first
    uint32_t among, row, scroll, page; // the cursor: in which list, on which of the 8 lines shown, and which these are
    uint32_t held, held_team, held_player; // which list the one who is moved is from, and their number there
    uint32_t flags, no; // from the uid; the answer of the question
    uint32_t busy[6]; // not 0 while something moves
};
constexpr Fields kSoloFields = {0x614, 0xB94, 88, 0x3440, 0x33F4, 0x3444, 0x3468, 0x343C, 0x34A0, 0x34A4, 12, 0, {0x33FC, 0x3418, 0x3460, 0x346C, 0x34AC, 0x34AC}};
constexpr Fields kMultiFields = {0x594, 0xA94, 80, 0x3010, 0x2FC4, 0x3014, 0x3030, 0x300C, 0x3084, 0x3088, 0, 0x3044, {0x2FCC, 0x2FE8, 0x3034, 0x303C, 0x304C, 0x308C}};
constexpr uint32_t kStaysFlags = 0x5A0, kAwayFlag = 0x40, kStoryFlag = 0x1000; // for the main team: cannot leave it, cannot come, needed by the story
constexpr uint32_t kWalks = 17; // from the uid, for the main team: on the field with the hero
constexpr uint32_t kInMain = 13; // from the uid, for the other teams

constexpr int kPageRows = 8, kPages = 13, kAll = kPageRows * kPages;
constexpr uint32_t kWhich = 0x08B41AE2u; // of the three teams

constexpr uint16_t kTitleWord = 447, kTeamWords = 448; // of the menu that opens them

class LineupScreen final : public PageScreen<LineupView> {
public:
    LineupScreen(const Where &where, const Fields &fields, bool solo) : PageScreen(where), f_(fields), solo_(solo) {}

private:
    uint8_t does() const { return memory.u8(from_ + kDoes); }
    uint32_t at(uint32_t field) const { return memory.u32(from_ + field); }
    bool among() const { return at(f_.among) != 0; }
    int page() const { return std::clamp(int(at(f_.page)), 0, kPages - 1); }
    int row() const { return std::clamp(int(at(f_.row)), 0, kPageRows - 1); }
    int scroll() const { return std::clamp(int(at(f_.scroll)), 0, kLineupRows - kPageRows); }
    int line() const { return among() ? page() * kPageRows + row() : scroll() + row(); }
    uint32_t entry_at(bool all, int number) const { return from_ + (all ? f_.players : f_.team) + uint32_t(number) * f_.line_size; }
    bool waits() const {
        return memory.u8(from_ + kSolo.state) == kWaits && does() != kSwaps && std::none_of(std::begin(f_.busy), std::end(f_.busy), [&](uint32_t one) { return at(one) != 0; });
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &) override {
        from_ = screen;
        if (news == News::None) return;
        going_ = false;
        title_ = text(game, kTitleWord);
        main_ = text(game, kTeamWords);
        name_ = text(game, kTeamWords, solo_ ? 0 : 1 + std::min<int>(memory.u8(kWhich), 2)); // Multi 1 to 3
    }

    // The cursor goes to a line in a few buttons of the game: into its list, onto its page, onto the line. What is just
    // before the page, or the line, is written first, so that one is always enough.
    void go(bool all, int number, bool then = false) { going_ = true, all_ = all, to_ = number, then_ = then, waited_ = 0; }
    uint32_t step() {
        const auto put = [&](uint32_t field, int value) { std::memcpy(mem::ptr(from_ + field), &value, sizeof value); };
        if (all_ != among()) return team::kRight;
        const int page_to = to_ / kPageRows, scroll_to = std::clamp(to_ - kPageRows / 2, 0, kLineupRows - kPageRows);
        if (all_ && page() != page_to) return put(f_.page, (page_to + kPages - 1) % kPages), team::kR;
        if (line() == to_) return 0;
        const int row_to = all_ ? to_ % kPageRows : to_ - scroll_to;
        if (!all_) put(f_.scroll, scroll_to);
        put(f_.row, row_to ? row_to - 1 : 1);
        return row_to ? team::kDown : team::kUp;
    }
    // To another column of the page, on the same line of it; the players' last column has fewer.
    void go_to_column(int column) { // 0: the team, 1 and 2: the players shown
        const int now = line(), across = now % kLineupRows, first = now_first();
        if (column == 0) return go(false, across);
        int to = first + (column - 1) * kLineupRows + across;
        if (to >= kAll) to = first + across;
        to = std::min(to, kAll - 1);
        if (among() && to == line()) return go(false, across); // the only column shown
        go(true, to);
    }
    int now_first() const { return page() * kPageRows / kLineupShown * kLineupShown; }
    // A click on a line goes there; a second one, even on the way, chooses it.
    void click(int area) {
        const bool all = area >= kLineupPlayer;
        const int number = area - (all ? kLineupPlayer : kLineupTeam);
        if (number < 0 || number >= (all ? kAll : kLineupRows)) return;
        const bool again = going_ ? all_ == all && to_ == number : among() == all && line() == number;
        go(all, number, again);
    }
    void turn(int by) { // the players shown
        constexpr int kViews = (kAll + kLineupShown - 1) / kLineupShown;
        const int view = (now_first() / kLineupShown + by + kViews) % kViews;
        if (among()) return go(true, std::min(view * kLineupShown + line() % kLineupShown, kAll - 1));
        turning_ = view * kLineupShown / kPageRows;
    }

    uint32_t gives(uint32_t, const Input &in) override {
        free_ = waits() && !moving();
        if (!free_) {
            if (going_ && in.area >= kLineupTeam) click(in.area);
            return 0;
        }
        const bool asks = does() == kAsks;
        if (in.area >= 0) {
            if (in.area < kLineupTeam) going_ = false;
            switch (in.area) {
                case kLineupOk: return team::kA;
                case kLineupBack: return team::kB;
                case kLineupCopy: return !solo_ && does() == kChooses ? uint32_t(team::kY) : 0;
                case kLineupBefore: case kLineupAfter:
                    if (!asks) turn(in.area == kLineupAfter ? 1 : -1);
                    break;
                case kLineupYes: case kLineupNo:
                    if (asks) go(false, in.area == kLineupYes, true);
                    break;
                default:
                    if (!asks) click(in.area);
            }
        } else if (!going_ && turning_ < 0) {
            for (const uint32_t one : {uint32_t(team::kA), uint32_t(team::kB), uint32_t(team::kUp), uint32_t(team::kDown)})
                if (in.pressed & one) return one;
            const uint32_t across = in.pressed & (team::kLeft | team::kRight), turned = in.pressed & (team::kL | team::kR);
            if (asks) return across;
            if (in.pressed & team::kY) return solo_ ? 0 : uint32_t(team::kY);
            if (turned) turn(turned & team::kR ? 1 : -1);
            else if (across) go_to_column(((among() ? 1 + line() % kLineupShown / kLineupRows : 0) + (across & team::kRight ? 1 : 2)) % 3);
        }
        if (turning_ >= 0) {
            const int to = std::exchange(turning_, -1), before = (to + kPages - 1) % kPages;
            std::memcpy(mem::ptr(from_ + f_.page), &before, sizeof before);
            return team::kR;
        }
        if (!going_) return 0;
        constexpr int kLongest = 60; // frames that wait for a button: the menu went elsewhere
        if (++waited_ > kLongest) return going_ = false, 0;
        if (asks) {
            const bool yes = at(f_.no) != 0; // "No" is the first
            if (yes != (to_ != 0)) return to_ ? team::kLeft : team::kRight;
        } else if (const uint32_t one = step()) {
            return one;
        }
        going_ = false;
        return std::exchange(then_, false) ? uint32_t(team::kA) : 0;
    }

    void read(bool all, int number, int &drawn, bool now, LineupPlayer &out) const {
        const uint32_t line = entry_at(all, number), uid = memory.u16(line);
        const std::optional<Person> who = uid ? person(memory, entry_of(memory, uid)) : std::nullopt;
        if (!who) return;
        TeamPlayer &p = out.who;
        p.uid = who->uid, p.name = nickname(memory, who->entry);
        p.position = who->position, p.element = who->element, p.level = who->level;
        if (solo_) {
            const uint32_t flags = memory.u32(line + f_.flags);
            p.locked = flags & (all ? kAwayFlag : kStaysFlags), p.key = flags & kStoryFlag, p.walking = !all && memory.u8(line + kWalks);
        } else {
            out.star = memory.u8(line + kInMain) != 0;
        }
        constexpr int kDrawn = 2; // faces in a frame: each takes a moment
        Portrait face;
        drawn += portrait(memory, *who, shirt(memory), now || drawn < kDrawn, face);
        p.picture_id = face.id, p.picture = std::move(face.picture);
    }

    // The game exchanges one of the team, or an empty place there, with one who is not in it; two of the team in the main one
    // alone, where the first four walk with the hero.
    void describe(LineupView &v) override {
        v = {};
        v.ready = true;
        v.dark = 1 - light();
        v.free = free_;
        v.title = title_, v.name = name_, v.main = main_, v.copies = !solo_;
        const uint8_t now = does();
        v.asks = now == kAsks, v.yes = v.asks && at(f_.no);
        v.holds = now == kHolds || now == kSwaps;
        v.among = among(), v.line = line();
        v.all = kAll, v.first = now_first();

        const bool held_among = at(f_.held) == 1;
        const int held = v.holds ? int(at(held_among ? f_.held_player : f_.held_team)) : -1;
        int drawn = 0;
        for (int i = 0; i < kLineupRows; i++) {
            read(false, i, drawn, !v.among && i == v.line, v.team[i]);
            v.team[i].held = v.holds && !held_among && held == i;
            v.team[i].refuses = v.team[i].who.locked || (!solo_ && v.holds && !held_among);
        }
        v.players.resize(size_t(std::min(kLineupShown, kAll - v.first)));
        for (int i = 0; i < int(v.players.size()); i++) {
            LineupPlayer &out = v.players[size_t(i)];
            read(true, v.first + i, drawn, v.among && v.first + i == v.line, out);
            out.held = v.holds && held_among && held == v.first + i;
            out.taken = out.who.uid && std::any_of(std::begin(v.team), std::end(v.team), [&](const LineupPlayer &one) { return one.who.uid == out.who.uid; });
            out.refuses = !out.who.uid || out.taken || out.who.locked || (v.holds && held_among);
        }

        const LineupPlayer &chosen = v.among ? v.players[size_t(v.line - v.first)] : v.team[v.line];
        const uint32_t entry = chosen.who.uid ? entry_of(memory, uint32_t(chosen.who.uid)) : 0;
        if (!entry) return;
        constexpr uint32_t kStats = 0x74;
        team_page::read_sheet(entry, v.sheet);
        for (uint32_t i = 0; i < 7; i++) v.sheet.stats[i] = memory.u8(entry + kStats + i);
        v.sheet.chosen = chosen.who;
        v.known = true;
    }
    void closed() override { going_ = false, turning_ = -1, forget_portraits(); }

    const Fields f_;
    const bool solo_;
    uint32_t from_ = 0;
    std::string title_, name_, main_;
    bool free_ = false;
    bool going_ = false, all_ = false, then_ = false; // where the cursor goes, and A there
    int to_ = 0, waited_ = 0;
    int turning_ = -1; // the page of the game's list to show, the cursor being in the team
};
LineupScreen solo(kSolo, kSoloFields, true), multi(kMulti, kMultiFields, false);

} // namespace

void install() { solo.install(), multi.install(); }
bool shown(LineupView &out) { return solo.shown(out) || multi.shown(out); }
void press(int area) { solo.press(area), multi.press(area); } // the closed one forgets it as it opens

} // namespace game::lineup_page
