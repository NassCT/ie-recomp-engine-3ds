// What Team Ogre Attacks! holds of the two other versions and never offers: the transfers of the Apostles from the Sky
// (Lightning Bolt) and of the Devil Army Z (Bomb Blast). Their 22 players are whole on the cartridge, with the scene of
// each recruit (docs/IE3-WORLD.md, "The two versions"). On trial, off until the player asks for it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <filesystem>
#include <iterator>
#include <vector>

class Dump;

namespace game::other_versions {

struct Team {
    uint8_t number;                // in team.pkb
    uint16_t first_uid, last_uid; // its players
};
constexpr Team kTeams[] = {{62, 3401, 3411}, {63, 3421, 3431}};

// usearch.dat: a line a player, its uid and the way to join. Gives those players the way the other versions give them.
// How many changed.
inline int offer_players(std::vector<uint8_t> &search) {
    constexpr size_t kLine = 44, kUid = 0x24, kWay = 0x26;
    constexpr uint8_t kNever = 0xFC, kTransfer = 0x0A;
    int changed = 0;
    for (size_t at = 0; at + kLine <= search.size(); at += kLine) {
        const uint16_t uid = uint16_t(search[at + kUid] | search[at + kUid + 1] << 8);
        for (const Team &team : kTeams)
            if (uid >= team.first_uid && uid <= team.last_uid && search[at + kWay] == kNever) search[at + kWay] = kTransfer, changed++;
    }
    return changed;
}

// HeadhuntList.dat: 64 lines of 4 bytes, the teams of the transfers in their order, a byte for each version then two
// 0; lines of 0 after the last. Adds the two teams there. False: no room, or not such a table; nothing changed then.
inline bool list_teams(std::vector<uint8_t> &list) {
    constexpr size_t kLine = 4;
    if (list.size() % kLine) return false;
    size_t end = list.size();
    while (end && !list[end - 1]) end--;
    end = (end + kLine - 1) / kLine * kLine;
    if (end + std::size(kTeams) * kLine > list.size()) return false;
    for (const Team &team : kTeams) list[end] = list[end + 1] = team.number, end += kLine;
    return true;
}

// The teams open to transfers, `count` numbers in `open`, which has room for `most`: adds those of the two whose bit is
// in `met`, the teams played against. What the other versions' story does after each of the two matches, and this one's
// does not. The new count.
inline uint32_t open_teams(uint8_t *open, uint32_t count, uint32_t most, uint64_t met) {
    for (const Team &team : kTeams) {
        bool there = false;
        for (uint32_t i = 0; i < count; i++) there |= open[i] == team.number;
        if (!there && count < most && met >> team.number & 1) open[count++] = team.number;
    }
    return count;
}

// Before the mods are put over the game: a folder of its two tables, made from the player's cartridge, for
// mods::apply. Empty: not asked for, or another game.
std::filesystem::path tables(Dump &dump, uint64_t program_id);
void install(); // once the game is loaded, before it starts

} // namespace game::other_versions
