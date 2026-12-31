// The page of the techniques index (binder_page.h). Its rules are binder_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "binder_page.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "binder_rules.h"
#include "cartridge_files.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"

namespace game::binder_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kIndex = {
    .cls = 0x00F3F7C0u,
    .opening = kModule + 0x1CB2B8u,
    .frame = kModule + 0x1CB59Cu,
    .closing = kModule + 0x1CBFE8u,
    .keys = kModule + 0x1CADA0u,
    .touch = kModule + 0x1CCA00u,
    .size = 0x3500,
    .ready = 10,
    .others = 1u << 6 | 1u << 7 | 1u << 8 | 1u << 9 | 1u << 11 | 1u << 12, // its list, who knows a technique
    .state = 208,
    .state_size = 1,
    .plain = ~0u,
    .themed = true,
};

// Of the screen.
constexpr uint32_t kState = 208, kLeaving = 13;
constexpr uint32_t kCount = 242, kPeople = 246, kMostPeople = 100; // how many techniques; the club, by uid, the team first
constexpr uint32_t kLines = 3276, kLineSize = 18, kMostLines = 388;
// Of a line: the technique, its manual, then at +5 its kind, the partners (the top bit: known), who know it, manuals in the
// bag, its place in each sort, and what the index says of it.
constexpr uint32_t kManual = 2, kKind = 5, kKnown = 7, kPlayers = 8, kManuals = 9, kOrder = 10, kAbout = 16;
constexpr int kKinds[kBinderTabs] = {3, 1, 2, 4, 5}; // of a technique's record, less 4, in the order of the game's screen

binder::Book read_book(uint32_t screen) {
    binder::Book out;
    const uint32_t count = std::min<uint32_t>(memory.u16(screen + kCount), kMostLines);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t at = screen + kLines + i * kLineSize;
        const auto *const tab = std::find(std::begin(kKinds), std::end(kKinds), memory.u8(at + kKind) - 4);
        if (tab == std::end(kKinds)) continue;
        binder::Entry e;
        e.technique = memory.u16(at), e.manual = memory.u16(at + kManual), e.about = memory.u16(at + kAbout);
        for (uint32_t k = 0; k < uint32_t(kBinderSorts); k++) e.order[k] = int16_t(memory.u16(at + kOrder + 2 * k));
        e.tab = uint8_t(tab - std::begin(kKinds));
        e.known = memory.u8(at + kKnown) & 0x80;
        e.players = memory.u8(at + kPlayers), e.manuals = memory.u8(at + kManuals);
        out.push_back(e);
    }
    return out;
}

class IndexScreen final : public PageScreen<BinderView> {
public:
    IndexScreen() : PageScreen(kIndex) {}

private:
    // The technique under the cursor, none when nothing is known of it.
    const binder::Entry *chosen() const {
        const std::vector<int> list = binder::list_of(book_, page_.tab, page_.sort);
        if (size_t(page_.at.line) >= list.size()) return nullptr;
        const binder::Entry &e = book_[size_t(list[size_t(page_.at.line)])];
        return e.known ? &e : nullptr;
    }
    int first_known() const { // where a list opens
        const std::vector<int> list = binder::list_of(book_, page_.tab, page_.sort);
        const auto at = std::find_if(list.begin(), list.end(), [&](int i) { return book_[size_t(i)].known; });
        return at == list.end() ? 0 : int(at - list.begin());
    }
    void who_knows(uint32_t screen) {
        people_.clear();
        const binder::Entry *const e = chosen();
        for (uint32_t i = 0; e && i < kMostPeople; i++) {
            const uint32_t uid = memory.u16(screen + kPeople + 2 * i);
            const std::optional<Person> who = uid ? person(memory, entry_of(memory, uid)) : std::nullopt;
            if (who && std::find(std::begin(who->techniques), std::end(who->techniques), e->technique) != std::end(who->techniques)) people_.push_back(*who);
        }
    }
    int pages() const { return (int(people_.size()) + kBinderPeople - 1) / kBinderPeople; }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            page_ = {};
            leaving_ = 0;
            if (news == News::Opened) frames_ = 0;
            book_ = read_book(screen);
            page_.at.line = int16_t(first_known());
        }
        binder::keep_in_range(page_, book_, 0xFF);
        who_knows(screen);
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (--leaving_ == 0) write8(screen + kState, kLeaving);
        } else if (frames_ >= kFadeFrames && (in.area >= 0 || in.pressed || in.repeated)) {
            const int tab = page_.tab;
            const list::Result r = in.area >= 0 ? binder::click(page_, book_, pages(), in.area) : binder::press(page_, book_, pages(), in.pressed, in.repeated);
            sound(game, uint32_t(r.sound));
            if (page_.tab != tab) page_.at.line = int16_t(first_known());
            if (r.leave) leaving_ = kFadeFrames;
            binder::keep_in_range(page_, book_, 0xFF);
            who_knows(screen);
        }
        binder::keep_in_range(page_, book_, pages());
    }

    void describe(BinderView &v) override;
    void closed() override { forget_portraits(); }

    binder::Page page_;
    binder::Book book_;
    std::vector<Person> people_; // who know the technique under the cursor
    int frames_ = 0, leaving_ = 0;
} screen;

BinderLine line_shown(const binder::Entry &e) {
    BinderLine out;
    const std::optional<Technique> of = technique(memory, e.technique);
    if (!of || !e.known) return out;
    out.known = true;
    out.name = technique_name(*of);
    out.element = of->element, out.cost = of->kind == 5 ? 0 : of->cost, out.sign = of->sign;
    out.players = e.players, out.manuals = e.manuals;
    return out;
}

void IndexScreen::describe(BinderView &v) {
    v = {};
    v.ready = true;
    v.dark = darkness(frames_, leaving_);
    v.tab = page_.tab, v.sort = page_.sort, v.line = page_.at.line, v.scroll = page_.at.scroll;
    v.page = page_.people, v.pages = pages();
    const std::vector<int> list = binder::list_of(book_, page_.tab, page_.sort);
    v.count = int(list.size());
    v.known = int(std::count_if(list.begin(), list.end(), [&](int i) { return book_[size_t(i)].known; }));
    for (int i = 0; i < kBinderLines && v.scroll + i < v.count; i++) v.shown[i] = line_shown(book_[size_t(list[size_t(v.scroll + i)])]);
    const binder::Entry *const e = chosen();
    if (!e) return;
    v.chosen = line_shown(*e);
    v.about = file_text(translated_file("logic/sp_binder.STR"), e->about, 160);
    const Shirt worn = shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    for (size_t i = size_t(page_.people * kBinderPeople); i < people_.size() && v.people.size() < size_t(kBinderPeople); i++) {
        const Person &who = people_[i];
        TeamPlayer &out = v.people.emplace_back();
        out.uid = who.uid;
        out.name = nickname(memory, who.entry);
        out.position = who.position, out.element = who.element, out.level = who.level;
        Portrait face;
        unpacked += portrait(memory, who, worn, unpacked < 3, face);
        out.picture_id = face.id;
        out.picture = std::move(face.picture);
    }
}

} // namespace

void install() { screen.install(); }
bool shown(BinderView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::binder_page
