// The page of the "Equipment" screen (equipment_page.h). Its rules are equipment_rules.h, the same as in the DS games'
// engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "equipment_page.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <vector>

#include "equipment_rules.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"

namespace game::equipment_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kEquipment = {
    .cls = 0x00F3D56Cu,
    .opening = kModule + 0x936F4u,
    .frame = kModule + 0x93A14u,
    .closing = kModule + 0x93E84u,
    .keys = kModule + 0x934E8u,
    .touch = kModule + 0x94198u,
    .size = 0x1620,
    .ready = 6,
};

// Of the screen.
constexpr uint32_t kState = 0x10, kNext = 132, kLeaving = 7; // two next screens, 0: back to the menu
constexpr uint32_t kCursor = 24, kModelOld = 45; // two bytes: the game's cursor, its player's model to be made again
constexpr uint32_t kShownPlayer = 34; // who the next screen opens on, given to it by the closing
constexpr uint32_t kPlayers = 144, kChosen = 176, kPlayerCount = 180, kAlone = 0x161A;
constexpr uint32_t kOrder = 200, kOrderCount = 204; // the order the game lists every item in (logic/itemsortlist.dat)

constexpr uint32_t kOtherTeam = kAsked + 287; // the screen shows a team that is not the club's
constexpr uint32_t kInMatch = kMatch + 0x88C; // the team is in a match
constexpr uint32_t kTeamPlainBoots = 48, kTeamPlainGloves = 52, kTeamGloves = 74; // of a team
constexpr uint32_t kRecordWorn = 0x10; // of a player's record: four items

constexpr uint32_t kStats = 0x74; // of a player's entry: the seven stats, a byte each, with what is worn

namespace code {
constexpr uint32_t kWear = kModule + 0x158478u; // (screen, who, the item or 0, the place, 1, 1): what is there goes first
constexpr uint32_t kWearGloves = kModule + 0x15B00Cu; // (the team, which side, the item)
} // namespace code

// --- What the page keeps, on the game's thread -------------------------------------------------------------------

equipment::Page g_page;
int g_frames = 0, g_leaving = 0;
equipment::Leave g_leave = equipment::Leave::No;

uint32_t our_team() { return kTeams + kTeamSize * our_side(memory); }

equipment::Thing thing(uint32_t id, int count) {
    const std::optional<Item> it = item(memory, id);
    if (!it) return {};
    equipment::Thing out{uint16_t(id), it->kind, uint8_t(std::min(count, 255)), {}};
    const Bonus bonus = item_bonus(memory, *it);
    std::copy(std::begin(bonus.stats), std::end(bonus.stats), out.gives);
    out.gives[7] = bonus.fp, out.gives[8] = bonus.tp;
    return out;
}

equipment::Facts look(uint32_t screen, const equipment::Page &p) {
    equipment::Facts f;
    const uint32_t team = our_team();
    f.plain_boots = memory.u16(team + kTeamPlainBoots), f.plain_gloves = memory.u16(team + kTeamPlainGloves);
    f.alone = memory.u8(screen + kAlone) != 0;
    const uint32_t players = std::min<uint32_t>(memory.u32(screen + kPlayerCount), kEquipPlayers);
    for (uint32_t i = 0; i < players; i++)
        if (const uint16_t uid = memory.u16(screen + kPlayers + 2 * i)) f.players[f.count++] = uid;

    const std::optional<Person> who = p.uid ? person(memory, entry_of(memory, p.uid)) : std::nullopt;
    if (!who) return f;
    f.keeper = who->other_shirt;
    f.worn[equipment::kBoots] = thing(who->boots, 1);
    f.worn[equipment::kFirst] = thing(who->accessories[0], 1);
    f.worn[equipment::kSecond] = thing(who->accessories[1], 1);
    if (f.keeper) f.worn[equipment::kGloves] = thing(memory.u16(team + kTeamGloves), 1);
    f.position = f.keeper ? uint8_t(1) : who->position; // in goal, whatever their own is
    const int slot = std::min<int>(p.slot, kEquipSlots - 1);

    // The bag counts what is worn too.
    std::vector<uint16_t> worn = {memory.u16(team + kTeamGloves)};
    for (const auto &[uid, entry] : entries(memory, true)) // as the game counts
        if (const uint32_t record = memory.u32(entry + 0x68); record && memory.readable(record, 0x18))
            for (uint32_t i = 0; i < 4; i++) worn.push_back(memory.u16(record + kRecordWorn + 2 * i));
    const uint32_t order = memory.u32(screen + kOrder), count = memory.u16(screen + kOrderCount);
    if (!order || !memory.readable(order, 2 * count)) return f;
    for (uint32_t i = 0; i < count; i++) {
        const uint16_t id = memory.u16(order + 2 * i);
        const int owned = item_count(memory, id);
        if (!owned) continue;
        const std::optional<Item> it = item(memory, id);
        if (!it || it->kind < equipment::kBootsKind || it->kind > equipment::kPendant) continue;
        const int left = owned - int(std::count(worn.begin(), worn.end(), id));
        if (left <= 0) continue;
        const equipment::Thing one = thing(id, left);
        equipment::offer(f, one);
        if (slot == equipment::kGloves && !f.keeper) continue;
        if (f.lines_count < equipment::kMostLines && equipment::fits(slot, id, it->kind, f)) f.lines[f.lines_count++] = one;
    }
    return f;
}

void change(const Game &game, uint32_t screen, const equipment::Facts &f, uint32_t slot, uint32_t item) {
    if (slot == equipment::kGloves) {
        game(code::kWearGloves, {kMatch, our_side(memory), item ? item : f.plain_gloves});
        return;
    }
    if (!item && slot == equipment::kBoots) item = f.plain_boots;
    const uint8_t cursor = memory.u8(screen + kCursor), old = memory.u8(screen + kModelOld);
    game(code::kWear, {screen, g_page.uid, item, slot, 1, 1});
    write8(screen + kCursor, cursor), write8(screen + kModelOld, old); // the game's picture is not seen
}

void close_page(uint32_t screen) {
    uint32_t next = 0;
    switch (g_leave) {
        case equipment::Leave::Items: next = 0x5B; break;
        case equipment::Leave::Techniques: next = 0x5C; break;
        case equipment::Leave::Formation: next = 0x5A; break;
        default: next = memory.u8(kFromFormation) ? 0x5A : memory.u8(kFromFriends) ? 0x71 : 0;
    }
    write16(screen + kShownPlayer, g_page.uid);
    mem::write32(screen + kNext, next);
    mem::write32(screen + kNext + 4, next);
    mem::write32(screen + kState, kLeaving);
}

EquipItem line_shown(const equipment::Thing &t, const equipment::Thing &worn) {
    EquipItem out{t.item, item_name(t.item), t.kind, t.count, {}};
    for (int i = 0; i < kEquipStats; i++) out.change[i] = t.gives[i] - worn.gives[i];
    return out;
}

// --- The screen --------------------------------------------------------------------------------------------------

class EquipmentScreen final : public PageScreen<EquipView> {
public:
    EquipmentScreen() : PageScreen(kEquipment) {}

private:
    bool wanted() const override { return !memory.u8(kInMatch) && !memory.u8(kOtherTeam); }

    // The facts depend on the player and the place, which they may correct.
    void read(uint32_t screen) {
        facts_ = look(screen, g_page);
        for (int i = 0; i < 2 && !equipment::keep_in_range(g_page, facts_); i++) facts_ = look(screen, g_page);
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            g_page = {};
            g_leaving = 0;
            if (news == News::Opened) g_frames = 0;
            const uint32_t chosen = memory.u32(screen + kChosen);
            if (chosen < uint32_t(kEquipPlayers)) g_page.uid = memory.u16(screen + kPlayers + 2 * chosen);
        }
        read(screen);
        g_frames = std::min(g_frames + 1, 100);
        if (g_page.fresh) --g_page.fresh;
        if (g_leaving) {
            if (--g_leaving == 0) close_page(screen);
            return;
        }
        if (g_frames < kFadeFrames) return;
        equipment::Result r;
        if (in.area >= 0) r = equipment::click(g_page, facts_, in.area);
        if (in.area < 0 || (in.pressed && equipment::only_over(in.area))) r = equipment::press(g_page, facts_, in.pressed, in.repeated);
        if (r.leave > equipment::Leave::Back && memory.u8(kNoScreens)) r = {equipment::kSoundNo};
        sound(game, uint32_t(r.sound));
        if (r.wear || r.take_off) {
            change(game, screen, facts_, g_page.slot, r.wear);
            g_page.fresh = equipment::kFreshFrames;
        }
        if (r.best) {
            for (uint32_t i = 0; i < uint32_t(kEquipSlots); i++)
                if (facts_.best[i].item) change(game, screen, facts_, i, facts_.best[i].item);
            g_page.fresh = equipment::kFreshFrames;
        }
        if (r.leave != equipment::Leave::No) g_leave = r.leave, g_leaving = kFadeFrames;
        read(screen);
    }

    void describe(EquipView &v) override;
    void closed() override { forget_portraits(); }

    equipment::Facts facts_;
} screen;

void EquipmentScreen::describe(EquipView &v) {
    const equipment::Page &p = g_page;
    const equipment::Facts &f = facts_;
    v = {};
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    v.mode = equipment::mode_of(p);
    v.count = f.count, v.player = equipment::player_line(p, f);
    v.alone = f.alone, v.keeper = f.keeper;
    v.slot = p.slot, v.lines = f.lines_count, v.scroll = p.scroll, v.line = p.line;
    v.option = p.option, v.can_take_off = equipment::can_take_off(p, f);
    v.fresh = float(p.fresh) / equipment::kFreshFrames;
    const equipment::Thing &worn = f.worn[p.slot];
    for (int i = 0; i < kEquipSlots; i++) v.worn[i] = line_shown(f.worn[i], f.worn[i]);
    for (int i = 0; i < kEquipLines && p.scroll + i < f.lines_count; i++) v.shown[i] = line_shown(f.lines[p.scroll + i], worn);
    v.can_best = equipment::better(f), v.yes = p.yes != 0;
    for (int i = 0; i < kEquipSlots; i++) {
        if (!f.best[i].item) continue;
        v.best[i] = line_shown(f.best[i], f.worn[i]);
        for (int k = 0; k < kEquipStats && v.mode == EquipMode::Best; k++) v.change[k] += v.best[i].change[k];
    }
    const equipment::Thing *const over = v.mode == EquipMode::List ? equipment::chosen(p, f) : nullptr;
    if (over) std::copy_n(line_shown(*over, worn).change, kEquipStats, v.change);
    if (const uint32_t item = over ? over->item : worn.item) v.about = item_words(item);
    const Shirt shirt = roster::shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    for (int i = 0; i < f.count; i++) {
        const std::optional<Person> about = person(memory, entry_of(memory, f.players[i]));
        if (!about) continue;
        TeamPlayer &out = v.players[i];
        out.uid = about->uid;
        out.name = nickname(memory, about->entry);
        out.position = about->position, out.element = about->element, out.level = about->level;
        if (i == v.player) {
            for (uint32_t k = 0; k < 7; k++) v.stats[k] = memory.u8(about->entry + kStats + k);
            v.stats[7] = about->fp_max, v.stats[8] = about->tp_max;
        }
        Portrait face;
        unpacked += portrait(memory, *about, shirt, unpacked < 3, face);
        out.picture_id = face.id;
        out.picture = std::move(face.picture);
    }
}

} // namespace

void install() { screen.install(); }
bool shown(EquipView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::equipment_page
