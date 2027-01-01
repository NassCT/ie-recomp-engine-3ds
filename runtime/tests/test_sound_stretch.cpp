// SPDX-License-Identifier: MIT
// Sound on a machine too slow for the game: audio_pacer.h and sound_stretch.h together, as host.cpp uses them, on a chord
// played to a simulated device.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

#include "audio/audio_pacer.h"
#include "audio/sound_stretch.h"

static int failures = 0;
static void check(bool ok, const char* what, double a = 0, double b = 0) {
    if (!ok) std::printf("FAIL: %s (%g, %g)\n", what, a, b), failures++;
}

constexpr double kPi = 3.14159265358979, kRate = 32728;
constexpr int kFrame = 160;  // stereo samples the game makes at once
constexpr int kBlock = 512;  // the device's, at the same rate here

static int16_t chord(int64_t n, int side) {
    const double t = double(n) / kRate;
    double s = 0;
    for (double f : {220.0, 277.2, 329.6, 440.0}) s += std::sin(2 * kPi * f * t + side * 0.3);
    return int16_t(s * 2500 * (1 + 0.2 * std::sin(2 * kPi * 3 * t)));
}

struct Heard {
    std::vector<int16_t> left;
    int starved = 0;           // times the device ran out
    int64_t made = 0, game = 0;  // samples queued, and made by the game
    bool same = true;          // the game's sound, to the bit
};

// The game's frame `n` takes `took(n)` seconds.
static Heard play(double seconds, const std::function<double(int)>& took) {
    audio::AudioPacer pacer(int(kRate / 15), 1.0);
    sound_stretch::Stretch stretch;
    pacer.set_min_target(2 * kBlock + 547);
    pacer.restart();
    Heard heard;
    std::vector<int16_t> queue, frame(kFrame * 2);
    size_t at = 0;
    double now = 0, device = 0;
    int missing = 0;
    bool out = true;
    for (int n = 0; now < seconds; n++) {
        now += took(n);
        for (; device + kBlock / kRate <= now && n > 0; device += kBlock / kRate) {
            const int there = int((queue.size() - at) / 2);
            if (there < kBlock && !out) {
                heard.starved++;
                missing += kBlock - there;
                int more = 0;
                const int16_t* on = stretch.conceal(kBlock - there, more);
                queue.insert(queue.end(), on, on + more * 2);
            }
            for (int i = 0; i < kBlock; i++) {
                heard.left.push_back(at < queue.size() ? queue[at] : int16_t(0));
                if (at < queue.size()) at += 2;
            }
        }
        if (n == 0) device = now;
        for (int i = 0; i < kFrame; i++)
            for (int side = 0; side < 2; side++) frame[size_t(i * 2 + side)] = chord(heard.game + i, side);
        const auto d = pacer.next(int((queue.size() - at) / 2), kFrame, missing);
        missing = 0;
        heard.game += kFrame;
        out = false;
        if (!d.push) continue;
        queue.insert(queue.end(), size_t(d.silence) * 2, int16_t(0));
        if (d.fade_in) stretch.reset();
        int made = 0;
        const int16_t* sound = stretch.push(frame.data(), kFrame, d.stretch, made);
        if (made != kFrame || sound != frame.data()) heard.same = false;
        const size_t start = queue.size();
        queue.insert(queue.end(), sound, sound + size_t(made) * 2);
        if (d.fade_in) audio::audio_fade(&queue[start], made, true, false);
        heard.made += made;
    }
    return heard;
}

// The quietest 10 ms, the largest step between two samples, and how much of 440 Hz and of its neighbours there is.
struct Shape { double quiet = 1e9, step = 0, in_tune = 0; };
static Shape shape(const std::vector<int16_t>& x, double from) {
    Shape s;
    const size_t start = size_t(from * kRate);
    for (size_t i = start; i + 327 < x.size(); i += 327) {
        double e = 0;
        for (size_t k = i; k < i + 327; k++) e += double(x[k]) * x[k];
        s.quiet = std::min(s.quiet, std::sqrt(e / 327));
    }
    for (size_t i = start + 1; i < x.size(); i++) s.step = std::max(s.step, std::fabs(double(x[i]) - x[i - 1]));
    const auto power = [&](double f) {
        double all = 0;
        for (size_t i = start; i + 3273 < x.size(); i += 3273) {  // a tenth of a second at a time
            double c = 0, q = 0;
            for (size_t k = 0; k < 3273; k++) {
                const double w = 2 * kPi * f * double(k) / kRate;
                c += x[i + k] * std::cos(w), q += x[i + k] * std::sin(w);
            }
            all += c * c + q * q;
        }
        return all;
    };
    s.in_tune = power(440) / std::max({power(440 * 50 / 60.0), power(440 * 40 / 60.0), power(415), power(466), 1.0});
    return s;
}

int main() {
    const double frame = kFrame / kRate;
    const Heard well = play(60, [&](int) { return frame; });
    const Shape plain = shape(well.left, 1);
    check(well.same && well.starved == 0, "in time: the game's own sound");
    for (double fps : {57, 50, 40, 30, 24}) {
        const Heard slow = play(40, [&](int) { return frame * 59.83 / fps; });
        const Shape s = shape(slow.left, 1);
        check(slow.starved <= 1, "slow: the device runs out once at most", fps, slow.starved);
        check(s.quiet > plain.quiet * 0.3, "slow: no hole", fps, s.quiet / plain.quiet);
        check(s.step < plain.step * 2.5, "slow: no click", fps, s.step / plain.step);
        check(s.in_tune > 4, "slow: same pitch", fps, s.in_tune);
        const double longer = double(slow.made) / double(slow.game), wanted = 59.83 / fps;
        check(std::fabs(longer / wanted - 1) < 0.02, "slow: as long as the game", fps, longer / wanted);
    }
    for (double ms : {50, 100, 150}) {
        const Heard hit = play(40, [&](int n) { return n % int(3 / frame) == int(2 / frame) ? ms / 1000 : frame; });
        const Shape s = shape(hit.left, 1);
        check(s.quiet > plain.quiet * 0.2, "a late frame: no hole", ms, s.quiet / plain.quiet);
        check(s.step < plain.step * 2.5, "a late frame: no click", ms, s.step / plain.step);
    }
    // a game that stops: the sound fades out, and comes back
    const Heard stop = play(12, [&](int n) { return n == int(5 / frame) ? 2.0 : frame; });
    double late = 0;
    for (size_t i = size_t(6 * kRate); i < size_t(6.8 * kRate); i++) late = std::max(late, std::fabs(double(stop.left[i])));
    check(late == 0, "stopped: silent in the end", late);
    check(shape(stop.left, 5).step < plain.step * 2.5, "stopped: no click", shape(stop.left, 5).step / plain.step);
    if (!failures) std::puts("ok");
    return failures != 0;
}
