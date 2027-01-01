// The pictures of the cartridge in packs of one texture ("a_data_replace/.../x.arc"), and of files of several such packs.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <iterator>

#include "cartridge_files.h"
#include "video/internal.h"

namespace game {

constexpr uint8_t kTextureMark[4] = {'C', 'T', 'P', 'K'};

// The texture of a pack in `file`, whose mark is at `start`. False: it is not such a pack.
inline bool packed_texture(const std::vector<uint8_t> &file, std::vector<uint8_t>::const_iterator start, pica::Texture &out) {
    if (file.end() - start < 0x40) return false;
    const uint8_t *const head = &*start;
    const size_t left = size_t(file.end() - start), at = size_t(le32(head + 8)) + le32(head + 0x28);
    pica::Texture t;
    t.bytes = le32(head + 0x24), t.format = le32(head + 0x2C), t.width = le16(head + 0x30), t.height = le16(head + 0x32);
    // The formats of whole bytes, and the two compressed ones: all there are here.
    const uint32_t half = t.format == 0 ? 8 : t.format == 1 ? 6 : t.format <= 4 ? 4 : t.format == 0xC ? 1 : t.format == 0xD ? 2 : 0; // bytes, of two pixels
    if (!half || !t.width || t.width > 1024 || !t.height || t.height > 1024 || (t.width | t.height) % 8) return false;
    if (t.bytes != t.width * t.height / 2 * half || at > left || t.bytes > left - at) return false;
    t.data = head + at;
    out = t;
    return true;
}

// False: no such file, or not such a pack. `out`'s bytes are the kept file's.
inline bool cartridge_texture(const char *path, pica::Texture &out) {
    const std::vector<uint8_t> &file = translated_file(path);
    return packed_texture(file, std::search(file.begin(), file.end(), std::begin(kTextureMark), std::end(kTextureMark)), out);
}

// The first of a file of several packs that is wanted.
template <class Wanted> bool cartridge_texture(const char *path, pica::Texture &out, Wanted &&wanted) {
    const std::vector<uint8_t> &file = translated_file(path);
    for (auto at = file.begin(); (at = std::search(at, file.end(), std::begin(kTextureMark), std::end(kTextureMark))) != file.end(); ++at) {
        pica::Texture t;
        if (!packed_texture(file, at, t) || !wanted(t)) continue;
        out = t;
        return true;
    }
    return false;
}

} // namespace game
