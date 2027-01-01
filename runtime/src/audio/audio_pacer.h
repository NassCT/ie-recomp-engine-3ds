#pragma once
// Adaptive audio pacing, anti-click fade ramps, and history tail for the 3DS audio output.
//
// The 3DS DSP produces 160 stereo samples per frame at 32728 Hz (~204.55 frames/s, ~4.89 ms).
// The host audio device drains on its own hardware clock, which never matches the game's pacing
// to the last part per million. AudioPacer keeps the stream queue near an adaptive target:
//   - smoothly bends playback ratio by at most +-0.5 % (inaudible, ~9 cents) using a sample-rate-
//     invariant PI controller so clock drift never piles up latency or drains the queue;
//   - when the queue gets low (under two fifths of the target), makes the frames longer at the same
//     pitch until it is back at the target (Decision::stretch, sound_stretch.h);
//   - on a genuine underrun after audio has started, raises the target gently (bounded by
//     max_target_); the sound has gone on from itself meanwhile (sound_stretch.h) and the next frame
//     is blended into it, without silence (but after a fifth of a second: nothing was heard any more);
//     pure digital silence before the first audible frame after boot/restart refills cleanly without
//     growing the target or logging false underruns;
//   - on queue overflow (> 3x target), requests a mirrored fade-to-zero tail on the first dropped
//     frame so the stream ramps smoothly to 0 before the gap and fades cleanly back in on resume;
//   - after sustained clean playback with spare headroom, gently shrinks the target back toward
//     the initial latency target;
//   - on pause/menu open, prepare_pause_fade() emits a 4-5 ms linear fade-out from AudioHistory,
//     and restart() refills cleanly on resume without counting an underrun or growing the target.
//
// Pure header with zero SDL dependencies, tested standalone by runtime/tests/test_audio_pacer.cpp.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace audio {

constexpr int kPacerDefaultSampleRate = 32728;
constexpr int kDefaultFadeSamples = 160; // ~4.89 ms at 32728 Hz (one DSP frame)
constexpr int kTailSamples = 128;        // ~3.91 ms at 32728 Hz (underrun / overflow tail)

class AudioPacer {
public:
    // Initial queue target in stereo samples for [audio] latency (0 low, 1 normal, 2 high).
    static int target_for_latency(int latency, int sample_rate = kPacerDefaultSampleRate) {
        static constexpr int kMs[3] = {50, 67, 100};
        const int idx = std::clamp(latency, 0, 2);
        return std::max(1, sample_rate * kMs[idx] / 1000);
    }

    explicit AudioPacer(int target, double base_ratio = 1.0, int sample_rate = kPacerDefaultSampleRate)
        : sample_rate_(std::max(1, sample_rate)),
          configured_min_(std::max(1, target)),
          min_target_(configured_min_),
          max_target_(std::max(min_target_ * 3, sample_rate_ / 5)),
          target_(min_target_),
          calm_window_samples_(int64_t(sample_rate_) * kCalmSeconds),
          base_ratio_(base_ratio > 0.0 ? base_ratio : 1.0) {}

    struct Stats {
        uint32_t underruns = 0;        // genuine device underruns (not intentional pause/restart)
        uint32_t refills = 0;          // intentional queue refills after pause/restart
        uint32_t dropped = 0;          // frames dropped because the queue grew far above target
        uint32_t longer = 0; //        frames made longer, which would have run out without it
        uint64_t silence_samples = 0;  // stereo samples the device lacked during genuine underruns
    };

    struct Decision {
        bool push = true;       // push this frame to the audio stream
        int stretch = 0;        // stereo samples more to make of this frame, or about (sound_stretch.h)
        int silence = 0;        // stereo samples of silence to queue before this frame
        bool fade_in = false;   // apply a linear fade-in at the start of this frame
        bool fade_out = false;  // apply a linear fade-out at the end of this frame
        bool fade_tail = false; // emit a mirrored fade-to-zero tail before dropping frames
        double ratio = 1.0;     // playback frequency ratio for the stream
    };

    // One chunk of `count` stereo samples is ready; `queued` stereo samples are still waiting
    // in the stream; `underrun_samples` were requested by the device beyond what was queued since
    // the previous call; `coming` stereo samples are immediately following in a catch-up burst;
    // `silent_frame` is true when the current frame is pure digital silence (all zeros).
    Decision next(int queued, int count, int underrun_samples, bool fast_forward = false, int coming = 0,
                  bool silent_frame = false) {
        queued = std::max(0, queued);
        count = std::max(1, count);
        underrun_samples = std::max(0, underrun_samples);
        coming = std::max(0, coming);

        if (!started_) {
            started_ = true;
            if (silent_frame) awaiting_audio_ = true;
        }

        const bool starved = underrun_samples > 0;
        if (!fast_forward && !starved && !restart_) release_device_margin(count);
        const double base = base_ratio_ * speed_;
        Decision d;
        d.ratio = base;

        if (fast_forward) {
            d.push = queued < target_;
            d.fade_in = d.fade_out = true;
            smoothed_ = -1.0;
            dropped_ = true;
            pushed_ = false;
            restart_ = false;
            return d;
        }

        if (queued > target_ * 3) {
            d.push = false;
            d.fade_tail = !dropped_ && pushed_;
            dropped_ = true;
            pushed_ = false;
            stats_.dropped++;
            d.ratio = base * (1.0 + kMaxAdjust);
            return d;
        }

        d.fade_in = dropped_;
        dropped_ = false;
        const int step = std::max(count, sample_rate_ / 60); // ~16.6 ms pacing step

        if (starved || restart_) {
            const bool on_purpose = restart_;
            const bool silent_gap = !on_purpose && (awaiting_audio_ || silent_samples_ >= target_);
            if (on_purpose) {
                stats_.refills++;
            } else if (!silent_gap) {
                const int grow = std::max(step, underrun_samples) + count;
                device_release_ = 0;
                release_credit_ = 0;
                target_ = std::min(target_ + grow, std::max({max_target_, min_target_, target_}));
                stats_.underruns++;
                stats_.silence_samples += uint64_t(underrun_samples);
            }
            calm_samples_ = 0;
            calm_min_ = 1 << 30;
            restart_ = false;
            // A gap made on purpose (or silence while something loads) is refilled up to the target. After a real
            // hiccup the sound has gone on from itself (sound_stretch.h): silence now would be a second cut.
            if (on_purpose || silent_gap) {
                d.silence = std::max(0, target_ - count - queued);
                d.fade_in = true;
            } else {
                slow_ = kSlowFrames;
                if (underrun_samples > kGoneFrames) {  // it had faded out: a little more silence, for what comes to last
                    d.silence = std::max(0, min_target_ / 2 - count - queued - coming);
                    d.fade_in = true;
                }
            }
            smoothed_ = -1.0;
            integral_ = std::min(integral_, 0.0);
        } else {
            calm_min_ = std::min(calm_min_, queued);
            calm_samples_ += count;
            if (calm_samples_ >= calm_window_samples_) {
                if (target_ > min_target_ && calm_min_ >= step)
                    target_ = std::max(min_target_, target_ - step / 2);
                calm_samples_ = 0;
                calm_min_ = 1 << 30;
            }
        }

        // Too slow for the device, or about to run out: longer sound (sound_stretch.h), up to the target, until
        // a second has passed without needing any. The frames about to be caught up count, but not for more than
        // a quarter of a second: a machine that is always late never catches up.
        const int level = queued + d.silence + count;
        const int soon = slow_for_ < kSlowFrames / 4 ? level + coming : level;
        if (level + coming < target_ * 2 / 5 || level < step * 5 / 4) slow_ = kSlowFrames;
        slow_for_ = slow_ > 0 ? std::min(slow_for_ + count, kSlowFrames) : 0;
        if (slow_ > 0 && !silent_frame) {
            slow_ -= count;
            if (target_ - soon > step / 2) {
                d.stretch = target_ - soon + step / 2; // half a frame over: far enough back to find the same note
                stats_.longer++;
                slow_ = kSlowFrames;
            }
        }
        const double after = double(level + d.stretch);
        const double dt = double(count) / double(sample_rate_);
        const double alpha = std::min(1.0, dt / kSmoothTauSec);
        smoothed_ = smoothed_ < 0.0 ? after : smoothed_ + (after - smoothed_) * alpha;
        const double err = (smoothed_ - target_) / target_;
        if (slow_ <= 0)
            integral_ = std::clamp(integral_ + err * kIntegralPerSec * dt, -kMaxAdjust, kMaxAdjust);
        d.ratio = base * (1.0 + std::clamp(err * kGain + integral_, -kMaxAdjust, kMaxAdjust));
        if (silent_frame) {
            silent_samples_ = std::min(std::max(max_target_, target_), silent_samples_ + count);
        } else {
            silent_samples_ = 0;
            awaiting_audio_ = false;
        }
        pushed_ = !d.fade_out;
        return d;
    }

    // Marks an intentional gap (startup, pause/resume, DSP reset): the next frame refills up to
    // target with a fade-in and does not count as an underrun or raise the target.
    void restart() {
        restart_ = true;
        awaiting_audio_ = true;
        silent_samples_ = 0;
        pushed_ = false;
    }

    void set_speed(double speed) {
        if (speed > 0.0) speed_ = speed;
    }

    // Refit the hardware floor at a device change, without sacrificing the
    // user's initial latency or the adaptive margin learned from underruns.
    // The old hardware margin is drained gradually, not dropped from the queue.
    void set_min_target(int samples) {
        const int next = std::max(configured_min_, samples);
        if (next == min_target_) return;
        if (next < min_target_) {
            const int planned = device_release_ ? device_release_ : target_;
            device_release_ = std::max(next, planned - (min_target_ - next));
        } else {
            device_release_ = 0;
        }
        release_credit_ = 0;
        calm_samples_ = 0;
        calm_min_ = 1 << 30;
        min_target_ = next;
        max_target_ = std::max(min_target_ * 3, sample_rate_ / 5);
        target_ = std::max(target_, min_target_);
        if (device_release_ >= target_) device_release_ = 0;
    }

    // Applies a new user latency setting cleanly.
    void reset_target(int target) {
        configured_min_ = std::max(1, target);
        min_target_ = configured_min_;
        device_release_ = 0;
        release_credit_ = 0;
        max_target_ = std::max(min_target_ * 3, sample_rate_ / 5);
        target_ = min_target_;
        calm_samples_ = 0;
        calm_min_ = 1 << 30;
        smoothed_ = -1.0;
        integral_ = 0.0;
        restart_ = true;
        awaiting_audio_ = true;
        silent_samples_ = 0;
        pushed_ = false;
    }

    int target() const { return target_; }
    int min_target() const { return min_target_; }
    int max_target() const { return max_target_; }
    int sample_rate() const { return sample_rate_; }
    const Stats &stats() const { return stats_; }

    static constexpr double kMaxAdjust = 0.005;      // +-0.5 % (~9 cents)
    static constexpr int kSlowFrames = 32728;    // a second
    static constexpr int kGoneFrames = 6500;     // as long as the sound goes on by itself (sound_stretch.h)
    static constexpr double kGain = 0.005;           // proportional gain
    static constexpr double kSmoothTauSec = 0.85;    // ~0.85 s queue level averaging
    static constexpr double kIntegralPerSec = 6e-4;  // settles steady clock drift smoothly
    static constexpr int kCalmSeconds = 300;         // 5 minutes clean before stepping target down

private:
    int sample_rate_;
    int configured_min_;
    int min_target_;
    int max_target_;
    int target_;
    int device_release_ = 0;     // requested target after releasing obsolete hardware buffering
    double release_credit_ = 0; // fractional samples, independent of callback block size
    void release_device_margin(int count) {
        if (!device_release_) return;
        if (target_ <= device_release_) {
            device_release_ = 0;
            release_credit_ = 0;
            return;
        }
        // The target moves by at most 0.25% of audio time, half of the
        // frequency controller's allowed correction. Real playback catches up
        // naturally even when the new device has much smaller blocks.
        release_credit_ += double(count) * kMaxAdjust * .5;
        const int step = int(release_credit_);
        release_credit_ -= step;
        target_ = std::max(device_release_, target_ - step);
        if (target_ == device_release_) {
            device_release_ = 0;
            release_credit_ = 0;
        }
    }
    int64_t calm_window_samples_;
    int64_t calm_samples_ = 0;
    int calm_min_ = 1 << 30;
    double base_ratio_;
    double speed_ = 1.0;
    double smoothed_ = -1.0;
    double integral_ = 0.0;
    int silent_samples_ = 0;
    bool dropped_ = false;
    bool pushed_ = false;
    bool started_ = false;
    bool awaiting_audio_ = false;
    bool restart_ = false;
    int slow_ = 0;  // samples left before the sound is no longer made longer
    int slow_for_ = 0; // since when it is
    Stats stats_;
};

// Ring buffer of the most recent stereo samples pushed to the stream, so sudden underruns or
// pause/menu transitions can fade out smoothly from the exact waveform instead of clicking.
class AudioHistory {
public:
    static constexpr int kSize = 16384; // ~500 ms at 32728 Hz

    void push(const int16_t *frames, int count) {
        if (!frames || count <= 0) return;
        for (int i = 0; i < count; i++) {
            buf_[pos_ * 2] = frames[i * 2];
            buf_[pos_ * 2 + 1] = frames[i * 2 + 1];
            pos_ = (pos_ + 1) % kSize;
        }
        filled_ = std::min(kSize, filled_ + count);
    }

    // Copies `len` stereo samples starting `back` samples before the newest pushed sample
    // (oldest first; back == len reads the newest `len` samples). Unpushed history reads as 0.
    void copy(int back, int len, int16_t *out) const {
        if (!out || len <= 0) return;
        for (int i = 0; i < len; i++) {
            const int age = back - i; // 1 = newest sample
            if (age < 1 || age > filled_) {
                out[i * 2] = 0;
                out[i * 2 + 1] = 0;
                continue;
            }
            const int at = ((pos_ - age) % kSize + kSize) % kSize;
            out[i * 2] = buf_[at * 2];
            out[i * 2 + 1] = buf_[at * 2 + 1];
        }
    }

    void clear() { filled_ = 0; }
    int filled() const { return filled_; }

private:
    int16_t buf_[kSize * 2] = {};
    int pos_ = 0;
    int filled_ = 0;
};

// Returns true if every sample in `frames` stereo s16 frames is digitally zero.
inline bool is_silent_frames(const int16_t *samples, int frames) {
    if (!samples || frames <= 0) return true;
    const int n = frames * 2;
    for (int i = 0; i < n; i++) {
        if (samples[i] != 0) return false;
    }
    return true;
}

// Generates a smooth fade-to-zero tail when the device runs dry or drops frames, mirroring the
// newest `n` stereo samples so the waveform turns back smoothly to exact zero without a click.
inline void audio_tail(const int16_t *last, int n, int16_t *out, int len) {
    if (!out || len <= 0) return;
    const int denom = std::max(1, len - 1);
    for (int i = 0; i < len; i++) {
        if (!last || n <= 0) {
            out[i * 2] = 0;
            out[i * 2 + 1] = 0;
            continue;
        }
        const int from = n - 1 - (i % n);
        const int gain = (len > 1) ? (len - 1 - i) : 0; // 1.0 at start -> exact 0.0 at end
        out[i * 2] = int16_t(int64_t(last[from * 2]) * gain / denom);
        out[i * 2 + 1] = int16_t(int64_t(last[from * 2 + 1]) * gain / denom);
    }
}

// Linearly ramps the first (fade_in) and/or last (fade_out) `len` stereo samples from/to 0.
inline void audio_fade(int16_t *frames, int count, bool fade_in, bool fade_out, int len = kDefaultFadeSamples) {
    if (!frames || count <= 0 || len <= 0 || (!fade_in && !fade_out)) return;
    const int limit = (fade_in && fade_out) ? count / 2 : count;
    len = std::min(len, limit);
    if (len <= 0) return;
    for (int i = 0; i < len; i++) {
        if (fade_in) {
            frames[i * 2] = int16_t(int64_t(frames[i * 2]) * i / len);
            frames[i * 2 + 1] = int16_t(int64_t(frames[i * 2 + 1]) * i / len);
        }
        if (fade_out) {
            const int j = count - 1 - i;
            frames[j * 2] = int16_t(int64_t(frames[j * 2]) * i / len);
            frames[j * 2 + 1] = int16_t(int64_t(frames[j * 2 + 1]) * i / len);
        }
    }
}

// Builds a smooth 4-5 ms fade-out buffer for pause/menu open from the unplayed queue head (or
// mirrored tail if the queue was already drained). Returns the number of stereo frames written.
inline int prepare_pause_fade(const AudioHistory &history, int queued_samples, int16_t *out,
                              int max_len = kDefaultFadeSamples) {
    if (!out || max_len <= 0) return 0;
    const int queued = std::min(std::max(0, queued_samples), AudioHistory::kSize);
    if (queued > 0 && history.filled() > 0) {
        const int len = std::min(queued, max_len);
        history.copy(queued, len, out);
        audio_fade(out, len, false, true, len);
        return len;
    }
    if (history.filled() > 0) {
        const int n = std::min(history.filled(), kTailSamples);
        const int len = std::min(max_len, kTailSamples);
        int16_t last[kTailSamples * 2];
        history.copy(n, n, last);
        audio_tail(last, n, out, len);
        return len;
    }
    return 0;
}

// Mixes stereo s16 frames to mono (averaged into both L and R). Safe when src == dst.
inline void downmix_mono(const int16_t *src, int16_t *dst, int frames) {
    if (!src || !dst || frames <= 0) return;
    for (int i = 0; i < frames; i++) {
        const int16_t avg = int16_t((int32_t(src[i * 2]) + int32_t(src[i * 2 + 1])) / 2);
        dst[i * 2] = avg;
        dst[i * 2 + 1] = avg;
    }
}

constexpr int kAudioChunkFrames = 512;

// Processes an arbitrary-length stereo s16 block in bounded chunks using a persistent work buffer,
// optionally downmixing to mono and applying linear fade-in / fade-out across the entire block.
// Never truncates blocks larger than `chunk_frames` and avoids repeated heap allocations.
template <typename Emit>
inline void for_each_audio_chunk(const int16_t *samples, int frames, bool mono, bool fade_in, bool fade_out,
                                 std::vector<int16_t> &work_buf, Emit &&emit, int chunk_frames = kAudioChunkFrames,
                                 int fade_len = kDefaultFadeSamples) {
    if (!samples || frames <= 0) return;
    if (chunk_frames <= 0) chunk_frames = kAudioChunkFrames;

    int eff_fade_len = 0;
    if ((fade_in || fade_out) && fade_len > 0) {
        const int limit = (fade_in && fade_out) ? frames / 2 : frames;
        eff_fade_len = std::min(fade_len, limit);
    }

    const int fo_start = frames - eff_fade_len;
    for (int offset = 0; offset < frames;) {
        const int n = std::min(frames - offset, chunk_frames);
        const int16_t *src = samples + size_t(offset) * 2;
        const bool chunk_fi = fade_in && eff_fade_len > 0 && offset < eff_fade_len;
        const bool chunk_fo = fade_out && eff_fade_len > 0 && offset + n > fo_start;

        if (!mono && !chunk_fi && !chunk_fo) {
            emit(src, n);
            offset += n;
            continue;
        }

        const size_t needed = size_t(n) * 2;
        if (work_buf.size() < needed) work_buf.resize(needed);
        int16_t *dst = work_buf.data();
        if (mono) {
            downmix_mono(src, dst, n);
        } else {
            std::memcpy(dst, src, size_t(n) * 4);
        }
        if (chunk_fi) {
            const int end_i = std::min(n, eff_fade_len - offset);
            for (int i = 0; i < end_i; i++) {
                const int g = offset + i;
                dst[i * 2] = int16_t(int64_t(dst[i * 2]) * g / eff_fade_len);
                dst[i * 2 + 1] = int16_t(int64_t(dst[i * 2 + 1]) * g / eff_fade_len);
            }
        }
        if (chunk_fo) {
            const int start_i = std::max(0, fo_start - offset);
            for (int i = start_i; i < n; i++) {
                const int dist = frames - 1 - (offset + i);
                dst[i * 2] = int16_t(int64_t(dst[i * 2]) * dist / eff_fade_len);
                dst[i * 2 + 1] = int16_t(int64_t(dst[i * 2 + 1]) * dist / eff_fade_len);
            }
        }
        emit(dst, n);
        offset += n;
    }
}

} // namespace audio
