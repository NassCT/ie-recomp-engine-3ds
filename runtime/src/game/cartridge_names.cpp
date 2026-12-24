// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "cartridge_names.h"

#include "frontend/ie3_save.h"

#include <algorithm>

namespace game::cartridge_names {

std::vector<std::string> read_commands(const std::vector<uint8_t> &commands, const std::vector<uint8_t> &texts) {
    constexpr size_t kRecord = 36, kText = 32, kNameAt = 0x18;
    std::vector<std::string> out(commands.size() / kRecord);
    for (size_t i = 0; i < out.size(); i++) {
        const size_t at = i * kRecord + kNameAt, text = size_t(commands[at] | commands[at + 1] << 8) * kText;
        if (text + kText <= texts.size()) out[i] = frontend::ie3_save::decode_ie3_text(&texts[text], kText);
    }
    return out;
}

std::map<int, std::string> read_teams(const std::vector<uint8_t> &teams) {
    constexpr size_t kRecord = 352, kName = 32, kNumberAt = 0x20;
    std::map<int, std::string> out;
    for (size_t at = 0; at + kRecord <= teams.size(); at += kRecord)
        out.emplace(teams[at + kNumberAt] | teams[at + kNumberAt + 1] << 8, frontend::ie3_save::decode_ie3_text(&teams[at], kName));
    return out;
}

} // namespace game::cartridge_names
