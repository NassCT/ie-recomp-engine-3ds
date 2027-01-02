#pragma once
// Inazuma Eleven 3's places and the light of the hour over them ([video] sky_time). The place comes from the map the game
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

enum class Mode { Default, Dynamic, Sunset, Dawn, Night, Clock };
// The words of the settings, the same as the DS games'; and those this game wrote before.
inline constexpr std::array<std::string_view, 6> kModes = {"game", "cycle", "evening", "dawn", "night", "clock"}, kFormer = {"default", "dynamic", "sunset"};
inline Mode mode_from_name(std::string_view name) {
    for (size_t i = 0; i < kModes.size(); i++)
        if (kModes[i] == name || (!kFormer[i].empty() && kFormer[i] == name)) return Mode(i);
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

// A name of 7 letters in a list of them, each with a space before and after.
inline bool among(std::string_view list, std::string_view name) {
    for (size_t at = 1; name.size() == 7 && at + 7 < list.size(); at += 8)
        if (list.substr(at, 7) == name) return true;
    return false;
}

// The seats and the benches of the open stadiums: a story scene goes there and back, the minimap stays on the pitch.
inline bool stands(std::string_view map) { return among(" mr88i04 mr88i05 mr88i06 ", map); }
// The open stadiums outside of a match: their story scenes. Left out, as in the matches: the Turtle's, the Ogres', the
// last fields.
inline bool stadium(std::string_view map) { return among(" mr20i04 mr21i03 mr29i01 mr30i01 mr31i01 mr32i01 ", map) || stands(map); }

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
    return among(day, map) || stadium(map) ? Place::Day : among(evening, map) ? Place::Evening : among(night, map) ? Place::Night : Place::None;
}
// The snow country: the changing weather brings snow there rather than rain.
inline bool cold(std::string_view map) { return map.substr(0, 5) == "mr10b" || among(" mf18g01 mf30g01 mf33g01 mf64g01 mf71g01 ", map); }

// Where it never snows by itself: Okinawa, and Liocott with its islands.
inline bool south(std::string_view map) {
    return among(" mr15b01 mr15b03 mr15b04 ", map) || (map.substr(0, 2) == "mr" && map.size() == 7 && map.substr(2, 2) >= "21" && map.substr(2, 2) <= "33" && map.substr(2, 2) != "28");
}

// The matches: the scene, then the record of the stadium played in, which starts with the name of its pitch.
inline constexpr uint32_t kMatchScene = 2, kPitch = 0x08B44340u;
// Each was played in and its scenes looked at. Left out: the stadiums with a roof, the warehouses, caves and corridors,
// the trainings, the pitches that show nothing, the fields of fire and of ice of the end. An unknown one stays as it is.
inline Place pitch_of(std::string_view pitch) {
    constexpr std::string_view day =
        " mf03g11 mf04g11 mf05g11 mf06g01 mf06g11 mf07g01 mf07g11 mf08g01 mf08g11 mf09g01 mf10g01 mf11g01 mf12g01 mf13g01"
        " mf15g01 mf17g01 mf18g01 mf18g11 mf19g01 mf21g01 mf21g11 mf23g01 mf24g01 mf25g01 mf28g01 mf29g01 mf29g11 mf30g11"
        " mf31g01 mf31g11 mf32g01 mf32g11 mf33g01 mf35g01 mf35g11 mf36g11 mf39g11 mf40g11 mf41g11 mf42g11 mf43g11 mf44g11"
        " mf45g11 mf46g11 mf47g11 mf48g11 mf50g11 mf53g01 mf54g01 mf55g01 mf56g01 mf57g01 mf59g01 mf61g01 mf63g01 mf64g01"
        " mf65g01 mf65g11 mf66g01 mf68g01 mf68g11 mf69g11 mf71g01 mf71g11 mf85g11 mf86g11 ";
    constexpr std::string_view evening = " mf17g11 mf22g01 mf34g01 mf67g01 ";
    constexpr std::string_view night = " mf10g11 mf16g01 mf24g11 mf25g11 mf30g01 mf69g01 mf70g01 mf70g11 ";
    return among(day, pitch) ? Place::Day : among(evening, pitch) ? Place::Evening : among(night, pitch) ? Place::Night : Place::None;
}
struct Where {
    Place place = Place::None;
    bool match = false;
    std::array<char, 7> map{};
    std::string_view name() const { return {map.data(), map.size()}; }
};

// Where the world on the lower screen is. The closing scenes go through the maps without naming them on the minimap:
// there the game directs everything, its own falling snow at the Alpine school and the Northern Ridge included, and
// nothing is added. The stands alone are known without their name.
template <class Mem>
Where where(const Mem &m) {
    if (!m.readable(kScene, 1)) return {};
    if (m.u8(kScene) == kMatchScene) {
        if (!m.readable(kPitch, 8) || m.u8(kPitch + 7) != 0) return {};
        Where w;
        for (uint32_t i = 0; i < w.map.size(); i++) w.map[i] = char(m.u8(kPitch + i));
        w.place = pitch_of(w.name()), w.match = true;
        return w;
    }
    if (m.u8(kScene) != kFieldScene || !m.readable(kMap, 8) || !m.readable(kMapLabel, 7) || m.u8(kMap + 7) != 0) return {};
    Where w, label;
    for (uint32_t i = 0; i < w.map.size(); i++) w.map[i] = char(m.u8(kMap + i)), label.map[i] = char(m.u8(kMapLabel + i));
    if (w.map != label.map && !(stands(w.name()) && stadium(label.name()))) return {};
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

// The PC's own day, by the minutes since midnight: the evening comes from 17:30 on, the night from 20:00 to 6:00, then the
// dawn until 8:00. The same hours as in the DS games.
inline Tint clock_light(int minutes, Tint sunset, Tint night, Tint dawn) {
    const auto since = [&](int from, int to) { return std::fmin(std::fmax(float(minutes - from) / float(to - from), 0.0f), 1.0f); };
    if (minutes >= 12 * 60) return mix(mix({}, sunset, since(17 * 60 + 30, 18 * 60 + 30)), night, since(19 * 60, 20 * 60));
    return mix(night, mix(dawn, {}, since(7 * 60, 8 * 60)), since(6 * 60, 7 * 60));
}

// A day in 24 minutes of play, from noon. A place painted in the evening or at night keeps its own hour.
// `minutes`: of the PC's day, for Mode::Clock.
inline Tint tint(Mode mode, Place place, double seconds, int minutes = 12 * 60) {
    constexpr Tint day{}, sunset{1.0f, .80f, .64f}, night{.52f, .60f, .86f}, dawn{.98f, .84f, .86f};
    if (place != Place::Day) return day;
    switch (mode) {
    case Mode::Default: return day;
    case Mode::Sunset: return sunset;
    case Mode::Dawn: return dawn;
    case Mode::Night: return night;
    case Mode::Clock: return clock_light(minutes, sunset, night, dawn);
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
