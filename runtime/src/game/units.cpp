// Who the cartridge knows (units.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "units.h"

#include <algorithm>
#include <array>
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

// What the same line of logic/unitstat.dat holds (docs/IE3-DATA.md): a value at level 1, at level 99, and how it goes
// from one to the other, a row of logic/status_up.dat.
constexpr size_t kStatLine = 72, kCurve = 104, kLevels = 99;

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

UnitLevel unit_at_level(uint16_t line, int level) {
    const std::vector<uint8_t> &f = translated_file("logic/unitstat.dat"), &curves = cartridge_file("logic/status_up.dat");
    const size_t at = line * kStatLine;
    if (!line || at + kStatLine > f.size()) return {};
    uint8_t u[kStatLine];
    std::copy_n(&f[at], kStatLine, u);
    unhide(u, kStatLine);
    const size_t step = size_t(std::clamp(level, 1, int(kLevels))) - 1;
    const auto grown = [&](int first, int last, uint8_t curve) {
        const size_t where = curve * kCurve + step;
        return first + (last - first) * (where < curves.size() ? curves[where] : 0) / 100;
    };
    UnitLevel out;
    out.fp = uint16_t(grown(le16(u), le16(u + 2), u[4])), out.tp = uint16_t(grown(le16(u + 8), le16(u + 10), u[12]));
    constexpr size_t kStats = 0x10, kPlaces[7] = {0, 1, 3, 2, 4, 6, 5}; // the file has Guard before Control, Guts before Stamina
    for (size_t i = 0; i < 7; i++) {
        const uint8_t *const s = u + kStats + 4 * kPlaces[i];
        out.stats[i] = uint8_t(grown(s[0], s[1], s[2]));
    }
    constexpr size_t kTechniques = 0x2C;
    std::array<const uint8_t *, 4> known;
    for (size_t i = 0; i < 4; i++) known[i] = u + kTechniques + 4 * i;
    std::stable_sort(known.begin(), known.end(), [](const uint8_t *a, const uint8_t *b) { return a[2] < b[2]; }); // as they are learnt
    for (size_t i = 0; i < 4; i++)
        if (le16(known[i]) && known[i][2] <= step + 1) out.techniques[i] = {le16(known[i]), known[i][3]};
    return out;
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
