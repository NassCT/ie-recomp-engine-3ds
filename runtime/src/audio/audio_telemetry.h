#pragma once

// Optional diagnostic window, separate from AudioPacer. It observes SDL's
// queued source samples and timings of producer submissions, not samples
// played at the hardware, end-to-end latency, or audible silence.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace audio::telemetry {

// The launcher's diagnostic flag and the existing 3DS audio-only flag both work.
inline bool enabled_flags(const char* launcher, const char* legacy) {
    const auto on = [](const char* value) { return value && *value && !(value[0] == '0' && value[1] == '\0'); };
    return on(launcher) || on(legacy);
}

struct Counters {
    uint64_t underruns = 0;
    uint64_t shortfall_samples = 0;
    uint64_t refills = 0;
    uint64_t dropped = 0;
};

struct Summary {
    double sample_rate = 1.0;
    double wall_ms = 0.0;
    uint64_t observations = 0, intervals = 0;
    int queue_min = 0, queue_max = 0;
    double queue_sum = 0.0;
    double gap_sum_ms = 0.0, gap_max_ms = 0.0;
    double deviation_sum_ms = 0.0, deviation_max_ms = 0.0;
    Counters delta;
    bool counter_reset = false;
};

class Window {
public:
    explicit Window(double source_rate) : rate_(std::max(1.0, source_rate)) {}

    void begin(uint64_t now_ns, Counters total = {}) {
        report_ns_ = now_ns;
        previous_ = total;
        started_ = true;
        window_ = {};
        break_interval();
    }

    // No inter-submission interval crosses an intentional pause, cold start,
    // fast-forward, invalid queue query or audio-device change. This does not
    // erase observations or counter deltas already made in the current window.
    void break_interval() { have_previous_ = false; }

    void observe(uint64_t now_ns, int queued_samples, int produced_samples, bool continuous = true) {
        if (!continuous || queued_samples < 0 || produced_samples <= 0) {
            break_interval();
            return;
        }
        if (!started_) begin(now_ns);
        if (!window_.observations) window_.queue_min = window_.queue_max = queued_samples;
        else {
            window_.queue_min = std::min(window_.queue_min, queued_samples);
            window_.queue_max = std::max(window_.queue_max, queued_samples);
        }
        ++window_.observations;
        window_.queue_sum += queued_samples;
        if (have_previous_ && now_ns >= previous_ns_) {
            const double gap_ms = double(now_ns - previous_ns_) / 1e6;
            const double nominal_ms = double(previous_samples_) * 1e3 / rate_;
            const double deviation_ms = std::abs(gap_ms - nominal_ms);
            ++window_.intervals;
            window_.gap_sum_ms += gap_ms;
            window_.gap_max_ms = std::max(window_.gap_max_ms, gap_ms);
            window_.deviation_sum_ms += deviation_ms;
            window_.deviation_max_ms = std::max(window_.deviation_max_ms, deviation_ms);
        }
        previous_ns_ = now_ns;
        previous_samples_ = produced_samples;
        have_previous_ = true;
    }

    // Report and drain this window. A normal interval straddling a report
    // belongs to the new window when its following submission is observed.
    Summary take(uint64_t now_ns, Counters total) {
        if (!started_) begin(now_ns, total);
        Summary result = window_;
        result.sample_rate = rate_;
        result.wall_ms = double(now_ns >= report_ns_ ? now_ns - report_ns_ : 0) / 1e6;
        auto delta = [&](uint64_t current, uint64_t previous) {
            if (current < previous) { result.counter_reset = true; return current; }
            return current - previous;
        };
        result.delta = {delta(total.underruns, previous_.underruns), delta(total.shortfall_samples, previous_.shortfall_samples),
                        delta(total.refills, previous_.refills), delta(total.dropped, previous_.dropped)};
        report_ns_ = now_ns;
        previous_ = total;
        window_ = {};
        return result;
    }

private:
    double rate_;
    bool started_ = false, have_previous_ = false;
    uint64_t report_ns_ = 0, previous_ns_ = 0;
    int previous_samples_ = 0;
    Counters previous_;
    Summary window_;
};

// A stable, labelled extra log line: preserve the old parser-facing lines.
// A queue with no observations is explicitly unknown, unlike an observed 0.
inline std::array<char, 512> format(const Summary& s, int target_samples) {
    std::array<char, 96> queue{};
    std::array<char, 144> cadence{};
    const double ms = 1e3 / s.sample_rate;
    if (s.observations) std::snprintf(queue.data(), queue.size(), "source_queue_ms=%.2f/%.2f/%.2f(min/mean/max)",
                                      s.queue_min * ms, s.queue_sum / double(s.observations) * ms, s.queue_max * ms);
    else std::snprintf(queue.data(), queue.size(), "source_queue_ms=n/a");
    if (s.intervals) std::snprintf(cadence.data(), cadence.size(), "submit_gap_ms=%.2f/%.2f(mean/max) nominal_deviation_ms=%.2f/%.2f(mean/max)",
                                    s.gap_sum_ms / double(s.intervals), s.gap_max_ms,
                                    s.deviation_sum_ms / double(s.intervals), s.deviation_max_ms);
    else std::snprintf(cadence.data(), cadence.size(), "submit_gap_ms=n/a nominal_deviation_ms=n/a");
    std::array<char, 512> out{};
    std::snprintf(out.data(), out.size(), "wall_ms=%.1f queue_obs=%llu %s target_end_ms=%.2f intervals=%llu %s "
                  "underruns_delta=%llu shortfall_ms=%.2f refills_delta=%llu drops_delta=%llu counter_reset=%d",
                  s.wall_ms, (unsigned long long)s.observations, queue.data(), std::max(0,target_samples)*ms,
                  (unsigned long long)s.intervals, cadence.data(), (unsigned long long)s.delta.underruns,
                  double(s.delta.shortfall_samples)*ms, (unsigned long long)s.delta.refills,
                  (unsigned long long)s.delta.dropped, s.counter_reset ? 1 : 0);
    return out;
}

} // namespace audio::telemetry
