// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "technique_names.h"

#include "frontend/ie3_save.h"

#include <algorithm>

namespace game::technique_names {

std::vector<std::string> read(const std::vector<uint8_t> &commands, const std::vector<uint8_t> &texts) {
    constexpr size_t kRecord = 36, kText = 32, kNameAt = 0x18;
    std::vector<std::string> out(commands.size() / kRecord);
    for (size_t i = 0; i < out.size(); i++) {
        const size_t at = i * kRecord + kNameAt, text = size_t(commands[at] | commands[at + 1] << 8) * kText;
        if (text + kText <= texts.size()) out[i] = frontend::ie3_save::decode_ie3_text(&texts[text], kText);
    }
    return out;
}

} // namespace game::technique_names
