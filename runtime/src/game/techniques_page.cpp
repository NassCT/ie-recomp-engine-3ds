// The page of the "Special Moves" screen (techniques_page.h). Its rules are techniques_rules.h, the same as in the DS
// games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "techniques_page.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "techniques_rules.h"

namespace game::techniques_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kMoves = {
    .cls = 0x00F40CD8u,
    .opening = kModule + 0x239E58u,
    .frame = kModule + 0x23A220u,
    .closing = kModule + 0x23AA0Cu,
    .keys = kModule + 0x237BC0u,
    .touch = kModule + 0x23AD5Cu,
    .size = 0x21B0,
    .ready = 5,
    .state_size = 1,
    .plain = 1, // the player's six
};

// Of the screen.
constexpr uint32_t kState = 0x10, kNext = 12, kLeaving = 6; // the next screen, 0: back to the menu
constexpr uint32_t kShownPlayer = 22; // who the next screen opens on, given to it by the closing
constexpr uint32_t kAskedPlayer = 0x08B41E32u; // who it is opened on: the game then keeps to the team, the page does not
constexpr uint32_t kRoom = 0x20A0; // where the game's own search of partners writes them, only while its list of them is open
constexpr uint32_t kOrder = 0x20B0, kOrderCount = 0x20B4; // the order the game lists every item in (logic/itemsortlist.dat)

constexpr uint32_t kOtherTeam = kAsked + 287, kUse = kAsked + 368; // the screen shows a team that is not the club's; what it is asked for
constexpr uint32_t kInMatch = kMatch + 0x88C; // the team is in a match

constexpr uint32_t kBattle = 0x08B40A7Au; // a byte: a match against another player

constexpr uint8_t kManual = 15; // the kind of an item
constexpr uint8_t kSomeone = 0x51; // what a technique asks of its partner: to be one player, always there
constexpr uint32_t kElements = 78; // the techniques that give an element, from the first: not to one who has it
constexpr uint32_t kRecordMates = 0x1C; // of a player's record: two for each technique

namespace code {
constexpr uint32_t kCanLearn = kModule + 0x1839ECu; // (the team, who, the technique's line, 1)
constexpr uint32_t kLearn = kModule + 0x16C74Cu; // (the team, the player's uid, the technique, the place)
constexpr uint32_t kDiscard = kModule + 0x16C804u; // (the team, the item, how many, 1)
constexpr uint32_t kKnownTechnique = kModule + 0x16CFB4u; // (the team, the technique): the club has seen it
constexpr uint32_t kPartners = kModule + 0x184040u; // (the team, who, the place, where to, 0)
constexpr uint32_t kSetPartners = kModule + 0x1051Cu; // (the team, who, the place, the two of them)
constexpr uint32_t kCanPartner = kModule + 0x2311C0u; // (the screen, who, the place, the other, 1 or 2: which): by uid
} // namespace code

// --- What the page keeps, on the game's thread -------------------------------------------------------------------

techniques::Page g_page;
int g_frames = 0, g_leaving = 0;
techniques::Leave g_leave = techniques::Leave::No;

uint32_t line_of(uint32_t id) { return memory.u32(kMatch + 2004) + id * 36; } // of the techniques

techniques::Facts look(uint32_t screen, const techniques::Page &p) {
    techniques::Facts f;
    f.no_learning = memory.u8(kBattle);
    bool in_team = false;
    for (int i = 0; i < kTechPlayers; i++)
        if (const uint32_t uid = team_uid(memory, i); uid && entry_of(memory, uid)) {
            f.players[f.count++] = uint16_t(uid);
            in_team = in_team || uid == p.uid;
        }
    const std::optional<Person> who = p.uid ? person(memory, entry_of(memory, p.uid)) : std::nullopt;
    f.alone = who && !in_team;
    if (f.alone) f.players[f.count] = p.uid;
    if (!who) return f;
    for (int i = 0; i < kTechSlots; i++)
        if (const std::optional<Technique> t = technique(memory, who->techniques[i]))
            f.known[i] = {who->techniques[i], t->partners, t->asks != 0, t->asks == kSomeone};
    const uint32_t order = memory.u32(screen + kOrder), count = memory.u16(screen + kOrderCount);
    if (!order || !memory.readable(order, 2 * count)) return f;
    for (uint32_t i = 0; i < count && f.lines_count < kTechManuals; i++) {
        const uint16_t id = memory.u16(order + 2 * i);
        const int owned = item_count(memory, id);
        if (!owned) continue;
        const std::optional<Item> it = item(memory, id);
        if (!it || it->kind != kManual || !technique(memory, it->points)) continue;
        f.lines[f.lines_count++] = {id, it->points, uint8_t(owned)};
    }
    return f;
}

// What the page keeps of the game's answers: they cost a search of the whole club.
void ask(const Game &game, uint32_t screen, techniques::Page &p, const techniques::Facts &f) {
    const uint32_t entry = entry_of(memory, p.uid);
    if (!entry) return;
    if (!p.asked) {
        p.asked = 1, p.mates_asked = 0;
        const std::optional<Person> who = person(memory, entry);
        for (int i = 0; i < f.lines_count; i++) {
            const uint16_t id = f.lines[i].id;
            const bool known = std::any_of(std::begin(f.known), std::end(f.known), [&](const techniques::Known &k) { return k.id == id; }) ||
                               (who && who->element && id == kElements + who->element - 1);
            p.can[i] = uint8_t(known ? TechCan::Known : !f.no_learning && game(code::kCanLearn, {kMatch, entry, line_of(id), 1}) ? TechCan::Yes : TechCan::No);
        }
        for (uint32_t i = 0; i < uint32_t(kTechSlots); i++) {
            p.mates[i][0] = p.mates[i][1] = 0;
            if (!f.known[i].id || !f.known[i].needs) continue;
            const uint32_t kept = memory.u32(screen + kRoom);
            game(code::kPartners, {kMatch, entry, i, screen + kRoom, 0});
            for (uint32_t k = 0; k < uint32_t(kTechMates); k++) p.mates[i][k] = memory.u16(screen + kRoom + 2 * k);
            mem::write32(screen + kRoom, kept);
        }
    }
    if (p.mates_asked) return;
    p.mates_asked = 1;
    const auto fits = [&](uint32_t slot, uint32_t uid, int place) {
        return entry_of(memory, uid) && game(code::kCanPartner, {screen, p.uid, slot, uid, uint32_t(place) + 1});
    };
    for (uint32_t i = 0; i < uint32_t(kTechSlots); i++)
        for (int k = 0; k < kTechMates; k++) p.fits[i][k] = p.mates[i][k] && fits(i, p.mates[i][k], k);
    std::fill(std::begin(p.can_mate), std::end(p.can_mate), uint8_t(0));
    if (!techniques::can_set(p, f)) return;
    const uint16_t other = p.mates[p.slot][!p.place];
    p.can_mate[0] = !f.known[p.slot].someone;
    for (int i = 0; i < f.count; i++) {
        const uint16_t uid = f.players[i];
        p.can_mate[i + 1] = uid != p.uid && uid != other && fits(p.slot, uid, p.place);
    }
}

// Whether the game has kept the partners chosen on the page: it does not when one of them cannot be.
bool kept_mates(uint32_t entry) {
    const uint32_t record = memory.u32(entry + 0x68);
    if (!record || !memory.readable(record, 0x58)) return false;
    for (uint32_t k = 0; k < uint32_t(kTechMates); k++)
        if ((memory.u16(record + kRecordMates + 2 * (2 * g_page.slot + k)) & 0xFFF) != (g_page.mates[g_page.slot][k] & 0xFFF)) return false;
    return true;
}

void act(const Game &game, const techniques::Facts &f, techniques::Result r) {
    techniques::Page &p = g_page;
    if (r.learn) {
        const techniques::Manual *const manual = techniques::chosen(p, f);
        if (!manual || !game(code::kLearn, {kMatch, p.uid, manual->id, p.slot})) {
            sound(game, uint32_t(techniques::kSoundNo));
            return;
        }
        game(code::kDiscard, {kMatch, manual->item, 1, 1});
        game(code::kKnownTechnique, {kMatch, manual->id});
        p.fresh = techniques::kFreshFrames;
    }
    if (r.mates) {
        const uint32_t entry = entry_of(memory, p.uid);
        const uint16_t(&mates)[kTechMates] = p.mates[p.slot];
        game(code::kSetPartners, {kMatch, entry, p.slot, entry_of(memory, mates[0]), entry_of(memory, mates[1])});
        if (kept_mates(entry)) p.fresh = techniques::kFreshFrames;
        else r.sound = techniques::kSoundMove; // the other one no longer fits: kept once it is changed too
    }
    sound(game, uint32_t(r.sound));
}

void close_page(uint32_t screen) {
    uint32_t next = 0;
    switch (g_leave) {
        case techniques::Leave::Items: next = 0x5B; break;
        case techniques::Leave::Equipment: next = 0x5D; break;
        case techniques::Leave::Formation: next = 0x5A; break;
        default: next = memory.u8(kFromFormation) ? 0x5A : memory.u8(kFromFriends) ? 0x71 : 0;
    }
    write16(screen + kShownPlayer, g_page.uid);
    mem::write32(screen + kNext, next);
    write8(screen + kState, kLeaving);
}

// --- The screen --------------------------------------------------------------------------------------------------

class TechniquesScreen final : public PageScreen<TechView> {
public:
    TechniquesScreen() : PageScreen(kMoves) {}

private:
    bool wanted() const override { return !memory.u8(kInMatch) && !memory.u8(kOtherTeam) && memory.u8(kUse) != 6; }

    // The facts depend on the player, whom they may correct.
    void read(const Game &game, uint32_t screen) {
        facts_ = look(screen, g_page);
        for (int i = 0; i < 2 && !techniques::keep_in_range(g_page, facts_); i++) facts_ = look(screen, g_page);
        ask(game, screen, g_page, facts_);
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            g_page = {};
            g_leaving = 0;
            if (news == News::Opened) g_frames = 0;
            const uint32_t asked = std::exchange(asked_, 0);
            g_page.uid = news == News::Opened && asked && entry_of(memory, asked) ? uint16_t(asked) : memory.u16(screen + kShownPlayer);
        }
        read(game, screen);
        keep_player(screen);
        g_frames = std::min(g_frames + 1, 100);
        if (g_page.fresh) --g_page.fresh;
        if (g_leaving) {
            if (--g_leaving == 0) close_page(screen);
            return;
        }
        if (g_frames < kFadeFrames) return;
        techniques::Result r;
        if (in.area >= 0) r = techniques::click(g_page, facts_, in.area);
        if (in.area < 0 || (in.pressed && techniques::only_over(in.area))) r = techniques::press(g_page, facts_, in.pressed, in.repeated);
        if (r.leave > techniques::Leave::Back && (memory.u8(kNoScreens) || (r.leave == techniques::Leave::Equipment && !equipment_opens())))
            r = {techniques::kSoundNo};
        act(game, facts_, r);
        if (r.leave != techniques::Leave::No) g_leave = r.leave, g_leaving = kFadeFrames;
        read(game, screen);
        keep_player(screen);
    }

    // The game's screen does not run meanwhile: a savestate or a rewind finds the player there.
    static void keep_player(uint32_t screen) { write16(screen + kShownPlayer, g_page.uid); }

    void describe(TechView &v) override;
    void opens() override { asked_ = memory.u16(kAskedPlayer); }
    void closed() override { forget_portraits(); }

    techniques::Facts facts_;
    uint32_t asked_ = 0;
} screen;

TeamTechnique sheet_line(const Technique &t, int uses) {
    TeamTechnique out;
    out.name = technique_name(t);
    out.kind = t.kind, out.cost = t.cost, out.element = t.element;
    out.sign = t.sign;
    out.grown = technique_grown(t, uses);
    return out;
}

void TechniquesScreen::describe(TechView &v) {
    const techniques::Page &p = g_page;
    const techniques::Facts &f = facts_;
    v = {};
    v.ready = true;
    v.dark = darkness(g_frames, g_leaving);
    v.mode = techniques::mode_of(p);
    v.count = f.count, v.player = techniques::player_line(p, f);
    v.alone = f.alone, v.no_learning = f.no_learning;
    v.slot = p.slot, v.lines = f.lines_count, v.scroll = p.scroll, v.line = p.line;
    v.option = p.option, v.place = p.place, v.mate = p.mate, v.yes = p.yes != 0;
    v.fresh = float(p.fresh) / techniques::kFreshFrames;
    if (const std::optional<Person> who = person(memory, entry_of(memory, p.uid))) {
        v.tp = std::min(who->tp, who->tp_max), v.tp_max = who->tp_max;
        for (int i = 0; i < kTechSlots; i++) {
            const std::optional<Technique> t = technique(memory, f.known[i].id);
            if (!t) continue;
            TechSlot &out = v.slots[i];
            out.known = true;
            out.what = sheet_line(*t, who->uses[i]);
            out.needs = std::min<int>(t->partners, kTechMates), out.can_set = f.known[i].can_set;
            for (int k = 0; k < out.needs; k++) {
                const int at = int(std::find(f.players, f.players + f.count, p.mates[i][k]) - f.players);
                out.mate[k] = p.mates[i][k] && at < f.count ? at : -1;
                out.fits[k] = p.fits[i][k] != 0;
            }
        }
    }
    for (int i = 0; i < kTechLines && p.scroll + i < f.lines_count; i++) {
        const techniques::Manual &manual = f.lines[p.scroll + i];
        const std::optional<Technique> t = technique(memory, manual.id);
        if (!t) continue;
        v.shown[i] = {true, sheet_line(*t, 0), manual.count, t->partners, TechCan(p.can[p.scroll + i])};
    }
    std::copy(std::begin(p.can_mate), std::end(p.can_mate), v.can_mate);
    const techniques::Manual *const manual = techniques::chosen(p, f);
    const bool learning = v.mode == TechMode::Manuals || v.mode == TechMode::Forget || v.mode == TechMode::Sure;
    if (const std::optional<Technique> t = technique(memory, learning && manual && v.mode != TechMode::Forget ? manual->id : f.known[p.slot].id))
        v.about = technique_words(*t);
    if (learning && manual) {
        if (const std::optional<Technique> t = technique(memory, manual->id)) v.learning = technique_name(*t);
        if (v.slots[p.slot].known) v.forgetting = v.slots[p.slot].what.name;
    }
    const Shirt shirt = roster::shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    for (int i = 0; i < f.count + int(f.alone); i++) {
        const std::optional<Person> about = person(memory, entry_of(memory, f.players[i]));
        if (!about) continue;
        TeamPlayer &out = v.players[i];
        out.uid = about->uid;
        out.name = nickname(memory, about->entry);
        out.position = about->position, out.element = about->element, out.level = about->level;
        Portrait face;
        unpacked += portrait(memory, *about, shirt, unpacked < 3, face);
        out.picture_id = face.id;
        out.picture = std::move(face.picture);
    }
}

} // namespace

void install() { screen.install(); }
bool shown(TechView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::techniques_page
