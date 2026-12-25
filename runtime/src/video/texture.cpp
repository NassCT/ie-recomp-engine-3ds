// Texture units: format decoding (all formats are 8x8-tiled, ETC1 in 4x4 blocks), wrapping,
// filtering, and an LRU decoded RGBA8 cache keyed by GPU address + dimensions + format + hash.
// Rows are stored bottom to top.
#include "internal.h"
#include "pica.h"

#include "game/control_words.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace pica {
namespace {

enum TexFormat : uint32_t {
    T_RGBA8, T_RGB8, T_RGB5A1, T_RGB565, T_RGBA4, T_IA8, T_RG8, T_I8, T_A8, T_IA4, T_I4, T_A4, T_ETC1, T_ETC1A4,
};
constexpr uint32_t BITS[16] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8, 0, 0};

// per unit: border, dims, params, address registers start here; format registers separately
constexpr uint32_t UNIT_BASE[3] = {TEX0_BORDER, 0x091, 0x099};
constexpr uint32_t UNIT_FORMAT[3] = {TEX0_FORMAT, 0x096, 0x09E};

constexpr int ETC1_MODIFIERS[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};

// Morton (Z-order) lookup within an 8x8 tile: tile index i in [0, 63] -> (x, y) in [0, 7]x[0, 7]
constexpr uint8_t MORTON_X[64] = {
    0, 1, 0, 1, 2, 3, 2, 3, 0, 1, 0, 1, 2, 3, 2, 3, 4, 5, 4, 5, 6, 7, 6, 7, 4, 5, 4, 5, 6, 7, 6, 7,
    0, 1, 0, 1, 2, 3, 2, 3, 0, 1, 0, 1, 2, 3, 2, 3, 4, 5, 4, 5, 6, 7, 6, 7, 4, 5, 4, 5, 6, 7, 6, 7,
};
constexpr uint8_t MORTON_Y[64] = {
    0, 0, 1, 1, 0, 0, 1, 1, 2, 2, 3, 3, 2, 2, 3, 3, 0, 0, 1, 1, 0, 0, 1, 1, 2, 2, 3, 3, 2, 2, 3, 3,
    4, 4, 5, 5, 4, 4, 5, 5, 6, 6, 7, 7, 6, 6, 7, 7, 4, 4, 5, 5, 4, 4, 5, 5, 6, 6, 7, 7, 6, 6, 7, 7,
};

inline uint8_t clamp_u8(int v) { return uint8_t(v < 0 ? 0 : (v > 255 ? 255 : v)); }

Rgba etc1(uint64_t block, uint32_t x, uint32_t y) {
    uint32_t texel = 4 * x + y;
    if ((block >> 32) & 1) std::swap(x, y); // flip: sub-blocks are stacked vertically
    bool second = x >= 2;
    int r, g, b;
    if ((block >> 33) & 1) { // differential: 5-bit base, 3-bit signed delta for the second
        auto delta = [&](int shift) { return int(int64_t(block << (61 - shift)) >> 61); };
        r = int((block >> 59) & 31), g = int((block >> 51) & 31), b = int((block >> 43) & 31);
        if (second) r += delta(56), g += delta(48), b += delta(40);
        r = expand5(uint32_t(r) & 31), g = expand5(uint32_t(g) & 31), b = expand5(uint32_t(b) & 31);
    } else {
        int shift = second ? 0 : 4;
        r = expand4((block >> (56 + shift)) & 15), g = expand4((block >> (48 + shift)) & 15),
        b = expand4((block >> (40 + shift)) & 15);
    }
    uint32_t table = second ? (block >> 34) & 7 : (block >> 37) & 7;
    int m = ETC1_MODIFIERS[table][(block >> texel) & 1];
    if ((block >> (16 + texel)) & 1) m = -m;
    return {clamp_u8(r + m), clamp_u8(g + m), clamp_u8(b + m), 255};
}

Rgba texel(const Texture &t, uint32_t x, uint32_t y) {
    const uint8_t *d = t.data;
    if (t.format >= T_ETC1) {
        bool alpha = t.format == T_ETC1A4;
        const uint8_t *tile = d + ((y / 8) * (t.width / 8) + x / 8) * (alpha ? 64 : 32);
        const uint8_t *sub = tile + ((x % 8) / 4 + 2 * ((y % 8) / 4)) * (alpha ? 16 : 8);
        x %= 4, y %= 4;
        uint8_t a = 255;
        uint64_t word;
        if (alpha) {
            std::memcpy(&word, sub, 8);
            a = expand4((word >> (4 * (4 * x + y))) & 15);
            sub += 8;
        }
        std::memcpy(&word, sub, 8);
        Rgba c = etc1(word, x, y);
        c.a = a;
        return c;
    }
    uint32_t i = tiled_index(x, y, t.width);
    switch (t.format) {
    case T_RGBA8: return fb_decode(FB_RGBA8, d + i * 4);
    case T_RGB8: return fb_decode(FB_RGB8, d + i * 3);
    case T_RGB5A1: return fb_decode(FB_RGB5A1, d + i * 2);
    case T_RGB565: return fb_decode(FB_RGB565, d + i * 2);
    case T_RGBA4: return fb_decode(FB_RGBA4, d + i * 2);
    case T_IA8: return {d[i * 2 + 1], d[i * 2 + 1], d[i * 2 + 1], d[i * 2]};
    case T_RG8: return {d[i * 2 + 1], d[i * 2], 0, 255};
    case T_I8: return {d[i], d[i], d[i], 255};
    case T_A8: return {0, 0, 0, d[i]};
    case T_IA4: {
        uint8_t v = expand4(d[i] >> 4);
        return {v, v, v, expand4(d[i] & 15)};
    }
    case T_I4: {
        uint8_t v = expand4((i & 1 ? d[i / 2] >> 4 : d[i / 2]) & 15);
        return {v, v, v, 255};
    }
    case T_A4: return {0, 0, 0, expand4((i & 1 ? d[i / 2] >> 4 : d[i / 2]) & 15)};
    default: return {0, 0, 0, 0};
    }
}

// Decodes a full tiled texture into linear RGBA8 (FlipY = true: row 0 = v = 0 for software fetch;
// FlipY = false: row 0 = memory row 0 / v = 1 for GPU upload). Bit-for-bit identical to calling
// texel(t, x, FlipY ? (t.height - 1 - fy) : fy) for every (x, fy).
template <bool FlipY, bool HasAlpha>
void decode_etc1_to_rgba(const uint8_t *d, uint32_t w, uint32_t h, uint8_t *out_bytes) {
    const uint32_t tiles_x = w >> 3, tiles_y = h >> 3;
    constexpr size_t tile_stride = HasAlpha ? 64u : 32u;
    constexpr size_t sub_stride = HasAlpha ? 16u : 8u;
    for (uint32_t ty = 0; ty < tiles_y; ++ty) {
        const uint32_t tile_by = ty << 3;
        for (uint32_t tx = 0; tx < tiles_x; ++tx) {
            const uint8_t *tile = d + (size_t(ty) * tiles_x + tx) * tile_stride;
            const uint32_t tile_bx = tx << 3;
            for (uint32_t sy = 0; sy < 2; ++sy) {
                const uint32_t by = tile_by + (sy << 2);
                for (uint32_t sx = 0; sx < 2; ++sx) {
                    const uint32_t bx = tile_bx + (sx << 2);
                    const uint8_t *sub = tile + (sx + 2 * sy) * sub_stride;
                    uint64_t alpha_word = 0;
                    if constexpr (HasAlpha) {
                        std::memcpy(&alpha_word, sub, 8);
                        sub += 8;
                    }
                    uint64_t block = 0;
                    std::memcpy(&block, sub, 8);
                    const bool flip = ((block >> 32) & 1u) != 0;
                    const bool diff = ((block >> 33) & 1u) != 0;
                    int br0, bg0, bb0, br1, bg1, bb1;
                    if (diff) {
                        auto delta = [&](int shift) { return int(int64_t(block << (61 - shift)) >> 61); };
                        const int r0 = int((block >> 59) & 31u);
                        const int g0 = int((block >> 51) & 31u);
                        const int b0 = int((block >> 43) & 31u);
                        br0 = expand5(uint32_t(r0));
                        bg0 = expand5(uint32_t(g0));
                        bb0 = expand5(uint32_t(b0));
                        br1 = expand5(uint32_t(r0 + delta(56)) & 31u);
                        bg1 = expand5(uint32_t(g0 + delta(48)) & 31u);
                        bb1 = expand5(uint32_t(b0 + delta(40)) & 31u);
                    } else {
                        br0 = expand4(uint32_t((block >> 60) & 15u));
                        bg0 = expand4(uint32_t((block >> 52) & 15u));
                        bb0 = expand4(uint32_t((block >> 44) & 15u));
                        br1 = expand4(uint32_t((block >> 56) & 15u));
                        bg1 = expand4(uint32_t((block >> 48) & 15u));
                        bb1 = expand4(uint32_t((block >> 40) & 15u));
                    }
                    const int *t0 = ETC1_MODIFIERS[(block >> 37) & 7u];
                    const int *t1 = ETC1_MODIFIERS[(block >> 34) & 7u];
                    auto pack_rgb = [](int r, int g, int b) -> uint32_t {
                        const uint32_t rb = clamp_u8(r), gb = clamp_u8(g), bb = clamp_u8(b);
                        if constexpr (std::endian::native == std::endian::little) {
                            return rb | (gb << 8) | (bb << 16) | (HasAlpha ? 0u : 0xFF000000u);
                        } else {
                            const Rgba c{uint8_t(rb), uint8_t(gb), uint8_t(bb), HasAlpha ? uint8_t(0) : uint8_t(255)};
                            uint32_t v = 0;
                            std::memcpy(&v, &c, 4);
                            return v;
                        }
                    };
                    const uint32_t pal0[4] = {
                        pack_rgb(br0 + t0[0], bg0 + t0[0], bb0 + t0[0]),
                        pack_rgb(br0 + t0[1], bg0 + t0[1], bb0 + t0[1]),
                        pack_rgb(br0 - t0[0], bg0 - t0[0], bb0 - t0[0]),
                        pack_rgb(br0 - t0[1], bg0 - t0[1], bb0 - t0[1]),
                    };
                    const uint32_t pal1[4] = {
                        pack_rgb(br1 + t1[0], bg1 + t1[0], bb1 + t1[0]),
                        pack_rgb(br1 + t1[1], bg1 + t1[1], bb1 + t1[1]),
                        pack_rgb(br1 - t1[0], bg1 - t1[0], bb1 - t1[0]),
                        pack_rgb(br1 - t1[1], bg1 - t1[1], bb1 - t1[1]),
                    };
                    const uint32_t lo_bits = uint32_t(block);
                    const uint32_t sign_bits = lo_bits >> 16;
                    auto write_px = [&](uint8_t *dst, const uint32_t *pal, uint32_t tidx) {
                        const uint32_t idx = (((sign_bits >> tidx) & 1u) << 1) | ((lo_bits >> tidx) & 1u);
                        uint32_t px = pal[idx];
                        if constexpr (HasAlpha) {
                            const uint32_t a = expand4(uint32_t((alpha_word >> (tidx << 2)) & 15u));
                            if constexpr (std::endian::native == std::endian::little) {
                                px |= a << 24;
                                std::memcpy(dst, &px, 4);
                            } else {
                                std::memcpy(dst, &px, 3);
                                dst[3] = uint8_t(a);
                            }
                        } else {
                            std::memcpy(dst, &px, 4);
                        }
                    };
                    const ptrdiff_t row_step = FlipY ? -ptrdiff_t(size_t(w) * 4u) : ptrdiff_t(size_t(w) * 4u);
                    uint8_t *row = out_bytes + (size_t(FlipY ? (h - 1u - by) : by) * w + bx) * 4u;
                    if (flip) {
                        for (uint32_t ly = 0; ly < 4; ++ly, row += row_step) {
                            const uint32_t *pal = (ly < 2) ? pal0 : pal1;
                            write_px(row + 0, pal, 0u + ly);
                            write_px(row + 4, pal, 4u + ly);
                            write_px(row + 8, pal, 8u + ly);
                            write_px(row + 12, pal, 12u + ly);
                        }
                    } else {
                        for (uint32_t ly = 0; ly < 4; ++ly, row += row_step) {
                            write_px(row + 0, pal0, 0u + ly);
                            write_px(row + 4, pal0, 4u + ly);
                            write_px(row + 8, pal1, 8u + ly);
                            write_px(row + 12, pal1, 12u + ly);
                        }
                    }
                }
            }
        }
    }
}

template <bool FlipY>
void decode_to_rgba_bytes(const Texture &t, uint8_t *out_bytes) {
    const uint8_t *d = t.data;
    const uint32_t w = t.width, h = t.height;
    const uint32_t tiles_x = w >> 3, tiles_y = h >> 3;

    if (t.format == T_ETC1) {
        decode_etc1_to_rgba<FlipY, false>(d, w, h, out_bytes);
        return;
    }
    if (t.format == T_ETC1A4) {
        decode_etc1_to_rgba<FlipY, true>(d, w, h, out_bytes);
        return;
    }

    auto decode_tiles = [&](auto &&decode_one) {
        size_t base_i = 0;
        for (uint32_t ty = 0; ty < tiles_y; ++ty) {
            const uint32_t by = ty << 3;
            for (uint32_t tx = 0; tx < tiles_x; ++tx, base_i += 64u) {
                const uint32_t bx = tx << 3;
                for (uint32_t k = 0; k < 64u; ++k) {
                    const uint32_t fy = FlipY ? (h - 1u - (by + MORTON_Y[k])) : (by + MORTON_Y[k]);
                    const Rgba c = decode_one(base_i + k);
                    std::memcpy(out_bytes + (size_t(fy) * w + (bx + MORTON_X[k])) * 4u, &c, 4);
                }
            }
        }
    };

    switch (t.format) {
    case T_RGBA8:
        decode_tiles([d](size_t i) -> Rgba { return fb_decode(FB_RGBA8, d + i * 4); });
        break;
    case T_RGB8:
        decode_tiles([d](size_t i) -> Rgba { return fb_decode(FB_RGB8, d + i * 3); });
        break;
    case T_RGB5A1:
        decode_tiles([d](size_t i) -> Rgba { return fb_decode(FB_RGB5A1, d + i * 2); });
        break;
    case T_RGB565:
        decode_tiles([d](size_t i) -> Rgba { return fb_decode(FB_RGB565, d + i * 2); });
        break;
    case T_RGBA4:
        decode_tiles([d](size_t i) -> Rgba { return fb_decode(FB_RGBA4, d + i * 2); });
        break;
    case T_IA8:
        decode_tiles([d](size_t i) -> Rgba { return {d[i * 2 + 1], d[i * 2 + 1], d[i * 2 + 1], d[i * 2]}; });
        break;
    case T_RG8:
        decode_tiles([d](size_t i) -> Rgba { return {d[i * 2 + 1], d[i * 2], 0, 255}; });
        break;
    case T_I8:
        decode_tiles([d](size_t i) -> Rgba { return {d[i], d[i], d[i], 255}; });
        break;
    case T_A8:
        decode_tiles([d](size_t i) -> Rgba { return {0, 0, 0, d[i]}; });
        break;
    case T_IA4:
        decode_tiles([d](size_t i) -> Rgba {
            uint8_t v = expand4(d[i] >> 4);
            return {v, v, v, expand4(d[i] & 15u)};
        });
        break;
    case T_I4:
        decode_tiles([d](size_t i) -> Rgba {
            uint8_t v = expand4((i & 1u ? d[i >> 1] >> 4 : d[i >> 1]) & 15u);
            return {v, v, v, 255};
        });
        break;
    case T_A4:
        decode_tiles([d](size_t i) -> Rgba {
            return {0, 0, 0, expand4((i & 1u ? d[i >> 1] >> 4 : d[i >> 1]) & 15u)};
        });
        break;
    default:
        std::memset(out_bytes, 0, size_t(w) * h * 4u);
        break;
    }
}

void decode_to_rgba_flipped(const Texture &t, Rgba *out) {
    static_assert(sizeof(Rgba) == 4, "Rgba must be tightly packed RGBA8");
    decode_to_rgba_bytes<true>(t, reinterpret_cast<uint8_t *>(out));
}

// ---- decoded RGBA8 texture cache ----

uint64_t hash_tex_bytes(const uint8_t *p, size_t n) {
    constexpr uint64_t kP0 = 0x9e3779b185ebca87ull;
    constexpr uint64_t kP1 = 0xc2b2ae3d27d4eb4full;
    constexpr uint64_t kP2 = 0x165667b19e3779f9ull;
    constexpr uint64_t kP3 = 0x85ebca77c2b2ae63ull;
    uint64_t h0 = 0xcbf29ce484222325ull ^ n;
    uint64_t h1 = 0x9e3779b97f4a7c15ull;
    uint64_t h2 = 0x517cc1b727220a95ull;
    uint64_t h3 = 0x94d049bb133111ebull;
    size_t i = 0;
    for (; i + 32 <= n; i += 32) {
        uint64_t w0, w1, w2, w3;
        std::memcpy(&w0, p + i + 0, 8);
        std::memcpy(&w1, p + i + 8, 8);
        std::memcpy(&w2, p + i + 16, 8);
        std::memcpy(&w3, p + i + 24, 8);
        h0 = (h0 ^ w0) * kP0;
        h1 = (h1 ^ w1) * kP1;
        h2 = (h2 ^ w2) * kP2;
        h3 = (h3 ^ w3) * kP3;
    }
    uint64_t h = (h0 ^ (h0 >> 29)) ^ ((h1 ^ (h1 >> 31)) * kP0) ^ ((h2 ^ (h2 >> 33)) * kP1) ^
                 ((h3 ^ (h3 >> 27)) * kP2);
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * kP0;
        h ^= h >> 29;
    }
    for (; i < n; ++i) h = (h ^ p[i]) * 0x100000001b3ull;
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return h;
}

uint32_t to_phys_addr(uint32_t addr) {
    if (addr >= mem::VRAM_BASE && addr < mem::VRAM_BASE + mem::VRAM_SIZE) return addr - mem::VRAM_BASE + 0x18000000u;
    if (addr >= mem::LINEAR_BASE && addr < mem::LINEAR_BASE + mem::LINEAR_SIZE) return addr - mem::LINEAR_BASE + 0x20000000u;
    return addr;
}

struct TexCacheKey {
    uint32_t addr, width, height, format;
    bool operator==(const TexCacheKey &o) const {
        return addr == o.addr && width == o.width && height == o.height && format == o.format;
    }
};

struct TexCacheKeyHash {
    size_t operator()(const TexCacheKey &k) const {
        uint64_t a = (uint64_t(k.addr) << 32) ^ (uint64_t(k.width) << 16) ^ (uint64_t(k.height) << 4) ^ k.format;
        a ^= a >> 33;
        a *= 0xff51afd7ed558ccdull;
        a ^= a >> 33;
        return size_t(a);
    }
};

struct TexCacheEntry {
    uint32_t bytes = 0;
    size_t decoded_bytes = 0;
    uint64_t hash = 0;
    uint64_t last_used = 0;
    std::shared_ptr<const Rgba[]> pixels;
    // a picture that shows the console's controls (game/control_words.h): the words last looked at, and
    // our image `pixels` holds (null: the original)
    bool controls = false;
    uint32_t words = 0;
    std::shared_ptr<const game::control_words::Image> ours;
};

// The player's controls in place of the console's, at the texture's own size.
std::shared_ptr<const game::control_words::Image> with_controls(const Texture &t) {
    return game::control_words::drawn(hash_bytes(t.data, t.bytes), t.width, t.height, 1, game::control_words::Style::Squares, [&](uint8_t *upright) {
        std::vector<Rgba> px(size_t(t.width) * t.height);
        decode_to_rgba_flipped(t, px.data());
        for (uint32_t y = 0; y < t.height; y++)
            std::memcpy(upright + size_t(y) * t.width * 4, &px[size_t(t.height - 1 - y) * t.width], size_t(t.width) * 4);
    });
}

constexpr size_t kMaxTexCacheBytes = 32u * 1024u * 1024u;
constexpr size_t kMaxTexCacheEntries = 512u;

std::mutex g_tex_cache_lock;
std::unordered_map<TexCacheKey, TexCacheEntry, TexCacheKeyHash> g_tex_cache;
size_t g_tex_cache_bytes = 0;
uint64_t g_tex_cache_clock = 0;
std::atomic<uint64_t> g_invalidation_gen{0};

// Command-list scoped decoded texture reuse (GPU command thread only: zero mutex locks on repeat binds).
bool g_in_command_list = false;
uint64_t g_seen_invalidation_gen = 0;
std::unordered_map<TexCacheKey, std::shared_ptr<const Rgba[]>, TexCacheKeyHash> g_list_decoded;

void evict_tex_cache_locked() {
    while (g_tex_cache.size() > kMaxTexCacheEntries || g_tex_cache_bytes > kMaxTexCacheBytes) {
        auto victim = g_tex_cache.begin();
        for (auto it = g_tex_cache.begin(); it != g_tex_cache.end(); ++it) {
            if (it->second.last_used < victim->second.last_used) victim = it;
        }
        if (victim == g_tex_cache.end()) break;
        g_tex_cache_bytes -= victim->second.decoded_bytes;
        g_tex_cache.erase(victim);
    }
}

Rgba fetch_fallback(const Texture &t, int x, int y) {
    const bool border_s = (t.wrap_s & 3u) == 1u;
    const bool border_t = (t.wrap_t & 3u) == 1u;
    if ((border_s && (x < 0 || x >= int(t.width))) || (border_t && (y < 0 || y >= int(t.height)))) return t.border;
    const bool pow2_w = (t.width & (t.width - 1u)) == 0;
    const bool pow2_h = (t.height & (t.height - 1u)) == 0;
    x = wrap_coord_fast(x, int(t.width), t.wrap_s, pow2_w);
    y = wrap_coord_fast(y, int(t.height), t.wrap_t, pow2_h);
    return texel(t, uint32_t(x), t.height - 1u - uint32_t(y));
}

// YW2_DUMP_TEXTURES=<dir>: writes each distinct texture (address, size, format) once as PPM
// (color) and PGM (alpha), for debugging
void dump_texture(const Texture &t, uint32_t addr) {
    static const char *dir = std::getenv("YW2_DUMP_TEXTURES");
    static std::set<uint64_t> seen;
    if (!dir || !t.data) return;
    uint64_t key = (uint64_t(addr) << 32) ^ (t.width << 20) ^ (t.height << 8) ^ t.format;
    if (!seen.insert(key).second) return;
    std::string base = std::string(dir) + "/" + std::to_string(seen.size()) + "_" + std::to_string(addr) + "_f" +
                       std::to_string(t.format) + "_" + std::to_string(t.width) + "x" + std::to_string(t.height);
    FILE *c = std::fopen((base + ".ppm").c_str(), "wb"), *a = std::fopen((base + "_a.pgm").c_str(), "wb");
    if (!c || !a) {
        if (c) std::fclose(c);
        if (a) std::fclose(a);
        return;
    }
    std::fprintf(c, "P6 %u %u 255\n", t.width, t.height);
    std::fprintf(a, "P5 %u %u 255\n", t.width, t.height);
    for (uint32_t y = 0; y < t.height; y++)
        for (uint32_t x = 0; x < t.width; x++) {
            Rgba p = texel(t, x, t.height - 1 - y);
            std::fputc(p.r, c), std::fputc(p.g, c), std::fputc(p.b, c), std::fputc(p.a, a);
        }
    std::fclose(c), std::fclose(a);
}

} // namespace

Texture load_texture(int unit) {
    Texture t;
    if (!((regs[TEX_CONFIG] >> unit) & 1)) return t;
    const uint32_t *r = &regs[UNIT_BASE[unit]];
    uint32_t param = r[2];
    if (unit == 0 && ((param >> 28) & 7) != 0 && ((param >> 28) & 7) != 3) return t; // cube/shadow: TODO
    t.height = r[1] & 0x7FF;
    t.width = (r[1] >> 16) & 0x7FF;
    t.format = regs[UNIT_FORMAT[unit]] & 0xF;
    t.mag_linear = (param >> 1) & 1;
    t.min_linear = (param >> 2) & 1;
    t.wrap_t = (param >> 8) & 7;
    t.wrap_s = (param >> 12) & 7;
    t.pow2_w = (t.width & (t.width - 1u)) == 0;
    t.pow2_h = (t.height & (t.height - 1u)) == 0;
    t.border_s = (t.wrap_s & 3u) == 1u;
    t.border_t = (t.wrap_t & 3u) == 1u;
    t.border = {uint8_t(r[0]), uint8_t(r[0] >> 8), uint8_t(r[0] >> 16), uint8_t(r[0] >> 24)};
    uint32_t bytes = t.width * t.height * BITS[t.format] / 8;
    if (!t.width || !t.height || !bytes || (t.width | t.height) & 7) return Texture{};
    t.addr = (r[4] & 0x0FFFFFFF) << 3, t.bytes = bytes;
    t.data = phys(t.addr, bytes);
    dump_texture(t, t.addr);
    return t;
}

void tex_cache_begin_list() {
    g_in_command_list = true;
    g_list_decoded.clear();
    g_seen_invalidation_gen = g_invalidation_gen.load(std::memory_order_acquire);
}

void tex_cache_end_list() {
    g_in_command_list = false;
    g_list_decoded.clear();
}

void invalidate_texture_cache(uint32_t addr, uint32_t size) {
    if (!size) return;
    const uint32_t phys_addr = to_phys_addr(addr);
    const uint64_t end = uint64_t(phys_addr) + uint64_t(size);
    std::lock_guard lk(g_tex_cache_lock);
    bool any_erased = false;
    for (auto it = g_tex_cache.begin(); it != g_tex_cache.end();) {
        const uint64_t e_start = it->first.addr;
        const uint64_t e_end = e_start + it->second.bytes;
        if (e_start < end && phys_addr < e_end) {
            g_tex_cache_bytes -= it->second.decoded_bytes;
            it = g_tex_cache.erase(it);
            any_erased = true;
        } else {
            ++it;
        }
    }
    if (any_erased) g_invalidation_gen.fetch_add(1, std::memory_order_release);
}

void clear_texture_cache() {
    std::lock_guard lk(g_tex_cache_lock);
    g_tex_cache.clear();
    g_tex_cache_bytes = 0;
    g_invalidation_gen.fetch_add(1, std::memory_order_release);
    g_list_decoded.clear();
}

void ensure_decoded_texture(Texture &t) {
    if (!t.data || !t.width || !t.height || !t.bytes) return;
    t.pow2_w = (t.width & (t.width - 1u)) == 0;
    t.pow2_h = (t.height & (t.height - 1u)) == 0;
    t.border_s = (t.wrap_s & 3u) == 1u;
    t.border_t = (t.wrap_t & 3u) == 1u;

    const TexCacheKey key{t.addr, t.width, t.height, t.format};
    if (g_in_command_list) {
        const uint64_t gen = g_invalidation_gen.load(std::memory_order_acquire);
        if (g_seen_invalidation_gen != gen) {
            g_list_decoded.clear();
            g_seen_invalidation_gen = gen;
        } else if (auto hit = g_list_decoded.find(key); hit != g_list_decoded.end()) {
            t.decoded_owner = hit->second;
            t.decoded = t.decoded_owner.get();
            return;
        }
    }

    const uint64_t h = hash_tex_bytes(t.data, t.bytes);
    const uint32_t words = game::control_words::version();
    {
        std::lock_guard lk(g_tex_cache_lock);
        auto it = g_tex_cache.find(key);
        if (it != g_tex_cache.end() && it->second.hash == h && it->second.controls && it->second.words != words &&
            with_controls(t) == it->second.ours)
            it->second.words = words;
        if (it != g_tex_cache.end() && it->second.hash == h && (!it->second.controls || it->second.words == words)) {
            it->second.last_used = ++g_tex_cache_clock;
            t.decoded_owner = it->second.pixels;
            t.decoded = t.decoded_owner.get();
            if (g_in_command_list) g_list_decoded.emplace(key, t.decoded_owner);
            return;
        }
    }

    const size_t pixel_count = size_t(t.width) * size_t(t.height);
    std::shared_ptr<Rgba[]> buf(new Rgba[pixel_count]);
    const bool controls = !game::control_words::spots(hash_bytes(t.data, t.bytes)).empty();
    const auto ours = controls ? with_controls(t) : nullptr;
    if (ours) {
        for (uint32_t y = 0; y < t.height; y++)
            std::memcpy(&buf[size_t(t.height - 1 - y) * t.width], &ours->rgba[size_t(y) * t.width * 4], size_t(t.width) * 4);
    } else {
        decode_to_rgba_flipped(t, buf.get());
    }
    std::shared_ptr<const Rgba[]> cbuf = std::move(buf);

    {
        std::lock_guard lk(g_tex_cache_lock);
        TexCacheEntry &e = g_tex_cache[key];
        g_tex_cache_bytes -= e.decoded_bytes;
        e.bytes = t.bytes;
        e.decoded_bytes = pixel_count * sizeof(Rgba);
        e.hash = h;
        e.last_used = ++g_tex_cache_clock;
        e.pixels = cbuf;
        e.controls = controls;
        e.words = words;
        e.ours = ours;
        g_tex_cache_bytes += e.decoded_bytes;
        evict_tex_cache_locked();
    }
    if (g_in_command_list) g_list_decoded[key] = cbuf;
    t.decoded_owner = std::move(cbuf);
    t.decoded = t.decoded_owner.get();
}

void decode_texture(const Texture &t, uint8_t *rgba) {
    if (!t.data || !rgba || !t.width || !t.height) return;
    if (((t.width | t.height) & 7u) == 0u) {
        decode_to_rgba_bytes<false>(t, rgba);
        return;
    }
    for (uint32_t y = 0; y < t.height; y++)
        for (uint32_t x = 0; x < t.width; x++) {
            Rgba c = texel(t, x, y);
            uint8_t *o = rgba + (size_t(y) * t.width + x) * 4;
            o[0] = c.r, o[1] = c.g, o[2] = c.b, o[3] = c.a;
        }
}

Rgba sample_texture(const Texture &t, float u, float v) {
    if (!t.data) return {0, 0, 0, 0};
    if (t.decoded) return sample_texture_cached(t, u, v);
    float s = u * float(t.width), tt = v * float(t.height);
    if (!std::isfinite(s) || !std::isfinite(tt)) return {0, 0, 0, 0};
    s = std::clamp(s, -1e6f, 1e6f), tt = std::clamp(tt, -1e6f, 1e6f);
    if (!(t.clean || (t.mag_linear && smooth_textures()))) return fetch_fallback(t, int(std::floor(s)), int(std::floor(tt)));

    s -= TEXEL_CENTRE, tt -= TEXEL_CENTRE;
    float fs = std::floor(s), ft = std::floor(tt);
    const int x = int(fs), y = int(ft);
    const int wx = int((s - fs) * 256.0f), wy = int((tt - ft) * 256.0f);
    Rgba c00 = fetch_fallback(t, x, y);
    Rgba c10 = fetch_fallback(t, x + 1, y);
    Rgba c01 = fetch_fallback(t, x, y + 1);
    Rgba c11 = fetch_fallback(t, x + 1, y + 1);
    if ((wx | wy) == 0) return c00;
    const int w00 = (256 - wx) * (256 - wy);
    const int w10 = wx * (256 - wy);
    const int w01 = (256 - wx) * wy;
    const int w11 = wx * wy;
    return {uint8_t((c00.r * w00 + c10.r * w10 + c01.r * w01 + c11.r * w11 + 32768) >> 16),
            uint8_t((c00.g * w00 + c10.g * w10 + c01.g * w01 + c11.g * w11 + 32768) >> 16),
            uint8_t((c00.b * w00 + c10.b * w10 + c01.b * w01 + c11.b * w11 + 32768) >> 16),
            uint8_t((c00.a * w00 + c10.a * w10 + c01.a * w01 + c11.a * w11 + 32768) >> 16)};
}

} // namespace pica
