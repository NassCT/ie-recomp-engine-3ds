// Who the cartridge knows (units.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "units.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

#include "cartridge_files.h"
#include "portrait.h"

namespace game {

namespace {

// A line of either file. The start of an entry of the roster is a line of the first; the second has other places, and
// neither position nor element.
constexpr size_t kLine = 104, kOtherLine = 80;

} // namespace

uint16_t unit_line(uint16_t uid) {
    static const std::unordered_map<uint16_t, uint16_t> lines = [] {
        std::unordered_map<uint16_t, uint16_t> out;
        const std::vector<uint8_t> &f = translated_file("logic/unitbase.dat");
        for (size_t i = 1; (i + 1) * kLine <= f.size(); i++) out.try_emplace(le16(&f[i * kLine + 0x4E]), uint16_t(i));
        return out;
    }();
    const auto found = lines.find(uid);
    return uid && found != lines.end() ? found->second : uint16_t(0);
}

Unit unit_at(uint16_t line) {
    const std::vector<uint8_t> &f = translated_file("logic/unitbase.dat");
    const size_t at = line * kLine;
    if (!line || at + kLine > f.size()) return {};
    const uint8_t *const u = &f[at];
    Unit out;
    out.name = file_text(f, at, 28), out.nickname = file_text(f, at + 0x1C, 16);
    out.profile = le16(u + 0x66);
    roster::Person &p = out.person;
    p.uid = le16(u + 0x4E), p.head = le16(u + 0x50), p.build = u[0x52], p.girl = u[0x5A] == 2, p.neck = u[0x5C];
    p.position = u[0x5D] >> 5, p.element = std::min<uint8_t>(u[0x62], 4);
    p.keeps_goal = p.position == 1;
    return out;
}

bool find_unit(uint16_t uid, Unit &out) {
    if (const uint16_t line = unit_line(uid)) {
        out = unit_at(line);
        return true;
    }
    const std::vector<uint8_t> &f = translated_file("logic/unitbase_npc.dat");
    for (size_t at = kOtherLine; uid && at + kOtherLine <= f.size(); at += kOtherLine) {
        const uint8_t *const u = &f[at];
        if (le16(u + 0x40) != uid) continue;
        out = {};
        out.name = out.nickname = file_text(f, at + 0x10, 16);
        out.person.uid = uid, out.person.head = le16(u + 0x42), out.person.build = u[0x44];
        out.person.girl = u[0x4C] == 2, out.person.neck = u[0x4E];
        return true;
    }
    return false;
}

bool show_unit(const roster::Memory &m, const Unit &unit, const roster::Shirt &worn, bool unpack, TeamPlayer &out) {
    out.uid = unit.person.uid;
    out.name = unit.nickname;
    out.position = unit.person.position, out.element = unit.person.element;
    Portrait face;
    const bool made = portrait(m, unit.person, worn, unpack, face);
    out.picture_id = face.id;
    out.picture = std::move(face.picture);
    return made;
}

} // namespace game
