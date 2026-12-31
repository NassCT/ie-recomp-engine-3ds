// The page of the records (records_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "records_page.h"

#include <algorithm>

#include "list_rules.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "team_rules.h"
#include "units.h"

namespace game::records_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kRecords = {
    .cls = 0x00F3E400u,
    .opening = kModule + 0xE5500u,
    .frame = kModule + 0xE5888u,
    .closing = kModule + 0xE5AD4u,
    .keys = kModule + 0xE5420u,
    .touch = kModule + 0xE5D1Cu,
    .size = 0x4E8,
    .ready = 5,
    .themed = true,
};
constexpr uint32_t kState = 0x10, kLeaving = 6, kLeaveTo = 0x78; // of the screen: two words, 0 for the field

// What it counted when it opened: the best scorers and the most used, eight bytes each (who, their rank, how many), then
// the totals.
constexpr uint32_t kScorers = 0x424, kPlayers = 0x474, kTotals = 0x4C8;

// What the scene manager asked for, its number at +8. Two of them are the title's menus, where the records are those of a
// save: there the screen stays the game's, from its first picture to its last.
constexpr uint32_t kRequest = 8, kNumber = 8, kOfASave[] = {0x1B, 0x1D};

class RecordsScreen final : public PageScreen<RecordsView> {
public:
    RecordsScreen() : PageScreen(kRecords) {}

private:
    bool wanted(uint32_t screen) const override {
        const uint32_t request = memory.u32(screen + kRequest);
        return memory.readable(request, kNumber + 1) && std::ranges::count(kOfASave, memory.u8(request + kNumber)) == 0;
    }
    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        screen_ = screen;
        if (news != News::None) leaving_ = 0, left_ = false;
        if (news == News::Opened) frames_ = 0;
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (leaving_ > 1) leaving_--;
            else left_ = true; // black, until the game's screen closes
        } else if (frames_ >= kFadeFrames && (in.area == kRecordsBack || in.pressed & team::kB)) { // as the game's B
            sound(game, list::kSoundBack);
            for (const uint32_t at : {kLeaveTo, kLeaveTo + 2, kLeaveTo + 4, kLeaveTo + 6, kState + 2}) write16(screen + at, 0);
            write16(screen + kState, kLeaving);
            leaving_ = kFadeFrames;
        }
    }

    void describe(RecordsView &v) override;
    void closed() override { forget_portraits(); }

    uint32_t screen_ = 0;
    int frames_ = 0, leaving_ = 0;
    bool left_ = false;
} screen;

void RecordsScreen::describe(RecordsView &v) {
    v = {};
    v.ready = true;
    v.dark = left_ ? 1 : darkness(frames_, leaving_);
    const uint32_t totals = screen_ + kTotals;
    v.hours = memory.u16(totals), v.minutes = memory.u16(totals + 2);
    v.challenges = memory.u16(totals + 12), v.friendlies = memory.u16(totals + 14), v.recruited = memory.u16(totals + 16);
    v.members = memory.u8(totals + 18), v.won = memory.u8(totals + 19), v.index = memory.u8(totals + 20), v.shirts = memory.u8(totals + 21);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    const auto ranking = [&](uint32_t from, RecordsLine(&out)[kRecordsRanked]) {
        for (int i = 0; i < kRecordsRanked; i++, from += 8) {
            Unit who;
            const uint16_t uid = memory.u16(from) & 0xFFF, count = memory.u16(from + 4);
            if (!count || !find_unit(uid, who)) break;
            unpacked += show_unit(memory, who, shirt(memory), unpacked < 3, out[i].who);
            out[i].rank = memory.u16(from + 2), out[i].count = count;
        }
    };
    ranking(screen_ + kScorers, v.scorers);
    ranking(screen_ + kPlayers, v.players);
}

} // namespace

void install() { screen.install(); }
bool shown(RecordsView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::records_page
