// The teams' emblems, of the cartridge.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

#include "cartridge_texture.h"
#include "emblem_view.h"

namespace game {

inline std::vector<uint32_t> decoded(const pica::Texture &t) {
    std::vector<uint32_t> out(size_t(t.width) * t.height);
    pica::decode_texture(t, reinterpret_cast<uint8_t *>(out.data()));
    return out;
}

inline Emblem made_emblem(uint32_t id, std::vector<uint32_t> picture, int width, int height) {
    return {id, std::make_shared<const std::vector<uint32_t>>(std::move(picture)), width, height};
}

// By the number in the team's record; none: not in this cartridge. From the game's thread.
inline Emblem team_emblem(int number) {
    char path[64];
    std::snprintf(path, sizeof path, "a_data_replace/emblem_l/data/ie03o_emblem_l_%03d.arc", number);
    pica::Texture t;
    if (!cartridge_texture(path, t)) return {};
    return made_emblem(kEmblemId + uint32_t(number), decoded(t), int(t.width), int(t.height));
}

} // namespace game
