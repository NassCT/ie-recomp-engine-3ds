#include "video/daylight.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>

namespace dl = pica::daylight;
struct Memory {
    std::map<uint32_t, uint8_t> bytes;
    bool readable(uint32_t a, uint32_t n) const {
        for (uint32_t i = 0; i < n; ++i) if (!bytes.count(a + i)) return false;
        return true;
    }
    uint8_t u8(uint32_t a) const { return bytes.at(a); }
    uint32_t u32(uint32_t a) const {
        return uint32_t(u8(a)) | uint32_t(u8(a + 1)) << 8 | uint32_t(u8(a + 2)) << 16 | uint32_t(u8(a + 3)) << 24;
    }
    void fill(uint32_t a, unsigned n) { for (unsigned i = 0; i < n; ++i) bytes[a + i] = 0; }
    void w32(uint32_t a, uint32_t v) { for (unsigned i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (8 * i)); }
    void map(std::string_view s) {
        fill(dl::kMapDirty, 15);
        for (unsigned i = 0; i < 10 && i < s.size(); ++i) bytes[dl::kMapLabel + i] = uint8_t(s[i]);
    }
};

int main() {
    Memory m;
    assert(!dl::outdoor_field(m));
    constexpr uint32_t field = 0x15000000;
    m.fill(dl::kScene, 2); m.bytes[dl::kScene] = 3;
    m.w32(dl::kField, field); m.fill(field, dl::kBag + 9); m.w32(field, dl::kFieldClass);
    // Verified real Mark's Street free-field object: state 0, X bag sprite 6 shown.
    m.bytes[field + dl::kFieldState] = 0;
    m.bytes[field + dl::kBag + 3] = 4;
    m.bytes[field + dl::kBag + 6] = 6;
    m.bytes[field + dl::kBag + 8] = 1;
    m.w32(dl::kMenu, 0); m.fill(dl::kFade, 9); m.map("mr02b05_mn");
    assert(dl::outdoor_field(m));
    // These are actual indoor/cave/sewer identifiers, including misleading 'b' maps.
    for (auto map : {"mr02i12_mn", "mr19i01_mn", "mr16b40_mn", "mr35b12_mn", "mr32b11_mn", "mr88b42_mn", "unknown_mn"}) {
        m.map(map); assert(!dl::outdoor_field(m));
    }
    m.map("mr02b15_mn"); assert(dl::outdoor_field(m));
    m.bytes[dl::kMapDirty] = 1; assert(!dl::outdoor_field(m)); m.bytes[dl::kMapDirty] = 0;
    m.bytes[dl::kPending] = 2; assert(!dl::outdoor_field(m)); m.bytes[dl::kPending] = 0;
    m.w32(dl::kMenu, 1); assert(!dl::outdoor_field(m)); m.w32(dl::kMenu, 0);
    m.bytes[dl::kFade + 8] = 1; assert(!dl::outdoor_field(m)); m.bytes[dl::kFade + 8] = 0;
    m.bytes[field + dl::kFieldState] = 13; assert(!dl::outdoor_field(m)); m.bytes[field + dl::kFieldState] = 0;
    m.bytes[field + dl::kBag + 8] = 0; assert(!dl::outdoor_field(m)); m.bytes[field + dl::kBag + 8] = 1;
    m.bytes[field + dl::kBag + 3] = 2; assert(!dl::outdoor_field(m)); m.bytes[field + dl::kBag + 3] = 4;
    m.bytes[field + dl::kBag + 6] = 0; assert(!dl::outdoor_field(m)); m.bytes[field + dl::kBag + 6] = 6;
    assert(dl::outdoor_field(m));
    m.w32(field, 0xDEADBEEF); assert(!dl::outdoor_field(m)); m.w32(field, dl::kFieldClass);
    m.bytes[dl::kScene] = 2; assert(!dl::outdoor_field(m)); m.bytes[dl::kScene] = 3;
    m.bytes.erase(dl::kMapLabel + 10); assert(!dl::outdoor_field(m));

    assert(dl::mode_from_name("bad") == dl::Mode::Default);
    assert(!dl::tint(dl::Mode::Default, UINT64_MAX).active());
    assert(!dl::tint(dl::Mode::Dynamic, 0).active()); // noon
    const auto dusk = dl::tint(dl::Mode::Dynamic, 7 * 60), manual = dl::tint(dl::Mode::Sunset, 123);
    assert(dusk.r == manual.r && dusk.g == manual.g && dusk.b == manual.b && manual.active());
    assert(dl::tint(dl::Mode::Dynamic, 12 * 60).active()); // midnight
    for (uint64_t t = 0; t < 24 * 60; ++t) {
        const auto a = dl::tint(dl::Mode::Dynamic, t), b = dl::tint(dl::Mode::Dynamic, t + 1), loop = dl::tint(dl::Mode::Dynamic, t + 24 * 60);
        assert(a.r >= .7f && a.r <= 1 && a.g >= .7f && a.g <= 1 && a.b >= .7f && a.b <= 1);
        assert(std::fabs(a.r - b.r) < .01f && std::fabs(a.g - b.g) < .01f && std::fabs(a.b - b.b) < .01f);
        assert(a.r == loop.r && a.g == loop.g && a.b == loop.b);
    }
    assert(dl::world_triangle(true, true, false, 1, 2, 3));
    assert(!dl::world_triangle(true, true, false, 1, 1, 1)); // flat UI even when it uses depth
    assert(!dl::world_triangle(true, false, false, 1, 2, 3));
    assert(!dl::world_triangle(false, true, false, 1, 2, 3)); // upper/minimap LCD
    assert(!dl::world_triangle(true, true, true, 1, 2, 3)); // fullscreen effect
    assert(!dl::world_triangle(true, true, false, std::numeric_limits<float>::quiet_NaN(), 2, 3));
    float rgba[4] = {.5f, .5f, .5f, .25f};
    dl::light_rgb(manual, rgba);
    assert(rgba[0] == .5f && rgba[1] < .5f && rgba[2] < rgba[1] && rgba[3] == .25f);
    std::puts("daylight: outdoor guards, 24-minute cycle, RGB/alpha and UI separation passed");
}
