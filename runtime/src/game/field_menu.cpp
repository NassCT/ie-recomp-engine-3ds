// The field's menu (field_menu.h): the game's lists by name, its sprites and the bag's left out of the picture, and a
// click played on its own menu.
//
// It is the menu of the DS games, whose fields are at the same places: found by reading its code in the game's module,
// then checked on its own picture (docs/NATIVE-PAGES.md).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "field_menu.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <mutex>

#include "emblem.h"
#include "frontend/frontend.h"
#include "hidden_sprites.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"

namespace game::field_menu {
namespace {

using native::kFading;
using native::kModule;
using native::light;
using native::memory;

// --- The game's lists ----------------------------------------------------------------------------------------------

// A line: the bit of the story's progress that gives it (0: from the start) and the list it opens (0: a screen).
struct Line {
    MenuItem item;
    uint8_t bit = 0, list = 0;
    uint16_t word = 0; // its own number in the game's texts; 0: it follows the line before it
};
struct List {
    uint32_t kind; // the game's number for it
    uint16_t title, words; // in the game's texts: the words of its lines follow one another from the second
    const Line *lines;
    int count;
};
constexpr uint32_t kMainList = 1;

using Item = MenuItem;
constexpr Line kMain[] = {{Item::Friends}, {Item::Inventory, 0, 20}, {Item::Formation, 0, 16}, {Item::Info, 0, 17}, {Item::System, 0, 19}, {Item::Save, 4}};
constexpr Line kInventory[] = {{Item::Items}, {Item::Equipment}, {Item::Techniques}};
constexpr Line kFormation[] = {{Item::Match, 0, 0, 794}, {Item::Battle, 0, 0, 105}, {Item::Connect, 0, 0, 385}, {Item::Connect, 0, 0, 386}, {Item::Connect, 0, 0, 387}};
constexpr Line kInfo[] = {{Item::Blog, 6},    {Item::Organise, 18, 21}, {Item::Binder, 7},       {Item::TechniqueBinder, 17},
                          {Item::Status, 1},  {Item::Kits, 10},         {Item::ConnectInfo, 11}, {Item::Standings, 12}};
// Bomb Blast and Lightning Bolt: what came with Ogre is not there.
constexpr Line kShortInfo[] = {{Item::Blog, 6}, {Item::Binder, 7}, {Item::Status, 1}, {Item::Kits, 10}, {Item::ConnectInfo, 11}, {Item::Standings, 12}};
constexpr Line kOrganise[] = {{Item::Match, 20}, {Item::Connect, 21}, {Item::Connect, 22}, {Item::Connect, 23}};
constexpr Line kSystem[] = {{Item::Records, 19}, {Item::Help, 2}, {Item::Settings, 3}};
constexpr List kLists[] = {{kMainList, 435, 436, kMain, int(std::size(kMain))},
                           {20, 440, 441, kInventory, int(std::size(kInventory))},
                           {16, 442, 0, kFormation, int(std::size(kFormation))},
                           {17, 444, 445, kInfo, int(std::size(kInfo))},
                           {21, 447, 448, kOrganise, int(std::size(kOrganise))},
                           {19, 449, 450, kSystem, int(std::size(kSystem))}};
constexpr List kShortInfoList = {17, 444, 446, kShortInfo, int(std::size(kShortInfo))};
constexpr uint16_t kPointWords[2] = {58, 59};

constexpr uint32_t kIsOgre = kModule + 0x182C18u; // (): the cartridge is Team Ogre Attacks!
std::atomic<bool> g_ogre{true};
void ask_cartridge(const native::Game &game) {
    static const bool ogre = game(kIsOgre, {}) != 0; // it never changes
    g_ogre.store(ogre, std::memory_order_relaxed);
}

const List *list_of(uint32_t kind) {
    if (kind == kShortInfoList.kind && !g_ogre.load(std::memory_order_relaxed)) return &kShortInfoList;
    for (const List &list : kLists)
        if (list.kind == kind) return &list;
    return nullptr;
}

constexpr uint32_t kProgress = 0x08B380A4u;
bool given(const Line &line) { return !line.bit || (memory.u32(kProgress) >> line.bit & 1); }

// --- The game's menu -----------------------------------------------------------------------------------------------

constexpr uint32_t kFieldKeys = kModule + 0xF7F00u; // (the field, the buttons just pressed): gives them to its menu
constexpr uint32_t kOpenList = kModule + 0x173220u; // (kind)
constexpr uint32_t kChooseLine = kModule + 0x27C2BCu; // (window, line, 0, 1)

// kMenu: how many lists are open, their kinds from +4, the dark veil's sprite at +0x24, then what it is about to do:
// close lists (+0x128, how many after it), open one (+0x12A). kWindows: the window of each list.
constexpr uint32_t kMenu = 0x08B5C42Cu, kWindows = 0x08B5C40Cu, kWindowClass = 0x00F41908u, kPointsBox = 0x08B1F7C0u;
constexpr uint32_t kKinds = 4, kVeil = 0x24, kClosing = 0x128, kClosingCount = 0x129, kOpening = 0x12A;
constexpr uint32_t kWindowSprites = 0xC, kWindowSpriteCount = 16, kLineCount = 0xB0, kChosen = 0xB8, kWindowSize = 0x150;
constexpr uint32_t kDeep = 8;

constexpr uint32_t kPoints = 0x08B40F30u; // the prestige, then the friendship
constexpr uint32_t kObjective = 0x08B37F4Au, kObjectiveSize = 64;

// The field: its state, and the bag in it: +2 the button it gives, +6 its sprite, +8 shown.
constexpr uint32_t kField = 0x08B1E4CCu, kFieldClass = 0x00F3E8A8u, kFieldState = 12, kFieldReady = 13, kBag = 0x1AAu, kButtonX = 0x400;

uint32_t depth() { return std::min(memory.u32(kMenu), kDeep); }
uint32_t kind_at(uint32_t level) { return memory.u32(kMenu + kKinds + 4 * level); }
uint32_t window_at(uint32_t level) { return memory.u32(kWindows + 4 * level); }
int chosen_at(uint32_t level) { return int(memory.u32(window_at(level) + kChosen)); }

// The menu is open, with no list but those above.
bool known() {
    const uint32_t lists = memory.readable(kMenu, kOpening + 2) ? depth() : 0;
    if (!lists || kind_at(0) != kMainList) return false;
    for (uint32_t i = 0; i < lists; i++) {
        const List *const list = list_of(kind_at(i));
        const uint32_t window = window_at(i);
        if (!list || !window || !memory.readable(window, kWindowSize) || memory.u32(window) != kWindowClass) return false;
        const int count = int(memory.u32(window + kLineCount));
        if (count != list->count && !(i == 0 && count == list->count - 1)) return false; // the game may leave Save out
    }
    return true;
}

uint32_t bag_sprite() { // 0: not shown
    const uint32_t field = memory.readable(kField, 4) ? memory.u32(kField) : 0;
    if (!field || !memory.readable(field, kBag + 0x10) || memory.u32(field) != kFieldClass) return 0;
    const uint32_t bag = field + kBag;
    return memory.u16(bag + 2) == kButtonX && memory.u8(bag + 8) ? memory.u16(bag + 6) : 0;
}

bool fading() { return memory.u8(kFading) || memory.u8(kFading + 8); }

// --- A click, on the game's thread ---------------------------------------------------------------------------------

std::atomic<bool> g_on{true};
// With a theme too, over the whole window; the bag then stays the game's.
bool drawn() { return (native::is_on() || native::look()) && g_on.load(std::memory_order_relaxed); }

std::mutex g_lock; // over what the window's thread gives and reads
int g_area = -1;
std::atomic<bool> g_loaded{false}, g_settings{false};
FieldMenuView g_view;
bool g_open = false;
float g_bag = 0;
int g_frame = 0;

// The lists on the way to a line opened, and the line the chosen one: A then does the rest, as with the buttons. A line
// the story has not given yet stops there, and the game refuses it. False when there is no such line.
bool go_to(const native::Game &game, const std::vector<int> &path) {
    uint32_t kind = kMainList;
    for (uint32_t level = 0; level < path.size(); level++) {
        const List *const list = list_of(kind);
        if (!list || path[level] >= list->count) return false;
        if (level == depth()) game(kOpenList, {kind});
        if (level >= depth()) return false; // no room for one more
        if (path[level] >= int(memory.u32(window_at(level) + kLineCount))) return false;
        game(kChooseLine, {window_at(level), uint32_t(path[level]), 0, 1});
        const Line &line = list->lines[path[level]];
        if (!given(line)) break;
        kind = line.list;
    }
    return true;
}

// The team of the wireless games, as the game's own screen of it reads it.
constexpr uint32_t kSide = kModule + 0x19492Cu, kTeamLevel = kModule + 0x189F18u; // (); (the teams, which): the average
constexpr uint32_t kWirelessLineUp = 2; // from this menu, its screen looks at the first line-up of the wireless games
constexpr uint32_t kRecord = 0x08B40A60u + 0x4DC; // matches played, won, all together

// The title of a record, teamtitle.dat: 20 lines of 32 bytes, a name and three conditions (a number, how to compare with
// it). The first line whose conditions are all met: the matches won as a percentage, how many were played, then the third
// number for each win.
std::string team_title(uint32_t played, uint32_t won, uint32_t third) {
    const auto met = [](int how, uint64_t value, uint64_t limit) {
        switch (how) {
            case 1: return value == limit;
            case 2: return value < limit;
            case 3: return value <= limit;
            case 4: return value >= limit;
            case 5: return value > limit;
            default: return true;
        }
    };
    const std::vector<uint8_t> &lines = translated_file("logic/teamtitle.dat");
    for (size_t at = 0; at + 32 <= lines.size(); at += 32) {
        const uint8_t *const l = &lines[at];
        if (met(l[0x1B], uint64_t(won) * 100, uint64_t(l[0x1A]) * std::max(played, 1u)) && met(l[0x1D], played, l[0x1C]) &&
            met(l[0x1F], won ? uint64_t(third) * 100 : 0, uint64_t(l[0x1E]) * std::max(won, 1u)))
            return file_text(lines, at, 25);
    }
    return {};
}

// The line under the player's hand, given by the story.
bool on_line(MenuItem item) {
    const uint32_t level = depth() - 1;
    const List *const list = list_of(kind_at(level));
    const int line = chosen_at(level);
    return line >= 0 && line < list->count && list->lines[line].item == item && given(list->lines[line]);
}

constexpr uint32_t kSoundChoose = 6;
constexpr uint32_t kA = 1, kB = 2, kRight = 0x10, kLeft = 0x20, kUpDown = 0xC0;

// The menu's frame, with the buttons just pressed: a click becomes the line chosen and A, or B to go back. Right opens
// the list of a line and Left leaves it: in the game they do nothing here.
bool menu_frame(Ctx *ctx, uint32_t, RecompFn) {
    if (!drawn()) return false;
    ask_cartridge({ctx});
    int area;
    {
        std::lock_guard lk(g_lock); // never held while the game runs
        if (!known()) g_area = -1;
        area = g_area;
    }
    if (!known()) return false;
    if (memory.u8(ctx->r[0] + kFieldState) != kFieldReady || memory.u8(kMenu + kClosing) || memory.u8(kMenu + kOpening)) return false;
    uint32_t &pressed = ctx->r[1];
    if (area >= 0) {
        if ((memory.u16(native::kRepeated) | pressed) & kUpDown) return false; // the cursor moves first, without looking at A
        const std::vector<int> path = menu_path(area);
        uint32_t keep = 1;
        while (keep < depth() && keep < path.size() && chosen_at(keep - 1) == path[keep - 1]) keep++;
        if (!path.empty() && depth() > keep) { // this frame closes those beside the way, the click is for the next one
            native::write8(kMenu + kClosingCount, depth() - keep);
            native::write8(kMenu + kClosing, 1);
            pressed = 0;
            return false;
        }
        {
            std::lock_guard lk(g_lock);
            g_area = -1;
        }
        pressed = path.empty() ? kB : go_to({ctx}, path) ? kA : 0;
    } else {
        const uint32_t level = depth() - 1;
        const List *const list = list_of(kind_at(level));
        const int line = chosen_at(level);
        if (pressed & kRight && line >= 0 && line < list->count && list->lines[line].list) pressed |= kA;
        if (pressed & kLeft && level > 0) pressed |= kB;
    }
    if (pressed & kA && on_line(Item::ConnectInfo)) pressed &= ~kA; // the menu shows it all
    if (pressed & kA && on_line(Item::Settings)) {
        pressed &= ~kA; // the game's screen stays closed
        native::sound({ctx}, kSoundChoose);
        g_settings = true;
    }
    return false;
}

// --- What it shows -------------------------------------------------------------------------------------------------

std::vector<MenuLine> read_lines(const native::Game &game, uint32_t kind) {
    std::vector<MenuLine> out;
    const List *const list = list_of(kind);
    for (int i = 0; list && i < list->count; i++) {
        const Line &line = list->lines[i];
        out.push_back({line.item, line.word ? native::text(game, line.word) : native::text(game, list->words, i), given(line),
                       line.list ? read_lines(game, line.list) : std::vector<MenuLine>()});
        if (!given(line)) out.back().label = "????"; // as the game writes it
    }
    if (kind == kMainList && !given(kMain[std::size(kMain) - 1])) out.pop_back(); // Save: the game leaves it out
    return out;
}

void read_team(const native::Game &game, MenuTeam &out) {
    out.shown = on_line(Item::ConnectInfo);
    if (!out.shown) return;
    const uint32_t side = game(kSide, {}), played = memory.u32(kRecord), won = memory.u32(kRecord + 4);
    out.name = roster::team_name(memory, int(side)), out.title = team_title(played, won, memory.u32(kRecord + 8));
    out.level = int(std::min(game(kTeamLevel, {roster::kMatch, kWirelessLineUp}), 99u)), out.wins = int(std::min(won, 999u));
    const int emblem = memory.u8(roster::kTeams + (side ? roster::kTeamSize : 0) + roster::kTeamEmblem);
    if (out.emblem.id != kEmblemId + uint32_t(emblem)) out.emblem = team_emblem(emblem), out.emblem.id = kEmblemId + uint32_t(emblem);
}

// The four who walk with the hero.
void read_walkers(MenuWalker (&out)[4]) {
    const roster::Shirt shirt = roster::shirt(memory);
    const auto ours = roster::entries(memory);
    int n = 0;
    for (uint32_t i = 0; i < 4; i++) {
        const uint16_t uid = memory.u16(roster::kMatch + 0x4CC + 16 * roster::our_side(memory) + 2 * i) & 0xFFF;
        const auto at = std::find_if(ours.begin(), ours.end(), [&](const auto &one) { return one.first == uid; });
        const std::optional<roster::Person> who = uid && at != ours.end() ? roster::person(memory, at->second) : std::nullopt;
        if (!who) continue;
        MenuWalker &w = out[n++];
        if (w.player.uid != who->uid) w.player = {}, w.player.uid = who->uid, w.player.name = roster::nickname(memory, who->entry);
        w.player.position = who->position, w.player.element = who->element, w.player.level = who->level;
        w.fp = who->fp, w.fp_max = who->fp_max, w.tp = who->tp, w.tp_max = who->tp_max;
        Portrait face;
        portrait(memory, *who, shirt, true, face);
        w.player.picture_id = face.id, w.player.picture = std::move(face.picture);
    }
    for (; n < 4; n++) out[n] = {};
}

void read(Ctx *ctx) {
    static FieldMenuView now;
    static bool was_open = false; // the words are read again each time it opens
    const native::Game game{ctx};
    ask_cartridge(game);
    const bool on = drawn(), open = on && known();
    if (open) {
        if (g_loaded.exchange(false) || !was_open) {
            now.lines = read_lines(game, kMainList);
            now.title = native::text(game, list_of(kMainList)->title);
            for (int i = 0; i < 2; i++) now.points[i] = native::text(game, kPointWords[i]);
            now.objective = objective();
            for (MenuWalker &who : now.walkers) who = {};
        }
        now.cursor.clear();
        for (uint32_t level = 0; level < depth(); level++) now.cursor.push_back(chosen_at(level));
        now.prestige = memory.u32(kPoints), now.friendship = memory.u32(kPoints + 4);
        now.light = light();
        read_team(game, now.team);
        if (native::look()) read_walkers(now.walkers); // only a theme shows them: their faces take time
    }
    std::lock_guard lk(g_lock);
    if (open) g_view = now;
    if (!open || !was_open || fading()) g_area = -1; // too late: it would be played when the player comes back
    was_open = g_open = open;
    g_bag = on && native::is_on() && bag_sprite() ? light() : 0;
    g_frame = frontend::game_frame_count();
}

// The veil, the windows, the box of points and the bag.
void hide(std::vector<int> &out) {
    if (!drawn()) return;
    if (const uint32_t bag = native::is_on() ? bag_sprite() : 0) out.push_back(int(bag));
    if (!known()) return;
    out.push_back(int(memory.u32(kMenu + kVeil)));
    if (const uint32_t box = memory.readable(kPointsBox, 4) ? memory.u32(kPointsBox) : 0; box && memory.readable(box, 12))
        out.push_back(int(memory.u32(box + 8)));
    for (uint32_t level = 0; level < depth(); level++)
        for (uint32_t i = 0; i < kWindowSpriteCount; i++)
            if (const uint32_t sprite = memory.u32(window_at(level) + kWindowSprites + 4 * i)) out.push_back(int(sprite));
}

bool still_shown() { return frontend::game_frame_count() - g_frame <= 8; }

} // namespace

void install() {
    kernel::add_call_hook({kFieldKeys}, menu_frame);
    hidden_sprites::add_source(hide, read);
}

void set_on(bool value) { g_on.store(value, std::memory_order_relaxed); }

void state_loaded() {
    std::lock_guard lk(g_lock);
    g_area = -1;
    g_loaded = true;
    g_settings = false;
}

bool shown(FieldMenuView &out) {
    std::lock_guard lk(g_lock);
    if (!g_open || !still_shown()) return false;
    out = g_view;
    return true;
}

void press(int area) {
    std::lock_guard lk(g_lock);
    if (g_open) g_area = area;
}

bool dark() { return memory.readable(kFading, 16) && light() <= 0 && light(kFading) <= 0; }

Place place() {
    if (!memory.readable(kFading, 16) || fading()) return Place::Elsewhere;
    return known() ? Place::Lists : bag_sprite() ? Place::Town : Place::Elsewhere;
}

std::string objective() {
    std::vector<uint8_t> letters(kObjectiveSize);
    for (uint32_t i = 0; i < kObjectiveSize; i++) letters[i] = memory.u8(kObjective + i);
    return file_text(letters, 0, letters.size());
}

bool settings_asked() { return g_settings.exchange(false); }

float bag() {
    std::lock_guard lk(g_lock);
    return !g_open && still_shown() ? g_bag : 0;
}

} // namespace game::field_menu
