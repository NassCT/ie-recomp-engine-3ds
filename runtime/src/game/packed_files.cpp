// The packs of files of the DS, that the 3DS game still has (cartridge_files.h). No game here: the unit tests use it alone.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "cartridge_files.h"

#include <utility>

namespace game {

std::vector<uint8_t> packed_entry(const std::vector<uint8_t> &head, const std::vector<uint8_t> &data, uint32_t id) {
    constexpr size_t kEntries = 0x30;
    if (head.size() < kEntries) return {};
    // kind 0 has an offset and a size for each entry, kind 3 a fixed size
    const uint16_t kind = le16(&head[0x12]), count = le16(&head[0x16]);
    const size_t fixed = le32(&head[0x1C]), step = kind == 0 ? 12 : 4;
    if ((kind != 0 && kind != 3) || head.size() < kEntries + count * step) return {};
    for (size_t lo = 0, hi = count; lo < hi;) {
        const size_t mid = (lo + hi) / 2;
        const uint8_t *e = &head[kEntries + mid * step];
        const uint32_t here = le32(e);
        if (here < id) {
            lo = mid + 1;
        } else if (here > id) {
            hi = mid;
        } else {
            const size_t offset = kind == 0 ? le32(e + 4) : mid * fixed, size = kind == 0 ? le32(e + 8) : fixed;
            if (offset > data.size() || size > data.size() - offset) return {};
            return {data.begin() + ptrdiff_t(offset), data.begin() + ptrdiff_t(offset + size)};
        }
    }
    return {};
}

std::vector<uint8_t> unpack_lz10(const std::vector<uint8_t> &in) {
    if (in.size() < 4 || in[0] != 0x10) return {};
    const size_t size = le32(&in[0]) >> 8;
    std::vector<uint8_t> out;
    out.reserve(size);
    for (size_t at = 4; out.size() < size;) {
        if (at >= in.size()) return {};
        const uint8_t flags = in[at++];
        for (int bit = 7; bit >= 0 && out.size() < size; bit--) {
            if (!(flags >> bit & 1)) {
                if (at >= in.size()) return {};
                out.push_back(in[at++]);
                continue;
            }
            if (at + 1 >= in.size()) return {};
            const size_t count = size_t(in[at] >> 4) + 3, back = (size_t(in[at] & 15) << 8 | in[at + 1]) + 1;
            at += 2;
            if (back > out.size()) return {};
            for (size_t i = 0; i < count && out.size() < size; i++) out.push_back(out[out.size() - back]);
        }
    }
    return out;
}

std::vector<uint8_t> unpack_sszl(const std::vector<uint8_t> &in) {
    constexpr size_t kMost = 64u << 20;
    if (in.size() < 16 || in[0] != 'S' || in[1] != 'S' || in[2] != 'Z' || in[3] != 'L') return {};
    const size_t size = le32(&in[12]);
    if (size > kMost) return {};
    std::vector<uint8_t> out, ring(4096); // the last bytes written, from a place of their own
    out.reserve(size);
    size_t here = 0xFEE;
    const auto put = [&](uint8_t byte) {
        out.push_back(ring[here] = byte);
        here = (here + 1) % ring.size();
    };
    for (size_t at = 16; out.size() < size;) {
        if (at >= in.size()) return {};
        const uint8_t flags = in[at++];
        for (int bit = 0; bit < 8 && out.size() < size; bit++) {
            if (at >= in.size()) return {};
            if (flags >> bit & 1) {
                put(in[at++]);
                continue;
            }
            if (at + 1 >= in.size()) return {};
            const size_t from = size_t(in[at] | (in[at + 1] & 0xF0) << 4), count = size_t(in[at + 1] & 15) + 3;
            at += 2;
            for (size_t i = 0; i < count && out.size() < size; i++) put(ring[(from + i) % ring.size()]);
        }
    }
    return out;
}

void unhide(uint8_t *record, size_t size) {
    for (size_t i = 0; i < size; i++) {
        const uint8_t v = record[i] ^ 0xAD;
        record[i] = uint8_t(v >> 2 | v << 6);
    }
    for (const size_t group : {3, 5, 7, 2})
        for (size_t i = 0; i + group <= size; i += group) std::swap(record[i], record[i + group - 1]);
}

} // namespace game
