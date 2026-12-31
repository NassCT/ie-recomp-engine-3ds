// The page of the training spots (train_page.h). Its rules are train_rules.h, the same as in the DS games' engine.
//
// What the game's screens do was read in their code and checked on them: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "train_page.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "train_rules.h"

namespace game::train_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kChoice = { // who trains
    .cls = 0x00F4140Cu,
    .opening = kModule + 0x261780u,
    .frame = kModule + 0x26194Cu,
    .closing = kModule + 0x261D8Cu,
    .keys = kModule + 0x2614D0u,
    .touch = kModule + 0x261F4Cu,
    .size = 0x4CC,
    .ready = 6,
    .plain = 0, // the list, no question
    .themed = true,
};
constexpr Screen::Where kGiven = { // what it gave: the game trains the player as this one opens
    .cls = 0x00F3DE08u,
    .opening = kModule + 0xBA7D8u,
    .frame = kModule + 0xBA8B0u,
    .closing = kModule + 0xBAB9Cu,
    .keys = kModule + 0xBA7A4u,
    .touch = kModule + 0xBB0A0u,
    .size = 0xA8,
    .ready = 5,
    .plain = ~0u,
    .themed = true,
};

constexpr uint32_t kSpot = 0x08B3D684u; // which one, given to both screens
constexpr uint32_t kMoney = 0x08B40F30u;
constexpr uint16_t kMoneyWord = 58; // of the game's texts
constexpr uint32_t kStats = 0x74u; // of a player's entry: the seven, a byte each, in the sheet's order
constexpr uint32_t kTimesTrained = 0x5Du; // of what the save keeps of a player

// Of the first screen.
constexpr uint32_t kState = 0x10, kMode = 0x14, kLeaving = 7;
constexpr uint32_t kNextScenes = 0x7C; // two, 0: back
constexpr uint32_t kPrices = 0x84, kPrice = 0x8A, kWho = 0x8C; // the cartridge's list; of the one asked about
constexpr uint32_t kList = 0xB4, kListed = 44; // the numbers of the players it shows
constexpr uint32_t kAnswering = 0x3E0, kAnswerFrames = 0x3E4, kLine = 0x478, kSaysNo = 0x49C;

// Of the second.
constexpr uint32_t kTrained = 0x5C, kTrainedSpot = 0x60, kBefore = 0x68, kAfter = 0x6C;
constexpr uint32_t kLoweredBefore = 0x70, kLoweredAfter = 0x74, kLoweredSpot = 0x78, kFull = 0x7C;
constexpr uint32_t kGivenLeaving = 6;

namespace code {
constexpr uint32_t kLibrary = 0x08B1E0BCu; // -> what those below are given first, then the player and the stat
constexpr uint32_t kRoom = kModule + 0x14CBECu; // what it can still gain
constexpr uint32_t kRaise = kModule + 0x14C8E8u; // (.., how much, 0: only what it would give)
constexpr uint32_t kTaken = kModule + 0x280318u; // (.., how much, 1): what the other stat would lose
constexpr uint32_t kOther = kModule + 0x14CB48u; // (library, the stat): the one it is taken from
constexpr uint32_t kAnswer = kModule + 0x260C34u; // (screen): a frame of the answer to its question
} // namespace code

constexpr int kFP = 7, kTP = 8;
constexpr uint32_t kKinds[kTrainStats] = {0x1E, 0x1F, 0x21, 0x20, 0x22, 0x24, 0x23, 0x14, 0x16}; // the library's numbers of them
constexpr bool is_points(int stat) { return stat >= kFP; } // these two have no other stat to take from

int stat_of(uint32_t entry, int stat) {
    return stat == kFP ? memory.u16(entry + 0x6C) : stat == kTP ? memory.u16(entry + 0x6E) : memory.u8(entry + kStats + uint32_t(stat));
}

bool read_player(const Person &who, const Shirt &worn, bool draw, TeamPlayer &out) { // true: their face was drawn, which takes time
    out.uid = who.uid;
    out.name = nickname(memory, who.entry);
    out.position = who.position, out.element = who.element;
    out.level = who.level;
    Portrait face;
    const bool drawn = portrait(memory, who, worn, draw, face);
    out.picture_id = face.id;
    out.picture = std::move(face.picture);
    return drawn;
}

// --- Who trains ---------------------------------------------------------------------------------------------------

class ChoiceScreen final : public PageScreen<TrainView> {
public:
    ChoiceScreen() : PageScreen(kChoice) {}

private:
    bool wanted(uint32_t) const override { return train::is_spot(memory.u8(kSpot)); }

    // What the game would let each of them gain: asked once, nothing changes it while the page is open.
    void ask(const Game &game, uint32_t screen) {
        facts_ = {};
        stat_ = memory.u8(kSpot) - 1;
        const uint32_t kind = kKinds[stat_], library = memory.u32(code::kLibrary), prices = memory.u32(screen + kPrices);
        int count = 0;
        for (uint32_t i = 0; i < kTrainPlayers; i++) {
            const std::optional<Person> who = person(memory, entry_of(memory, memory.u16(screen + kList + i * kListed)));
            if (!who) continue;
            const int at = count++;
            facts_.players[at] = who->uid, line_[at] = i, now_[at] = stat_of(who->entry, stat_);
            const uint32_t times = std::min<uint32_t>(memory.u8(memory.u32(who->entry + 0x68) + kTimesTrained), train::kTimes - 1);
            facts_.price[at] = prices && memory.readable(prices, 2 * train::kTimes) ? memory.u16(prices + 2 * times) : 0;
            const int room = int(game(code::kRoom, {library, who->entry, kind}));
            const bool can = room > 0 && (is_points(stat_) || int(game(code::kRaise, {library, who->entry, kind, 1, 0})) > 0);
            facts_.room[at] = can ? room : 0;
            lowers_[at] = -1;
            if (!can || is_points(stat_) || int(game(code::kTaken, {library, who->entry, kind, 1, 1})) <= 0) continue;
            const uint32_t *const other = std::find(std::begin(kKinds), std::end(kKinds), game(code::kOther, {library, kind}));
            if (other != std::end(kKinds)) lowers_[at] = int(other - kKinds);
        }
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            page_ = {};
            leaving_ = 0, train_ = false;
            if (news == News::Opened) frames_ = 0;
            money_word_ = text(game, kMoneyWord);
            ask(game, screen);
        }
        facts_.money = int(memory.u32(kMoney));
        frames_ = std::min(frames_ + 1, 100);
        if (page_.quiet) --page_.quiet;
        if (leaving_) {
            if (--leaving_) return;
            if (train_) pay(game, screen);
            else mem::write32(screen + kNextScenes, 0), mem::write32(screen + kNextScenes + 4, 0), mem::write32(screen + kState, kLeaving);
            return;
        }
        train::keep_in_range(page_, facts_);
        if (frames_ < kFadeFrames) return;
        const train::Result r = in.area >= 0 ? train::click(page_, facts_, in.area) : train::press(page_, facts_, in.pressed, in.repeated);
        sound(game, uint32_t(r.sound));
        if (r.leave) leaving_ = kFadeFrames, train_ = r.train;
    }

    // The game's screen does it, on the last frame of a "yes" to its question: it takes the points, tells the story who was
    // chosen, and leaves.
    void pay(const Game &game, uint32_t screen) {
        constexpr uint32_t kLastFrame = 8;
        const int i = page_.player;
        mem::write32(screen + kLine, line_[i]);
        write16(screen + kPrice, uint32_t(facts_.price[i])), write16(screen + kWho, facts_.players[i]);
        mem::write32(screen + kMode, 1), mem::write32(screen + kSaysNo, 0);
        mem::write32(screen + kAnswering, 1), mem::write32(screen + kAnswerFrames, kLastFrame);
        game(code::kAnswer, {screen});
    }

    void describe(TrainView &v) override {
        v = {};
        v.ready = true;
        v.dark = darkness(frames_, leaving_);
        v.mode = page_.sure ? TrainMode::Sure : TrainMode::List;
        v.stat = stat_;
        v.money = facts_.money, v.money_word = money_word_;
        v.player = page_.player, v.yes = page_.yes;
        const Shirt worn = shirt(memory);
        int drawn = 0;
        for (int i = 0; i < kTrainPlayers; i++) {
            const std::optional<Person> who = facts_.players[i] ? person(memory, entry_of(memory, facts_.players[i])) : std::nullopt;
            if (!who) continue;
            TrainPlayer &out = v.players[i];
            drawn += read_player(*who, worn, drawn < 3, out.who);
            out.stat = now_[i], out.room = facts_.room[i], out.price = facts_.price[i], out.lowers = lowers_[i];
            out.why = train::why(facts_, i);
        }
    }
    void closed() override { forget_portraits(); }

    train::Page page_;
    train::Facts facts_;
    int stat_ = 0, now_[kTrainPlayers] = {}, lowers_[kTrainPlayers] = {};
    uint32_t line_[kTrainPlayers] = {}; // in the game's list
    int frames_ = 0, leaving_ = 0;
    bool train_ = false;
    std::string money_word_;
} choice;

// --- What it gave -------------------------------------------------------------------------------------------------

class GivenScreen final : public PageScreen<TrainView> {
public:
    GivenScreen() : PageScreen(kGiven) {}

private:
    bool wanted(uint32_t) const override { return train::is_spot(memory.u8(kSpot)); }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            leaving_ = 0;
            if (news == News::Opened) frames_ = 0;
        }
        from_ = screen;
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (--leaving_ == 0) mem::write32(screen + kState, kGivenLeaving);
            return;
        }
        if (frames_ < kFadeFrames || (!(in.pressed & (team::kA | team::kB)) && in.area != kTrainOk)) return;
        sound(game, list::kSoundOk);
        leaving_ = kFadeFrames;
    }

    void describe(TrainView &v) override {
        v = {};
        v.dark = darkness(frames_, leaving_);
        const uint32_t spot = memory.u32(from_ + kTrainedSpot);
        const std::optional<Person> who = person(memory, entry_of(memory, memory.u16(from_ + kTrained)));
        if (!who || !train::is_spot(spot)) return;
        v.ready = true;
        v.mode = TrainMode::Done;
        v.stat = int(spot) - 1;
        read_player(*who, shirt(memory), true, v.who);
        for (int k = 0; k < kTrainStats; k++) v.before[k] = v.after[k] = stat_of(who->entry, k);
        v.before[v.stat] = int(memory.u32(from_ + kBefore)), v.after[v.stat] = int(memory.u32(from_ + kAfter));
        if (const uint32_t other = memory.u32(from_ + kLoweredSpot); train::is_spot(other) && memory.u32(from_ + kLoweredBefore) && memory.u32(from_ + kLoweredAfter))
            v.before[other - 1] = int(memory.u32(from_ + kLoweredBefore)), v.after[other - 1] = int(memory.u32(from_ + kLoweredAfter));
        v.full = memory.u32(from_ + kFull) != 0;
    }
    void closed() override { forget_portraits(); }

    uint32_t from_ = 0;
    int frames_ = 0, leaving_ = 0;
} given;

} // namespace

void install() { choice.install(), given.install(); }
bool shown(TrainView &out) { return choice.shown(out) || given.shown(out); }
void press(int area) { choice.press(area), given.press(area); } // the closed one forgets it as it opens

} // namespace game::train_page
