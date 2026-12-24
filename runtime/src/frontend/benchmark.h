#pragma once
// Built-in 3D performance benchmark state machine (roadmap 1.8.b).
//
// Sweeps 3D resolution scales (default 1x, 2x, 3x, 4x) over short measurement windows after
// warm-up, computes p50 / p95 / p99 frame times and % within the 33.333 ms (30 FPS) budget,
// recommends the highest smooth scale, and cleanly restores the caller's original scale on
// completion or early cancellation.
//
// Pure C++20 header with zero SDL or ImGui dependencies so runtime/tests/test_benchmark.cpp
// tests it directly in both full and CLOCKWORK_TESTS_ONLY builds.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace frontend {

inline constexpr double kBenchmarkDefaultBudgetMs = 33.333;      // 30 FPS smooth 3DS gameplay budget
inline constexpr double kBenchmarkDefaultP95LimitMs = 30.0;      // 90% of 33.333 ms budget
inline constexpr double kBenchmarkDefaultMeanLimitMs = 26.667;   // 80% of 33.333 ms budget
inline constexpr double kBenchmarkDefaultMaxOverBudgetPct = 5.0; // >= 95% frames within budget
inline constexpr uint32_t kBenchmarkDefaultWarmupFrames = 15;    // ~0.5 s at 30 FPS
inline constexpr uint32_t kBenchmarkDefaultMeasureFrames = 60;   // ~2.0 s per scale at 30 FPS
inline constexpr uint32_t kBenchmarkMaxWarmupFrames = 3600;
inline constexpr uint32_t kBenchmarkMaxMeasureFrames = 36000;
inline constexpr int kBenchmarkMinScale = 1;
inline constexpr int kBenchmarkMaxScale = 8;

namespace detail {

inline std::string bench_format_fixed(double value, int precision) {
    if (!std::isfinite(value)) value = 0.0;
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::fixed << std::setprecision(precision) << value;
    return oss.str();
}

inline bool bench_parse_uint32_strict(const char *text, uint32_t &out) {
    if (!text) return false;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(text);
    while (*p && std::isspace(*p)) ++p;
    if (!*p || !std::isdigit(*p)) return false;
    uint64_t value = 0;
    while (*p && std::isdigit(*p)) {
        value = value * 10 + uint64_t(*p - '0');
        if (value > 0xFFFFFFFFull) return false;
        ++p;
    }
    while (*p && std::isspace(*p)) ++p;
    if (*p != '\0') return false;
    out = uint32_t(value);
    return true;
}

inline std::vector<int> bench_sanitize_scales(const std::vector<int> &raw) {
    std::vector<int> out;
    out.reserve(raw.size());
    for (int s : raw) {
        const int clamped = std::clamp(s, kBenchmarkMinScale, kBenchmarkMaxScale);
        if (std::find(out.begin(), out.end(), clamped) == out.end()) out.push_back(clamped);
    }
    if (out.empty()) out = {1, 2, 3, 4, 6, 8};
    return out;
}

inline double bench_percentile_sorted(const std::vector<double> &sorted, double fraction) {
    if (sorted.empty()) return 0.0;
    if (sorted.size() == 1) return sorted[0];
    const double clamped = std::clamp(fraction, 0.0, 1.0);
    const double pos = clamped * double(sorted.size() - 1);
    const size_t lo = size_t(std::floor(pos));
    const size_t hi = std::min(sorted.size() - 1, lo + 1);
    const double t = pos - double(lo);
    return sorted[lo] + (sorted[hi] - sorted[lo]) * t;
}

inline bool bench_has_parent_traversal(const std::string &path) {
    size_t i = 0;
    const size_t n = path.size();
    while (i < n) {
        while (i < n && (path[i] == '/' || path[i] == '\\')) ++i;
        const size_t start = i;
        while (i < n && path[i] != '/' && path[i] != '\\') ++i;
        if (i - start == 2 && path[start] == '.' && path[start + 1] == '.') return true;
    }
    return false;
}

inline std::filesystem::path bench_utf8_path(const std::string &utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

inline const char *bench_first_env(const char *a, const char *b) {
    if (const char *va = std::getenv(a); va && *va) return va;
    if (const char *vb = std::getenv(b); vb && *vb) return vb;
    return nullptr;
}

} // namespace detail

struct BenchmarkConfig {
    std::vector<int> scales = {1, 2, 3, 4, 6, 8};
    uint32_t warmup_frames = kBenchmarkDefaultWarmupFrames;
    uint32_t measure_frames = kBenchmarkDefaultMeasureFrames;
    double target_budget_ms = kBenchmarkDefaultBudgetMs;
    double p95_limit_ms = kBenchmarkDefaultP95LimitMs;
    double mean_limit_ms = kBenchmarkDefaultMeanLimitMs;
    double max_over_budget_pct = kBenchmarkDefaultMaxOverBudgetPct;
    std::string output_json_path;

    static std::vector<int> parse_scales(const std::string &spec) {
        std::vector<int> parsed;
        size_t i = 0;
        const size_t n = spec.size();
        while (i < n) {
            while (i < n && (spec[i] == ',' || spec[i] == ';' || std::isspace(static_cast<unsigned char>(spec[i])))) {
                ++i;
            }
            const size_t start = i;
            while (i < n && spec[i] != ',' && spec[i] != ';' && !std::isspace(static_cast<unsigned char>(spec[i]))) {
                ++i;
            }
            if (i == start) continue;
            const std::string token = spec.substr(start, i - start);
            char *end = nullptr;
            const long val = std::strtol(token.c_str(), &end, 10);
            if (end && end != token.c_str() && *end == '\0') {
                const int clamped = std::clamp(int(val), kBenchmarkMinScale, kBenchmarkMaxScale);
                if (std::find(parsed.begin(), parsed.end(), clamped) == parsed.end()) parsed.push_back(clamped);
            }
        }
        if (parsed.empty()) return {1, 2, 3, 4, 6, 8};
        return parsed;
    }

    static BenchmarkConfig from_strings(const char *scales_spec, const char *warmup_spec, const char *frames_spec,
                                        const char *out_path) {
        BenchmarkConfig cfg;
        if (scales_spec && *scales_spec) cfg.scales = parse_scales(scales_spec);
        uint32_t value = 0;
        if (detail::bench_parse_uint32_strict(warmup_spec, value)) {
            cfg.warmup_frames = std::min(value, kBenchmarkMaxWarmupFrames);
        }
        if (detail::bench_parse_uint32_strict(frames_spec, value) && value >= 1) {
            cfg.measure_frames = std::clamp(value, 1u, kBenchmarkMaxMeasureFrames);
        }
        if (out_path && *out_path) cfg.output_json_path = out_path;
        return cfg;
    }

    static BenchmarkConfig from_env() {
        return from_strings(detail::bench_first_env("YW2_BENCHMARK_SCALES", "NTR_BENCHMARK_SCALES"),
                            detail::bench_first_env("YW2_BENCHMARK_WARMUP", "NTR_BENCHMARK_WARMUP"),
                            detail::bench_first_env("YW2_BENCHMARK_FRAMES", "NTR_BENCHMARK_FRAMES"),
                            detail::bench_first_env("YW2_BENCHMARK_OUT", "NTR_BENCHMARK_OUT"));
    }
};

struct BenchmarkScaleStats {
    int scale = 1;
    uint32_t samples = 0;
    uint32_t observed_3d_frames = 0;
    uint32_t within_budget_frames = 0;
    uint32_t over_budget_frames = 0;
    double mean_ms = 0.0;
    double p50_ms = 0.0;
    double p95_ms = 0.0;
    double p99_ms = 0.0;
    double max_ms = 0.0;
    double mean_3d_ms = 0.0;
    double within_budget_pct = 100.0;
    double over_budget_pct = 0.0;
    bool sustainable = false;
};

inline std::string benchmark_json_escape(const std::string &text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[7];
                std::snprintf(buf, sizeof buf, "\\u%04x", unsigned(c));
                out += buf;
            } else {
                out.push_back(ch);
            }
            break;
        }
    }
    return out;
}

struct BenchmarkReport {
    bool completed = false;
    bool cancelled = false;
    int recommended_scale = 1;
    uint32_t observed_3d_frames = 0;
    double target_budget_ms = kBenchmarkDefaultBudgetMs;
    double p95_limit_ms = kBenchmarkDefaultP95LimitMs;
    double mean_limit_ms = kBenchmarkDefaultMeanLimitMs;
    double max_over_budget_pct = kBenchmarkDefaultMaxOverBudgetPct;
    std::string renderer;
    std::string scene;
    std::vector<BenchmarkScaleStats> scales;

    const BenchmarkScaleStats *find_scale(int scale) const {
        for (const BenchmarkScaleStats &s : scales) {
            if (s.scale == scale) return &s;
        }
        return nullptr;
    }

    // Clean [bench] log lines with zero RecompLauncher troubleshoot trigger words.
    std::string format_log_summary() const {
        std::ostringstream oss;
        oss.imbue(std::locale::classic());

        if (cancelled) {
            oss << "[bench] performance benchmark stopped early (" << scales.size()
                << " phases finished); original 3D resolution restored\n";
        } else if (!completed) {
            oss << "[bench] performance benchmark idle (0 phases recorded)\n";
            return oss.str();
        } else {
            oss << "[bench] performance benchmark complete (" << scales.size()
                << " scales, budget " << detail::bench_format_fixed(target_budget_ms, 3)
                << " ms, recommended 3D resolution: x" << recommended_scale << ")\n";
        }

        bool any_phase_without_3d = false;
        for (const BenchmarkScaleStats &s : scales) {
            if (s.observed_3d_frames == 0) any_phase_without_3d = true;
            oss << "[bench]   x" << s.scale
                << ": mean " << detail::bench_format_fixed(s.mean_ms, 2) << " ms"
                << ", p50 " << detail::bench_format_fixed(s.p50_ms, 2) << " ms"
                << ", p95 " << detail::bench_format_fixed(s.p95_ms, 2) << " ms"
                << ", p99 " << detail::bench_format_fixed(s.p99_ms, 2) << " ms"
                << ", max " << detail::bench_format_fixed(s.max_ms, 2) << " ms"
                << ", 3D " << detail::bench_format_fixed(s.mean_3d_ms, 2) << " ms"
                << ", within budget " << detail::bench_format_fixed(s.within_budget_pct, 1) << "%"
                << " (" << s.samples << " frames, " << s.observed_3d_frames << " with 3D)"
                << " -> " << (s.sustainable ? "sustainable" : "over budget") << "\n";
        }

        if (completed) {
            if (observed_3d_frames == 0) {
                oss << "[bench] note: 0 3D frames observed; recommendation stays conservative at x"
                    << recommended_scale << " (run during a 3D scene for full accuracy)\n";
            } else if (any_phase_without_3d) {
                oss << "[bench] note: some phases observed 0 3D frames and stayed capped at x2\n";
            }
        }
        return oss.str();
    }

    std::string format_json() const {
        std::ostringstream oss;
        oss.imbue(std::locale::classic());
        oss << "{\n";
        oss << "  \"completed\": " << (completed ? "true" : "false") << ",\n";
        oss << "  \"cancelled\": " << (cancelled ? "true" : "false") << ",\n";
        oss << "  \"recommended_scale\": " << recommended_scale << ",\n";
        oss << "  \"observed_3d_frames\": " << observed_3d_frames << ",\n";
        oss << "  \"target_budget_ms\": " << detail::bench_format_fixed(target_budget_ms, 3) << ",\n";
        oss << "  \"p95_limit_ms\": " << detail::bench_format_fixed(p95_limit_ms, 3) << ",\n";
        oss << "  \"mean_limit_ms\": " << detail::bench_format_fixed(mean_limit_ms, 3) << ",\n";
        oss << "  \"max_over_budget_pct\": " << detail::bench_format_fixed(max_over_budget_pct, 2) << ",\n";
        oss << "  \"renderer\": \"" << benchmark_json_escape(renderer) << "\",\n";
        oss << "  \"scene\": \"" << benchmark_json_escape(scene) << "\",\n";
        oss << "  \"scales\": [";
        if (!scales.empty()) oss << "\n";
        for (size_t i = 0; i < scales.size(); ++i) {
            const BenchmarkScaleStats &s = scales[i];
            oss << "    {\n";
            oss << "      \"scale\": " << s.scale << ",\n";
            oss << "      \"samples\": " << s.samples << ",\n";
            oss << "      \"observed_3d_frames\": " << s.observed_3d_frames << ",\n";
            oss << "      \"within_budget_frames\": " << s.within_budget_frames << ",\n";
            oss << "      \"over_budget_frames\": " << s.over_budget_frames << ",\n";
            oss << "      \"mean_ms\": " << detail::bench_format_fixed(s.mean_ms, 3) << ",\n";
            oss << "      \"p50_ms\": " << detail::bench_format_fixed(s.p50_ms, 3) << ",\n";
            oss << "      \"p95_ms\": " << detail::bench_format_fixed(s.p95_ms, 3) << ",\n";
            oss << "      \"p99_ms\": " << detail::bench_format_fixed(s.p99_ms, 3) << ",\n";
            oss << "      \"max_ms\": " << detail::bench_format_fixed(s.max_ms, 3) << ",\n";
            oss << "      \"mean_3d_ms\": " << detail::bench_format_fixed(s.mean_3d_ms, 3) << ",\n";
            oss << "      \"within_budget_pct\": " << detail::bench_format_fixed(s.within_budget_pct, 2) << ",\n";
            oss << "      \"over_budget_pct\": " << detail::bench_format_fixed(s.over_budget_pct, 2) << ",\n";
            oss << "      \"sustainable\": " << (s.sustainable ? "true" : "false") << "\n";
            oss << "    }" << (i + 1 < scales.size() ? "," : "") << "\n";
        }
        oss << (scales.empty() ? "]\n" : "  ]\n");
        oss << "}\n";
        return oss.str();
    }
};

inline bool is_safe_benchmark_output_path(const std::string &path) {
    if (path.empty()) return false;
    for (char ch : path) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) return false;
    }
    if (path.back() == '/' || path.back() == '\\') return false;
    if (detail::bench_has_parent_traversal(path)) return false;

    const std::filesystem::path p = detail::bench_utf8_path(path);
    if (!p.has_filename()) return false;
    for (const auto &part : p) {
        if (part == "..") return false;
    }

    std::error_code ec;
    const std::filesystem::file_status st = std::filesystem::symlink_status(p, ec);
    if (!ec) {
        if (std::filesystem::is_symlink(st) || std::filesystem::is_directory(st)) return false;
    }
    return true;
}

inline bool write_benchmark_report_json(const std::string &path, const BenchmarkReport &report) {
    if (!is_safe_benchmark_output_path(path)) return false;
    const std::filesystem::path p = detail::bench_utf8_path(path);
    std::error_code ec;
    if (p.has_parent_path() && !p.parent_path().empty()) {
        std::filesystem::create_directories(p.parent_path(), ec);
        if (ec) return false;
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    const std::string json = report.format_json();
    out.write(json.data(), std::streamsize(json.size()));
    out.flush();
    return out.good();
}

inline bool benchmark_env_truthy(const char *env_value) {
    if (!env_value || !*env_value) return false;
    std::string lower(env_value);
    for (char &ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return !(lower == "0" || lower == "false" || lower == "off" || lower == "no");
}

inline bool benchmark_flag_enabled(const char *env_value, const std::vector<std::string> &args) {
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--benchmark") return true;
    }
    return benchmark_env_truthy(env_value);
}

enum class BenchmarkState {
    Idle,
    Running,
    Completed,
    Cancelled,
};

struct BenchmarkStep {
    bool scale_changed = false;
    int next_scale = 0;
    bool phase_finished = false;
    bool completed = false;
    BenchmarkScaleStats finished_phase;
};

class BenchmarkRunner {
public:
    int start(const BenchmarkConfig &config, int original_scale, bool original_was_auto = false) {
        config_ = config;
        config_.scales = detail::bench_sanitize_scales(config.scales);
        config_.warmup_frames = std::min(config.warmup_frames, kBenchmarkMaxWarmupFrames);
        config_.measure_frames = std::clamp(config.measure_frames, 1u, kBenchmarkMaxMeasureFrames);
        if (!std::isfinite(config_.target_budget_ms) || config_.target_budget_ms <= 0.0) {
            config_.target_budget_ms = kBenchmarkDefaultBudgetMs;
        }
        if (!std::isfinite(config_.p95_limit_ms) || config_.p95_limit_ms <= 0.0) {
            config_.p95_limit_ms = kBenchmarkDefaultP95LimitMs;
        }
        if (!std::isfinite(config_.mean_limit_ms) || config_.mean_limit_ms <= 0.0) {
            config_.mean_limit_ms = kBenchmarkDefaultMeanLimitMs;
        }
        if (!std::isfinite(config_.max_over_budget_pct) || config_.max_over_budget_pct < 0.0) {
            config_.max_over_budget_pct = kBenchmarkDefaultMaxOverBudgetPct;
        }

        original_scale_ = std::clamp(original_scale, kBenchmarkMinScale, kBenchmarkMaxScale);
        original_was_auto_ = original_was_auto;
        phase_index_ = 0;
        phase_frame_ = 0;
        samples_ms_.clear();
        samples_ms_.reserve(config_.measure_frames);
        sum_total_ms_ = 0.0;
        sum_3d_ms_ = 0.0;
        phase_3d_frames_ = 0;
        phase_over_budget_ = 0;

        report_ = BenchmarkReport{};
        report_.target_budget_ms = config_.target_budget_ms;
        report_.p95_limit_ms = config_.p95_limit_ms;
        report_.mean_limit_ms = config_.mean_limit_ms;
        report_.max_over_budget_pct = config_.max_over_budget_pct;
        report_.scales.reserve(config_.scales.size());

        state_ = BenchmarkState::Running;
        return config_.scales[0];
    }

    BenchmarkStep record_frame(double total_ms, double render_3d_ms, bool drew_3d, int active_scale = 0) {
        BenchmarkStep step;
        if (state_ != BenchmarkState::Running || phase_index_ >= config_.scales.size()) return step;
        const int expected_scale = config_.scales[phase_index_];
        if (active_scale > 0 && active_scale != expected_scale) return step;

        if (!std::isfinite(total_ms) || total_ms < 0.0) total_ms = 0.0;
        if (!std::isfinite(render_3d_ms) || render_3d_ms < 0.0) render_3d_ms = 0.0;
        if (render_3d_ms > total_ms) render_3d_ms = total_ms;

        if (phase_frame_ < config_.warmup_frames) {
            phase_frame_++;
            return step;
        }
        phase_frame_++;

        samples_ms_.push_back(total_ms);
        sum_total_ms_ += total_ms;
        sum_3d_ms_ += render_3d_ms;
        if (drew_3d) phase_3d_frames_++;
        if (total_ms > config_.target_budget_ms) phase_over_budget_++;

        if (samples_ms_.size() < config_.measure_frames) return step;

        step.finished_phase = finalize_phase();
        step.phase_finished = true;
        report_.scales.push_back(step.finished_phase);
        report_.observed_3d_frames += step.finished_phase.observed_3d_frames;

        phase_index_++;
        phase_frame_ = 0;
        samples_ms_.clear();
        sum_total_ms_ = 0.0;
        sum_3d_ms_ = 0.0;
        phase_3d_frames_ = 0;
        phase_over_budget_ = 0;

        if (phase_index_ < config_.scales.size()) {
            step.scale_changed = true;
            step.next_scale = config_.scales[phase_index_];
        } else {
            report_.recommended_scale = choose_recommendation();
            report_.completed = true;
            report_.cancelled = false;
            state_ = BenchmarkState::Completed;
            step.completed = true;
            step.scale_changed = true;
            step.next_scale = original_scale_;
        }
        return step;
    }

    int cancel() {
        if (state_ != BenchmarkState::Running) return original_scale_;
        state_ = BenchmarkState::Cancelled;
        report_.completed = false;
        report_.cancelled = true;
        phase_frame_ = 0;
        samples_ms_.clear();
        sum_total_ms_ = 0.0;
        sum_3d_ms_ = 0.0;
        phase_3d_frames_ = 0;
        phase_over_budget_ = 0;
        return original_scale_;
    }

    void reset() {
        state_ = BenchmarkState::Idle;
        phase_index_ = 0;
        phase_frame_ = 0;
        samples_ms_.clear();
        sum_total_ms_ = 0.0;
        sum_3d_ms_ = 0.0;
        phase_3d_frames_ = 0;
        phase_over_budget_ = 0;
        report_ = BenchmarkReport{};
    }

    void set_metadata(const std::string &renderer, const std::string &scene) {
        report_.renderer = renderer;
        report_.scene = scene;
    }

    BenchmarkState state() const { return state_; }
    bool running() const { return state_ == BenchmarkState::Running; }
    bool completed() const { return state_ == BenchmarkState::Completed; }
    bool cancelled() const { return state_ == BenchmarkState::Cancelled; }

    int current_scale() const {
        if (state_ != BenchmarkState::Running || phase_index_ >= config_.scales.size()) return 0;
        return config_.scales[phase_index_];
    }
    int original_scale() const { return original_scale_; }
    bool original_was_auto() const { return original_was_auto_; }
    bool in_warmup() const { return state_ == BenchmarkState::Running && phase_frame_ < config_.warmup_frames; }
    size_t current_phase_index() const { return phase_index_; }
    size_t total_phases() const { return config_.scales.size(); }

    uint32_t completed_frames() const {
        const uint32_t per_phase = config_.warmup_frames + config_.measure_frames;
        if (state_ == BenchmarkState::Completed) return total_frames();
        if (state_ != BenchmarkState::Running) return uint32_t(report_.scales.size()) * per_phase;
        return uint32_t(phase_index_) * per_phase + phase_frame_;
    }

    uint32_t total_frames() const {
        return uint32_t(config_.scales.size()) * (config_.warmup_frames + config_.measure_frames);
    }

    double progress() const {
        const uint32_t total = total_frames();
        if (total == 0) return 0.0;
        return std::clamp(double(completed_frames()) / double(total), 0.0, 1.0);
    }

    const BenchmarkConfig &config() const { return config_; }
    const BenchmarkReport &report() const { return report_; }

private:
    BenchmarkScaleStats finalize_phase() {
        BenchmarkScaleStats stats;
        stats.scale = config_.scales[phase_index_];
        stats.samples = uint32_t(samples_ms_.size());
        stats.observed_3d_frames = phase_3d_frames_;
        stats.over_budget_frames = phase_over_budget_;
        stats.within_budget_frames = stats.samples >= phase_over_budget_ ? (stats.samples - phase_over_budget_) : 0u;
        if (stats.samples == 0) return stats;

        std::sort(samples_ms_.begin(), samples_ms_.end());
        stats.mean_ms = sum_total_ms_ / double(stats.samples);
        stats.mean_3d_ms = sum_3d_ms_ / double(stats.samples);
        stats.p50_ms = detail::bench_percentile_sorted(samples_ms_, 0.50);
        stats.p95_ms = detail::bench_percentile_sorted(samples_ms_, 0.95);
        stats.p99_ms = detail::bench_percentile_sorted(samples_ms_, 0.99);
        stats.max_ms = samples_ms_.back();
        stats.over_budget_pct = 100.0 * double(phase_over_budget_) / double(stats.samples);
        stats.within_budget_pct = 100.0 - stats.over_budget_pct;
        stats.sustainable = (stats.p95_ms <= config_.p95_limit_ms) && (stats.mean_ms <= config_.mean_limit_ms) &&
                            (stats.over_budget_pct <= config_.max_over_budget_pct);
        return stats;
    }

    int choose_recommendation() const {
        int best = kBenchmarkMinScale;
        for (const BenchmarkScaleStats &s : report_.scales) {
            if (!s.sustainable) continue;
            const int candidate = (s.observed_3d_frames > 0) ? s.scale : std::min(s.scale, 2);
            if (candidate > best) best = candidate;
        }
        return best;
    }

    BenchmarkState state_ = BenchmarkState::Idle;
    BenchmarkConfig config_;
    BenchmarkReport report_;
    int original_scale_ = 2;
    bool original_was_auto_ = false;
    size_t phase_index_ = 0;
    uint32_t phase_frame_ = 0;
    std::vector<double> samples_ms_;
    double sum_total_ms_ = 0.0;
    double sum_3d_ms_ = 0.0;
    uint32_t phase_3d_frames_ = 0;
    uint32_t phase_over_budget_ = 0;
};

} // namespace frontend
