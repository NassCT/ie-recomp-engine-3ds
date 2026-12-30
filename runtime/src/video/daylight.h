#pragma once
// First outdoor lighting trial for IE3. The game's own map label comes from script 0x4037.
// Only positively identified outdoor maps in the free-field state may use this light. It is
// applied to 3D vertex colours before either renderer, not to the composed LCD or its UI.
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace pica::daylight {

enum class Mode { Default, Dynamic, Sunset };
inline Mode mode_from_name(std::string_view name) {
    return name == "dynamic" ? Mode::Dynamic : name == "sunset" ? Mode::Sunset : Mode::Default;
}
inline const char *name(Mode mode) {
    return mode == Mode::Dynamic ? "dynamic" : mode == Mode::Sunset ? "sunset" : "default";
}

// EU IE3, ina_main3ogre. The actual field class, free-walking state and bag
// sprite were verified in a real Mark's Street checkpoint. State 13 in
// field_menu.cpp is the menu callback's context, not the free field object.
inline constexpr uint32_t kScene = 0x08B1E465u, kPending = 0x08B1E466u;
inline constexpr uint32_t kField = 0x08B1E4CCu, kFieldClass = 0x00F3E8A8u;
inline constexpr uint32_t kFieldState = 12, kFreeFieldState = 0, kBag = 0x1AA, kBagButton = 0x400;
inline constexpr uint32_t kMenu = 0x08B5C42Cu, kFade = 0x08B48920u;
inline constexpr uint32_t kMapLabel = 0x08B37EC8u, kMapDirty = kMapLabel - 4;

// Technical map identifiers, not localized place names. An initial conservative subset:
// river pitch and residences, secret hill, Raimon courtyard, parks and open ports. A 'b'
// is not sufficient: even caves and sewers have this letter. Unknown maps stay untouched.
inline bool outdoor_label(std::string_view map) {
    constexpr std::array<std::string_view, 11> confirmed = {
        "mr02b03_mn", "mr02b04_mn", "mr02b05_mn", "mr02b15_mn", "mr07b03_mn",
        "mr09b01_mn", "mr10b02_mn", "mr12b06_mn", "mr21b03_mn", "mr21b04_mn", "mr24b04_mn"};
    for (auto known : confirmed) if (map == known) return true;
    return false;
}

template <class Mem>
bool outdoor_field(const Mem &m) {
    if (!m.readable(kScene, 2) || m.u8(kScene) != 3 || m.u8(kPending) != 0 || !m.readable(kField, 4) ||
        !m.readable(kMenu, 4) || m.u32(kMenu) != 0 || !m.readable(kFade, 9) || m.u8(kFade) || m.u8(kFade + 8) ||
        !m.readable(kMapDirty, 15) || m.u8(kMapDirty)) return false;
    const uint32_t field = m.u32(kField);
    if (field < 0x08000000u || field >= 0x20000000u || !m.readable(field, kBag + 9) || m.u32(field) != kFieldClass ||
        m.u8(field + kFieldState) != kFreeFieldState) return false;
    // The game's own bag is visible in free play. This positive marker (the
    // same button/sprite/visibility fields as field_menu.cpp) avoids assuming
    // every Adventure frame with a known map is interactive, e.g. a cutscene.
    const uint32_t bag = field + kBag;
    const auto u16 = [&](uint32_t a) { return uint32_t(m.u8(a)) | (uint32_t(m.u8(a + 1)) << 8); };
    if (u16(bag + 2) != kBagButton || u16(bag + 6) == 0 || !m.u8(bag + 8)) return false;
    char label[11]{};
    for (unsigned i = 0; i < sizeof label; ++i) label[i] = char(m.u8(kMapLabel + i));
    return label[10] == 0 && outdoor_label(std::string_view(label, 10));
}

struct Tint {
    float r = 1, g = 1, b = 1;
    bool active() const { return r != 1 || g != 1 || b != 1; }
};
inline Tint mix(Tint a, Tint b, float v) { return {a.r + (b.r - a.r) * v, a.g + (b.g - a.g) * v, a.b + (b.b - a.b) * v}; }

// One full day per 24 minutes of emulated running time, starting at noon. A manual sunset
// has the same light as the cycle. Daylight is exactly the original colour at noon.
inline Tint tint(Mode mode, uint64_t seconds) {
    constexpr Tint day{}, sunset{1.0f, .85f, .73f}, night{.70f, .76f, .91f};
    if (mode == Mode::Default) return day;
    if (mode == Mode::Sunset) return sunset;
    const float h = float(((seconds % (24u * 60u)) + 12u * 60u) % (24u * 60u)) / 60.0f;
    if (h < 5 || h >= 21) return night;
    if (h < 8) return mix(night, day, (h - 5) / 3);
    if (h < 17) return day;
    if (h < 19) return mix(day, sunset, (h - 17) / 2);
    return mix(sunset, night, (h - 19) / 2);
}

// The engine's PICA projection distinguishes the world (perspective W) from screen layers
// (unit W). The real Adventure world is on the lower LCD (the upper display
// shows the minimap); it must be depth-tested and not a fullscreen overlay.
inline bool world_triangle(bool field_screen, bool depth, bool full_screen, float w0, float w1, float w2) {
    if (!field_screen || !depth || full_screen || !std::isfinite(w0) || !std::isfinite(w1) || !std::isfinite(w2)) return false;
    return std::fabs(w0 - 1) > 1e-4f || std::fabs(w1 - 1) > 1e-4f || std::fabs(w2 - 1) > 1e-4f;
}
inline void light_rgb(Tint t, float *rgba) { rgba[0] *= t.r; rgba[1] *= t.g; rgba[2] *= t.b; }

} // namespace pica::daylight
