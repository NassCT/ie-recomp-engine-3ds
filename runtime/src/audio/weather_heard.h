#pragma once
// The added weather, from the picture to the sound: pica.cpp says after each picture of the world what is in the air,
// the thread that mixes the sound (hle/dsp.cpp) adds what it sounds like, over the game's own sound.
#include "video/weather.h"
#include "weather_sound.h"

#include <atomic>

namespace audio {

// Between the two threads. Nothing in the air: silence.
struct WeatherAir {
    std::atomic<float> rain{0}, storm{0}, wind{0};
    std::atomic<uint32_t> pictures{0};

    void show(const pica::weather::Air &air) {
        // Rain and snow are at .6 when they simply fall; what is above is the storm's and the blizzard's.
        const auto falls = [](float v) { return std::clamp(v / .6f, 0.0f, 1.0f); };
        const auto rages = [](float v) { return std::clamp((v - .6f) / .4f, 0.0f, 1.0f); };
        rain.store(falls(air.rain), std::memory_order_relaxed);
        storm.store(rages(air.rain), std::memory_order_relaxed);
        wind.store(std::max(falls(air.snow) + .5f * rages(air.snow), air.leaves * .6f), std::memory_order_relaxed);
        pictures.fetch_add(1, std::memory_order_relaxed);
    }
};
inline WeatherAir weather_air;

// On the sound's thread.
class WeatherHeard {
public:
    explicit WeatherHeard(int rate) : rate_(rate), sound_(rate) {}

    void mix(int16_t *stereo, int count, const WeatherAir &air) {
        // No new picture for a while (a film, a loading): the weather is not there any more.
        const uint32_t pictures = air.pictures.load(std::memory_order_relaxed);
        unseen_ = pictures == pictures_ ? std::min(unseen_ + count, rate_) : 0;
        pictures_ = pictures;
        const bool there = unseen_ < rate_ / 2;
        const float rain = there ? air.rain.load(std::memory_order_relaxed) : 0, storm = there ? air.storm.load(std::memory_order_relaxed) : 0;
        sound_.set(rain, storm, there ? air.wind.load(std::memory_order_relaxed) : 0);
        // IE3's storm draws no lightning: only far thunder, a roll every 10 to 26 seconds.
        if (rain * storm < .5f) {
            until_roll_ = 4 * rate_;
        } else if ((until_roll_ -= count) <= 0) {
            seed_ = seed_ * 1664525u + 1013904223u;
            until_roll_ = 10 * rate_ + int(seed_ >> 20) * rate_ / 256;
            sound_.strike(0, float(seed_ >> 12 & 255) / 255 * .5f);
        }
        sound_.mix(stereo, size_t(count));
    }

private:
    int rate_, unseen_ = 0, until_roll_ = 0;
    uint32_t pictures_ = 0, seed_ = 1;
    WeatherSound sound_;
};

} // namespace audio
