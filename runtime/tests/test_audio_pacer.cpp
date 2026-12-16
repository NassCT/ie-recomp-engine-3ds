#include "audio/audio_pacer.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

using audio::AudioHistory;
using audio::AudioPacer;

constexpr int kRate = audio::kPacerDefaultSampleRate; // 32728 Hz
constexpr int kDspFrame = 160;                        // 3DS DSP frame (~4.89 ms)

void test_latency_targets() {
    const int low = AudioPacer::target_for_latency(0, kRate);
    const int normal = AudioPacer::target_for_latency(1, kRate);
    const int high = AudioPacer::target_for_latency(2, kRate);
    CHECK(low == kRate * 50 / 1000);
    CHECK(normal == kRate * 67 / 1000);
    CHECK(high == kRate * 100 / 1000);
    CHECK(low < normal && normal < high);
    // Out-of-range indices clamp cleanly.
    CHECK(AudioPacer::target_for_latency(-5, kRate) == low);
    CHECK(AudioPacer::target_for_latency(99, kRate) == high);
}

void test_fade_ramps() {
    // Single-sided fade-in across a full 160-sample (~4.89 ms) 3DS DSP frame.
    std::vector<int16_t> in(kDspFrame * 2, 16000);
    audio::audio_fade(in.data(), kDspFrame, true, false, audio::kDefaultFadeSamples);
    CHECK(in[0] == 0 && in[1] == 0);
    CHECK(in[(kDspFrame / 2) * 2] == 8000);
    CHECK(in[(kDspFrame - 1) * 2] == 15900);
    for (int i = 1; i < kDspFrame; i++) CHECK(in[i * 2] >= in[(i - 1) * 2]);

    // Single-sided fade-out across a full 160-sample frame (not halved when only one side fades).
    std::vector<int16_t> out(kDspFrame * 2, 16000);
    audio::audio_fade(out.data(), kDspFrame, false, true, audio::kDefaultFadeSamples);
    CHECK(out[0] == 15900 && out[1] == 15900);
    CHECK(out[(kDspFrame / 2) * 2] == 7900);
    CHECK(out[(kDspFrame - 1) * 2] == 0 && out[(kDspFrame - 1) * 2 + 1] == 0);
    for (int i = 1; i < kDspFrame; i++) CHECK(out[i * 2] <= out[(i - 1) * 2]);

    // Double-sided fade on a 200-sample buffer with len=64: middle stays untouched.
    std::vector<int16_t> both(200 * 2, 10000);
    audio::audio_fade(both.data(), 200, true, true, 64);
    CHECK(both[0] == 0 && both[1] == 0);
    CHECK(both[32 * 2] == 5000);
    CHECK(both[100 * 2] == 10000 && both[100 * 2 + 1] == 10000);
    CHECK(both[199 * 2] == 0 && both[199 * 2 + 1] == 0);

    // Extreme int16_t values must not overflow during fade calculation.
    std::vector<int16_t> extreme(kDspFrame * 2);
    for (int i = 0; i < kDspFrame; i++) {
        extreme[i * 2] = -32768;
        extreme[i * 2 + 1] = 32767;
    }
    audio::audio_fade(extreme.data(), kDspFrame, true, false, kDspFrame);
    CHECK(extreme[0] == 0 && extreme[1] == 0);
    CHECK(extreme[(kDspFrame / 2) * 2] == -16384);
    CHECK(extreme[(kDspFrame - 1) * 2] < -32000 && extreme[(kDspFrame - 1) * 2 + 1] > 32000);

    // Degenerate inputs are safe no-ops.
    audio::audio_fade(nullptr, 10, true, true, 10);
    audio::audio_fade(in.data(), 0, true, true, 10);
    audio::audio_fade(in.data(), kDspFrame, false, false, 10);
}

void test_pause_resume_zero_click() {
    // Push a continuous 440 Hz stereo sine wave into AudioHistory.
    AudioHistory history;
    constexpr double kOmega = 2.0 * 3.14159265358979323846 * 440.0 / kRate;
    constexpr int kTotal = 1600;
    std::vector<int16_t> wave(kTotal * 2);
    for (int i = 0; i < kTotal; i++) {
        wave[i * 2] = int16_t(std::lround(20000.0 * std::sin(kOmega * i)));
        wave[i * 2 + 1] = int16_t(std::lround(20000.0 * std::cos(kOmega * i)));
    }
    history.push(wave.data(), kTotal);

    // Pause while 600 samples remain queued in the stream: fade starts seamlessly from the
    // unplayed queue head (wave[1000]) and ends at 0 over 160 samples (~4.89 ms).
    int16_t pause_buf[audio::kDefaultFadeSamples * 2];
    const int n_fade = audio::prepare_pause_fade(history, 600, pause_buf, audio::kDefaultFadeSamples);
    CHECK(n_fade == audio::kDefaultFadeSamples);
    const int16_t prev_played_l = wave[999 * 2];
    const int16_t prev_played_r = wave[999 * 2 + 1];
    const int max_step = int(std::ceil(20000.0 * kOmega)) + 250; // natural sine step + tiny ramp step
    CHECK(std::abs(int(pause_buf[0]) - int(prev_played_l)) <= max_step);
    CHECK(std::abs(int(pause_buf[1]) - int(prev_played_r)) <= max_step);
    CHECK(pause_buf[(n_fade - 1) * 2] == 0 && pause_buf[(n_fade - 1) * 2 + 1] == 0);

    // Pause when queue already drained (queued == 0): uses mirrored tail from newest sample.
    int16_t tail_buf[audio::kDefaultFadeSamples * 2];
    const int n_tail = audio::prepare_pause_fade(history, 0, tail_buf, audio::kDefaultFadeSamples);
    CHECK(n_tail == audio::kTailSamples);
    CHECK(tail_buf[0] == wave[(kTotal - 1) * 2] && tail_buf[1] == wave[(kTotal - 1) * 2 + 1]);
    CHECK(std::abs(tail_buf[(n_tail - 1) * 2]) <= 200);
    CHECK(std::abs(tail_buf[(n_tail - 1) * 2 + 1]) <= 200);

    // Resume via AudioPacer::restart(): refills target with silence, requests fade-in, does NOT
    // count as an underrun or grow target.
    const int target = AudioPacer::target_for_latency(1, kRate);
    AudioPacer pacer(target, 1.0, kRate);
    for (int i = 0; i < 50; i++) pacer.next(target, kDspFrame, 0);
    pacer.restart();
    const AudioPacer::Decision d = pacer.next(0, kDspFrame, 1024);
    CHECK(d.push);
    CHECK(d.fade_in);
    CHECK(!d.fade_out);
    CHECK(d.silence == target - kDspFrame);
    CHECK(pacer.target() == target);
    CHECK(pacer.stats().underruns == 0);
    CHECK(pacer.stats().refills == 1);
    CHECK(pacer.stats().silence_samples == 0);

    // Fading in the resumed frame begins at exact 0 (zero-click join with pause silence).
    std::vector<int16_t> resumed(wave.begin(), wave.begin() + kDspFrame * 2);
    audio::audio_fade(resumed.data(), kDspFrame, d.fade_in, d.fade_out);
    CHECK(resumed[0] == 0 && resumed[1] == 0);
}

void test_adaptive_growth_and_recovery() {
    const int base_target = AudioPacer::target_for_latency(1, kRate); // 67 ms
    AudioPacer pacer(base_target, 1.0, kRate);

    // Genuine underrun: grows target gently, logs underrun + silence_samples, fades in.
    const AudioPacer::Decision d1 = pacer.next(0, kDspFrame, 320);
    CHECK(d1.push && d1.fade_in);
    CHECK(pacer.target() > base_target);
    CHECK(pacer.target() < pacer.max_target());
    CHECK(pacer.stats().underruns == 1);
    CHECK(pacer.stats().silence_samples == 320);
    const int grown_once = pacer.target();

    // Repeated large underruns saturate cleanly at max_target().
    for (int i = 0; i < 20; i++) pacer.next(0, kDspFrame, 2000);
    CHECK(pacer.target() == pacer.max_target());
    CHECK(pacer.stats().underruns == 21);

    // If queue dips too low (< ~16.6 ms) during a calm period, margin is still needed -> no shrink.
    const int frames_per_calm = (AudioPacer::kCalmSeconds * kRate + kDspFrame - 1) / kDspFrame;
    const int before_tight = pacer.target();
    for (int i = 0; i < frames_per_calm; i++) {
        const int q = (i == 100) ? 100 : before_tight;
        pacer.next(q, kDspFrame, 0);
    }
    CHECK(pacer.target() == before_tight);

    // Sustained clean playback with healthy headroom shrinks target gently back to min_target().
    int prev = pacer.target();
    for (int window = 0; window < 40 && pacer.target() > base_target; window++) {
        for (int i = 0; i < frames_per_calm; i++) pacer.next(pacer.target(), kDspFrame, 0);
        CHECK(pacer.target() < prev);
        prev = pacer.target();
    }
    CHECK(pacer.target() == base_target);

    // Further clean playback never shrinks below min_target().
    for (int i = 0; i < frames_per_calm; i++) pacer.next(base_target, kDspFrame, 0);
    CHECK(pacer.target() == base_target);
    CHECK(grown_once > base_target);
}

void test_clock_drift_and_overfull() {
    const int target = AudioPacer::target_for_latency(1, kRate);
    constexpr double kFrameSec = double(kDspFrame) / double(kRate);

    for (double drift : {-0.003, 0.0, 0.003}) {
        for (int block : {256, 512}) {
            AudioPacer pacer(target, 1.0, kRate);
            pacer.restart();
            double queue = 0.0, dev_t = 0.0, ratio = 1.0, t = 0.0;
            double missing = 0.0, sum_q = 0.0;
            int measured = 0;
            double max_adjust = 0.0;

            constexpr double kDuration = 120.0;
            for (int f = 0; t < kDuration; f++) {
                t += kFrameSec;
                const double block_t = double(block) / (double(kRate) * (1.0 + drift));
                while (dev_t + block_t <= t) {
                    dev_t += block_t;
                    const double want = double(block) * ratio;
                    if (queue < want - 64.0) missing += want - queue;
                    queue = std::max(0.0, queue - want);
                }
                const AudioPacer::Decision d = pacer.next(int(queue), kDspFrame, int(missing));
                missing = 0.0;
                ratio = d.ratio;
                max_adjust = std::max(max_adjust, std::fabs(d.ratio - 1.0));
                CHECK(d.push);
                queue += d.silence + kDspFrame;
                if (t > kDuration - 10.0) {
                    sum_q += queue;
                    measured++;
                }
            }
            const double avg_q = sum_q / double(measured);
            CHECK(pacer.stats().underruns == 0);
            CHECK(pacer.stats().dropped == 0);
            CHECK(max_adjust <= AudioPacer::kMaxAdjust + 1e-9);
            CHECK(std::fabs(avg_q - target - block * 0.5) < target * 0.5);
        }
    }

    // Overfull queue drops the frame, speeds up playback, and fades in the first kept frame.
    AudioPacer over(target, 1.0, kRate);
    const AudioPacer::Decision drop = over.next(target * 3 + 1, kDspFrame, 0);
    CHECK(!drop.push);
    CHECK(over.stats().dropped == 1);
    CHECK(std::fabs(drop.ratio - (1.0 + AudioPacer::kMaxAdjust)) < 1e-9);
    const AudioPacer::Decision after_drop = over.next(target, kDspFrame, 0);
    CHECK(after_drop.push && after_drop.fade_in);

    // Fast-forward keeps queue bounded and fades in the first normal frame afterward.
    const AudioPacer::Decision ff_drop = over.next(target, kDspFrame, 0, true);
    CHECK(!ff_drop.push);
    const AudioPacer::Decision ff_keep = over.next(target / 2, kDspFrame, 0, true);
    CHECK(ff_keep.push && ff_keep.fade_in && ff_keep.fade_out);
    const AudioPacer::Decision after_ff = over.next(target, kDspFrame, 0, false);
    CHECK(after_ff.push && after_ff.fade_in);
}

void test_mono_and_stereo_handling() {
    // Stereo input with asymmetric L/R channels and int16_t extremes.
    const int16_t stereo[8] = {
        1000, -1000,   // avg = 0
        2000, 4000,    // avg = 3000
        -32768, -32768, // avg = -32768 (must not overflow int16_t)
        32767, 32767,   // avg = 32767
    };
    int16_t mono[8] = {};
    audio::downmix_mono(stereo, mono, 4);
    CHECK(mono[0] == 0 && mono[1] == 0);
    CHECK(mono[2] == 3000 && mono[3] == 3000);
    CHECK(mono[4] == -32768 && mono[5] == -32768);
    CHECK(mono[6] == 32767 && mono[7] == 32767);

    // In-place downmix followed by fade-in preserves mono symmetry (L == R for every frame).
    std::vector<int16_t> buf(kDspFrame * 2);
    for (int i = 0; i < kDspFrame; i++) {
        buf[i * 2] = 12000;
        buf[i * 2 + 1] = 4000;
    }
    audio::downmix_mono(buf.data(), buf.data(), kDspFrame);
    audio::audio_fade(buf.data(), kDspFrame, true, false, kDspFrame);
    CHECK(buf[0] == 0 && buf[1] == 0);
    CHECK(buf[(kDspFrame / 2) * 2] == 4000 && buf[(kDspFrame / 2) * 2 + 1] == 4000);
    for (int i = 0; i < kDspFrame; i++) CHECK(buf[i * 2] == buf[i * 2 + 1]);
}

void test_mono_chunked_no_truncation() {
    std::vector<int16_t> scratch;
    scratch.reserve(size_t(audio::kAudioChunkFrames) * 2);

    // Null / empty inputs emit nothing.
    int calls = 0;
    audio::for_each_audio_chunk(nullptr, 100, true, false, false, scratch, [&](const int16_t *, int) { calls++; });
    int16_t dummy[4] = {10, 20, 30, 40};
    audio::for_each_audio_chunk(dummy, 0, true, false, false, scratch, [&](const int16_t *, int) { calls++; });
    CHECK(calls == 0);

    // Blocks exceeding the fixed 512-frame chunk size must never be truncated in mono mode,
    // and must match monolithic downmix + fade sample-for-sample even when fades span chunks.
    for (int total : {1, 160, 512, 513, 1920, 2500}) {
        std::vector<int16_t> src(size_t(total) * 2);
        for (int i = 0; i < total; i++) {
            src[size_t(i) * 2] = int16_t(((i * 73) % 20000) - 10000);
            src[size_t(i) * 2 + 1] = int16_t(((i * 197) % 20000) - 10000);
        }

        for (int mode = 0; mode < 4; mode++) {
            const bool fi = (mode & 1) != 0;
            const bool fo = (mode & 2) != 0;
            for (bool mono : {false, true}) {
                std::vector<int16_t> expected = src;
                if (mono) audio::downmix_mono(expected.data(), expected.data(), total);
                audio::audio_fade(expected.data(), total, fi, fo, audio::kDefaultFadeSamples);

                std::vector<int16_t> got;
                got.reserve(size_t(total) * 2);
                int chunk_count = 0;
                // Use small chunk size (64) so fades (160) cross multiple chunk boundaries.
                audio::for_each_audio_chunk(
                    src.data(), total, mono, fi, fo, scratch,
                    [&](const int16_t *chunk, int n) {
                        CHECK(n > 0 && n <= 64);
                        chunk_count++;
                        got.insert(got.end(), chunk, chunk + size_t(n) * 2);
                    },
                    64, audio::kDefaultFadeSamples);

                CHECK(got.size() == expected.size());
                CHECK(chunk_count == (total + 63) / 64);
                for (size_t i = 0; i < expected.size(); i++) CHECK(got[i] == expected[i]);
            }
        }
    }

    // Persistent scratch buffer stays bounded at kAudioChunkFrames * 2 across repeated large mono blocks.
    std::vector<int16_t> persistent(size_t(audio::kAudioChunkFrames) * 2, 0);
    const size_t initial_cap = persistent.capacity();
    std::vector<int16_t> big(4096 * 2);
    for (int i = 0; i < 4096; i++) {
        big[size_t(i) * 2] = 16000;
        big[size_t(i) * 2 + 1] = -8000;
    }
    int emitted = 0;
    audio::for_each_audio_chunk(big.data(), 4096, true, false, false, persistent,
                                [&](const int16_t *chunk, int n) {
                                    CHECK(n <= audio::kAudioChunkFrames);
                                    for (int i = 0; i < n; i++) CHECK(chunk[i * 2] == 4000 && chunk[i * 2 + 1] == 4000);
                                    emitted += n;
                                });
    CHECK(emitted == 4096);
    CHECK(persistent.capacity() == initial_cap);
}

} // namespace

int main() {
    test_latency_targets();
    test_fade_ramps();
    test_pause_resume_zero_click();
    test_adaptive_growth_and_recovery();
    test_clock_drift_and_overfull();
    test_mono_and_stereo_handling();
    test_mono_chunked_no_truncation();
    std::printf("test_audio_pacer: ok\n");
    return 0;
}
