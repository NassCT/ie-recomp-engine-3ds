// What Team Ogre Attacks! holds of the two other versions and never offers: the transfers of the Apostles from the Sky
// (Lightning Bolt) and of the Devil Army Z (Bomb Blast). Their 22 players are whole on the cartridge, with the scene of
// each recruit (docs/IE3-WORLD.md, "The two versions"). On trial, off until the player asks for it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <utility>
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
// 0; lines of 0 after the last. Adds the two teams there, then the last again until the lines are in sixes as they were
// (18): the screen shows six a page, and its cursor goes no further than what is left over. A team's second line stays
// empty. False: no room, or not such a table; nothing changed then.
inline bool list_teams(std::vector<uint8_t> &list) {
    constexpr size_t kLine = 4, kPage = 6;
    if (list.size() % kLine) return false;
    size_t end = list.size();
    while (end && !list[end - 1]) end--;
    end = (end + kLine - 1) / kLine * kLine;
    const size_t lines = (end / kLine + std::size(kTeams) + kPage - 1) / kPage * kPage;
    if (lines * kLine > list.size()) return false;
    for (size_t i = 0; end < lines * kLine; i++, end += kLine) list[end] = list[end + 1] = kTeams[std::min(i, std::size(kTeams) - 1)].number;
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

// Team Ogre Attacks! left in Japanese what the terminal says of those 22 players: the end of the text of their script.
// The other versions' half of the cartridge has the same script, its texts in the same order, all translated. A script
// (SSD) says where its texts are in strings "@offset,size" of the text file beside it: gives `script` the places of
// `other`, to go with the text of `other`. False: not such scripts, or not as many texts; nothing changed then.
inline bool take_places(std::vector<uint8_t> &script, const std::vector<uint8_t> &other) {
    constexpr size_t kHeader = 32, kSize = 8, kCode = 16, kStrings = 20, kHead = 4; // a string: its line, which of it, its size
    const auto word = [](const std::vector<uint8_t> &in, size_t at) { return uint32_t(in[at] | in[at + 1] << 8 | in[at + 2] << 16) | uint32_t(in[at + 3]) << 24; };
    const auto strings = [&](const std::vector<uint8_t> &in, auto &&each) { // false: damaged
        if (in.size() < kHeader || in[0] != 'S' || in[1] != 'S' || in[2] != 'D' || in[3]) return false;
        if (word(in, kSize) != in.size() || word(in, kCode) > in.size() - kHeader) return false;
        for (size_t at = kHeader + word(in, kCode); at != in.size(); at += in[at + 3]) {
            if (in.size() - at < kHead || in[at + 3] <= kHead || in[at + 3] > in.size() - at) return false;
            each(at, in[at + 3], in[at + kHead] == '@');
        }
        return true;
    };
    std::vector<std::vector<uint8_t>> places;
    if (!strings(other, [&](size_t at, size_t size, bool place) {
            if (place) places.emplace_back(other.begin() + long(at + kHead), other.begin() + long(at + size));
        })) return false;
    std::vector<uint8_t> out;
    size_t next = 0;
    if (!strings(script, [&](size_t at, size_t size, bool place) {
            if (out.empty()) out.assign(script.begin(), script.begin() + long(at));
            const size_t head = out.size();
            out.insert(out.end(), script.begin() + long(at), script.begin() + long(place ? at + kHead : at + size));
            if (!place || next++ >= places.size()) return;
            out.insert(out.end(), places[next - 1].begin(), places[next - 1].end());
            out[head + 3] = uint8_t(out.size() - head);
        })) return false;
    if (!next || next != places.size()) return false;
    const auto put = [&](size_t at, size_t value) { for (int i = 0; i < 4; i++) out[at + size_t(i)] = uint8_t(value >> 8 * i); };
    put(kSize, out.size()), put(kStrings, out.size() - kHeader - word(out, kCode));
    script = std::move(out);
    return true;
}

// The DS's compression (0x10, the size on three bytes), without compressing: eight bytes as they are after each 0.
inline std::vector<uint8_t> store_lz10(const std::vector<uint8_t> &in) {
    std::vector<uint8_t> out = {0x10, uint8_t(in.size()), uint8_t(in.size() >> 8), uint8_t(in.size() >> 16)};
    for (size_t i = 0; i < in.size(); i++) {
        if (i % 8 == 0) out.push_back(0);
        out.push_back(in[i]);
    }
    return out;
}

// A pack of files: `head` has 48 bytes, then a line a file, its number, where it is in `data` and its size. Gives that
// file other bytes, put at the end. False: no such file.
inline bool put_packed(std::vector<uint8_t> &head, std::vector<uint8_t> &data, uint32_t id, const std::vector<uint8_t> &bytes) {
    for (size_t at = 48; at + 12 <= head.size(); at += 12) {
        const auto put = [&](size_t to, size_t value) { for (int i = 0; i < 4; i++) head[to + size_t(i)] = uint8_t(value >> 8 * i); };
        if ((uint32_t(head[at] | head[at + 1] << 8 | head[at + 2] << 16) | uint32_t(head[at + 3]) << 24) != id) continue;
        data.resize((data.size() + 15) / 16 * 16);
        put(at + 4, data.size()), put(at + 8, bytes.size());
        data.insert(data.end(), bytes.begin(), bytes.end());
        data.resize((data.size() + 15) / 16 * 16);
        return true;
    }
    return false;
}

// Before the mods are put over the game: a folder of those tables and scripts, made from the player's cartridge, for
// mods::apply. Empty: not asked for, or another game.
std::filesystem::path tables(Dump &dump, uint64_t program_id);
void install(); // once the game is loaded, before it starts

} // namespace game::other_versions
