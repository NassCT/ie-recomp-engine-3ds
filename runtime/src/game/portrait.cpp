// The players' portraits (portrait.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "portrait.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

#include "cartridge_files.h"
#include "outlines.h"

namespace game {
namespace {

constexpr int kSide = 64;

// A 64x64 picture of 16 colours (palette, tile map, tiles, sizes) laid over `out`, colour 0 clear. False: not one.
bool lay(std::vector<uint16_t> &out, const std::vector<uint8_t> &packed_picture, const std::vector<uint8_t> &other_palette) {
    const std::vector<uint8_t> pac = unpack_lz10(packed_picture);
    if (pac.size() < 0x24 || le32(&pac[0]) < 3) return false;
    const uint32_t palette = le32(&pac[4]), tiles = le32(&pac[0x14]), bytes = le32(&pac[0x18]);
    if (bytes != kSide * kSide / 2 || tiles > pac.size() || bytes > pac.size() - tiles || palette > pac.size() - 32) return false;
    const uint8_t *colours = other_palette.size() >= 32 ? other_palette.data() : &pac[palette];
    for (int i = 0; i < kSide * kSide; i++) {
        const uint8_t v = pac[tiles + size_t(i / 2)] >> (i & 1 ? 4 : 0) & 15;
        const int x = i / 64 % 8 * 8 + i % 8, y = i / 512 * 8 + i / 8 % 8;
        if (v) out[size_t(y * kSide + x)] = uint16_t((le16(colours + v * 2) & 0x7FFF) | outlines::kDrawn);
    }
    return true;
}

// The picture six times larger, its outlines redrawn (outlines.h), RGBA with the edges' cover in the alpha.
TeamPicture enlarge(const std::vector<uint16_t> &in) {
    constexpr int k = kTeamPictureSize / kSide;
    auto out = std::make_shared<std::vector<uint32_t>>(size_t(kTeamPictureSize) * kTeamPictureSize);
    struct Colour {
        float r, g, b, a;
    };
    auto of = [](uint16_t c) {
        auto part = [&](int s) { return float(c >> s & 31) * 255.0f / 31.0f; };
        return c & outlines::kDrawn ? Colour{part(0), part(5), part(10), 1} : Colour{0, 0, 0, 0};
    };
    for (int y = 0; y < kSide; y++) {
        for (int x = 0; x < kSide; x++) {
            const uint16_t *p = &in[size_t(y * kSide + x)];
            const outlines::Corners cuts = outlines::find_corners(p, x, y, kSide, kSide);
            for (int i = 0; i < k * k; i++) {
                Colour c = of(*p);
                for (int q = 0; cuts && q < 4; q++) {
                    const uint32_t cut = outlines::cut_of(cuts, q);
                    if (!cut) continue;
                    const Colour n = of(outlines::from_row(cuts, q) ? p[outlines::side_y(q) * kSide] : p[outlines::side_x(q)]);
                    const float w = float(outlines::cover(k, cut, q)[i]) / 256.0f, a = c.a * (1 - w) + n.a * w;
                    if (a <= 0) { // cut away whole: clear, or the outline keeps its steps
                        c.a = 0;
                        continue;
                    }
                    auto mix = [&](float u, float v) { return (u * c.a * (1 - w) + v * n.a * w) / a; };
                    c = {mix(c.r, n.r), mix(c.g, n.g), mix(c.b, n.b), a};
                }
                auto byte = [](float v) { return uint32_t(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
                (*out)[size_t((y * k + i / k) * kTeamPictureSize + x * k + i % k)] =
                    byte(c.r) | byte(c.g) << 8 | byte(c.b) << 16 | byte(c.a * 255) << 24;
            }
        }
    }
    return out;
}

// The game's list of shirts: 12 bytes a line, those a match's team has one after the other. The eight with a cut of
// their own for girls, 4 lines further.
constexpr uint32_t kShirts = 0x08B1E304u, kShirtSize = 12, kGirlShirts = 0x00F1A388u;

} // namespace

namespace {
std::unordered_map<uint64_t, Portrait> made; // by head, body and colours
}

void forget_portraits() { made.clear(); }

bool portrait(const roster::Memory &m, const roster::Person &who, const roster::Shirt &worn, bool unpack, Portrait &out) {
    const uint32_t shirts = m.readable(kShirts, 4) ? m.u32(kShirts) : 0;
    if (!shirts || !m.readable(shirts + worn.line * kShirtSize, kShirtSize)) return false;
    uint32_t line = worn.line;
    // A shirt with four looks: at home and away, the goalkeeper's and the others'.
    if (m.u8(shirts + line * kShirtSize + 10)) line += (worn.home ? 0u : 2u) + (who.other_shirt || who.keeps_goal ? 1u : 0u);
    for (uint32_t i = 0; i < 8 && who.girl && m.readable(kGirlShirts, 32); i++)
        if (m.u32(kGirlShirts + 4 * i) == worn.line) {
            line += 4;
            break;
        }
    const uint32_t look = shirts + line * kShirtSize;
    if (!m.readable(look, kShirtSize)) return false;
    const uint32_t head = who.head * 100u + who.expression, colours = m.u16(look + 2);
    const uint32_t body = m.u8(look) * 1000000u + m.u8(look + 1) * 10000u + who.neck * 100u + who.build;
    const uint64_t key = uint64_t(head) << 40 ^ uint64_t(body) << 12 ^ colours;
    auto kept = made.find(key);
    const bool fresh = kept == made.end();
    if (fresh) {
        if (!unpack) return false;
        if (made.size() >= 128) made.clear(); // 75 MB at most; what is shown is made again
        std::vector<uint16_t> picture(size_t(kSide) * kSide);
        lay(picture, packed_file("face2d/fab", body), packed_file("face2d/ppu", colours));
        const bool face = lay(picture, packed_file("face2d/fac", head), {}) || lay(picture, packed_file("face2d/fac", who.head * 100u), {}); // without one: no picture, and not asked again
        static uint32_t ids = 0;
        kept = made.emplace(key, Portrait{++ids, face ? enlarge(picture) : TeamPicture{}}).first;
    }
    out = kept->second;
    return fresh;
}

} // namespace game
