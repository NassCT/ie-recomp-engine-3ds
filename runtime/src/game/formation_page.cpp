// The page of the "Formation" screen (formation_page.h). Its rules are formation_rules.h, the same as in the DS games'
// engine; the special tactics are this game's own.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "formation_page.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>

#include "formation_rules.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "team_rules.h"

namespace game::formation_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kFormation = {
    .cls = 0x00F3F04Cu,
    .opening = kModule + 0x1AD7B0u,
    .frame = kModule + 0x1ADEE0u,
    .closing = kModule + 0x1AEF28u,
    .keys = kModule + 0x1ACD00u,
    .touch = kModule + 0x1AF358u,
    .size = 0x10B0,
    .ready = 6,
    .state = 0x22,
    .state_size = 1,
    .themed = true,
};

// Of the screen.
constexpr uint32_t kState = 34, kMenu = 35, kLeaving = 9; // bytes; kMenu: what is open on it, 0: nothing
constexpr uint32_t kNext = 24, kNextKind = 32; // two next screens, 0: back to the menu; 1 to one of the player's screens
constexpr uint32_t kCanItems = 16, kCanTechniques = 12, kCanEquipment = 8, kNoKey = 3968; // what its menu lets through
constexpr uint32_t kPlayers = 1232; // the entries of the sixteen, in no order that matters
constexpr uint32_t kSpot = 1436; // the chosen place, from 1: the closing tells the next screen who is there
constexpr uint32_t kReturned = 33; // a byte: it opens after one of the player's screens
constexpr uint32_t kShapes = 1652, kShapeCount = 3700; // the club's formations: items
constexpr uint32_t kTactics = 4064, kTacticCount = 4192; // its special tactics: items
constexpr uint32_t kMostTactics = 32;
static_assert(kTacticCount + 2 <= kFormation.size);

// The four of the battles are on the same screen, shown in the themes. Its other uses stay the game's: a team that is not the
// club's, a link with another console.
constexpr uint32_t kFourASide = kAsked + 286, kOtherTeam = kAsked + 287, kLink = kAsked + 288;
constexpr uint32_t kAskedPlayer = kAsked + 282; // who the player's screens open on
constexpr uint32_t kInMatch = kMatch + 0x88C;
constexpr uint32_t kBattle = 0x08B40A7Au; // a byte: a match against another player

constexpr uint16_t kBattleWord = 105; // of the field's menu
constexpr uint32_t kTeamTp = 67, kTeamTpMost = kMatch + 1990; // of a team; of each of them
constexpr uint32_t kStats = 0x74, kRecord = 0x68, kRecordFlags = 0x5A; // of a player's entry, of their record

namespace code {
constexpr uint32_t kSwap = kModule + 0x13591Cu; // (the team, which side, the two places, from 1)
constexpr uint32_t kSetFormation = kModule + 0x135608u; // (the team, which side, the formation, four a side, another team, 1)
constexpr uint32_t kSetKey = kModule + 0x135428u; // (screen, one of its players, whether they are the key player)
constexpr uint32_t kIsKey = kModule + 0x136EF8u; // (screen, one of its players)
constexpr uint32_t kCanLeave = kModule + 0x1A8690u; // (screen): a goalkeeper, enough players; else its message opens
constexpr uint32_t kCountTp = kModule + 0x193E50u; // (the team, which side): the team's TP, by who is in it
} // namespace code

// --- What the page keeps, on the game's thread -------------------------------------------------------------------

form::Page g_page;
int g_frames = 0, g_leaving = 0;
form::Leave g_leave = form::Leave::No;

uint32_t our_team() { return kTeams + kTeamSize * our_side(memory); }
bool four() { return memory.u8(kFourASide) != 0; }
uint32_t uid_at(int place) { return !four() ? team_uid(memory, place) : place < team::kFour ? four_uid(memory, place) : 0; }
uint32_t current_shape() { return memory.u16(our_team() + (four() ? kTeamFour : kTeamFormation)); }
uint32_t shape_number(uint32_t item_id) {
    const std::optional<Item> it = item(memory, item_id);
    return it ? it->number : 0;
}

// The formation `number`, for the pitch.
team::Formation shape_of(uint32_t number) { return roster::formation(number).value_or(team::Formation{}); }

// The players' entries by their place, 0 for an empty one, and the formations' items.
struct Look {
    form::Facts f;
    uint32_t entries[kFormPlaces] = {};
    uint16_t items[form::kMostShapes] = {};
};

Look seen(uint32_t screen) {
    Look out;
    form::Facts &f = out.f;
    if (four()) f.eleven = f.places = team::kFour;
    const auto all = entries(memory);
    for (int i = 0; i < kFormPlaces; i++) {
        const uint32_t uid = uid_at(i);
        const auto at = std::find_if(all.begin(), all.end(), [&](const auto &e) { return uid && e.first == uid; });
        if (at == all.end()) continue;
        const uint32_t record = memory.u32(at->second + kRecord);
        if (!record || !memory.readable(record, kRecordFlags + 2)) continue;
        out.entries[i] = at->second;
        f.players[i] = {uint16_t(uid), memory.u16(record + kRecordFlags)};
    }
    f.free = four() || memory.u8(kBattle) || memory.u8(0x08B1E061u) || memory.u8(0x08B41A60u + 689);
    f.can[2] = !memory.u32(screen + kNoKey);
    f.can[3] = memory.u32(screen + kCanEquipment) && equipment_opens();
    f.can[4] = memory.u32(screen + kCanTechniques) != 0;
    f.can[5] = memory.u32(screen + kCanItems) != 0;
    f.can[1] = !four();
    f.tactics = four() ? 0 : int(std::min<uint32_t>(memory.u16(screen + kTacticCount), kMostTactics));
    const uint32_t current = current_shape(), count = memory.u32(screen + kShapeCount);
    for (uint32_t i = 0; i < std::min<uint32_t>(count, form::kMostShapes); i++) {
        const uint16_t id = memory.u16(screen + kShapes + 2 * i);
        const uint32_t number = shape_number(id);
        if (!number) continue;
        if (number == current) f.current = f.count;
        out.items[f.count] = id;
        f.shapes[f.count++] = uint16_t(number);
    }
    form::lay(f, shape_of(current));
    return out;
}

// The game's own checks. When they fail its message is about to open: the page says it instead.
bool can_leave(const Game &game, uint32_t screen) {
    if (game(code::kCanLeave, {screen})) return true;
    write8(screen + kState, kFormation.ready), write8(screen + kMenu, 0);
    return false;
}

void close_page(uint32_t screen) {
    uint32_t next = 0;
    switch (g_leave) {
        case form::Leave::Equipment: next = 0x5D; break;
        case form::Leave::Techniques: next = 0x5C; break;
        case form::Leave::Items: next = 0x5B; break;
        default: next = memory.u8(kFromFriends) ? 0x71 : 0;
    }
    mem::write32(screen + kNext, next);
    mem::write32(screen + kNext + 4, next);
    write8(screen + kNextKind, g_leave != form::Leave::Back);
    mem::write32(screen + kSpot, g_page.place + 1u);
    write8(screen + kState, kLeaving);
}

void apply(const Game &game, uint32_t screen, const form::Result &r, const Look &now) {
    const uint32_t side = our_side(memory);
    if (r.swap) {
        game(code::kSwap, {kMatch, side, g_page.swapped[0] + 1u, g_page.swapped[1] + 1u});
        game(code::kCountTp, {kMatch, side});
    }
    if (r.shape) game(code::kSetFormation, {kMatch, side, r.shape, four(), 0, 1});
    if (!r.key) return;
    for (uint32_t i = 0; i < uint32_t(kFormPlaces); i++) {
        const uint32_t entry = memory.u32(screen + kPlayers + 4 * i);
        if (entry) game(code::kSetKey, {screen, i, entry == now.entries[g_page.place]});
    }
}

// How good each player is in each role, by the reckoning of the Players page (less for one whose position is another).
void rate(const Look &now) {
    for (int i = 0; i < kFormPlaces; i++) {
        const uint16_t uid = now.f.players[i].uid;
        if (g_page.rated[i] == uid) continue;
        g_page.rated[i] = uid;
        team::Player one;
        one.uid = uid;
        for (uint32_t k = 0; uid && k < 7; k++) one.stats[k + 1] = memory.u8(now.entries[i] + kStats + k);
        const std::optional<Person> who = uid ? person(memory, now.entries[i]) : std::nullopt;
        for (int role = 1; role <= 4; role++) {
            const float good = who ? team::fitness(one, who->position, role, kTeamBalanced) : 0.0f; // an empty place counts for nothing
            g_page.good[i][role - 1] = int16_t(std::lround(good * float(form::kGoodUnit)));
        }
    }
}

// --- The screen --------------------------------------------------------------------------------------------------

class FormationScreen final : public PageScreen<FormationView> {
public:
    FormationScreen() : PageScreen(kFormation) {}

private:
    bool wanted(uint32_t) const override {
        if (four() && !look()) return false;
        for (const uint32_t other : {kNoScreens, kOtherTeam, kLink, kInMatch, kBattle})
            if (memory.u8(other)) return false;
        return our_side(memory) < 2;
    }

    bool stays(uint32_t) const override { return !four() || look(); }

    void read(uint32_t screen) {
        now_ = seen(screen);
        form::keep_in_range(g_page, now_.f);
        rate(now_);
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        screen_at_ = screen;
        if (news != News::None) {
            g_page = {};
            g_leaving = 0;
            battle_ = text(game, kBattleWord);
            if (news == News::Opened) g_frames = 0;
            if (news == News::Opened && memory.u8(screen + kReturned)) // on the same player
                for (int i = 0; i < kFormPlaces; i++)
                    if (uid_at(i) == memory.u16(kAskedPlayer)) g_page.place = uint8_t(i);
        }
        read(screen);
        g_frames = std::min(g_frames + 1, 100);
        if (g_page.moved) --g_page.moved;
        if (g_leaving) {
            if (--g_leaving == 0) close_page(screen);
        } else if (g_frames >= kFadeFrames) {
            form::Result r;
            if (in.area >= 0) r = form::click(g_page, now_.f, in.area);
            if (in.area < 0 || (in.pressed && form::only_over(in.area))) r = form::press(g_page, now_.f, in.pressed, in.repeated);
            if (r.sound) g_page.refused = 0;
            if (r.leave != form::Leave::No && !can_leave(game, screen)) r = {form::kSoundNo}, g_page.refused = 1;
            sound(game, uint32_t(r.sound));
            apply(game, screen, r, now_);
            if (r.leave != form::Leave::No) g_leave = r.leave, g_leaving = kFadeFrames;
            read(screen);
        }
        key_ = 0;
        for (uint32_t i = 0; i < uint32_t(kFormPlaces); i++) {
            const uint32_t entry = memory.u32(screen + kPlayers + 4 * i);
            if (entry && game(code::kIsKey, {screen, i})) key_ = entry;
        }
    }

    void describe(FormationView &v) override;
    void closed() override { forget_portraits(); }

    Look now_;
    std::string battle_;
    uint32_t screen_at_ = 0, key_ = 0; // the key player's entry
} screen;

void FormationScreen::describe(FormationView &v) {
    const form::Page &p = g_page;
    const form::Facts &f = now_.f;
    v = {};
    v.ready = true;
    v.four = four();
    if (v.four) v.title = battle_;
    v.dark = darkness(g_frames, g_leaving);
    v.mode = form::mode_of(p);
    v.place = p.place;
    if (v.mode == FormMode::Carry) v.carried = p.carried;
    v.dragged = p.dragged != 0;
    v.option = p.option;
    std::copy(std::begin(f.can), std::end(f.can), v.can);
    v.refused = p.refused != 0;
    v.moved = float(p.moved) / form::kMovedFrames;
    if (p.moved) std::copy(std::begin(p.swapped), std::end(p.swapped), v.swapped);
    v.count = f.count, v.scroll = p.scroll, v.current = f.current;
    v.line = v.mode == FormMode::Shapes ? p.line : f.current;
    v.now = v.next = shape_of(current_shape());
    if (v.line >= 0 && v.line < f.count) {
        v.next = shape_of(f.shapes[v.line]);
        v.changes = v.line != f.current;
        v.name = item_name(now_.items[v.line]);
        v.about = item_words(now_.items[v.line]);
    }
    for (int i = 0; i < kFormShown && p.scroll + i < f.count; i++) {
        FormShape &out = v.shown[i];
        out.item = now_.items[p.scroll + i];
        out.name = item_name(uint32_t(out.item));
        const team::Formation shape = shape_of(f.shapes[p.scroll + i]);
        out.players = f.eleven;
        for (size_t k = 0; k < size_t(f.eleven); k++) out.at[k] = form::spot_of(shape.x[k], shape.y[k]);
    }
    v.team_tp = memory.u8(our_team() + kTeamTp), v.team_tp_max = memory.u8(kTeamTpMost + our_side(memory));
    v.tactic = p.tactic;
    for (int i = 0; i < f.tactics; i++) {
        const Tactic t = tactic(memory, shape_number(memory.u16(screen_at_ + kTactics + 2 * uint32_t(i))));
        v.tactics.push_back({t.name, t.words, std::min<int>(t.kind, 4), t.cost});
    }
    form::strengths(p, f, f.role, -1, -1, v.strength);
    const bool over = v.carried >= 0 && form::can_swap(f, v.carried, p.place);
    form::strengths(p, f, v.next.role.data(), over ? v.carried : -1, over ? p.place : -1, v.strength_after);
    const Shirt shirt = roster::shirt(memory);
    const uint32_t captain = memory.u16(our_team() + kTeamCaptain);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    for (int i = 0; i < kFormPlaces; i++) {
        const std::optional<Person> who = person(memory, now_.entries[i]);
        v.refuses[i] = v.carried >= 0 && i != v.carried && !form::can_swap(f, v.carried, i);
        TeamPlayer &out = v.players[i];
        out.refuses = v.refuses[i];
        if (!who) continue;
        out.uid = who->uid;
        out.name = nickname(memory, who->entry);
        out.position = who->position, out.element = who->element, out.level = who->level;
        out.captain = who->uid == captain;
        if (v.carried >= 0 && i != v.carried && !out.refuses)
            if (const std::optional<int> gain = form::gain(p, f, v.carried, i)) out.rated = true, out.gain = *gain;
        v.fp[i] = std::min(who->fp, who->fp_max), v.fp_max[i] = who->fp_max;
        v.locked[i] = out.locked = form::locked(f, i);
        if (key_ == who->entry) v.key = i;
        Portrait face;
        unpacked += portrait(memory, *who, shirt, unpacked < 3, face);
        out.picture_id = face.id;
        out.picture = std::move(face.picture);
    }
}

} // namespace

void install() { screen.install(); }
bool shown(FormationView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::formation_page
