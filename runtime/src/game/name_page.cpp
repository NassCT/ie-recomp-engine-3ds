// The page of the entry of a name (name_page.h). The game's screen goes on behind it: a key of the page, or a letter typed
// on the player's keyboard, is given to its own function for a key, as its button B does, so the letters it has, the
// sounds, the names it refuses and what follows are the game's.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "name_page.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <string_view>

#include "frontend/ie3_save.h"
#include "hle/service.h"
#include "list_rules.h"
#include "native_page.h"
#include "team_rules.h"
#include "team_view.h"

namespace game::name_page {
namespace {

using namespace native;
using namespace name;
using enum team::Key;

constexpr uint32_t kReady = 4;
constexpr uint8_t kFrench = 2; // of the console's languages
constexpr Screen::Where kWhere = {
    .cls = 0x00F3EF44u,
    .opening = kModule + 0x1A58FCu,
    .frame = kModule + 0x1A5C0Cu,
    .closing = kModule + 0x1A5DB8u,
    .keys = kModule + 0x1A52ACu,
    .touch = kModule + 0x1A6F4Cu,
    .size = 0x294,
    .ready = kReady,
    .state = 0x1C,
    .state_size = 1,
    .plain = ~0u,
    .themed = true,
};

// Of the screen: what it shows and will show (0 the keys, then a word of the game), the cursor (what it is on, the square,
// the letter there), the capital of one letter, the most letters, which keyboard, the three of them.
constexpr uint32_t kMode = 0x1D, kNextMode = 0x1E, kCursor = 0x4C, kCursorAt = 0x50, kLetter = 0x58, kShift = 0x5C, kMost = 0x64, kKeyboard = 0x68, kKeyboards = 0x23C;
enum Mode : uint8_t { kKeys, kRefused, kWrong, kCorrect };
enum On : uint8_t { kOnKey = 1, kOnOk = 4 };
enum Keyboard : uint8_t { kSmall, kCapital, kOther };
// The name: what it is for, how long in bytes, its letters, whether it may be empty.
constexpr uint32_t kUse = kAsked + 4, kLength = kAsked + 8, kName = kAsked + 12, kMayBeEmpty = kAsked + 270;
constexpr int kMostBytes = 32;
bool two_bytes(uint8_t c) { return (c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC); }
// A new team cannot be left without a name; from 4 on, the game's own page is the one of a password.
enum Use : uint8_t { kForPlayer = 0, kForNewTeam = 2, kForTeam = 3, kPasswords = 4 };

namespace code {
constexpr uint32_t kPutCursor = kModule + 0x1A338Cu; // (screen, column, line, screen + kCursor)
constexpr uint32_t kGiveKey = kModule + 0x1A2EECu; // (screen): the letter of the cursor
constexpr uint32_t kOk = kModule + 0x1A4B44u, kBack = kModule + 0x1A5F48u; // (screen)
} // namespace code

using Squares = std::array<uint16_t, kSquares>;
Squares squares(uint32_t screen, uint32_t keyboard) {
    Squares out{};
    const uint32_t at = memory.u32(screen + kKeyboards + 12 * std::min(keyboard, uint32_t(kOther)));
    for (size_t i = 0; at && memory.readable(at, 2 * kSquares) && i < out.size(); i++) {
        const uint16_t c = memory.u16(at + 2 * uint32_t(i));
        out[i] = two_bytes(uint8_t(c)) || c >= 0xA000 ? c : uint8_t(c); // a letter of one byte is there twice
    }
    return out;
}

std::string in_window(uint16_t letter) {
    const uint8_t bytes[2] = {uint8_t(letter), uint8_t(letter >> 8)};
    return letter == ' ' ? " " : frontend::ie3_save::decode_ie3_text(bytes, two_bytes(bytes[0]) ? 2 : 1);
}
bool does(uint16_t letter) { return (letter & 0xFF) == 0x82 && letter >= kAllCapitals; } // a key that writes nothing

std::string utf8(char32_t c) {
    if (c < 0x80) return {char(c)};
    if (c < 0x800) return {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
    return {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
}

// A letter as the game writes it, 0: none of its keyboards has it. One it does not have loses its accent.
uint16_t to_game(uint32_t screen, char32_t typed) {
    if (typed == ' ') return kSpace;
    const auto find = [&](char32_t c) -> uint16_t {
        const std::string wanted = utf8(c);
        for (const uint32_t keyboard : {kSmall, kCapital, kOther})
            for (const uint16_t letter : squares(screen, keyboard))
                if (letter && letter != ' ' && !does(letter) && in_window(letter) == wanted) return letter;
        return 0;
    };
    if (const uint16_t letter = find(typed)) return letter;
    static constexpr std::u32string_view kAccented = U"àâäáãåçéèêëíìîïñóòôöõúùûüýÿÀÂÄÁÃÅÇÉÈÊËÍÌÎÏÑÓÒÔÖÕÚÙÛÜÝ’";
    static constexpr std::u32string_view kPlain = U"aaaaaaceeeeiiiinooooouuuuyyAAAAAACEEEEIIIINOOOOOUUUUY'";
    static_assert(kAccented.size() == kPlain.size());
    const size_t i = kAccented.find(typed);
    return i == std::u32string_view::npos ? uint16_t(0) : find(kPlain[i]);
}

class NameScreen final : public PageScreen<NameView> {
public:
    NameScreen() : PageScreen(kWhere) {}

private:
    bool wanted(uint32_t) const override { return look() != 0; } // the page exists in the themes alone

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        from_ = screen;
        if (news == News::Opened) frames_ = 0;
        if (news != News::None) leaving_ = 0;
        frames_ = std::min(frames_ + 1, 100);
        read(screen);
        const uint8_t mode = memory.u8(screen + kMode);
        if (frames_ < kFadeFrames || mode != memory.u8(screen + kNextMode)) return;
        if (mode != kKeys) { // what the game says: its own A ends it
            if (in.area == kNameSaid || in.area == kNameOk || in.area == kNameBack || in.pressed & (kA | kB | kSelect)) game(kWhere.keys, {screen, kA, 0});
            return;
        }
        if (leaving_) {
            if (--leaving_ == 0) game(code::kBack, {screen});
            else leaving_ = std::max(leaving_, 1);
            return;
        }
        if (in.area >= kTeamType) {
            const uint16_t letter = to_game(screen, char32_t(in.area - kTeamType));
            return letter ? give(game, screen, letter) : sound(game, list::kSoundNo);
        }
        if (in.area >= kNameKey && in.area < kNameKey + int(keys_.size())) return use(game, screen, keys_[size_t(in.area - kNameKey)]);
        if (in.area == kNameOk || in.pressed & kSelect) return ok(game, screen);
        if (in.area == kNameErase || in.pressed & kX) return give(game, screen, kErase);
        if (in.area == kNameBack || in.pressed & kB) {
            if (can_leave()) leaving_ = kFadeFrames;
            return;
        }
        if (in.area == kNameCapitals || in.pressed & kY) return capitals(game, screen);
        const int dx = in.repeated & kRight ? 1 : in.repeated & kLeft ? -1 : 0, dy = in.repeated & kDown ? 1 : in.repeated & kUp ? -1 : 0;
        if (dx || dy) {
            put(game, screen, keys_[size_t(next(keys_, cursor_, dy ? 0 : dx, dy))]);
            return sound(game, list::kSoundMove);
        }
        if (in.pressed & kA) use(game, screen, keys_[size_t(cursor_)]);
    }

    static bool can_confirm() { return memory.u8(kName) && (memory.u32(kLength) || memory.u8(kMayBeEmpty)); } // as the game's own keys check it
    static bool can_leave() { return memory.u8(kUse) != kForNewTeam; }

    void read(uint32_t screen) {
        keyboard_ = std::min<uint8_t>(memory.u8(screen + kKeyboard), kOther);
        const Squares shown = squares(screen, keyboard_), plain = keyboard_ == kSmall ? shown : squares(screen, kSmall);
        keys_ = keys(shown.data(), plain.data(), keyboard_ == kOther, hle::console_identity().language == kFrench);
        cursor_ = 0;
        for (size_t i = 0; i < keys_.size(); i++) {
            const Key &k = keys_[i];
            const bool here = memory.u8(screen + kCursor) != kOnKey ? k.kind == KeyKind::Ok
                                                                   : k.kind != KeyKind::Ok && k.column == int(memory.u32(screen + kCursorAt)) && k.line == int(memory.u32(screen + kCursorAt + 4));
            if (here) cursor_ = int(i);
        }
    }

    void put(const Game &game, uint32_t screen, const Key &k) {
        if (k.kind == KeyKind::Ok) write8(screen + kCursor, kOnOk);
        else game(code::kPutCursor, {screen, uint32_t(k.column), uint32_t(k.line), screen + kCursor});
    }
    void use(const Game &game, uint32_t screen, const Key &k) {
        if (k.kind == KeyKind::Ok) return ok(game, screen);
        put(game, screen, k);
        if (k.kind == KeyKind::Capitals) capitals(game, screen);
        else give(game, screen, k.letter);
    }
    // The letter of the cursor for a moment, as the game's B does to erase.
    void give(const Game &game, uint32_t screen, uint16_t letter) {
        const uint16_t was = memory.u16(screen + kLetter);
        write16(screen + kLetter, two_bytes(uint8_t(letter)) ? letter : uint16_t(letter * 0x101)); // one byte: twice, as on the keyboard
        game(code::kGiveKey, {screen});
        write16(screen + kLetter, was);
    }
    // One, all, none.
    void capitals(const Game &game, uint32_t screen) {
        if (keyboard_ == kOther) return;
        give(game, screen, keyboard_ == kSmall ? kOneCapital : kAllCapitals); // the second turns the capital of one letter into all, then all off
    }
    void ok(const Game &game, uint32_t screen) {
        if (!can_confirm()) return sound(game, list::kSoundNo);
        write8(screen + kCursor, kOnOk);
        game(code::kOk, {screen});
    }

    void describe(NameView &v) override {
        v = {};
        v.ready = true;
        v.dark = darkness(frames_, leaving_);
        const uint8_t use = memory.u8(kUse), mode = memory.u8(from_ + kMode);
        v.use = use == kForPlayer ? NameUse::Player : use == kForNewTeam || use == kForTeam ? NameUse::Team : use >= kPasswords ? NameUse::Password : NameUse::Other;
        v.can_leave = can_leave(), v.can_confirm = can_confirm();
        v.most = std::clamp(int(memory.u32(from_ + kMost)), 1, 16);
        for (uint32_t i = 0; i < kMostBytes && memory.u8(kName + i);) {
            const uint32_t size = two_bytes(memory.u8(kName + i)) ? 2 : 1;
            v.letters.push_back(in_window(uint16_t(memory.u8(kName + i) | (size == 2 ? memory.u8(kName + i + 1) << 8 : 0))));
            i += size;
        }
        read(from_);
        v.accents = keyboard_ == kOther;
        v.one_capital = keyboard_ == kCapital && memory.u8(from_ + kShift);
        v.capitals = keyboard_ == kCapital && !v.one_capital;
        v.keys = keys_, v.cursor = cursor_;
        for (const Key &k : keys_) v.labels.push_back(k.kind == KeyKind::Letter ? in_window(k.letter) : "");
        if (mode == memory.u8(from_ + kNextMode)) v.word = mode == kRefused ? NameWord::Refused : mode == kWrong ? NameWord::Wrong : mode == kCorrect ? NameWord::Right : NameWord::None;
    }

    uint32_t from_ = 0;
    int frames_ = 0, leaving_ = 0;
    uint8_t keyboard_ = kSmall;
    std::vector<Key> keys_;
    int cursor_ = 0;
} page;

} // namespace

void install() { page.install(); }
bool shown(NameView &out) { return page.shown(out); }
void press(int area) { page.press(area); }

} // namespace game::name_page
