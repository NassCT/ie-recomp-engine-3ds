// The page of the "Items" screen (items_page.h): the bag and the team read in the game's memory, its library called to
// give an item or throw one away, and what the page shows. Its rules are items_rules.h, the same as in the DS games'
// engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "items_page.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <vector>

#include "items_rules.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"

namespace game::items_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kItems = {
    .cls = 0x00F3CF78u,
    .opening = kModule + 0x79AECu,
    .frame = kModule + 0x79DB0u,
    .closing = kModule + 0x7A58Cu,
    .keys = kModule + 0x7984Cu,
    .touch = kModule + 0x7A7B4u,
    .size = 0xD00,
    .ready = 7,
    .aside = 10, // a map, a ticket: the event that says what it opens
    .themed = true,
};

constexpr uint32_t kState = 0x10, kNext = 124, kLeaving = 8; // two next screens, 0: back to the menu
constexpr uint32_t kUsedFrom = 8; // of the screen: the events are given it
constexpr uint32_t kOrder = 2948, kOrderCount = 2952; // the order the game lists every item in (logic/itemsortlist.dat)
constexpr uint32_t kInMatch = kMatch + 0x88C; // the team is in a match: what is used there is counted

constexpr uint32_t kEvents = 0x08B2BC0Cu, kFirstEvent = 35500000; // the event of each map or ticket, by its number

namespace code {
constexpr uint32_t kUse = kModule + 0xCEE4u; // (the team, who, the item, 0)
constexpr uint32_t kDiscard = kModule + 0x16C804u; // (the team, the item, how many, 0)
constexpr uint32_t kEventClear = kModule + 0x16D9E8u, kEventAsk = kModule + 0x18AB74u, kEventStart = kModule + 0x160638u;
} // namespace code

// --- What the page keeps, on the game's thread -------------------------------------------------------------------

items::Page g_page;
int g_frames = 0, g_leaving = 0;
items::Leave g_leave = items::Leave::No;
struct {
    int fresh = 0, to = 0, fp = 0, tp = 0; // the last gift
} g_gift;

// Where the list was when another of the menu's screens was opened from it.
struct {
    uint8_t tab = 0;
    int16_t line = 0, scroll = 0;
} g_shown;

items::Facts look(uint32_t screen, int tab) {
    items::Facts f;
    const uint32_t order = memory.u32(screen + kOrder), count = memory.u16(screen + kOrderCount);
    if (order && memory.readable(order, 2 * count))
        for (uint32_t i = 0; i < count && f.count < items::kMostLines; i++) {
            const uint16_t id = memory.u16(order + 2 * i);
            const int owned = item_count(memory, id);
            if (!owned) continue;
            const std::optional<Item> it = item(memory, id);
            if (!it || items::tab_of(it->kind) != tab) continue;
            f.lines[f.count++] = {id, it->kind, uint8_t(owned), int16_t(it->worn() ? 0 : it->points), uint8_t(it->price != 0)};
        }
    for (int i = 0; i < kItemsPlayers; i++) {
        const uint32_t uid = team_uid(memory, i);
        const std::optional<Person> who = uid ? person(memory, entry_of(memory, uid)) : std::nullopt;
        if (who) f.team[i] = {uint16_t(uid), int16_t(who->fp), int16_t(who->fp_max), int16_t(who->tp), int16_t(who->tp_max)};
    }
    return f;
}

void give(const Game &game, const items::Result &r) {
    const uint32_t entry = entry_of(memory, r.to);
    const std::optional<Person> before = person(memory, entry);
    const int count = item_count(memory, r.give);
    if (!before || !count) return;
    game(code::kUse, {kMatch, r.to, r.give, 0});
    const std::optional<Person> after = person(memory, entry);
    if (!after || item_count(memory, r.give) == count) { // the game would not
        sound(game, items::kSoundNo);
        return;
    }
    sound(game, items::kSoundUse);
    g_gift = {items::kGiftFrames, r.to, after->fp - before->fp, after->tp - before->tp};
}

// One thing after the other, as if each had been given by hand.
void heal(const Game &game, const items::Facts &f) {
    int fp = 0, tp = 0;
    for (const items::Step &step : items::heal_plan(f)) {
        const uint32_t uid = f.team[step.place].uid, entry = entry_of(memory, uid);
        const std::optional<Person> before = person(memory, entry);
        if (!before || !item_count(memory, step.item)) continue;
        game(code::kUse, {kMatch, uid, step.item, 0});
        if (const std::optional<Person> after = person(memory, entry)) fp += after->fp - before->fp, tp += after->tp - before->tp;
    }
    if (fp || tp) g_gift = {items::kGiftFrames, kItemsAll, fp, tp};
}

// What the game's own screen does with a map, a ticket or a notebook: its event says what it opens, takes it from the
// bag, and the screen comes back.
void open_with(const Game &game, uint32_t screen, uint16_t id) {
    const std::optional<Item> it = item(memory, id);
    if (!it) return;
    game(code::kEventClear, {kEvents, 12, 1});
    game(code::kEventAsk, {kEvents, 12, 1, kFirstEvent + it->number, 0});
    mem::write32(screen + kState, kItems.aside);
    game(code::kEventStart, {kEvents, 25, 0, 0, memory.u32(screen + kUsedFrom)});
}

void close_page(uint32_t screen) {
    uint32_t next = 0;
    switch (g_leave) {
        case items::Leave::Equipment: next = 0x5D; break;
        case items::Leave::Techniques: next = 0x5C; break;
        case items::Leave::Formation: next = 0x5A; break;
        default: next = memory.u8(kFromFormation) ? 0x5A : memory.u8(kFromFriends) ? 0x71 : 0;
    }
    if (g_leave == items::Leave::Back) g_shown = {};
    else g_shown = {g_page.tab, g_page.line, g_page.scroll};
    mem::write32(screen + kNext, next);
    mem::write32(screen + kNext + 4, next);
    mem::write32(screen + kState, kLeaving);
}

ItemsLine line_shown(const items::Line &line) { return {line.item, item_name(line.item), line.kind, line.count, line.points}; }

// --- The screen --------------------------------------------------------------------------------------------------

class ItemsScreen final : public PageScreen<ItemsView> {
public:
    ItemsScreen() : PageScreen(kItems) {}

private:
    bool wanted(uint32_t) const override { return !memory.u8(kInMatch); } // at half-time: the match's own screens

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            g_page = {};
            g_gift = {};
            g_leaving = 0;
            g_page.tab = g_shown.tab, g_page.line = g_shown.line, g_page.scroll = g_shown.scroll;
            g_shown = {};
            if (news == News::Opened) g_frames = 0;
        }
        facts_ = look(screen, g_page.tab);
        items::keep_in_range(g_page, facts_);
        g_frames = std::min(g_frames + 1, 100);
        if (g_gift.fresh) --g_gift.fresh;
        g_page.fresh = uint8_t(g_gift.fresh);
        if (g_leaving) {
            if (--g_leaving == 0) close_page(screen);
            return;
        }
        if (g_frames < kFadeFrames) return;
        items::Result r = in.area >= 0 ? items::click(g_page, facts_, in.area) : items::press(g_page, facts_, in.pressed, in.repeated);
        if (!g_page.fresh) g_gift = {};
        const bool no_equipment = !equipment_opens();
        if (r.leave > items::Leave::Back && (memory.u8(kNoScreens) || (r.leave == items::Leave::Equipment && no_equipment))) r = {items::kSoundNo};
        if (r.give) give(game, r);
        else sound(game, uint32_t(r.sound));
        if (r.heal) heal(game, facts_);
        if (r.discard) game(code::kDiscard, {kMatch, r.discard, 1, 0});
        if (r.use) open_with(game, screen, r.use);
        if (r.leave != items::Leave::No) g_leave = r.leave, g_leaving = kFadeFrames;
        facts_ = look(screen, g_page.tab);
        items::keep_in_range(g_page, facts_);
    }

    void describe(ItemsView &v) override;
    void loaded() override { g_shown = {}; }
    void closed() override { forget_portraits(); }

    items::Facts facts_;
} screen;

void ItemsScreen::describe(ItemsView &v) {
    const items::Page &p = g_page;
    const items::Facts &f = facts_;
    v = {};
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    v.mode = items::mode_of(p);
    v.tab = p.tab;
    v.count = f.count, v.scroll = p.scroll, v.line = p.line;
    v.option = p.option, v.yes = p.yes != 0, v.player = p.player;
    for (int i = 0; i < kItemsLines && p.scroll + i < f.count; i++) v.shown[i] = line_shown(f.lines[p.scroll + i]);
    const items::Line *const chosen = items::chosen(p, f);
    if (chosen) {
        v.chosen = line_shown(*chosen);
        v.about = item_words(chosen->item);
        v.usable = items::tab_of(chosen->kind) == kItemsToUse;
        v.can_use = items::can_use(chosen->kind);
        v.can_discard = items::can_discard(*chosen);
    }
    const std::vector<items::Step> plan = p.tab == kItemsToUse ? items::heal_plan(f) : std::vector<items::Step>();
    const bool healing = v.mode == ItemsMode::Heal;
    items::Player healed[kItemsPlayers];
    std::copy(std::begin(f.team), std::end(f.team), healed);
    v.can_heal = !plan.empty();
    if (healing) {
        for (int i = 0; i < f.count; i++) {
            const int used = int(std::count_if(plan.begin(), plan.end(), [&](const items::Step &s) { return s.item == f.lines[i].item; }));
            if (!used) continue;
            v.spent.push_back(line_shown(f.lines[i]));
            v.spent.back().count = used;
        }
        for (const items::Step &s : plan) {
            const auto *const line = std::find_if(f.lines, f.lines + f.count, [&](const items::Line &l) { return l.item == s.item; });
            items::Player &who = healed[s.place];
            const int fp = items::gain_fp(*line, who), tp = items::gain_tp(*line, who);
            who.fp = int16_t(who.fp + fp), who.tp = int16_t(who.tp + tp);
        }
    }
    const Shirt worn = shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    for (int i = 0; i < kItemsPlayers; i++) {
        const items::Player &who = f.team[p.order[i]];
        const std::optional<Person> about = who.uid ? person(memory, entry_of(memory, who.uid)) : std::nullopt;
        if (!about) continue;
        ItemsPlayer &out = v.players[i];
        out.who.uid = who.uid;
        out.who.name = nickname(memory, about->entry);
        out.who.position = about->position, out.who.element = about->element;
        out.fp_max = who.fp_max, out.tp_max = who.tp_max;
        out.fp = std::min(who.fp, who.fp_max), out.tp = std::min(who.tp, who.tp_max);
        if (chosen) {
            out.gain_fp = items::gain_fp(*chosen, who), out.gain_tp = items::gain_tp(*chosen, who);
            out.can = items::can_give(*chosen, who);
        }
        if (healing) out.gain_fp = healed[p.order[i]].fp - who.fp, out.gain_tp = healed[p.order[i]].tp - who.tp, out.can = true;
        Portrait face;
        unpacked += portrait(memory, *about, worn, unpacked < 3, face);
        out.who.picture_id = face.id;
        out.who.picture = std::move(face.picture);
        if (g_gift.fresh && g_gift.to == who.uid) v.given_name = out.who.name;
    }
    if (g_gift.fresh) v.fresh = float(g_gift.fresh) / items::kGiftFrames, v.given_to = g_gift.to, v.given_fp = g_gift.fp, v.given_tp = g_gift.tp;
}

} // namespace

void install() { screen.install(); }
bool shown(ItemsView &out) { return screen.shown(out); }
bool behind() { return screen.behind(); }
void press(int area) { screen.press(area); }

} // namespace game::items_page
