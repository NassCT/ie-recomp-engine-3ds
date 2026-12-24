// The page of the shirts (shirts_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "shirts_page.h"

#include <algorithm>

#include "frontend/frontend.h"
#include "hidden_sprites.h"
#include "list_rules.h"
#include "native_page.h"
#include "roster.h"
#include "team_rules.h"
#include "team_view.h"

namespace game::shirts_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kShirts = {
    .cls = 0x00F3E478u,
    .opening = kModule + 0xE8834u,
    .frame = kModule + 0xE8B78u,
    .closing = kModule + 0xE9114u,
    .keys = kModule + 0xE8280u,
    .touch = kModule + 0xE920Cu,
    .size = 0x1E0,
    .ready = 5,
    .state_size = 1,
    .plain = 1, // the list; the others are questions
};
constexpr uint32_t kState = 0x10, kLeaving = 6, kLeaveTo = 0x0C; // 0: the field

// The list (its line, how many), the shirts it has, four bytes each: the item first, then who tries them on and how.
constexpr uint32_t kList = 0x8C, kListCount = kList + 4, kItems = 0x148, kPlayer = 0x144, kKeeper = 0x15D;
constexpr uint32_t kMostShirts = 256, kRowsShown = 4; // the second as the game's arrows give it
// Its sprites, of which only the picture behind the player (+0x5C) is left: the help line's and the lines', the buttons', the
// list's.
constexpr struct { uint32_t at, count; } kSprites[] = {{0x20, 14}, {0x60, 3}, {0xAC, 17}};
// The team's own fields: trying a shirt on changes the first, which leaving without a choice puts back.
constexpr uint32_t kTeamTried = 0x28, kTeamHome = 0x2C, kTeamChosen = 0x40, kTeamUsual = 0x26;
constexpr uint32_t kTriedBefore = 0x15A, kHomeBefore = 0x15C;

constexpr uint32_t kSide = kModule + 0x19492Cu, kTeam = kModule + 0x1940B4u; // (); (the team and its library, which)
constexpr uint32_t kSelect = kModule + 0x13E1B8u; // (screen, list, line, rows, 1: the bar beside it as well): moved
constexpr uint32_t kTryOn = kModule + 0x13E53Cu;  // (screen, who, the look)
constexpr uint32_t kChoose = kModule + 0xE5ECCu;  // (screen)
constexpr uint32_t kSoundChoose = 6, kSoundMove = 8;

// What the scene manager asked for, its number at +8. Before some matches with another console it asks for a shirt here:
// the screen then has questions of its own, and stays the game's.
constexpr uint32_t kRequest = 8, kNumber = 8, kBeforeAMatch[] = {0x0F, 0x1E};

class ShirtsScreen final : public PageScreen<ShirtsView> {
public:
    ShirtsScreen() : PageScreen(kShirts) {}
    void hide(std::vector<int> &out) const { // what the game writes over the player
        if (frontend::game_frame_count() - drawn_at_ > 2 || !memory.readable(screen_, kShirts.size)) return;
        for (const auto &[at, sprites] : kSprites)
            for (uint32_t i = 0; i < sprites; i++)
                if (const uint32_t sprite = memory.u32(screen_ + at + 4 * i)) out.push_back(int(sprite));
    }

private:
    bool wanted(uint32_t screen) const override {
        const uint32_t request = memory.u32(screen + kRequest);
        return memory.readable(request, kNumber + 1) && std::ranges::count(kBeforeAMatch, memory.u8(request + kNumber)) == 0;
    }

    int count() const {
        const uint32_t items = memory.u32(screen_ + kItems), all = std::min(memory.u32(screen_ + kListCount), kMostShirts);
        return items && memory.readable(items, std::max(4 * all, 4u)) ? int(all) : 0;
    }
    uint32_t item_of(int line) const { return memory.u16(memory.u32(screen_ + kItems) + 4 * uint32_t(line)); }
    uint16_t look_of(int line) const {
        const std::optional<Item> shirt = item(memory, item_of(line));
        return shirt ? shirt->number : uint16_t(0);
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        screen_ = screen;
        drawn_at_ = frontend::game_frame_count();
        if (news != News::None) leaving_ = 0;
        if (news == News::Opened) frames_ = 0;
        const uint32_t team = game(kTeam, {kMatch, game(kSide, {})});
        worn_ = memory.u16(team + kTeamChosen);
        if (!worn_) worn_ = memory.u16(screen + kTriedBefore);
        if (!worn_) worn_ = memory.u16(team + kTeamUsual);
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (--leaving_) return;
            write16(screen + kLeaveTo, 0), write16(screen + kLeaveTo + 2, 0);
            write8(screen + kState, kLeaving);
            return;
        }
        uint32_t pressed = in.pressed;
        switch (in.area) {
            case -1: break;
            case kShirtsBack: pressed = team::kB; break;
            case kShirtsWear: pressed = team::kA; break;
            case kShirtsKeeper: pressed = team::kX; break;
            case kShirtsPlayerBefore: pressed = team::kLeft; break;
            case kShirtsPlayerNext: pressed = team::kRight; break;
            case kTeamPrevious: pressed = team::kUp; break;
            case kTeamNext: pressed = team::kDown; break;
            default:
                if (const int line = in.area - kShirtsLine; line >= 0 && line < count() && line != int(memory.u32(screen + kList))) {
                    if (!game(kSelect, {screen, screen + kList, uint32_t(line), kRowsShown, 1})) break;
                    sound(game, kSoundMove);
                    game(kTryOn, {screen, memory.u16(screen + kPlayer), look_of(line)});
                }
        }
        if (frames_ < kFadeFrames) return;
        if (pressed & team::kA) { // as the game does, with the page's fade before it closes
            sound(game, kSoundChoose);
            game(kChoose, {screen});
            leaving_ = kFadeFrames;
        } else if (pressed & team::kB) {
            sound(game, list::kSoundBack);
            write16(team + kTeamTried, memory.u16(screen + kTriedBefore));
            write8(team + kTeamHome, memory.u8(screen + kHomeBefore));
            leaving_ = kFadeFrames;
        } else {
            game(kShirts.keys, {screen, pressed}); // the arrows, who tries it on: the game's own, which also repeats them
        }
    }

    void describe(ShirtsView &v) override {
        v = {};
        v.ready = true;
        v.dark = darkness(frames_, leaving_);
        for (int i = 0; i < count(); i++) v.lines.push_back({item_name(item_of(i)), look_of(i) == worn_});
        v.line = std::clamp(int(memory.u32(screen_ + kList)), 0, std::max(int(v.lines.size()) - 1, 0));
        if (!v.lines.empty()) v.about = item_words(item_of(v.line));
        if (const uint32_t who = entry_of(memory, memory.u16(screen_ + kPlayer))) v.player = nickname(memory, who);
        v.keeper = memory.u8(screen_ + kKeeper);
    }
    void closed() override { drawn_at_ = -100; }

    uint32_t screen_ = 0;
    int frames_ = 0, leaving_ = 0;
    uint16_t worn_ = 0; // the look of the shirt our team has
    int drawn_at_ = -100;
} screen;

} // namespace

void install() {
    screen.install();
    hidden_sprites::add_source([](std::vector<int> &out) { screen.hide(out); });
}
bool shown(ShirtsView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::shirts_page
