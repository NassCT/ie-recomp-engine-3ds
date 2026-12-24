// The picture of a pack of one texture of the cartridge ("a_data_replace/.../x.arc").
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <iterator>

#include "cartridge_files.h"
#include "video/internal.h"

namespace game {

// False: no such file, or not such a pack. `out`'s bytes are the kept file's.
inline bool cartridge_texture(const char *path, pica::Texture &out) {
    const std::vector<uint8_t> &file = translated_file(path);
    static constexpr uint8_t kMark[4] = {'C', 'T', 'P', 'K'};
    const auto start = std::search(file.begin(), file.end(), std::begin(kMark), std::end(kMark));
    if (file.end() - start < 0x40) return false;
    const uint8_t *const head = &*start;
    const size_t left = size_t(file.end() - start), at = size_t(le32(head + 8)) + le32(head + 0x28);
    pica::Texture t;
    t.bytes = le32(head + 0x24), t.format = le32(head + 0x2C), t.width = le16(head + 0x30), t.height = le16(head + 0x32);
    const uint32_t pixel = t.format == 0 ? 4 : t.format == 1 ? 3 : t.format <= 4 ? 2 : 0; // the formats of whole bytes: all there are here
    if (!pixel || !t.width || t.width > 1024 || !t.height || t.height > 1024 || (t.width | t.height) % 8) return false;
    if (t.bytes != t.width * t.height * pixel || at > left || t.bytes > left - at) return false;
    t.data = head + at;
    out = t;
    return true;
}

} // namespace game
