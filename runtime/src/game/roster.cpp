// The players of the team in the game's memory (roster.h). What is where: docs/IE3-DATA.md and docs/IE3-SAVE.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "roster.h"
#include "technique_sign.h"

#include <algorithm>

#include "cartridge_files.h"
#include "formations.h"

namespace game::roster {
namespace {

constexpr uint32_t kRoster = 0x08B1E390u; // a pointer: +8 the list of the players' entries, +0x18 how many it can have
constexpr uint32_t kEntrySize = 0x98u, kRecordSize = 0x6Cu;
constexpr uint32_t kCommands = kMatch + 0x7D4u, kCommandSize = 36, kCommandCount = 512;
constexpr size_t kItemSize = 44, kLine = 32;
constexpr uint32_t kItemCount = 1024, kBag = 0x08B40A60u + 0xB0; // how many of each, a byte

} // namespace

std::vector<std::pair<uint16_t, uint32_t>> entries(const Memory &m, bool gone) {
    std::vector<std::pair<uint16_t, uint32_t>> out;
    const uint32_t roster = m.readable(kRoster, 4) ? m.u32(kRoster) : 0;
    if (!roster || !m.readable(roster, 0x1C)) return out;
    const uint32_t list = m.u32(roster + 8), count = m.u16(roster + 0x18);
    if (!list || count > 256 || !m.readable(list, 4 * count)) return out;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t e = m.u32(list + 4 * i);
        if (e && m.readable(e, kEntrySize) && (gone || (m.u16(e + 0x8E) & 1))) out.emplace_back(m.u16(e + 0x4E), e);
    }
    return out;
}

uint32_t entry_of(const Memory &m, uint32_t uid) {
    for (const auto &[who, entry] : entries(m))
        if (uid && who == uid) return entry;
    return 0;
}

std::optional<Person> person(const Memory &m, uint32_t entry) {
    if (!entry || !m.readable(entry, kEntrySize)) return std::nullopt;
    const uint32_t r = m.u32(entry + 0x68);
    if (!r || !m.readable(r, kRecordSize)) return std::nullopt;
    Person p;
    p.entry = entry;
    p.uid = m.u16(entry + 0x4E);
    p.build = m.u8(entry + 0x52);
    p.head = m.u16(entry + 0x50);
    p.girl = m.u8(entry + 0x5A) == 2;
    p.neck = m.u8(entry + 0x5C);
    p.position = m.u8(entry + 0x5D) >> 5;
    p.element = std::min<uint8_t>(m.u8(entry + 0x62), 4);
    p.profile = m.u16(entry + 0x66);
    p.fp_max = m.u16(entry + 0x6C), p.tp_max = m.u16(entry + 0x6E);
    p.other_shirt = (m.u16(entry + 0x8E) & 0x80) != 0;
    p.keeps_goal = m.u8(r + 0x57) == 1; // their spot in the last match's team
    p.number = m.u8(entry + 0x96);
    p.xp = m.u32(r);
    p.boots = m.u16(r + 0x10);
    p.accessories[0] = m.u16(r + 0x12), p.accessories[1] = m.u16(r + 0x14);
    p.fp = m.u16(r + 0x34), p.tp = m.u16(r + 0x36);
    for (uint32_t i = 0; i < 6; i++) p.techniques[i] = m.u16(r + 0x38 + 2 * i), p.uses[i] = m.u8(r + 0x44 + i);
    p.level = m.u8(r + 0x4A);
    return p;
}

std::string letters(const Memory &m, uint32_t at, size_t size) {
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; i++) bytes[i] = m.u8(at + uint32_t(i));
    return file_text(bytes, 0, size);
}
std::string name(const Memory &m, uint32_t entry) { return entry ? letters(m, entry, 28) : std::string(); }
std::string nickname(const Memory &m, uint32_t entry) { return entry ? letters(m, entry + 0x1C, 16) : std::string(); }

std::string team_name(const Memory &m, int team) { return letters(m, kTeams + (team ? kTeamSize : 0) + kTeamName, 32); }

std::optional<Technique> technique(const Memory &m, uint32_t id) {
    const uint32_t table = m.readable(kCommands, 4) ? m.u32(kCommands) : 0;
    if (!id || id >= kCommandCount || !table || !m.readable(table + id * kCommandSize, kCommandSize)) return std::nullopt;
    const uint32_t at = table + id * kCommandSize;
    const uint8_t kind = m.u8(at), effect = m.u8(at + 0x13);
    Technique t;
    t.kind = uint8_t(kind >= 5 && kind <= 9 ? kind - 4 : 0);
    t.cost = m.u16(at + 4);
    t.element = m.u8(at + 8);
    t.sign = technique_sign(effect);
    t.growth = m.u8(at + 0x14);
    t.line = m.u16(at + 0x18), t.words = m.u16(at + 0x1A);
    t.partners = m.u8(at + 0xA), t.asks = m.u8(at + 0xB);
    return t;
}

uint32_t technique_at(const Memory &m, uint32_t id) { return m.u32(kCommands) + id * kCommandSize; }

std::string technique_name(const Technique &t) { return file_text(translated_file("logic/command.STR"), size_t(t.line) * kLine, kLine); }

std::string technique_words(const Technique &t) { // what it is on a line, what it is for under it
    const std::vector<uint8_t> &text = translated_file("logic/command.STR");
    const size_t from = size_t(t.words) * kLine, end = std::min(from + 4 * kLine, text.size());
    size_t cut = from;
    while (cut < end && text[cut] && text[cut] != '\n') cut++;
    std::string out = file_text(text, from, cut - from);
    if (cut < end && text[cut]) out += '\n' + file_text(text, cut + 1, end - cut - 1);
    return out;
}

std::string technique_stage(const Technique &t, int stage) {
    if (stage < 2) return {};
    return t.growth > 200 ? "V" + std::to_string(stage) : t.growth > 100 ? "+" + std::to_string(stage - 1) : "L" + std::to_string(stage);
}

std::string technique_grown(const Technique &t, int uses) {
    constexpr size_t kRecord = 41;
    const std::vector<uint8_t> &f = cartridge_file("logic/lvup_command.dat"); // the group, then for each stage the uses and the power
    int level = 1;
    for (size_t at = 0; t.growth && at + kRecord <= f.size(); at += kRecord) {
        if (f[at] != t.growth) continue;
        for (size_t i = 1; i + 1 < kRecord && f[at + i] != 255 && f[at + i] && uses >= f[at + i]; i += 2) level++;
        break;
    }
    return technique_stage(t, level);
}

std::optional<Item> item(const Memory &m, uint32_t id) {
    if (!id || id >= kItemCount || !m.readable(kMatch + 2008, 40)) return std::nullopt;
    const uint32_t lines = m.u32(kMatch + 2044), records = m.u32(kMatch + 2008);
    if (!lines || !records || !m.readable(lines + 2 * id, 2)) return std::nullopt;
    const uint32_t at = records + m.u16(lines + 2 * id) * uint32_t(kItemSize);
    if (!m.readable(at, kItemSize)) return std::nullopt;
    uint8_t r[kItemSize]; // hidden in memory as in the file
    for (uint32_t i = 0; i < kItemSize; i++) r[i] = m.u8(at + i);
    unhide(r, sizeof(r));
    return Item{r[0x1D], le16(&r[0x1E]), le16(&r[0x20]), le16(&r[0x26]), r[0x25]};
}

int item_count(const Memory &m, uint32_t id) { return id && id < kItemCount ? m.u8(kBag + id) : 0; }

Bonus item_bonus(const Memory &m, const Item &item) {
    const uint32_t table = m.u32(kMatch + 2012), at = table + 16 * (item.points & 0x3FFu);
    if (item.points >> 14 != 1 || !table || !m.readable(at, 16)) return {};
    constexpr uint32_t kOrder[7] = {4, 5, 7, 6, 8, 10, 9}; // kick, body, control, guard, speed, stamina, guts
    Bonus out;
    for (int i = 0; i < 7; i++) out.stats[i] = int8_t(m.u8(at + kOrder[i]));
    out.fp = int16_t(m.u16(at)), out.tp = int16_t(m.u16(at + 2));
    return out;
}

Tactic tactic(const Memory &m, uint32_t number) {
    constexpr uint32_t kSize = 20, kCount = 64;
    const uint32_t table = m.u32(kMatch + 2060), at = table + kSize * number;
    if (!number || number >= kCount || !table || !m.readable(at, kSize)) return {};
    const std::vector<uint8_t> &text = translated_file("logic/tacticscmd.STR");
    return {m.u8(at), m.u8(at + 4), file_text(text, m.u16(at + 12) * kLine, kLine), file_text(text, m.u16(at + 14) * kLine, 5 * kLine)};
}

namespace {
std::vector<uint8_t> item_record(uint32_t id) { // of the cartridge, in the game's language
    const std::vector<uint8_t> &f = translated_file("logic/item.dat");
    const size_t at = size_t(id) * kItemSize;
    if (!id || at + kItemSize > f.size()) return {};
    std::vector<uint8_t> record(f.begin() + ptrdiff_t(at), f.begin() + ptrdiff_t(at + kItemSize));
    unhide(record.data(), record.size());
    return record;
}
} // namespace

std::string item_name(uint32_t item) { return file_text(item_record(item), 0, 29); }

std::string item_words(uint32_t item) {
    const std::vector<uint8_t> record = item_record(item);
    return record.empty() ? std::string() : file_text(translated_file("logic/item.STR"), size_t(le16(&record[0x2A])) * kLine, 256);
}

uint32_t our_side(const Memory &m) {
    if (!m.u8(0x08B40A7Au) && m.u8(0x08B41E37u)) return 2;
    return std::min<uint32_t>(m.u8(0x08B41E2Eu), 2);
}

uint32_t team_uid(const Memory &m, int spot) { return m.u16(kMatch + 0x40C + 32 * our_side(m) + 2 * uint32_t(spot)) & 0xFFF; }

uint32_t four_uid(const Memory &m, int spot) {
    const uint32_t four = kMatch + 0x4CC + 16 * our_side(m);
    for (uint32_t i = 0; i < 4; i++)
        if (m.u8(four + 10 + i) == spot + 1) return m.u16(four + 2 * i) & 0xFFF;
    return 0;
}

std::optional<team::Formation> formation(uint32_t number) {
    using team::kFormationDrawing, team::kFormationRecord;
    const std::vector<uint8_t> &records = cartridge_file("logic/fmt.pkb"), &drawings = cartridge_file("logic/fmtsm.dat");
    const bool four = number >= team::kFirstOfFour;
    const uint32_t line = four ? team::kOfEleven + number - team::kFirstOfFour : number - 1;
    if (number < 1 || (line + 1) * kFormationRecord > records.size() || (number + 1) * kFormationDrawing > drawings.size()) return std::nullopt;
    return team::read_formation(&records[line * kFormationRecord], kFormationRecord, &drawings[number * kFormationDrawing],
                                kFormationDrawing, four ? team::kFour : team::kEleven);
}

Shirt shirt(const Memory &m, int team) {
    const uint32_t at = kTeams + (team ? kTeamSize : 0);
    if (!m.readable(at, kTeamSize)) return {};
    const uint16_t chosen = m.u16(at + 0x28); // for this match; else the team's own
    return {chosen ? chosen : m.u16(at + 0x26), m.u8(at + 0x2C) != 0};
}

} // namespace game::roster
