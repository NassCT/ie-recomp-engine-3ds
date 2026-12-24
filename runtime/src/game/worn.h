// What the players wear, for the pages where it changes (equipment_page.cpp, shop_page.cpp).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <optional>

#include "equipment_rules.h"
#include "native_page.h"
#include "roster.h"

namespace game::equipment {

constexpr uint32_t kTeamPlainBoots = 48, kTeamPlainGloves = 52, kTeamGloves = 74; // of a team

inline uint32_t our_team() { return roster::kTeams + roster::kTeamSize * roster::our_side(native::memory); }

inline Thing thing(uint32_t id, int count) {
    const std::optional<roster::Item> it = roster::item(native::memory, id);
    if (!it) return {};
    Thing out{uint16_t(id), it->kind, uint8_t(std::min(count, 255)), {}};
    const roster::Bonus bonus = roster::item_bonus(native::memory, *it);
    std::copy(std::begin(bonus.stats), std::end(bonus.stats), out.gives);
    out.gives[7] = bonus.fp, out.gives[8] = bonus.tp;
    return out;
}

// What a player has on; a goalkeeper, the team's gloves too.
inline void read_worn(const roster::Person &who, Thing (&worn)[kEquipSlots]) {
    worn[kBoots] = thing(who.boots, 1);
    worn[kFirst] = thing(who.accessories[0], 1);
    worn[kSecond] = thing(who.accessories[1], 1);
    worn[kGloves] = who.other_shirt ? thing(native::memory.u16(our_team() + kTeamGloves), 1) : Thing{};
}

namespace code {
constexpr uint32_t kWearGloves = native::kModule + 0x15B00Cu; // (the team, which side, the item)
}

} // namespace game::equipment
