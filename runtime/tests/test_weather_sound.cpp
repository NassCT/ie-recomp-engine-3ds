// The sound of the added weather (audio/weather_sound.h) and what the picture tells it (audio/weather_heard.h).
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "audio/weather_heard.h"

using namespace audio;

namespace {

int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), g_failed++;
}

constexpr double kRate = 32728.5;

std::vector<int16_t> play(WeatherSound& w, double seconds, int16_t under = 0) {
    std::vector<int16_t> out(size_t(seconds * kRate) * 2, under);
    for (size_t at = 0; at < out.size(); at += 1092) w.mix(out.data() + at, std::min<size_t>(1092, out.size() - at) / 2);  // a frame at a time
    return out;
}

double loud(const std::vector<int16_t>& s, double from = 0, double to = 1e9) {
    double sum = 0, n = 0;
    for (size_t i = size_t(from * kRate) * 2; i < std::min(s.size(), size_t(std::min(to * kRate, 1e9)) * 2); i++) sum += double(s[i]) * s[i], n++;
    return n > 0 ? std::sqrt(sum / n) : 0;
}

}  // namespace

int main() {
    WeatherSound none(kRate);
    check(none.silent() && play(none, 0.1, 1234) == std::vector<int16_t>(size_t(0.1 * kRate) * 2, 1234), "no weather leaves the game's sound as it is");

    WeatherSound w(kRate);
    w.set(1, 0, 0);
    const auto rain = play(w, 4);
    check(loud(rain, 0, 0.02) < 0.1 * loud(rain, 1), "the rain comes without a click");
    check(loud(rain, 1) > 300 && loud(rain, 1) < 2500, "the rain is heard, and stays under the game");
    w.set(1, 1, 0);
    check(loud(play(w, 6), 1) > 1.3 * loud(rain, 1), "a storm is louder than the rain");
    w.set(0, 0, 0);
    play(w, 1);
    check(w.silent(), "it goes away with the weather");
    w.set(0, 1, 0);
    check(w.silent(), "a storm without rain is none");

    w.set(0, 0, 1);
    const double snow = loud(play(w, 6), 1);
    check(snow > 100 && snow < loud(rain, 1), "the wind of the snow is softer than the rain");
    w.set(0, 0, 1.5f);
    check(loud(play(w, 6), 1) > 1.3 * snow, "a blizzard blows harder");
    w.set(0, 0, 0);
    play(w, 1);

    w.set(1, 1, 0);
    const double storm = loud(play(w, 3), 1);
    w.strike(1, 1);
    const auto clap = play(w, 9);
    check(loud(clap, 0, 0.99) < 1.3 * storm && loud(clap, 1, 2) > 1.6 * storm, "the thunder comes when it is due");
    check(loud(clap, 7.5) < 1.3 * storm, "and ends");
    w.strike(0, 0);
    check(loud(play(w, 8), 0, 2) < loud(clap, 1, 3), "from far away it is weaker");
    w.strike(0.1f, 1), w.strike(2, 1);
    play(w, 0.5);
    w.set(0, 0, 0);  // a door
    check(loud(play(w, 4), 0.7) == 0 && w.silent(), "indoors the thunder stops too, and the one still to come");

    w.set(1, 1, 0);
    w.strike(0, 1);
    bool wraps = false;
    for (int16_t s : play(w, 3, 32000)) wraps |= s < 0;
    check(!wraps, "over a loud game it stops at the top");

    // From the picture to the sound: `pictures` of 1/30 s with this in the air, then `still` seconds without any.
    const auto hear = [](WeatherHeard& h, WeatherAir& air, const pica::weather::Air& in, double seconds, double still = 0) {
        std::vector<int16_t> out(size_t((seconds + still) * 32728 / 160) * 320);
        for (size_t frame = 0; frame * 320 < out.size(); frame++) {
            if (frame % 7 == 0 && double(frame) * 160 / 32728 < seconds) air.show(in);
            h.mix(out.data() + frame * 320, 160, air);
        }
        return out;
    };
    using pica::weather::Mode;
    using pica::weather::air_of;
    {
        WeatherHeard h(32728);
        WeatherAir air;
        check(loud(hear(h, air, air_of(Mode::Fog), 2)) == 0, "a mist makes no sound");
        const double rains = loud(hear(h, air, air_of(Mode::Rain), 4), 1);
        check(rains > 300 && loud(hear(h, air, air_of(Mode::Storm), 4), 1) > 1.3 * rains, "a storm of IE3 is louder than its rain");
        check(loud(hear(h, air, {}, 2), 1) == 0, "a picture with nothing added is silent");
        const auto film = hear(h, air, air_of(Mode::Rain), 3, 3);
        check(loud(film, 1, 3) > 300 && loud(film, 4.5) == 0, "no picture of the world any more: silence");
        const double snows = loud(hear(h, air, air_of(Mode::Snow), 6), 1);
        check(snows > 100 && loud(hear(h, air, air_of(Mode::Blizzard), 6), 1) > 1.3 * snows, "a blizzard of IE3 blows harder than its snow");
        check(loud(hear(h, air, air_of(Mode::Leaves), 6), 1) > 20, "the wind of the leaves is heard");
        const auto rolls = hear(h, air, air_of(Mode::Storm), 40);
        std::vector<double> parts;
        for (int t = 1; t < 40; t++) parts.push_back(loud(rolls, t, t + 1));
        std::sort(parts.begin(), parts.end());
        check(parts.back() > 1.15 * parts[parts.size() / 2], "thunder rolls in the storm");
    }
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
