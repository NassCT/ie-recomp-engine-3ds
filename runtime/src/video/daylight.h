#pragma once
// Inazuma Eleven 3's places and the light of the hour over them (hidden trial). The place comes from the map the game
// has loaded; the light covers the world of the lower screen, under everything the game draws flat.
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace pica::daylight {

struct Tint {
    float r = 1, g = 1, b = 1;
    bool active() const { return r != 1 || g != 1 || b != 1; }
};
inline Tint mix(Tint a, Tint b, float v) { return {a.r + (b.r - a.r) * v, a.g + (b.g - a.g) * v, a.b + (b.b - a.b) * v}; }
inline Tint operator*(Tint a, Tint b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }

enum class Mode { Default, Dynamic, Sunset, Dawn, Night };
inline constexpr std::array<std::string_view, 5> kModes = {"default", "dynamic", "sunset", "dawn", "night"};
inline Mode mode_from_name(std::string_view name) {
    for (size_t i = 0; i < kModes.size(); i++)
        if (kModes[i] == name) return Mode(i);
    return Mode::Default;
}
inline const char *name(Mode mode) { return kModes[size_t(mode)].data(); }

// EU IE3, ina_main3ogre, read in the running game: the scene (3: the field, its menus and its story scenes), the
// map in memory, the map named by the minimap, and the camera (eye then the point it looks at, 20.12).
inline constexpr uint32_t kScene = 0x08B1E465u, kFieldScene = 3;
inline constexpr uint32_t kMap = 0x08B38008u, kMapLabel = 0x08B37EC8u;
inline constexpr uint32_t kCamera = 0x08B1E100u, kCameraEye = 0x40;

// The hour the game itself painted a place at. None: inside, unknown, or a place with a weather of its own.
enum class Place { None, Day, Evening, Night };

// Each map was opened in the game and looked at. Left out on purpose: the interiors, caves and towers; the Sea Turtle's
// path (mr33b11 to b20), where the game draws its own mist; Mount Magnitude; the maps not seen. An unknown map stays
// as it is.
inline Place place_of(std::string_view map) {
    constexpr std::string_view day =
        " mr01b07 mr02b02 mr02b03 mr02b04 mr02b05 mr02b07 mr02b08 mr02b09 mr02b10 mr02b11 mr02b12 mr02b13 mr02b15 mr07b03"
        " mr08b01 mr09b01 mr09b02 mr09b03 mr09b04 mr10b01 mr10b02 mr10b05 mr11b02 mr11b03 mr12b03 mr12b06 mr13b01 mr13b02"
        " mr13b04 mr13b05 mr15b01 mr15b03 mr15b04 mr19b01 mr19b02 mr19b03 mr20b01 mr20b03 mr20b04 mr20b05 mr20b06 mr21b01"
        " mr21b02 mr21b03 mr21b04 mr21b05 mr22b01 mr22b02 mr23b01 mr23b02 mr24b01 mr24b02 mr24b04 mr25b01 mr25b02 mr25b03"
        " mr26b01 mr26b02 mr26b03 mr27b01 mr27b02 mr27b03 mr29b04 mr29b05 mr29b11 mr29b12 mr29b13 mr29b14 mr29b15 mr30b05"
        " mr30b06 mr30b11 mr30b12 mr30b13 mr30b14 mr30b15 mr30b16 mr31b05 mr31b06 mr31b11 mr31b14 mr31b15 mr32b06 mr32b07"
        " mr33b07 mr33b08 mr88b40 mr88b41 mr88b42 mr88b51 ";
    constexpr std::string_view evening = " mr02b91 mr14b01 mr14b02 mr28b01 mr28b02 mr88b02 mr88b03 ";
    constexpr std::string_view night = " mr10b03 mr16b01 mr16b02 mr16b03 mr20b02 mr88b01 ";
    if (map.size() != 7) return Place::None;
    const auto among = [&](std::string_view list) {
        for (size_t at = 1; at + 7 < list.size(); at += 8)
            if (list.substr(at, 7) == map) return true;
        return false;
    };
    return among(day) ? Place::Day : among(evening) ? Place::Evening : among(night) ? Place::Night : Place::None;
}
// The snow country: the changing weather brings snow there rather than rain.
inline bool cold(std::string_view map) { return map.substr(0, 5) == "mr10b"; }

struct Where {
    Place place = Place::None;
    std::array<char, 7> map{};
    std::string_view name() const { return {map.data(), map.size()}; }
};

// Where the world on the lower screen is. The closing scenes go through the maps without naming them on the minimap:
// there the game directs everything, its own falling snow at the Alpine school and the Northern Ridge included, and
// nothing is added.
template <class Mem>
Where where(const Mem &m) {
    if (!m.readable(kScene, 1) || m.u8(kScene) != kFieldScene || !m.readable(kMap, 8) || !m.readable(kMapLabel, 7) || m.u8(kMap + 7) != 0) return {};
    Where w;
    for (uint32_t i = 0; i < w.map.size(); i++) {
        w.map[i] = char(m.u8(kMap + i));
        if (w.map[i] != char(m.u8(kMapLabel + i))) return {};
    }
    w.place = place_of(w.name());
    return w;
}

// The game's camera: where it stands and the point it looks at, in the game's units.
struct Look {
    std::array<float, 3> eye{}, at{};
    float distance() const { return std::hypot(at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]); }
};
template <class Mem>
Look look_of(const Mem &m) {
    Look l;
    if (!m.readable(kCamera, 4)) return l;
    const uint32_t view = m.u32(kCamera);
    if (view < 0x08000000u || view >= 0x20000000u || !m.readable(view + kCameraEye, 24)) return l;
    for (uint32_t i = 0; i < 3; i++) {
        l.eye[i] = float(int32_t(m.u32(view + kCameraEye + 4 * i))) / 4096;
        l.at[i] = float(int32_t(m.u32(view + kCameraEye + 12 + 4 * i))) / 4096;
    }
    return l;
}

// The light the game painted into a place, for what is added to it.
inline Tint painted(Place place) {
    return place == Place::Evening ? Tint{.95f, .78f, .62f} : place == Place::Night ? Tint{.55f, .62f, .78f} : Tint{};
}

// A day in 24 minutes of play, from noon. A place painted in the evening or at night keeps its own hour.
inline Tint tint(Mode mode, Place place, double seconds) {
    constexpr Tint day{}, sunset{1.0f, .80f, .64f}, night{.52f, .60f, .86f}, dawn{.98f, .84f, .86f};
    if (place != Place::Day) return day;
    switch (mode) {
    case Mode::Default: return day;
    case Mode::Sunset: return sunset;
    case Mode::Dawn: return dawn;
    case Mode::Night: return night;
    case Mode::Dynamic: break;
    }
    const float h = float(std::fmod(seconds / 60 + 12, 24));
    if (h < 5 || h >= 21) return night;
    if (h < 6.5f) return mix(night, dawn, (h - 5) / 1.5f);
    if (h < 8) return mix(dawn, day, (h - 6.5f) / 1.5f);
    if (h < 17) return day;
    if (h < 19) return mix(day, sunset, (h - 17) / 2);
    return mix(sunset, night, (h - 19) / 2);
}

} // namespace pica::daylight
