// What the added weather of video/weather.h sounds like (docs/IE3-PARITY.md): the rain, the wind of the snow and of the
// storm, the thunder. Everything is made here, sample by sample, from noise and sines: no recording, nothing of a game.
// The same as in the DS engine: a change goes to both.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace audio {

class WeatherSound {
public:
    explicit WeatherSound(double rate) : rate_(float(rate)) {
        for (Side& s : side_) s.gust.set(0.35f / rate_), s.swell.set(0.6f / rate_), s.pitch.set(0.22f / rate_);
    }

    // How much of each there is, 0 to 1, from now on; `wind`: 1 with a quiet snow, up to 1.5 in a blizzard. A weather that comes slowly is followed; one that is there at once,
    // or gone at once (a door), takes kFade seconds.
    void set(float rain, float storm, float wind) { wanted_ = {rain, storm * rain, wind}; }

    // A lightning of the storm was seen (without one, nothing is heard): its thunder comes `delay` seconds later. `closeness`: 0 far away, a low roll; 1 close, with its crack.
    void strike(float delay, float closeness) {
        Thunder* free = &thunder_[0];
        for (Thunder& t : thunder_)
            if (t.age > free->age) free = &t;  // the oldest
        *free = {};
        free->age = -delay;
        free->closeness = closeness;
        free->length = 3.5f + 2.5f * unit();
        free->rolls.set((3 + 3 * unit()) / rate_);
        thundering_ = true;
    }

    bool silent() const { return !thundering_ && now_ == Mix{} && wanted_ == Mix{}; }

    // Added to `count` stereo samples.
    void mix(int16_t* frames, size_t count) {
        if (silent()) return;
        const float most = 1 / (kFade * rate_);
        for (size_t i = 0; i < count; i++) {
            now_.rain += std::clamp(wanted_.rain - now_.rain, -most, most);
            now_.storm += std::clamp(wanted_.storm - now_.storm, -most, most);
            now_.wind += std::clamp(wanted_.wind - now_.wind, -2 * most, 2 * most);
            float out[2] = {0, 0};
            if (now_.rain > 0) rain(out);
            if (now_.wind > 0 || now_.storm > 0) wind(out);
            if (thundering_) thunder(out);  // it goes with its storm, one still to come too
            for (int k = 0; k < 2; k++) {
                // Round at the top, so that a close thunder does not crackle.
                const float loud = 0.6f * std::tanh(out[k] / 0.6f) * 32767;
                frames[i * 2 + size_t(k)] = int16_t(std::clamp(int(std::lround(loud)) + frames[i * 2 + size_t(k)], -32768, 32767));
            }
        }
    }

private:
    static constexpr float kFade = 0.6f, kTau = 6.2831853f;
    struct Mix {
        float rain = 0, storm = 0, wind = 0;
        bool operator==(const Mix&) const = default;
    };
    // One pole: the lows of what goes in.
    struct Low {
        float y = 0;
        float operator()(float x, float k) { return y += k * (x - y); }
    };
    // A band around a frequency (`f`: 2 sin(pi hz / rate)); `damp`: 2 wide, 0.1 a whistle.
    struct Band {
        float low = 0, band = 0;
        float operator()(float x, float f, float damp) {
            low += f * band;
            band += f * (x - low - damp * band);
            return band;
        }
    };
    // 0 to 1, from one drawn value to the next, smoothly.
    struct Drift {
        float from = 0.5f, to = 0.5f, at = 1, step = 0;
        void set(float s) { step = s; }
        float operator()(WeatherSound& w) {
            if ((at += step) >= 1) at -= std::floor(at), from = to, to = w.unit();
            return from + (to - from) * at * at * (3 - 2 * at);
        }
    };
    struct Side {
        Low hiss_low, hiss_low2, hiss_high, wash, wash2, wash3, breath;
        Band wind, wind2, whistle;
        Drift gust, swell, pitch;
    };
    // A drop that lands close: a tick on what is hard, or the round sound of a bubble in a puddle.
    struct Drop {
        float loud = 0, fade = 0, turn = 0, step = 0, bend = 0, pan = 0;
        Band band;
        bool puddle = false;
    };
    struct Thunder {
        float age = 1e9f, closeness = 0, length = 0;
        Drift rolls;
        Low low[2][3], crack[2];
    };

    uint32_t draw() {
        seed_ ^= seed_ << 13, seed_ ^= seed_ >> 17, seed_ ^= seed_ << 5;
        return seed_;
    }
    float unit() { return float(draw() >> 8) / 16777216.0f; }
    float noise() { return float(int32_t(draw())) / 2147483648.0f; }
    float pole(float hz) const { return 1 - std::exp(-kTau * hz / rate_); }
    float tuned(float hz) const { return 2 * std::sin(kTau / 2 * hz / rate_); }

    void rain(float* sum) {
        const float heavy = now_.storm, loud = 1.55f - 0.3f * heavy;  // under the music, by some 10 dB
        float out[2] = {0, 0};
        for (int k = 0; k < 2; k++) {
            Side& s = side_[size_t(k)];
            const float n = noise();
            const float bright = s.hiss_low2(s.hiss_low(n, k_hiss_), k_hiss_);
            const float hiss = bright - s.hiss_high(bright, k_floor_);
            const float ground = s.wash2(s.wash(n, k_wash_), k_wash_), wash = ground - s.wash3(ground, k_deep_);  // the same rain further away, on the ground
            out[k] += now_.rain * (0.8f + 0.4f * s.swell(*this)) * (hiss * (0.060f + 0.030f * heavy) + wash * (0.12f + 0.12f * heavy));
        }
        if (unit() * rate_ < now_.rain * (190 + 170 * heavy)) land(false);
        if (unit() * rate_ < now_.rain * 16) land(true);
        for (Drop& d : drops_) {
            if (d.loud < 1e-4f) continue;
            float v;
            if (d.puddle) {
                d.turn += d.step, d.step *= d.bend;
                v = std::sin(d.turn) * d.loud;
            } else {
                v = d.band(noise(), d.step, 0.5f) * d.loud;
            }
            d.loud *= d.fade;
            out[0] += v * (1 - d.pan), out[1] += v * d.pan;
        }
        for (int k = 0; k < 2; k++) sum[k] += out[k] * loud;
    }

    void land(bool puddle) {
        Drop& d = drops_[next_drop_++ % drops_.size()];
        const float close = unit(), size = unit();
        d = {};
        d.puddle = puddle;
        d.pan = 0.12f + 0.76f * unit();
        if (puddle) {
            d.loud = 0.006f + 0.026f * close * close * close;
            d.step = kTau * (650 + 1700 * size * size) / rate_;
            d.bend = 1 + 5.0f / rate_;  // the bubble closes: higher and higher
            d.fade = std::exp(-1 / ((0.007f + 0.016f * unit()) * rate_));
        } else {
            d.loud = 0.012f + 0.13f * close * close * close * close;
            d.step = tuned(1500 + 4300 * size);
            d.fade = std::exp(-1 / ((0.0012f + 0.0045f * (1 - size)) * rate_));
        }
    }

    void wind(float* out) {
        const float blows = std::max(now_.wind * 1.45f, now_.storm);
        for (int k = 0; k < 2; k++) {
            Side& s = side_[size_t(k)];
            // The two sides breathe apart, but not wholly: the gust goes over from one to the other.
            const float gust = s.gust(*this), high = s.pitch(*this);
            gust_[k] = gust;
            const float force = 0.25f + 0.75f * (0.7f * gust + 0.3f * gust_[1 - k]);
            const float n = noise();
            const float soft = s.breath(n, k_breath_);
            const float hz = 170 + 260 * force + 90 * high;
            const float f = kTau * hz / rate_;  // low enough for the sine to be its angle
            const float body = s.wind2(s.wind(soft, f, 0.7f), f, 0.9f);
            const float whistle = s.whistle(soft, f * (2.3f + 0.4f * high), 0.09f);
            out[k] += blows * force * force * (body * 0.42f + whistle * 0.035f * force);
        }
    }

    void thunder(float* out) {
        if (now_.storm <= 0 && wanted_.storm <= 0) {
            thunder_ = {}, thundering_ = false;
            return;
        }
        bool any = false;
        const float step = 1 / rate_;
        for (Thunder& t : thunder_) {
            if (t.age > t.length) continue;
            any = true;
            if ((t.age += step) < 0) continue;
            const float fades = 1 - t.age / t.length;
            const float rises = std::min(1.0f, t.age / (0.02f + 0.5f * (1 - t.closeness)));
            const float roll = t.rolls(*this);
            const float body = rises * fades * fades * (0.25f + 1.1f * roll * roll) * (0.35f + 0.65f * t.closeness);
            const float k_low = k_rumble_ * (0.7f + 1.6f * t.closeness * fades * fades);
            // The crack: a tear in a few pieces, only from close by.
            const float tear = t.closeness > 0.55f && t.age < 0.5f ? (t.closeness - 0.55f) * 2.2f * std::exp(-t.age * 9) * (std::sin(t.age * 130) > -0.2f ? 1.0f : 0.35f) : 0;
            for (int k = 0; k < 2; k++) {
                const float n = noise();
                const float deep = t.low[k][1](t.low[k][0](n, k_low), k_low);
                const float deeper = deep - t.low[k][2](deep, k_thump_);  // what no speaker plays is taken out
                out[k] += now_.storm * (deeper * body * 3.4f + (tear > 0 ? t.crack[k](n, k_crack_) * tear * 0.55f : 0));
            }
        }
        thundering_ = any;
    }

    float rate_;
    Mix wanted_, now_;
    std::array<Side, 2> side_{};
    float gust_[2] = {0.5f, 0.5f};
    std::array<Drop, 64> drops_{};
    size_t next_drop_ = 0;
    std::array<Thunder, 4> thunder_{};
    bool thundering_ = false;
    uint32_t seed_ = 0x2545F491u;
    const float k_hiss_ = pole(7500), k_floor_ = pole(800), k_wash_ = pole(620), k_breath_ = pole(1800), k_rumble_ = pole(150),
                k_thump_ = pole(28), k_deep_ = pole(110), k_crack_ = pole(2600);
};

}  // namespace audio
