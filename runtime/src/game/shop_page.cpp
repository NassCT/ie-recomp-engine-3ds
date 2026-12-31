// The page of the shops (shop_page.h), to buy and to sell. Its rules are shop_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "shop_page.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include "cartridge_files.h"
#include "items_rules.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "shop_rules.h"
#include "techniques_page.h"
#include "worn.h"

namespace game::shop_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kShop = {
    .cls = 0x00F3D08Cu,
    .opening = kModule + 0x827C8u,
    .frame = kModule + 0x82A58u,
    .closing = kModule + 0x82FB8u,
    .keys = kModule + 0x81C44u,
    .touch = kModule + 0x83290u,
    .size = 0x510,
    .ready = 4,
    .state = 20,
    .state_size = 1,
    .plain = 1, // the list, no question
    .themed = true,
};

// Of the screen.
constexpr uint32_t kNext = 12, kState = 20, kLeaving = 5; // two next screens, 0: back
constexpr uint32_t kNumber = 22, kSelling = 23; // of its name; a byte, it buys from the player
constexpr uint32_t kLines = 1268, kLineCount = 1272, kLineSize = 12, kMostLines = 1024; // what it lists
constexpr uint32_t kLineBag = 4, kLinePrice = 6; // of a line, after the item's number

constexpr uint32_t kMoney = 0x08B40F30u;
constexpr uint32_t kKnown = 0x08B41A92u, kMostKnown = 480; // a bit for each technique the club has seen
constexpr uint16_t kMoneyWord = 58; // of the game's texts

constexpr uint8_t kManual = 15; // the kind of an item
constexpr uint32_t kElements = 78; // the techniques that give an element, from the first: not to one who has it

namespace code {
constexpr uint32_t kLibrary = 0x08B1E0BCu; // -> what the two below are given first
constexpr uint32_t kBuy = kModule + 0x2807ECu, kSell = kModule + 0x27FCDCu; // (it, the item, how many): 0 done
constexpr uint32_t kList = kModule + 0x7EC8Cu; // (screen): its lines again
constexpr uint32_t kTakeOff = kModule + 0x105D4u; // (the team, who, the place, 0)
constexpr uint32_t kWear = kModule + 0x16CB9Cu; // (the team, who, the item, the place, 1: their stats are worked out)
constexpr uint32_t kCanLearn = kModule + 0x1839ECu; // (the team, who, the technique's line, 1)
} // namespace code

bool is_worn(int kind) { return kind >= equipment::kBootsKind && kind <= equipment::kPendant; }

std::optional<Person> member(int place) {
    const uint32_t uid = team_uid(memory, place);
    return uid ? person(memory, entry_of(memory, uid)) : std::nullopt;
}

// The place a thing would take on one of the team, -1: they cannot wear it; `now`: what is there.
int place_on(const Person &who, const equipment::Thing &t, equipment::Thing &now) {
    equipment::Thing worn[kEquipSlots];
    equipment::read_worn(who, worn);
    const int slot = equipment::place_for(t.kind, worn, who.other_shirt);
    if (slot >= 0) now = worn[slot];
    return slot;
}

int taught(uint32_t id) { // by a manual, 0: nothing
    const std::optional<Item> it = item(memory, id);
    return it && it->kind == kManual && technique(memory, it->points) ? it->points : 0;
}
bool knows(const Person &who, int technique) {
    return std::find(std::begin(who.techniques), std::end(who.techniques), technique) != std::end(who.techniques) ||
           (who.element && technique == int(kElements) + who.element - 1);
}

shop::Facts look(uint32_t screen, const shop::Page &p) {
    shop::Facts f;
    f.selling = memory.u8(screen + kSelling);
    f.money = int(std::min<uint32_t>(memory.u32(kMoney), shop::kMostMoney));
    const uint32_t lines = memory.u32(screen + kLines), count = std::min(memory.u32(screen + kLineCount), kMostLines);
    for (uint32_t i = 0; i < count && memory.readable(lines, count * kLineSize); i++) {
        const uint32_t at = lines + i * kLineSize;
        const uint16_t id = memory.u16(at);
        const std::optional<Item> it = item(memory, id);
        if (!it) continue;
        f.lines.push_back({id, it->kind, uint8_t(std::clamp<int>(int16_t(memory.u16(at + kLineBag)), 0, 255)), uint8_t(item_count(memory, id)),
                           memory.u16(at + kLinePrice)});
    }
    const shop::Line *const l = shop::chosen(p, f);
    equipment::Thing thing;
    if (l && l->count && is_worn(l->kind)) {
        const uint32_t team = equipment::our_team();
        if (l->item != memory.u16(team + equipment::kTeamPlainBoots) && l->item != memory.u16(team + equipment::kTeamPlainGloves))
            thing = equipment::thing(l->item, l->count);
    }
    for (int i = 0; i < kShopPlayers; i++) {
        const std::optional<Person> who = member(i);
        if (!who) continue;
        f.players[i] = who->uid;
        equipment::Thing now;
        f.can_wear[i] = thing.item && place_on(*who, thing, now) >= 0 && now.item != thing.item;
    }
    return f;
}

// Who could learn from the chosen manual: the game is asked once, it costs a search.
void ask(const Game &game, shop::Page &p, const shop::Facts &f) {
    const shop::Line *const l = shop::chosen(p, f);
    const uint16_t id = l ? l->item : uint16_t(0);
    if (p.asked == id) return;
    p.asked = id, p.can = p.has = 0;
    const int number = taught(id);
    if (!number) return;
    for (int i = 0; i < kShopPlayers; i++) {
        const std::optional<Person> who = member(i);
        if (!who) continue;
        if (knows(*who, number)) p.has |= uint16_t(1u << i);
        else if (game(code::kCanLearn, {kMatch, who->entry, technique_at(memory, uint32_t(number)), 1})) p.can |= uint16_t(1u << i);
    }
}

// As the game's screen does it: what is worn goes back to the bag first.
void put_on(const Game &game, uint32_t uid, uint32_t slot, uint32_t id) {
    if (slot == uint32_t(equipment::kGloves)) {
        game(equipment::code::kWearGloves, {kMatch, our_side(memory), id});
        return;
    }
    game(code::kTakeOff, {kMatch, uid, slot, 0});
    game(code::kWear, {kMatch, uid, id, slot, 1});
}

std::string shop_name(int number) { // a line each, of any length
    const std::vector<uint8_t> &f = translated_file("logic/ShopName.dat");
    auto at = f.begin();
    for (int i = 0; i < number && at != f.end(); i++) {
        at = std::find(at, f.end(), uint8_t('\n'));
        if (at != f.end()) ++at;
    }
    const auto end = std::find_if(at, f.end(), [](uint8_t c) { return c == '\r' || c == '\n' || !c; });
    return file_text(f, size_t(at - f.begin()), size_t(end - at));
}

ShopItem line_shown(const shop::Line &l) {
    ShopItem out{l.item, item_name(l.item), l.kind, l.count, l.price, false, {}};
    if (const uint32_t number = uint32_t(taught(l.item))) {
        out.teaches = techniques_page::sheet_line(*technique(memory, number), 0);
        out.fresh = number <= kMostKnown && !(memory.u8(kKnown + number / 8) >> number % 8 & 1);
    }
    return out;
}

ShopKind side_of(int kind) {
    if (items::tab_of(kind) == kItemsToUse) return ShopKind::Gauge;
    return is_worn(kind) ? ShopKind::Worn : kind == kManual ? ShopKind::Manual : ShopKind::Other;
}

// --- The screen --------------------------------------------------------------------------------------------------

class ShopScreen final : public PageScreen<ShopView> {
public:
    ShopScreen() : PageScreen(kShop) {}

private:
    // Who can wear the chosen thing depends on the line, which the facts may correct.
    void read(const Game &game, uint32_t screen) {
        facts_ = look(screen, page_);
        const uint16_t item = page_.item;
        shop::keep_in_range(page_, facts_);
        if (page_.item != item) {
            facts_ = look(screen, page_);
            shop::keep_in_range(page_, facts_);
        }
        ask(game, page_, facts_);
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            page_ = {};
            leaving_ = 0;
            if (news == News::Opened) frames_ = 0;
            name_ = shop_name(memory.u8(screen + kNumber)), money_word_ = text(game, kMoneyWord);
        }
        read(game, screen);
        frames_ = std::min(frames_ + 1, 100);
        if (page_.fresh) --page_.fresh;
        if (page_.quiet) --page_.quiet;
        if (leaving_) {
            if (--leaving_) return;
            mem::write32(screen + kNext, 0), mem::write32(screen + kNext + 4, 0);
            write8(screen + kState, kLeaving);
            return;
        }
        if (frames_ < kFadeFrames) return;
        const shop::Result r = in.area >= 0 ? shop::click(page_, facts_, in.area) : shop::press(page_, facts_, in.pressed, in.repeated);
        act(game, screen, r);
        if (r.leave) leaving_ = kFadeFrames;
        read(game, screen);
    }

    void act(const Game &game, uint32_t screen, const shop::Result &r) {
        const shop::Line *const l = shop::chosen(page_, facts_);
        if (r.deal && l) {
            if (r.deal > shop::most(*l, facts_) || game(facts_.selling ? code::kSell : code::kBuy, {memory.u32(code::kLibrary), l->item, uint32_t(r.deal)})) {
                sound(game, uint32_t(shop::kSoundNo));
                return;
            }
            page_.done = l->item, page_.done_count = uint16_t(r.deal), page_.fresh = shop::kFreshFrames;
            page_.amount = 1;
            game(code::kList, {screen});
        }
        if (r.wear && l) {
            const std::optional<Person> who = person(memory, entry_of(memory, r.wear));
            equipment::Thing now;
            const int slot = who ? place_on(*who, equipment::thing(l->item, 1), now) : -1;
            if (slot < 0) return;
            put_on(game, r.wear, uint32_t(slot), l->item);
            page_.done = l->item, page_.done_count = 0, page_.fresh = shop::kFreshFrames;
            game(code::kList, {screen});
        }
        sound(game, uint32_t(r.sound));
    }

    void describe(ShopView &v) override;
    void closed() override { forget_portraits(); }

    shop::Page page_;
    shop::Facts facts_;
    int frames_ = 0, leaving_ = 0;
    std::string name_, money_word_;
} screen;

void ShopScreen::describe(ShopView &v) {
    const shop::Page &p = page_;
    const shop::Facts &f = facts_;
    v = {};
    v.ready = true;
    v.dark = darkness(frames_, leaving_);
    v.name = name_, v.money_word = money_word_;
    v.selling = f.selling;
    v.mode = shop::mode_of(p);
    v.count = int(f.lines.size()), v.scroll = p.scroll, v.line = p.line;
    v.money = f.money, v.amount = p.amount;
    v.player = p.player, v.yes = p.yes != 0;
    v.can_wear = shop::can_wear(f);
    for (int i = 0; i < kShopLines && p.scroll + i < v.count; i++) v.shown[i] = line_shown(f.lines[size_t(p.scroll + i)]);
    v.fresh = float(p.fresh) / shop::kFreshFrames;
    if (p.fresh) v.done = item_name(p.done), v.done_count = p.done_count;
    equipment::Thing thing;
    items::Line eaten;
    if (const shop::Line *const l = shop::chosen(p, f)) {
        v.chosen = line_shown(*l);
        v.about = item_words(l->item);
        v.kind = side_of(l->kind);
        v.most = shop::most(*l, f), v.why = shop::why(*l, f);
        v.total = p.amount * l->price;
        if (v.kind == ShopKind::Worn) thing = equipment::thing(l->item, 1);
        if (const std::optional<Item> it = v.kind == ShopKind::Gauge ? item(memory, l->item) : std::nullopt)
            v.points = it->points, eaten = {l->item, l->kind, 1, int16_t(v.points), 1};
    }
    const Shirt worn = shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    for (int i = 0; i < kShopPlayers; i++) {
        const std::optional<Person> who = member(i);
        if (!who) continue;
        ShopPlayer &out = v.players[i];
        out.who.uid = who->uid;
        out.who.name = nickname(memory, who->entry);
        out.who.position = who->position, out.who.element = who->element;
        Portrait face;
        unpacked += portrait(memory, *who, worn, unpacked < 3, face);
        out.who.picture_id = face.id;
        out.who.picture = std::move(face.picture);
        out.fp_max = who->fp_max, out.tp_max = who->tp_max;
        out.fp = std::min(who->fp, who->fp_max), out.tp = std::min(who->tp, who->tp_max);
        if (v.kind == ShopKind::Gauge) {
            const items::Player tired{who->uid, int16_t(out.fp), int16_t(out.fp_max), int16_t(out.tp), int16_t(out.tp_max)};
            out.gain_fp = items::gain_fp(eaten, tired), out.gain_tp = items::gain_tp(eaten, tired);
            out.can = out.gain_fp || out.gain_tp;
        } else if (v.kind == ShopKind::Worn) {
            equipment::Thing now;
            out.can = place_on(*who, thing, now) >= 0;
            out.has = out.can && now.item == thing.item;
            for (int k = 0; k < kShopStats && out.can; k++) out.change[k] = thing.gives[k] - now.gives[k];
        } else if (v.kind == ShopKind::Manual) {
            out.can = p.can >> i & 1, out.has = p.has >> i & 1;
        }
    }
}

} // namespace

void install() { screen.install(); }
bool shown(ShopView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::shop_page
