#include "video/daylight.h"

#include <cassert>
#include <cstdio>
#include <map>
#include <string>

namespace d = pica::daylight;

// The game's memory, as far as these reads go.
struct Mem {
    std::map<uint32_t, uint8_t> bytes;
    bool mapped = true;
    bool readable(uint32_t, uint32_t) const { return mapped; }
    uint8_t u8(uint32_t a) const { const auto i = bytes.find(a); return i == bytes.end() ? uint8_t(0) : i->second; }
    uint32_t u32(uint32_t a) const { return u8(a) | uint32_t(u8(a + 1)) << 8 | uint32_t(u8(a + 2)) << 16 | uint32_t(u8(a + 3)) << 24; }
    void text(uint32_t a, const std::string &s) { for (size_t i = 0; i <= s.size(); i++) bytes[a + uint32_t(i)] = i < s.size() ? uint8_t(s[i]) : uint8_t(0); }
    void word(uint32_t a, uint32_t v) { for (uint32_t i = 0; i < 4; i++) bytes[a + i] = uint8_t(v >> (8 * i)); }
};

int main() {
    Mem m;
    m.bytes[d::kScene] = 3;
    m.text(d::kMap, "mr02b05"), m.text(d::kMapLabel, "mr02b05_mn");
    assert(d::where(m).place == d::Place::Day && d::where(m).name() == "mr02b05");
    m.bytes[d::kScene] = 1; // a match, the title screen
    assert(d::where(m).place == d::Place::None);
    m.bytes[d::kScene] = 3;
    m.text(d::kMap, "mr10b05"); // the closing scenes: a map the minimap does not name
    assert(d::where(m).place == d::Place::None);
    m.text(d::kMapLabel, "mr10b05_mn");
    assert(d::where(m).place == d::Place::Day && d::cold(d::where(m).name()));
    assert(!d::where(m).match);
    m.text(d::kMap, "mr88i04"); // the stands, while the minimap stays on the pitch of a stadium, and only then
    assert(d::where(m).place == d::Place::None);
    m.text(d::kMapLabel, "mr20i04_mn");
    assert(d::where(m).place == d::Place::Day && d::where(m).name() == "mr88i04");
    m.bytes[d::kScene] = 2; // a match: the pitch says where, whatever the town around
    assert(d::where(m).place == d::Place::None);
    m.text(d::kPitch, "mf03g11");
    assert(d::where(m).match && d::where(m).place == d::Place::Day && d::where(m).name() == "mf03g11");
    assert(d::pitch_of("mf17g11") == d::Place::Evening && d::pitch_of("mf10g11") == d::Place::Night);
    for (const char *inside : {"mf03g01", "mf14g01", "mf62g01", "mf90g01", "mf20g11", ""}) assert(d::pitch_of(inside) == d::Place::None);
    assert(d::cold("mf18g01") && !d::cold("mf03g11"));
    m.text(d::kPitch, "mf99g991");
    assert(d::where(m).place == d::Place::None);
    m.bytes[d::kScene] = 3;
    m.mapped = false;
    assert(d::where(m).place == d::Place::None);

    // interiors, the Sea Turtle's own mist, Mount Magnitude, unknown and cut names stay as they are
    for (const char *map : {"mr20i04", "mr21i03", "mr29i01", "mr32i01"}) assert(d::stadium(map) && d::place_of(map) == d::Place::Day);
    assert(!d::stadium("mr33i01") && !d::stadium("mr20i05") && !d::stadium("mr02b07"));
    for (const char *map : {"mr33i01", "mr34i01", "mr35i02", "mr02i05", "mr33b11", "mr33b20", "mr34b12", "mr32b14", "mr31b16", "mr99b99", "mr02b0", " mr02b0", "02b05 m", ""})
        assert(d::place_of(map) == d::Place::None);
    assert(d::place_of("mr01b07") == d::Place::Day && d::place_of("mr88b51") == d::Place::Day);
    assert(d::place_of("mr02b91") == d::Place::Evening && d::place_of("mr88b03") == d::Place::Evening);
    assert(d::place_of("mr10b03") == d::Place::Night && d::place_of("mr88b01") == d::Place::Night);
    assert(!d::cold("mr02b05"));

    // the camera
    m.mapped = true;
    m.word(d::kCamera, 0x149BB180);
    const float at[6] = {-8, 17.75f, 12.5f, -8, .25f, -10};
    for (uint32_t i = 0; i < 6; i++) m.word(0x149BB180 + d::kCameraEye + 4 * i, uint32_t(int32_t(at[i] * 4096)));
    const d::Look look = d::look_of(m);
    assert(look.eye[1] == 17.75f && look.at[2] == -10 && std::fabs(look.distance() - std::hypot(17.5f, 22.5f)) < 1e-3f);
    m.word(d::kCamera, 0);
    assert(d::look_of(m).distance() == 0);

    // a day goes round without a jump, from an untouched noon; a place painted at another hour keeps it
    assert(!d::tint(d::Mode::Dynamic, d::Place::Day, 0).active());
    d::Tint last = d::tint(d::Mode::Dynamic, d::Place::Day, 0);
    for (int s = 1; s <= 2 * 24 * 60; s++) {
        const d::Tint now = d::tint(d::Mode::Dynamic, d::Place::Day, s);
        assert(std::fabs(now.r - last.r) < .02f && std::fabs(now.g - last.g) < .02f && std::fabs(now.b - last.b) < .02f);
        assert(now.r > .4f && now.r <= 1 && now.g > .4f && now.g <= 1 && now.b > .4f && now.b <= 1);
        last = now;
    }
    for (const auto mode : {d::Mode::Dynamic, d::Mode::Sunset, d::Mode::Dawn, d::Mode::Night}) {
        assert(!d::tint(mode, d::Place::Evening, 500).active() && !d::tint(mode, d::Place::Night, 500).active());
        assert(d::mode_from_name(d::name(mode)) == mode);
    }
    for (const char *word : {"game", "cycle", "dawn", "evening", "night", "clock"}) assert(d::name(d::mode_from_name(word)) == word);
    assert(d::mode_from_name("default") == d::Mode::Default && d::mode_from_name("dynamic") == d::Mode::Dynamic && d::mode_from_name("sunset") == d::Mode::Sunset);
    // the PC's clock: a plain day, then the evening, the night, the dawn, without a jump from one minute to the next
    const auto at_clock = [](int minutes) { return d::tint(d::Mode::Clock, d::Place::Day, 0, minutes); };
    const auto same = [](d::Tint a, d::Tint b) { return std::fabs(a.r - b.r) < .001f && std::fabs(a.g - b.g) < .001f && std::fabs(a.b - b.b) < .001f; };
    assert(!at_clock(8 * 60).active() && !at_clock(12 * 60).active() && !at_clock(17 * 60 + 30).active());
    assert(same(at_clock(18 * 60 + 45), d::tint(d::Mode::Sunset, d::Place::Day, 0)) && same(at_clock(7 * 60), d::tint(d::Mode::Dawn, d::Place::Day, 0)));
    for (int m : {20 * 60, 23 * 60 + 59, 0, 3 * 60, 6 * 60}) assert(same(at_clock(m), d::tint(d::Mode::Night, d::Place::Day, 0)));
    for (int m = 1; m < 24 * 60; m++) assert(std::fabs(at_clock(m).r - at_clock(m - 1).r) < .03f && std::fabs(at_clock(m).b - at_clock(m - 1).b) < .03f);
    assert(!d::tint(d::Mode::Clock, d::Place::Night, 0, 0).active());
    assert(d::south("mr15b01") && d::south("mr21b01") && !d::south("mr02b05") && !d::south("mr10b05") && !d::south("") && !d::south("mf17g01"));
    assert(d::mode_from_name("bogus") == d::Mode::Default && !d::tint(d::Mode::Default, d::Place::Day, 700).active());
    assert(d::painted(d::Place::Night).active() && !d::painted(d::Place::Day).active());
    std::puts("daylight: ok");
}
