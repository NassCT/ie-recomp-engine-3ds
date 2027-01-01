// The page of the friendly matches (friendly_page.h): the board of a person, then who plays, one of the game's screens
// after the other. The game opens the matches, gives the prizes and starts the match; its questions that only ask again
// are answered at once.
//
// What the game's screens do was read in their code and checked on them: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "friendly_page.h"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "cartridge_files.h"
#include "emblem.h"
#include "list_rules.h"
#include "native_page.h"
#include "team_rules.h"

namespace game::friendly_page {
namespace {

using namespace native;
using namespace friendly;
using enum team::Key;

constexpr uint32_t kReady = 5, kBetween = 4; // of both screens: it takes the buttons; it goes from one question to another
constexpr Screen::Where kBoard = {
    .cls = 0x00F41318u,
    .opening = kModule + 0x25BD04u,
    .frame = kModule + 0x25BE64u,
    .closing = kModule + 0x25C314u,
    .keys = kModule + 0x25B4C0u,
    .touch = kModule + 0x25C774u,
    .size = 0x15C0,
    .ready = kReady,
    .state = 0x2A,
    .state_size = 1,
    .plain = ~0u,
    .passing = 1u << kBetween,
    .themed = true,
};
constexpr Screen::Where kWho = {
    .cls = 0x00F41394u,
    .opening = kModule + 0x25E99Cu,
    .frame = kModule + 0x25EA6Cu,
    .closing = kModule + 0x25F0B0u,
    .keys = kModule + 0x25E3E4u,
    .touch = kModule + 0x25F49Cu,
    .size = 0x24C,
    .ready = kReady,
    .state = 0x0C,
    .state_size = 1,
    .plain = ~0u,
    .passing = 1u << kBetween,
    .themed = true,
};

// Of the first screen: what it asks, the answer (0: yes), the square, the half of the board it shows and whether that turns.
constexpr uint32_t kBoardMode = 0x2B, kBoardAnswer = 0x264, kSquare = 0x3D3, kHalf = 0x3D4, kTurning = 0x3DC;
constexpr uint32_t kTune = 0x15B8; // of a prize, while it plays
enum BoardMode : uint8_t { kBoardPlain, kLeave, kPlay, kPrize, kSigns };

// Of the second: what it asks or says, the answer, who plays, the team for two consoles (3: none), why it cannot.
constexpr uint32_t kWhoMode = 0x0D, kNoticeWait = 0x8C, kWhoAnswer = 0x178, kWay = 0x234, kWith = 0x23C, kWhy = 0x248;
constexpr uint32_t kScreens = 0x08; // -> the game's list of what each screen shows
enum WhoMode : uint8_t { kWhoPlain, kStart, kCannot, kSave, kWithWhich, kNotice };

constexpr uint32_t kBoardNumber = 0x08B1E060u;
constexpr size_t kTitleLine = 64;
constexpr uint32_t kMatch = 0x08B41C42u; // the number of the match chosen on the board
constexpr uint32_t kInTown = 0x08B1E260u, kInTownSquare = 0x1918u; // -> what a match asked for in town is
constexpr uint32_t kProgress = 0x08B41718u, kProgressSize = 88, kKnown = 0x48, kOpen = 0x50; // two sets of 64 bits
constexpr uint32_t kIsBombBlast = 0x08B444C0u;

namespace code {
constexpr uint32_t kPutCursor = kModule + 0x118630u; // (screen): where the square is
constexpr uint32_t kTurn = kModule + 0x1183A0u; // (screen, half, 0)
constexpr uint32_t kShownScene = kModule + 0x16A4ECu; // (its list): the number of the small screen's
constexpr uint32_t kWhoScene = 0x8E;
} // namespace code

// A line of a board's file.
constexpr size_t kLine = 94, kTeamOrPrize = 0x0A, kText = 0x0C, kRankText = 0x30, kTextSize = 32, kNumber = 0x50, kSquareLinks = 0x52, kAsks = 0x5B;
constexpr size_t kCondition = 128; // of ClearCondition.dat

uint32_t progress() { return kProgress + kProgressSize * memory.u8(kBoardNumber); }
bool in_set(uint32_t set, int square) { return memory.u32(progress() + set + uint32_t(square) / 32 * 4) >> (square % 32) & 1; }

const std::vector<uint8_t> &board_file() {
    char path[40];
    const int board = memory.u8(kBoardNumber);
    if (memory.u8(kIsBombBlast)) {
        std::snprintf(path, sizeof path, "logic/PracticeGame%dB.dat", board);
        if (const std::vector<uint8_t> &file = translated_file(path); !file.empty()) return file;
    }
    std::snprintf(path, sizeof path, "logic/PracticeGame%dF.dat", board);
    return translated_file(path);
}

// The board, for both screens.
class Board {
public:
    void read() {
        const std::vector<uint8_t> &file = board_file();
        if (std::exchange(number_, memory.u8(kBoardNumber)) != memory.u8(kBoardNumber)) emblems_.clear();
        emblems_.resize(kSquares);
        lines_.assign(kSquares, {}), places_.assign(kSquares, {});
        for (size_t i = 0; i < size_t(kSquares) && (i + 1) * kLine <= file.size(); i++) {
            const uint8_t *const l = &file[i * kLine];
            Square &s = places_[i];
            if (l[0] > 3 || l[1] > 1) continue;
            constexpr Kind kKinds[] = {Kind::Start, Kind::Match, Kind::Chest, Kind::Away};
            s.kind = kKinds[l[0]];
            s.page = l[1], s.x = le16(l + 4), s.y = le16(l + 6);
            for (int n = 0; n < kLinks; n++) {
                const int to = int16_t(le16(l + kSquareLinks + 2 * size_t(n)));
                s.links[n] = to >= 0 && to < kSquares ? to : -1;
            }
            lines_[i] = {l[2], s.page, !le16(l + kTeamOrPrize), l[kAsks], le16(l + kTeamOrPrize), le16(l + kNumber)};
        }
        for (Square &s : places_)
            for (int &to : s.links)
                if (to >= 0 && places_[size_t(to)].kind == Kind::None) to = -1;
        place(places_);
    }
    // Nothing read, or another board: the page has come back to a screen it did not see open (a savestate, a theme put on).
    bool stale() const { return emblems_.empty() || number_ != memory.u8(kBoardNumber); }
    void forget() { emblems_.clear(), number_ = -1; }

    const std::vector<Square> &places() const { return places_; }
    Kind kind(int square) const { return places_[size_t(square)].kind; }
    int half(int square) const { return lines_[size_t(square)].half; }
    uint16_t word(int square) const { return memory.u16(progress() + 2u * std::min(lines_[size_t(square)].number, 33)); }
    bool open(int square) const { return in_set(kKnown, square) && in_set(kOpen, square); }
    bool can_choose(int square) const {
        const Kind k = kind(square);
        return k == Kind::Match ? open(square) : k == Kind::Chest && to_take(word(square), lines_[size_t(square)].ranks);
    }
    int of_match(int number) const {
        for (int i = 0; i < kSquares; i++)
            if (kind(i) == Kind::Match && lines_[size_t(i)].match == number) return i;
        return 0;
    }
    // The board opens on its start, where there is nothing to do: the first team not beaten yet instead.
    int first() const {
        int found = -1;
        for (int i = 0; i < kSquares; i++) {
            if ((kind(i) != Kind::Match && kind(i) != Kind::Away) || !open(i)) continue;
            if (!wins(word(i))) return i;
            if (found < 0) found = i;
        }
        return std::max(found, 0);
    }

    // `alone`: the match was asked for in town; `won`: the prize of this chest is being given.
    void describe(FriendlyView &v, int square, bool alone, bool won) {
        const std::vector<uint8_t> &titles = translated_file("logic/BattleRouteTitle.dat"); // the board's number, then its words
        v.title.clear();
        for (size_t i = 0; i + kTitleLine <= titles.size(); i += kTitleLine)
            if (titles[i] == memory.u8(kBoardNumber)) v.title = file_text(titles, i + 1, kTitleLine - 1);
        v.places = places_;
        v.squares.assign(kSquares, {});
        v.square = square;
        const std::vector<uint8_t> &file = board_file();
        int drawn = 0;
        for (int i = 0; i < kSquares; i++) {
            const Kind k = kind(i);
            if (k == Kind::None) continue;
            const Line &l = lines_[size_t(i)];
            const uint16_t w = word(i);
            FriendlySquare &s = v.squares[size_t(i)];
            s.known = in_set(kKnown, i) || (alone && i == square), s.open = open(i);
            if (k == Kind::Chest) {
                s.ranks = l.ranks, s.taken = taken(w, l.ranks);
                s.open = s.taken || to_take(w, l.ranks); // the ways to it may be won before the last match it is for
                if (s.taken || (won && i == square)) s.prize = file_text(file, size_t(i) * kLine + (l.ranks ? kRankText : kText), kTextSize);
                continue;
            }
            if (k == Kind::Start || !s.known) continue;
            s.name = file_text(file, size_t(i) * kLine + kText, kTextSize);
            s.wins = wins(w), s.rank = rank(w);
            std::pair<bool, Emblem> &e = emblems_[size_t(i)];
            if (!e.first && drawn < 4) { // it takes time
                e = {true, team_emblem(l.team)}; // of the team's own number
                drawn++;
            }
            s.emblem = e.second;
        }
        const std::vector<uint8_t> &conditions = translated_file("logic/ClearCondition.dat");
        const size_t asks = size_t(lines_[size_t(square)].asks) * kCondition;
        if (asks + kCondition <= conditions.size()) v.condition = file_text(conditions, asks + 1, kCondition - 1);
        std::replace(v.condition.begin(), v.condition.end(), '\n', ' ');
    }

private:
    struct Line {
        int number = 0, half = 0;
        bool ranks = false; // of a chest
        int asks = 0; // its condition
        int team = 0;
        int match = 0;
    };
    std::vector<Line> lines_ = std::vector<Line>(kSquares);
    std::vector<Square> places_ = std::vector<Square>(kSquares);
    std::vector<std::pair<bool, Emblem>> emblems_; // read?
    int number_ = -1;
} board;

int asked_way = -1, asked_square = -1; // clicked on the other half of the page, for when the screen that takes it is there

// What both do: the page goes dark, then the game gets the button that ends its screen, until it has taken it.
struct Leaving {
    int frames = 0;
    uint16_t button = 0;
    void with(uint16_t b) { frames = kFadeFrames, button = b; }
    uint16_t next() { // to give now
        if (!button) return 0;
        if (frames > 1) return --frames, uint16_t(0);
        return button;
    }
    float dark(int since) const { return !button ? darkness(since, 0) : frames > 1 ? darkness(since, frames) : 1; }
};

// --- The board ----------------------------------------------------------------------------------------------------

class BoardScreen final : public PageScreen<FriendlyView> {
public:
    BoardScreen() : PageScreen(kBoard) {}

private:
    bool wanted(uint32_t) const override { return look() != 0; } // the page exists in the themes alone
    void opens() override { opened_ = true; }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        from_ = screen;
        if (news == News::Loaded || opened_ || board.stale()) {
            if (!opened_) asked_way = asked_square = -1; // clicked before that
            leaving_ = {}, sent_ = 0;
            board.read();
            if (std::exchange(opened_, false)) {
                frames_ = 0;
                const int back_to = std::exchange(asked_square, -1);
                if (back_to >= 0) choose(back_to);
                else if (board.kind(square()) == Kind::Start) choose(board.first());
            }
            game(code::kPutCursor, {screen});
        }
        frames_ = std::min(frames_ + 1, 100);
        const uint8_t mode = memory.u8(screen + kBoardMode);
        if (mode != kBoardPlain) return answer(game, screen, mode, in);
        ok_ = false;
        // The game's screen follows: it takes no button while it turns.
        const bool turning = memory.u8(screen + kTurning);
        const uint32_t half = uint32_t(board.half(square()));
        if (!turning && memory.u32(screen + kHalf) != half) return void(game(code::kTurn, {screen, half, 0}));
        if (const uint16_t button = leaving_.next()) return give(game, screen, button);
        if (leaving_.button) return;
        if (sent_) return give(game, screen, sent_);
        if (frames_ < kFadeFrames) return;

        asked_way = -1;
        int to = square();
        if (in.area >= kFriendlySquare && in.area < kFriendlySquare + kSquares) {
            to = in.area - kFriendlySquare;
            if (to == square()) return enter(game, to);
        } else if (in.area >= kFriendlyWay && in.area < kFriendlyWay + kWays) {
            if (board.kind(to) == Kind::Match && board.can_choose(to)) asked_way = in.area - kFriendlyWay;
            return enter(game, to);
        } else if (in.area == kFriendlyBack || in.pressed & kB) {
            return leaving_.with(kB);
        } else if (in.pressed & kA) {
            return enter(game, to);
        } else {
            const int dx = in.repeated & kRight ? 1 : in.repeated & kLeft ? -1 : 0, dy = in.repeated & kDown ? 1 : in.repeated & kUp ? -1 : 0;
            if (dx || dy) to = step(board.places(), to, dx, dx ? 0 : dy);
        }
        if (to == square() || board.kind(to) == Kind::None) return;
        choose(to);
        game(code::kPutCursor, {screen});
        sound(game, list::kSoundMove);
    }

    int square() const { return std::min<int>(memory.u8(from_ + kSquare), kSquares - 1); }
    void choose(int to) { write8(from_ + kSquare, uint32_t(to)); }

    void enter(const Game &game, int square) {
        if (!board.can_choose(square)) return sound(game, list::kSoundNo);
        if (board.kind(square) == Kind::Chest) sent_ = kA; // said over the page
        else leaving_.with(kA);
    }
    void give(const Game &game, uint32_t screen, uint16_t button) { game(kBoard.keys, {screen, button, 0}); }

    void answer(const Game &game, uint32_t screen, uint8_t mode, const Input &in) {
        sent_ = 0;
        switch (mode) {
            case kLeave:
            case kPlay:
                mem::write32(screen + kBoardAnswer, 0);
                return give(game, screen, kA);
            case kPrize:
                ok_ |= in.area == kFriendlyOk || in.pressed & (kA | kB);
                if (ok_ && !memory.u8(screen + kTune)) give(game, screen, kA); // the game first plays the tune of the prize
                return;
            default: return give(game, screen, kB); // what the game's signs mean: the page writes it
        }
    }

    void describe(FriendlyView &v) override {
        v = {};
        v.ready = true;
        v.dark = opened_ ? 1 : leaving_.dark(frames_);
        const bool won = memory.u8(from_ + kBoardMode) == kPrize;
        board.describe(v, square(), false, won);
        if (!won) return;
        v.word = FriendlyWord::Prize;
    }
    void closed() override {
        board.forget();
        leaving_ = {}, sent_ = 0;
    }

    uint32_t from_ = 0;
    bool opened_ = false;
    int frames_ = 0;
    Leaving leaving_;
    uint16_t sent_ = 0; // given to the game until it asks something
    bool ok_ = false; // to the prize
} choice;

// --- Who plays ----------------------------------------------------------------------------------------------------

class WhoScreen final : public PageScreen<FriendlyView> {
public:
    WhoScreen() : PageScreen(kWho) {}

private:
    bool wanted(uint32_t) const override { return look() != 0; } // the page exists in the themes alone
    void opens() override { opened_ = true; }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        from_ = screen;
        const uint8_t mode = memory.u8(screen + kWhoMode);
        if (news == News::Loaded || opened_ || board.stale()) {
            if (!opened_) asked_way = asked_square = -1; // clicked before that
            leaving_ = {}, sent_ = 0;
            board.read();
            alone_ = game(code::kShownScene, {memory.u32(screen + kScreens)}) == code::kWhoScene;
            square_ = alone_ ? int(std::min<uint32_t>(memory.u32(memory.u32(kInTown) + kInTownSquare), kSquares - 1)) : board.of_match(memory.u16(kMatch));
            if (std::exchange(opened_, false)) {
                frames_ = 0;
                if (const int way = std::exchange(asked_way, -1); way >= 0) mem::write32(screen + kWay, uint32_t(way)), sent_ = kA;
            }
        }
        frames_ = std::min(frames_ + 1, 100);
        if (mode != kWhoPlain) sent_ = 0;
        switch (mode) {
            case kWhoPlain: break;
            case kStart:
                if (!leaving_.button) leaving_.with(kA);
                mem::write32(screen + kWhoAnswer, 0);
                if (const uint16_t button = leaving_.next()) give(game, screen, button);
                return;
            case kCannot:
                if (in.area == kFriendlyOk || in.pressed & (kA | kB)) give(game, screen, kA);
                return;
            case kSave: return save(game, screen, in);
            case kWithWhich: return with(game, screen, in);
            case kNotice: // the console's lid and HOME menu would cut the link: nothing to read here
                if (!memory.u8(screen + kNoticeWait)) give(game, screen, kA);
                return;
            default: return; // on its way to the one before
        }
        if (const uint16_t button = leaving_.next()) return give(game, screen, button);
        if (leaving_.button) return;
        if (sent_) return give(game, screen, sent_);
        if (frames_ < kFadeFrames) return;

        const int way = int(memory.u32(screen + kWay));
        if (in.area >= kFriendlyWay && in.area < kFriendlyWay + kWays) {
            mem::write32(screen + kWay, uint32_t(in.area - kFriendlyWay));
            sent_ = kA;
        } else if (in.area >= kFriendlySquare && in.area < kFriendlySquare + kSquares && !alone_) {
            if (in.area - kFriendlySquare != square_) asked_square = in.area - kFriendlySquare, leaving_.with(kB);
        } else if (in.area == kFriendlyBack || in.pressed & kB) {
            asked_square = alone_ ? -1 : square_;
            leaving_.with(kB);
        } else if (in.pressed & kA) {
            sent_ = kA;
        } else {
            const int dx = in.repeated & kRight ? 1 : in.repeated & kLeft ? -1 : 0, dy = in.repeated & kDown ? 1 : in.repeated & kUp ? -1 : 0;
            const int to = step_way(way, dx, dx ? 0 : dy);
            if (to == way) return;
            mem::write32(screen + kWay, uint32_t(to));
            sound(game, list::kSoundMove);
        }
    }

    void give(const Game &game, uint32_t screen, uint16_t button) { game(kWho.keys, {screen, button, 0}); }

    void save(const Game &game, uint32_t screen, const Input &in) {
        if (in.area == kFriendlyYes || in.area == kFriendlyNo) {
            mem::write32(screen + kWhoAnswer, in.area == kFriendlyNo);
            give(game, screen, kA);
        } else if (in.pressed) {
            give(game, screen, in.pressed);
        }
    }

    void with(const Game &game, uint32_t screen, const Input &in) {
        const int now = std::min(int(memory.u32(screen + kWith)), kMultiTeams - 1);
        mem::write32(screen + kWith, uint32_t(now));
        const int clicked = in.area - kFriendlyWay - 1;
        if (clicked >= 0 && clicked < kMultiTeams) {
            mem::write32(screen + kWith, uint32_t(clicked));
            return give(game, screen, kA);
        }
        if (in.area == kFriendlyBack || in.pressed & kB) return give(game, screen, kB);
        if (in.pressed & kA) return give(game, screen, kA);
        const int to = std::clamp(now + (in.repeated & kRight ? 1 : in.repeated & kLeft ? -1 : 0), 0, kMultiTeams - 1);
        if (to == now) return;
        mem::write32(screen + kWith, uint32_t(to));
        sound(game, list::kSoundMove);
    }

    void describe(FriendlyView &v) override {
        v = {};
        v.ready = true;
        v.dark = opened_ ? 1 : leaving_.dark(frames_);
        v.alone = alone_;
        board.describe(v, square_, alone_, false);
        v.way = std::clamp(int(memory.u32(from_ + kWay)), 0, kWays - 1);
        const uint8_t mode = memory.u8(from_ + kWhoMode);
        if (mode == kCannot) v.word = FriendlyWord::Refused, v.why = Refused(memory.u8(from_ + kWhy) & 3);
        if (mode == kSave) v.word = FriendlyWord::Save, v.yes = memory.u32(from_ + kWhoAnswer) == 0;
        if (mode == kWithWhich || mode == kNotice) v.with = true, v.way = 1 + std::min(int(memory.u32(from_ + kWith)), kMultiTeams - 1);
    }
    void closed() override {
        board.forget();
        leaving_ = {}, sent_ = 0;
    }

    uint32_t from_ = 0;
    bool opened_ = false, alone_ = false;
    int frames_ = 0, square_ = 0;
    Leaving leaving_;
    uint16_t sent_ = 0;
} who;

} // namespace

void install() { choice.install(), who.install(); }
bool shown(FriendlyView &out) { return choice.shown(out) || who.shown(out); }
void press(int area) { choice.press(area), who.press(area); } // the closed one forgets it as it opens

} // namespace game::friendly_page
