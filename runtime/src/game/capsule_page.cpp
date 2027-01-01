// The page of the capsule machines (capsule_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "capsule_page.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "cartridge_files.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "team_rules.h"

namespace game::capsule_page {
namespace {

using namespace native;
using namespace roster;

// What the screen is doing, a byte. Its menu, asked every frame, goes from those that wait for nobody to the next.
enum State : uint32_t {
    kOpening = 1, kChoosing = 2, kInserting = 3, kInserted = 4, kTurning = 5, kFalling = 6, kFallen = 7, kOpened = 8,
    kAskCall = 9, kAskSure = 10, // call them? really not?
    kItem = 11, kTaking = 13 // 12, nothing in the capsule: the handle does not turn then
};

constexpr Screen::Where kMachine = {
    .cls = 0x00F3E388u,
    .opening = kModule + 0xE0320u,
    .frame = kModule + 0xE0878u,
    .closing = kModule + 0xE3770u,
    .keys = kModule + 0xDFFACu,
    .touch = kModule + 0xE3950u,
    .size = 0x298,
    .ready = kOpening,
    .state = 0x1F6,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};

// Of the screen.
constexpr uint32_t kComment = 0x34; // -> what it says of the capsule
constexpr uint32_t kBusy = 0x118; // how much it still has to show before it listens
constexpr uint32_t kYes = 0x17D; // the answer under the cursor
constexpr uint32_t kCoins = 0x1FC, kNumber = 0x202, kCoin = 0x203; // a byte for each coin; the machine
constexpr uint32_t kPlayer = 0x204, kWonItem = 0x210;
constexpr uint32_t kHandleTurned = 0x22A, kResult = 0x22D, kCanTurn = 0x22E;
constexpr uint8_t kRare = 2, kResultItem = 3; // kResult: 1 a player

// CapsulePoint.dat: a machine a line, its name first. The number of a machine is ten times its line, and 1.
constexpr size_t kPointLine = 36, kPointName = 32;

// Of the game's texts. "%s": the player or the item.
constexpr uint16_t kCoinNames = 832, kRareWords = 583, kCallThem = 582, kCallRare = 584, kReceived = 585, kSureNot = 759;

constexpr uint32_t kStats = 0x74u; // of a player's entry, a byte each

// The name in its place, and what follows its sentence on another line.
std::string with(std::string words, const std::string &name) {
    const size_t at = words.find("%s");
    if (at == std::string::npos) return words;
    words.replace(at, 2, name);
    const size_t stop = words.find_first_of(".!", at + name.size()), space = stop == std::string::npos ? stop : words.find(' ', stop);
    if (space != std::string::npos) words[space] = '\n';
    return words;
}

class MachineScreen final : public PageScreen<CapsuleView> {
public:
    MachineScreen() : PageScreen(kMachine) {}

private:
    uint8_t at(uint32_t offset) const { return memory.u8(from_ + offset); }
    uint32_t state() const { return at(kMachine.state); }

    void frame(const Game &game, uint32_t screen, News news, const Input &) override {
        from_ = screen;
        if (news != News::None) {
            want_ = -1, answer_ = -1, waited_ = 0, said_ = 0;
            const size_t line = at(kNumber) / 10u;
            name_ = file_text(translated_file("logic/CapsulePoint.dat"), line * kPointLine, kPointName);
            for (int i = 0; i < kCapsuleCoins; i++) coin_names_[i] = text(game, uint16_t(kCoinNames + i));
        }
        speak(game);
    }

    // What the player does, one button at a time in this order; none while the machine is busy.
    uint32_t gives(uint32_t screen, const Input &in) override {
        free_ = !memory.u32(screen + kBusy) && !memory.u8(kFading) && !memory.u8(kFading + 8);
        if (!free_) return 0;
        uint32_t buttons = in.area >= 0 ? click(in.area) : pending() ? 0 : in.pressed;
        if (state() == kChoosing && buttons & (team::kUp | team::kDown)) buttons |= buttons & team::kDown ? team::kRight : team::kLeft; // the page has them one below the other
        for (const uint32_t one : {uint32_t(team::kA), uint32_t(team::kB), uint32_t(team::kRight), uint32_t(team::kLeft)})
            if (buttons & one) return one;
        return pending() ? follow() : 0;
    }

    bool asking() const { return state() == kAskCall || state() == kAskSure; }
    bool pending() const { return want_ >= 0 || answer_ >= 0; }

    // The mouse chooses a coin or an answer, which its menu goes to with the arrows.
    uint32_t click(int area) {
        want_ = answer_ = -1, waited_ = 0;
        if (area == kCapsuleOk) return team::kA;
        if (area == kCapsuleBack) return team::kB;
        if (asking() && (area == kCapsuleYes || area == kCapsuleNo)) answer_ = area == kCapsuleYes;
        if (state() == kChoosing && area >= kCapsuleCoin && area < kCapsuleCoin + kCapsuleCoins) {
            if (area - kCapsuleCoin == at(kCoin)) return team::kA;
            want_ = area - kCapsuleCoin;
        }
        return 0;
    }
    uint32_t follow() {
        constexpr int kLongest = 60; // frames: the menu went elsewhere
        const bool lost = ++waited_ > kLongest || (want_ >= 0 && state() != kChoosing) || (answer_ >= 0 && !asking());
        if (lost || want_ == at(kCoin)) return want_ = answer_ = -1, 0;
        if (want_ >= 0) return (want_ + kCapsuleCoins - at(kCoin)) % kCapsuleCoins == 1 ? team::kRight : team::kLeft;
        if (answer_ != (at(kYes) == 1)) return team::kRight;
        answer_ = -1;
        return team::kA;
    }

    static CapsuleStep step_of(uint32_t state, bool turned) {
        switch (state) {
            case kInserted: return CapsuleStep::Inserted;
            case kTurning: return turned ? CapsuleStep::Turning : CapsuleStep::Inserted;
            case kFalling: case kFallen: return CapsuleStep::Fallen;
            case kAskCall: case kAskSure: return CapsuleStep::Player;
            case kItem: case kTaking: return CapsuleStep::Item;
            default: return CapsuleStep::Choose;
        }
    }

    // The words of the step, read once: what the game calls the player and the item is found then too.
    void speak(const Game &game) {
        const uint32_t now = state();
        CapsuleStep step = step_of(now, at(kHandleTurned) != 0);
        if (now == kOpened) step = at(kResult) == kResultItem ? CapsuleStep::Item : CapsuleStep::Player;
        frames_ = step == step_ ? frames_ + 1 : 0;
        if (now == said_ && step == step_) return;
        said_ = now, step_ = step;
        const uint8_t result = at(kResult);
        words_.clear(), item_.clear(), item_kind_ = 0;
        if (step == CapsuleStep::Fallen && now == kFallen) {
            const uint32_t comment = memory.u32(from_ + kComment);
            words_ = result == kRare ? with(text(game, kRareWords), {}) : comment ? with(letters(memory, comment, 128), {}) : std::string();
        } else if (step == CapsuleStep::Item) {
            const uint32_t won = memory.u16(from_ + kWonItem);
            const std::optional<Item> what = item(memory, won);
            item_ = item_name(won), item_kind_ = what ? what->kind : 0;
            words_ = with(text(game, kReceived), item_);
        } else if (step == CapsuleStep::Player) {
            const uint32_t entry = entry_of(memory, memory.u16(from_ + kPlayer));
            words_ = with(text(game, now == kAskSure ? kSureNot : result == kRare ? kCallRare : kCallThem), entry ? nickname(memory, entry) : std::string());
        }
    }

    void describe(CapsuleView &v) override {
        v = {};
        v.ready = true;
        v.dark = 1 - light();
        v.step = step_, v.frames = frames_;
        v.name = name_, v.words = words_;
        v.free = free_, v.empty = state() == kInserted && !at(kCanTurn);
        v.coin = std::min<int>(at(kCoin), kCapsuleCoins - 1);
        for (int i = 0; i < kCapsuleCoins; i++) v.coins[i] = at(kCoins + uint32_t(i)), v.coin_name[i] = coin_names_[i];
        v.asks = asking(), v.yes = at(kYes) == 1;
        v.item = item_, v.item_kind = item_kind_;
        if (step_ != CapsuleStep::Player) return;
        const std::optional<Person> who = person(memory, entry_of(memory, memory.u16(from_ + kPlayer)));
        if (!who) return;
        v.who.uid = who->uid, v.who.name = nickname(memory, who->entry);
        v.who.position = who->position, v.who.element = who->element, v.who.level = who->level;
        Portrait face;
        portrait(memory, *who, shirt(memory), true, face);
        v.who.picture_id = face.id, v.who.picture = std::move(face.picture);
        v.full_name = roster::name(memory, who->entry);
        constexpr size_t kProfile = 256;
        v.about = file_text(translated_file("logic/unitbase.STR"), who->profile * kProfile, kProfile);
        for (int i = 0; i < kCapsuleStats; i++) v.stats[i] = memory.u8(who->entry + kStats + uint32_t(i));
        v.fp = who->fp_max, v.tp = who->tp_max;
    }
    void closed() override { forget_portraits(); }

    uint32_t from_ = 0, said_ = 0;
    bool free_ = false;
    int want_ = -1, answer_ = -1, waited_ = 0; // the coin and the answer clicked, on their way
    CapsuleStep step_ = CapsuleStep::Choose;
    int frames_ = 0, item_kind_ = 0;
    std::string name_, coin_names_[kCapsuleCoins], words_, item_;
} screen;

} // namespace

void install() { screen.install(); }
bool shown(CapsuleView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::capsule_page
