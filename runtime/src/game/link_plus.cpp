// The gifts of "Link + (Ogres)" without a second console (link_plus.h).
//
// On the title screen, where the game would wait for the other console, it goes straight to its mode for matches, as it
// does once the consoles have found each other; there, to the list the exchange would have ended on, with nothing asked
// of the other team. What is taken, what is refused and the save are all the game's.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "link_plus.h"

#include "log.h"
#include "native_page.h"

namespace game::link_plus {
namespace {

using namespace native;

// What the game is about to play. "Link + " sets the first two or the last; kOgres: the tables of this menu's.
constexpr uint32_t kSession = 0x08B40A60u;
constexpr uint32_t kWireless = kSession + 26, kStreetPass = kSession + 27;
constexpr uint32_t kForPlayers = kSession + 119, kForItems = kSession + 120, kOgres = kSession + 121;

bool chosen() { return memory.u8(kOgres) && (memory.u8(kForPlayers) || memory.u8(kForItems)); }

// A mode of the game and its scenes: two at once, each with the one shown and the one asked for.
constexpr uint32_t kTitle = 0x00F3D444u, kTitleFrame = kModule + 0x8BD4Cu;
constexpr uint32_t kMatch = 0x00F3CCA4u, kMatchFrame = kModule + 0x6D450u;
constexpr uint32_t kChanges = 4, kTurn = 12, kScenes = 20;
constexpr uint32_t kSetScene = kModule + 0x175FC8u; // (mode, which of the two, scene)
constexpr uint32_t kFade = kModule + 0x18BE10u;     // (frames)
constexpr uint32_t kSetMode = kModule + 0x1690E0u;  // (mode)
constexpr uint32_t kMatches = 2;
constexpr uint8_t kWaiting = 33, kFirst = 50, kPlayerList = 77, kItemList = 80;

uint32_t asked_at(uint32_t mode, uint32_t which) {
    return mode + kScenes + 6 * (memory.u32(mode + kTurn + 4 * which) & 1) + 3 * which + 2;
}

bool on_title(Ctx *ctx, uint32_t, RecompFn) {
    const uint32_t mode = ctx->r[0];
    if (!memory.readable(mode, kScenes + 12) || memory.u32(mode) != kTitle) return false;
    if (!memory.u8(mode + kChanges) || memory.u8(asked_at(mode, 0)) != kWaiting || !chosen()) return false;
    const Game game{ctx};
    write8(mode + kChanges, 0); // the scene shown stays until the mode ends
    write8(kWireless, 0);
    write8(kStreetPass, 0);
    game(kFade, {6});
    game(kSetMode, {kMatches});
    LOG("[link+] no other console needed: %s", memory.u8(kForPlayers) ? "players" : "items");
    return false;
}

bool on_match(Ctx *ctx, uint32_t, RecompFn) {
    const uint32_t mode = ctx->r[0];
    if (!memory.readable(mode, kScenes + 12) || memory.u32(mode) != kMatch) return false;
    if (!memory.u8(mode + kChanges) || memory.u8(asked_at(mode, 0)) != kFirst || !chosen()) return false;
    if (memory.u8(kWireless) || memory.u8(kStreetPass)) return false;
    const Game game{ctx};
    const uint32_t list = memory.u8(kForPlayers) ? kPlayerList : kItemList;
    for (uint32_t which = 0; which < 2; which++) game(kSetScene, {mode, which, list});
    return false;
}

// The two lists. Their first frame reads the table and lists what the other team earned; the next, here, lists the rest.
struct List {
    uint32_t cls, frame, records, count, empty, fill;
    const Table &table;
};
constexpr List kLists[] = {
    {0x00F40284u, kModule + 0x200EE4u, 464, 476, 31, kModule + 0x1FEFDCu, kPlayers},
    {0x00F401E8u, kModule + 0x1FE028u, 468, 472, 43, kModule + 0x1FC2F8u, kItems},
};
constexpr uint32_t kState = 20, kRead = 1, kListSize = 480;
constexpr uint32_t kTeam = 0x08B1FAE0u;              // the other console's, without which nothing is listed
constexpr uint32_t kEmptyTeam = kModule + 0x131858u; // makes one, nobody in it; the game frees it as it leaves the list

bool on_list(Ctx *ctx, uint32_t target, RecompFn) {
    const List &list = kLists[target == kLists[1].frame];
    const uint32_t screen = ctx->r[0];
    if (!memory.readable(screen, kListSize) || memory.u32(screen) != list.cls) return false;
    if (memory.u32(screen + kState) != kRead || !chosen()) return false;
    const uint32_t records = memory.u32(screen + list.records), count = memory.u32(screen + list.count);
    if (!count || count > 1000 || !memory.readable(records, count * list.table.record)) return false;
    if (!ask_nothing(list.table, mem::ptr(records), count)) return false;
    const Game game{ctx};
    if (!memory.u32(kTeam)) game(kEmptyTeam, {});
    write8(screen + list.empty, 0);
    game(list.fill, {screen});
    return false;
}

} // namespace

void install() {
    kernel::add_call_hook({kTitleFrame}, on_title);
    kernel::add_call_hook({kMatchFrame}, on_match);
    for (const List &list : kLists) kernel::add_call_hook({list.frame}, on_list);
}

} // namespace game::link_plus
