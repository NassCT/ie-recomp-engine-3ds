#include "audio/audio_pacer.h"
#include "audio/audio_telemetry.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

    // Genuine underrun: grows target gently, logs underrun + silence_samples, makes the sound longer.
    const AudioPacer::Decision d1 = pacer.next(0, kDspFrame, 320);
    CHECK(d1.push && !d1.fade_in && d1.silence == 0 && d1.stretch > 0); // goes on from what was concealed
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
                CHECK(d.push && d.stretch == 0); // in time: the game's sound untouched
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

void test_overflow_drop_zero_click() {
    // Full-scale 440 Hz stereo sine wave pushed through AudioPacer + AudioHistory + audio_tail +
    // for_each_audio_chunk across single- and multi-frame queue-overflow drops (queued > target * 3)
    // in both normal (67 ms) and low-latency (50 ms) modes: ZERO hard step-to-zero clicks.
    constexpr double kOmega = 2.0 * 3.14159265358979323846 * 440.0 / kRate;
    constexpr double kAmp = 30000.0;
    // Maximum natural per-sample delta of 440 Hz @ 30000 amplitude (~2535) plus fade ramp slope (~250).
    const int kMaxAllowedJump = int(std::ceil(kAmp * kOmega)) + 400;

    for (int latency : {0, 1}) {
        const int target = AudioPacer::target_for_latency(latency, kRate);
        AudioPacer pacer(target, 1.0, kRate);
        AudioHistory history;
        std::vector<int16_t> scratch;
        std::vector<int16_t> stream;
        bool tail_played = true;

        int64_t sample_idx = 0;
        auto gen_frame = [&]() {
            std::vector<int16_t> buf(kDspFrame * 2);
            for (int i = 0; i < kDspFrame; i++, sample_idx++) {
                buf[i * 2] = int16_t(std::lround(kAmp * std::sin(kOmega * double(sample_idx))));
                buf[i * 2 + 1] = int16_t(std::lround(kAmp * std::cos(kOmega * double(sample_idx))));
            }
            return buf;
        };

        auto emit_step = [&](int queued, const std::vector<int16_t> &frame) -> AudioPacer::Decision {
            const AudioPacer::Decision d = pacer.next(queued, kDspFrame, 0);
            if (d.push) {
                audio::for_each_audio_chunk(frame.data(), kDspFrame, false, d.fade_in, d.fade_out, scratch,
                                            [&](const int16_t *chunk, int n) {
                                                stream.insert(stream.end(), chunk, chunk + size_t(n) * 2);
                                                history.push(chunk, n);
                                            });
                tail_played = false;
            } else if (d.fade_tail && !tail_played) {
                tail_played = true;
                const int n = std::min(history.filled(), audio::kTailSamples);
                CHECK(n == audio::kTailSamples);
                int16_t last[audio::kTailSamples * 2];
                int16_t tail[audio::kTailSamples * 2];
                history.copy(n, n, last);
                audio::audio_tail(last, n, tail, audio::kTailSamples);
                CHECK(tail[(audio::kTailSamples - 1) * 2] == 0);
                CHECK(tail[(audio::kTailSamples - 1) * 2 + 1] == 0);
                stream.insert(stream.end(), tail, tail + size_t(audio::kTailSamples) * 2);
                history.push(tail, audio::kTailSamples);
            }
            return d;
        };

        // 1) Normal playback approaching the overflow threshold.
        for (int f = 0; f < 10; f++) {
            const AudioPacer::Decision d = emit_step(target * 3 - kDspFrame, gen_frame());
            CHECK(d.push && !d.fade_in && !d.fade_tail);
        }

        // 2) Multi-frame overflow burst (4 dropped frames): ONLY the first requests fade_tail.
        const AudioPacer::Decision drop1 = emit_step(target * 3 + 16, gen_frame());
        CHECK(!drop1.push && drop1.fade_tail);
        for (int f = 0; f < 3; f++) {
            const AudioPacer::Decision drop_more = emit_step(target * 3 + 16, gen_frame());
            CHECK(!drop_more.push && !drop_more.fade_tail);
        }
        CHECK(pacer.stats().dropped == 4);

        // 3) Resume below threshold: fades smoothly in from exact 0, joining the exact-0 tail end.
        const AudioPacer::Decision resume1 = emit_step(target * 2, gen_frame());
        CHECK(resume1.push && resume1.fade_in && !resume1.fade_tail);

        // 4) Second single-frame overflow drop followed immediately by resume (worst-case chatter).
        const AudioPacer::Decision keep_mid = emit_step(target * 3, gen_frame());
        CHECK(keep_mid.push && !keep_mid.fade_in && !keep_mid.fade_tail);
        const AudioPacer::Decision drop5 = emit_step(target * 3 + 1, gen_frame());
        CHECK(!drop5.push && drop5.fade_tail);
        const AudioPacer::Decision resume2 = emit_step(target * 2, gen_frame());
        CHECK(resume2.push && resume2.fade_in && !resume2.fade_tail);
        for (int f = 0; f < 4; f++) {
            const AudioPacer::Decision tail_keep = emit_step(target, gen_frame());
            CHECK(tail_keep.push && !tail_keep.fade_in && !tail_keep.fade_tail);
        }
        CHECK(pacer.stats().dropped == 5);

        // Verify ZERO hard step discontinuities anywhere in the emitted stereo waveform!
        const int total_frames = int(stream.size() / 2);
        CHECK(total_frames > kDspFrame * 14);
        int max_jump = 0;
        for (int i = 1; i < total_frames; i++) {
            const int dl = std::abs(int(stream[i * 2]) - int(stream[(i - 1) * 2]));
            const int dr = std::abs(int(stream[i * 2 + 1]) - int(stream[(i - 1) * 2 + 1]));
            max_jump = std::max(max_jump, std::max(dl, dr));
        }
        CHECK(max_jump <= kMaxAllowedJump);

        // Verify AudioHistory stayed sample-aligned across overflow tail emission so a pause right
        // after an overflow drop still fades smoothly from the exact unplayed queue head.
        const AudioPacer::Decision drop_before_pause = emit_step(target * 3 + 1, gen_frame());
        CHECK(!drop_before_pause.push && drop_before_pause.fade_tail);
        const int queued_now = 600;
        const int stream_head_idx = int(stream.size() / 2) - queued_now;
        int16_t pause_fade[audio::kDefaultFadeSamples * 2];
        const int n_pause = audio::prepare_pause_fade(history, queued_now, pause_fade, audio::kDefaultFadeSamples);
        CHECK(n_pause == audio::kDefaultFadeSamples);
        CHECK(std::abs(int(pause_fade[0]) - int(stream[(stream_head_idx - 1) * 2])) <= kMaxAllowedJump);
        CHECK(std::abs(int(pause_fade[1]) - int(stream[(stream_head_idx - 1) * 2 + 1])) <= kMaxAllowedJump);
        CHECK(pause_fade[(n_pause - 1) * 2] == 0 && pause_fade[(n_pause - 1) * 2 + 1] == 0);
    }
}

void test_boot_silence_underrun_immunity() {
    // 1) is_silent_frames() helper checks.
    std::vector<int16_t> zeros(kDspFrame * 2, 0);
    CHECK(audio::is_silent_frames(nullptr, kDspFrame));
    CHECK(audio::is_silent_frames(zeros.data(), 0));
    CHECK(audio::is_silent_frames(zeros.data(), kDspFrame));
    zeros[(kDspFrame - 1) * 2 + 1] = 1;
    CHECK(!audio::is_silent_frames(zeros.data(), kDspFrame));

    // 2) Boot / CRO-loading silence after restart(): repeated device underruns during digital
    // silence must NEVER ratchet target_ from 67 ms to 201 ms or log false underruns.
    const int base_target = AudioPacer::target_for_latency(1, kRate); // 67 ms
    AudioPacer pacer(base_target, 1.0, kRate);
    pacer.restart();

    // First frame after restart refills cleanly to base_target.
    const AudioPacer::Decision first = pacer.next(0, kDspFrame, 0, false, 0, true);
    CHECK(first.push && first.fade_in);
    CHECK(first.silence == base_target - kDspFrame);
    CHECK(pacer.target() == base_target);
    CHECK(pacer.stats().refills == 1);
    CHECK(pacer.stats().underruns == 0);

    // Simulate 50 severe boot/CRO-load stalls during pure digital silence.
    for (int i = 0; i < 50; i++) {
        const AudioPacer::Decision d = pacer.next(0, kDspFrame, 1024, false, 0, true);
        CHECK(d.push && d.fade_in);
        CHECK(d.silence == base_target - kDspFrame);
        CHECK(pacer.target() == base_target);
        CHECK(pacer.stats().underruns == 0);
        CHECK(pacer.stats().silence_samples == 0);
    }

    // Trailing underrun accumulated during preceding silence just as the first audible frame
    // arrives is also absorbed without bloating target_.
    const AudioPacer::Decision first_audible = pacer.next(0, kDspFrame, 768, false, 0, false);
    CHECK(first_audible.push && first_audible.fade_in);
    CHECK(first_audible.silence == base_target - kDspFrame);
    CHECK(pacer.target() == base_target);
    CHECK(pacer.stats().underruns == 0);
    CHECK(pacer.stats().silence_samples == 0);

    // 3) Once real audio has started, genuine mid-gameplay underruns MUST still grow target_,
    // count underruns + silence_samples.
    const AudioPacer::Decision real_u1 = pacer.next(0, kDspFrame, 512, false, 0, false);
    CHECK(real_u1.push && !real_u1.fade_in && real_u1.stretch > 0);
    CHECK(pacer.target() > base_target);
    CHECK(pacer.stats().underruns == 1);
    CHECK(pacer.stats().silence_samples == 512);

    // Even if a brief quiet frame occurs mid-gameplay, awaiting_audio_ remains false so real
    // underruns are still detected until the next intentional restart().
    const int target_after_u1 = pacer.target();
    const AudioPacer::Decision real_u2 = pacer.next(0, kDspFrame, 512, false, 0, true);
    CHECK(real_u2.push && !real_u2.fade_in);
    CHECK(pacer.target() > target_after_u1);
    CHECK(pacer.stats().underruns == 2);
    CHECK(pacer.stats().silence_samples == 1024);

    // 4) Brief boot chime followed by sustained digital silence (e.g. IE3 logo chime then 8s CRO
    // loading screen): once >= target_ consecutive silent samples have been pushed, loading-screen
    // stalls do not bloat target_ or log false underruns, while real mid-music underruns still do.
    {
        AudioPacer boot_chime(base_target, 1.0, kRate);
        boot_chime.restart();
        boot_chime.next(0, kDspFrame, 0, false, 0, false); // brief boot chime (audible)
        // Push > target_ samples of pure digital silence (loading screen after logo chime).
        const int silent_frames_needed = (base_target + kDspFrame - 1) / kDspFrame;
        for (int i = 0; i < silent_frames_needed; i++)
            boot_chime.next(base_target, kDspFrame, 0, false, 0, true);
        // Loading stalls during sustained silence keep target_ at base_target (67 ms) & 0 underruns.
        for (int i = 0; i < 20; i++) {
            const AudioPacer::Decision d = boot_chime.next(0, kDspFrame, 1024, false, 0, true);
            CHECK(d.push && d.fade_in);
            CHECK(boot_chime.target() == base_target);
            CHECK(boot_chime.stats().underruns == 0);
        }
        // First audible frame of Title BGM starts cleanly, then a genuine underrun is detected.
        boot_chime.next(base_target, kDspFrame, 0, false, 0, false);
        boot_chime.next(0, kDspFrame, 512, false, 0, false);
        CHECK(boot_chime.target() > base_target);
        CHECK(boot_chime.stats().underruns == 1);
    }

    // 5) Low-latency mode without explicit restart(): starting with silent_frame = true still
    // protects target_ (50 ms) until first audible audio arrives.
    const int low_target = AudioPacer::target_for_latency(0, kRate); // 50 ms
    AudioPacer low_pacer(low_target, 1.0, kRate);
    low_pacer.next(0, kDspFrame, 0, false, 0, true);
    for (int i = 0; i < 10; i++) low_pacer.next(0, kDspFrame, 512, false, 0, true);
    CHECK(low_pacer.target() == low_target);
    CHECK(low_pacer.stats().underruns == 0);
    low_pacer.next(low_target, kDspFrame, 0, false, 0, false); // audible starts
    low_pacer.next(0, kDspFrame, 512, false, 0, false);       // genuine underrun
    CHECK(low_pacer.target() > low_target);
    CHECK(low_pacer.stats().underruns == 1);
}

} // namespace

static void test_device_switch() {
    const int base=AudioPacer::target_for_latency(1,32728);
    constexpr int large=6000, count=547;
    AudioPacer pacer(base,1.0,32728);
    pacer.set_min_target(large);
    pacer.next(large-count,count,0);
    pacer.set_min_target(base/2);
    CHECK(pacer.target()==large && pacer.min_target()==base);
    double queue=large;
    int previous=pacer.target(), seconds_to_floor=0;
    for(int i=0;i<60*120;++i) {
        pacer.set_min_target(base/2);
        auto d=pacer.next(int(queue),count,0);
        CHECK(d.push && d.silence==0 && !d.fade_tail);
        CHECK(pacer.target()<=previous && previous-pacer.target()<=2);
        if(pacer.target()==base && !seconds_to_floor) seconds_to_floor=i/60+1;
        previous=pacer.target();
        queue=std::max(0.0,queue+count-double(count)*d.ratio);
    }
    std::printf("device switch IE3: %d -> %d target in %ds, final queue %.0f, underruns %u, drops %u\n",
                large,pacer.target(),seconds_to_floor,queue,pacer.stats().underruns,pacer.stats().dropped);
    CHECK(pacer.target()==base && seconds_to_floor>30 && seconds_to_floor<90);
    CHECK(queue<base+count*2 && !pacer.stats().dropped && !pacer.stats().underruns);

    AudioPacer learned(base,1.0,32728);
    learned.set_min_target(large);
    learned.next(large,count,0);
    learned.next(0,count,700);
    const int old=learned.target();
    CHECK(old>large);
    learned.set_min_target(base);
    for(int i=0;i<60*120;++i) learned.next(learned.target(),count,0);
    CHECK(learned.target()==base+old-large);

    AudioPacer shaky(base,1.0,32728);
    shaky.set_min_target(large);
    shaky.next(large,count,0);
    shaky.set_min_target(base);
    for(int i=0;i<60;++i) shaky.next(shaky.target(),count,0);
    const int before=shaky.target();
    shaky.next(0,count,512);
    const int after=shaky.target();
    CHECK(after>=before && shaky.stats().underruns==1);
    for(int i=0;i<60*100;++i) shaky.next(shaky.target(),count,0);
    CHECK(shaky.target()==after);
    shaky.reset_target(base/2);
    CHECK(shaky.target()==base/2 && shaky.min_target()==base/2);
}

void test_audio_telemetry() {
    const auto expect = [](bool ok,const char* why) { if (!ok) { std::fprintf(stderr,"%s\n",why); CHECK(ok); } };
    using namespace audio::telemetry;
    Window w(1000.0); // synthetic source rate, no stream or audio samples
    constexpr uint64_t ms=1000000;
    expect(!enabled_flags(nullptr,nullptr) && !enabled_flags("0", ""), "both diagnostic flags off by default");
    expect(enabled_flags("1",nullptr) && enabled_flags(nullptr,"1"), "launcher or old flag enables diagnostic");
    w.begin(1000*ms,{5,40,2,1});
    w.observe(1010*ms,20,10);
    w.observe(1020*ms,10,20);
    w.observe(1045*ms,0,10);
    auto s=w.take(1050*ms,{7,74,3,4});
    expect(s.wall_ms==50 && s.observations==3 && s.queue_min==0 && s.queue_max==20 && s.queue_sum==30, "real zero depth distinct, source queue min/mean/max");
    expect(s.intervals==2 && s.gap_sum_ms==35 && s.gap_max_ms==25, "two irregular submission gaps");
    expect(s.deviation_sum_ms==5 && s.deviation_max_ms==5, "variable chunk duration, deviation not hardware latency");
    expect(s.delta.underruns==2 && s.delta.shortfall_samples==34 && s.delta.refills==1 && s.delta.dropped==3 && !s.counter_reset, "window counters not totals");
    auto text=format(s,25);
    expect(std::strstr(text.data(),"source_queue_ms=0.00/10.00/20.00") && std::strstr(text.data(),"shortfall_ms=34.00"), "sample values converted to source milliseconds");
    expect(std::strstr(text.data(),"submit_gap_ms=17.50/25.00") && std::strstr(text.data(),"nominal_deviation_ms=2.50/5.00"), "format means and maxima");
    s=w.take(1060*ms,{7,74,3,4});
    text=format(s,25);
    expect(!s.observations && !s.intervals && !s.delta.underruns && !s.delta.dropped, "report drains observations and deltas");
    expect(std::strstr(text.data(),"source_queue_ms=n/a") && std::strstr(text.data(),"submit_gap_ms=n/a"), "unobserved is not zero");
    w.observe(1070*ms,12,10);
    s=w.take(1080*ms,{7,74,3,4});
    expect(s.observations==1 && s.intervals==1 && s.gap_max_ms==25 && s.deviation_max_ms==15, "continuous gap assigned to window containing next observation");
    w.break_interval(); // pause/restart/device change: never measure that wall gap
    w.observe(5000*ms,12,10);
    w.observe(5010*ms,13,10);
    w.observe(5020*ms,-1,10); // SDL query failed: no observation, no continuity
    w.observe(6000*ms,14,10);
    w.observe(6010*ms,8,10,false); // intentional fast forward
    w.observe(9000*ms,16,10);
    s=w.take(9010*ms,{7,74,4,4});
    expect(s.observations==4 && s.intervals==1 && s.gap_max_ms==10 && !s.deviation_max_ms, "paused/invalid/fast-forward gaps excluded");
    expect(s.delta.refills==1 && !s.delta.underruns && !s.delta.shortfall_samples, "intentional refill not reported as shortfall");
    s=w.take(9020*ms,{1,2,0,0});
    expect(s.counter_reset && s.delta.underruns==1 && s.delta.shortfall_samples==2 && !s.delta.dropped, "counter reset explicit, no unsigned underflow");
}

int main() {
    test_audio_telemetry();
    test_device_switch();
    test_latency_targets();
    test_fade_ramps();
    test_pause_resume_zero_click();
    test_adaptive_growth_and_recovery();
    test_clock_drift_and_overfull();
    test_overflow_drop_zero_click();
    test_boot_silence_underrun_immunity();
    test_mono_and_stereo_handling();
    test_mono_chunked_no_truncation();
    std::printf("test_audio_pacer: ok\n");
    return 0;
}
