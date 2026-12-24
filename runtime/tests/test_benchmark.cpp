// Standalone Release-active unit tests for the 3DS 3D Performance Benchmark (roadmap 1.8.b).

#include "frontend/benchmark.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using namespace frontend;

static bool approx(double a, double b, double eps = 1e-3) { return std::fabs(a - b) <= eps; }

static bool has_trigger_word(const std::string &text) {
    std::string low;
    low.reserve(text.size());
    for (unsigned char c : text) low.push_back(char(std::tolower(c)));
    const char *const kWords[] = {"missing", "not found", "error", "failed"};
    for (const char *w : kWords) {
        size_t pos = low.find(w);
        while (pos != std::string::npos) {
            const bool left_ok = (pos == 0 || !std::isalnum(static_cast<unsigned char>(low[pos - 1])));
            const size_t end = pos + std::char_traits<char>::length(w);
            const bool right_ok = (end >= low.size() || !std::isalnum(static_cast<unsigned char>(low[end])));
            if (left_ok && right_ok) return true;
            pos = low.find(w, pos + 1);
        }
    }
    return false;
}

static void test_percentiles_and_within_budget_math() {
    BenchmarkConfig cfg;
    cfg.scales = {2};
    cfg.warmup_frames = 3;
    cfg.measure_frames = 20;
    cfg.target_budget_ms = 33.333;
    cfg.p95_limit_ms = 30.0;
    cfg.mean_limit_ms = 26.667;
    cfg.max_over_budget_pct = 5.0;

    BenchmarkRunner r;
    CHECK(r.state() == BenchmarkState::Idle);
    CHECK(r.start(cfg, 3, false) == 2);
    CHECK(r.running() && r.in_warmup() && r.current_scale() == 2);

    // Stale scale frames ignored
    BenchmarkStep stale = r.record_frame(100.0, 90.0, true, 3);
    CHECK(!stale.phase_finished && r.completed_frames() == 0);

    // 3 huge warmup frames excluded from stats
    for (int i = 0; i < 3; ++i) {
        BenchmarkStep s = r.record_frame(999.0, 900.0, true, 2);
        CHECK(!s.phase_finished);
    }
    CHECK(!r.in_warmup());

    // Feed 20 frames: 1..19 are 10..28 ms (step +1 ms), frame 20 is 40 ms (1 over 33.333 ms = 5.0% over, 95.0% within)
    BenchmarkStep last;
    for (int i = 0; i < 20; ++i) {
        const double ms = (i < 19) ? (10.0 + double(i)) : 40.0;
        last = r.record_frame(ms, ms * 0.5, true, 2);
    }
    CHECK(last.phase_finished && last.completed && last.scale_changed && last.next_scale == 3);
    CHECK(r.completed());

    const BenchmarkScaleStats *st = r.report().find_scale(2);
    CHECK(st != nullptr);
    CHECK(st->samples == 20 && st->observed_3d_frames == 20);
    CHECK(st->within_budget_frames == 19 && st->over_budget_frames == 1);
    CHECK(approx(st->within_budget_pct, 95.0, 1e-2));
    CHECK(approx(st->over_budget_pct, 5.0, 1e-2));
    // Sorted values: [10, 11, ..., 28, 40] -> index 9..10 => p50 = 19.5
    CHECK(approx(st->p50_ms, 19.5, 1e-3));
    // pos = 0.95 * 19 = 18.05 -> 28 + 0.05 * (40 - 28) = 28.6
    CHECK(approx(st->p95_ms, 28.6, 1e-3));
    // pos = 0.99 * 19 = 18.81 -> 28 + 0.81 * (40 - 28) = 37.72
    CHECK(approx(st->p99_ms, 37.72, 1e-3));
    CHECK(approx(st->max_ms, 40.0, 1e-3));
    CHECK(st->sustainable);
    CHECK(r.report().recommended_scale == 2);
}

static void test_scale_sweep_recommendation_and_no_3d_cap() {
    // Case 1: 1x and 2x smooth (<= 33.3 ms), 3x and 4x over budget -> recommends 2x
    {
        BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 2;
        cfg.measure_frames = 10;
        BenchmarkRunner r;
        CHECK(r.start(cfg, 2, true) == 1);
        const double per_scale_ms[4] = {10.0, 22.0, 35.0, 50.0};
        for (int p = 0; p < 4; ++p) {
            for (int f = 0; f < 12; ++f) {
                BenchmarkStep step = r.record_frame(per_scale_ms[p], per_scale_ms[p] * 0.6, true, p + 1);
                if (f == 11) {
                    CHECK(step.phase_finished && step.scale_changed);
                    if (p < 3) CHECK(!step.completed && step.next_scale == p + 2);
                    else CHECK(step.completed && step.next_scale == 2);
                }
            }
        }
        CHECK(r.completed());
        CHECK(r.original_was_auto());
        CHECK(r.report().recommended_scale == 2);
        CHECK(r.report().scales.size() == 4);
        CHECK(r.report().find_scale(1)->sustainable);
        CHECK(r.report().find_scale(2)->sustainable);
        CHECK(!r.report().find_scale(3)->sustainable);
        CHECK(!r.report().find_scale(4)->sustainable);
    }

    // Case 2: All 4 scales smooth with real 3D -> recommends 4x
    {
        BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 1;
        cfg.measure_frames = 8;
        BenchmarkRunner r;
        r.start(cfg, 1, false);
        for (int p = 0; p < 4; ++p) {
            for (int f = 0; f < 9; ++f) r.record_frame(8.0 + p * 3.0, 5.0 + p * 2.0, true, p + 1);
        }
        CHECK(r.completed() && r.report().recommended_scale == 4);
    }

    // Case 3: All 4 scales fast but 0 3D frames observed -> stays conservative at 2x
    {
        BenchmarkConfig cfg;
        cfg.scales = {1, 2, 3, 4};
        cfg.warmup_frames = 1;
        cfg.measure_frames = 8;
        BenchmarkRunner r;
        r.start(cfg, 1, false);
        for (int p = 0; p < 4; ++p) {
            for (int f = 0; f < 9; ++f) r.record_frame(4.0, 0.0, false, p + 1);
        }
        CHECK(r.completed() && r.report().observed_3d_frames == 0 && r.report().recommended_scale == 2);
    }

    // Case 4: Even 1x over budget -> falls back safely to 1x
    {
        BenchmarkConfig cfg;
        cfg.scales = {1, 2};
        cfg.warmup_frames = 0;
        cfg.measure_frames = 5;
        BenchmarkRunner r;
        r.start(cfg, 3, false);
        for (int p = 0; p < 2; ++p) {
            for (int f = 0; f < 5; ++f) r.record_frame(45.0, 30.0, true, p + 1);
        }
        CHECK(r.completed() && r.report().recommended_scale == 1);
    }
}

static void test_cancellation_restore_and_reset() {
    BenchmarkConfig cfg;
    cfg.scales = {1, 2, 3, 4};
    cfg.warmup_frames = 2;
    cfg.measure_frames = 10;

    BenchmarkRunner r;
    CHECK(r.start(cfg, 3, true) == 1);
    for (int f = 0; f < 12; ++f) r.record_frame(12.0, 6.0, true, 1); // finish phase 1
    CHECK(r.current_scale() == 2);
    r.record_frame(15.0, 8.0, true, 2); // mid-phase 2
    CHECK(r.progress() > 0.2 && r.progress() < 0.5);

    const int restored = r.cancel();
    CHECK(restored == 3);
    CHECK(r.cancelled() && !r.running() && !r.completed());
    CHECK(r.original_was_auto());
    CHECK(r.report().cancelled && !r.report().completed);
    CHECK(r.report().scales.size() == 1);

    // Extra frames after cancellation are ignored
    BenchmarkStep after = r.record_frame(10.0, 5.0, true, 2);
    CHECK(!after.phase_finished && !after.completed);

    const std::string cancel_log = r.report().format_log_summary();
    CHECK(!has_trigger_word(cancel_log));

    r.reset();
    CHECK(r.state() == BenchmarkState::Idle);
    CHECK(r.report().scales.empty());
}

static void test_config_parsing_json_and_log_hygiene() {
    const auto parsed = BenchmarkConfig::parse_scales("1, 2, 99, 2, 3, 0, bad");
    CHECK(parsed.size() == 4);
    CHECK(parsed[0] == 1 && parsed[1] == 2 && parsed[2] == 8 && parsed[3] == 3);

    const auto fallback = BenchmarkConfig::parse_scales("   ");
    CHECK(fallback.size() == 6 && fallback[0] == 1 && fallback[5] == 8);

    const BenchmarkConfig cfg = BenchmarkConfig::from_strings("1,2", "5", "20", "/tmp/bench.json");
    CHECK(cfg.scales.size() == 2 && cfg.warmup_frames == 5 && cfg.measure_frames == 20);
    CHECK(cfg.output_json_path == "/tmp/bench.json");

    CHECK(benchmark_flag_enabled("1", {"clockwork"}));
    CHECK(!benchmark_flag_enabled("0", {"clockwork"}));
    CHECK(!benchmark_flag_enabled("false", {"clockwork"}));
    CHECK(benchmark_flag_enabled(nullptr, {"clockwork", "--benchmark"}));
    CHECK(!benchmark_flag_enabled(nullptr, {"clockwork", "--play"}));

    // Safe output path checks
    CHECK(!is_safe_benchmark_output_path(""));
    CHECK(!is_safe_benchmark_output_path("../escape.json"));
    CHECK(!is_safe_benchmark_output_path("/tmp/sub/../escape.json"));
    CHECK(!is_safe_benchmark_output_path("/tmp/dir/"));
    CHECK(!is_safe_benchmark_output_path(std::string("/tmp/bad\n.json")));

    // Write real JSON report and verify clean log summary across states
    BenchmarkRunner r;
    CHECK(!has_trigger_word(r.report().format_log_summary()));
    BenchmarkConfig run_cfg;
    run_cfg.scales = {1, 2};
    run_cfg.warmup_frames = 1;
    run_cfg.measure_frames = 4;
    r.start(run_cfg, 2, false);
    r.set_metadata("SDL_GPU (test \"gpu\")", "Story mode");
    for (int f = 0; f < 5; ++f) r.record_frame(14.0, 9.0, true, 1);
    for (int f = 0; f < 5; ++f) r.record_frame(20.0, 14.0, true, 2);
    CHECK(r.completed());
    const std::string log = r.report().format_log_summary();
    CHECK(!has_trigger_word(log));
    CHECK(log.find("within budget") != std::string::npos);
    CHECK(log.find("recommended 3D resolution: x2") != std::string::npos);

    const std::filesystem::path tmp_json = std::filesystem::temp_directory_path() / "ie3_test_benchmark_report.json";
    std::error_code ec;
    std::filesystem::remove(tmp_json, ec);
    CHECK(write_benchmark_report_json(tmp_json.string(), r.report()));
    std::ifstream in(tmp_json, std::ios::binary);
    CHECK(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string json = ss.str();
    CHECK(json.find("\"completed\": true") != std::string::npos);
    CHECK(json.find("\"recommended_scale\": 2") != std::string::npos);
    CHECK(json.find("\"within_budget_pct\": 100.00") != std::string::npos);
    CHECK(json.find("\\\"gpu\\\"") != std::string::npos);
    std::filesystem::remove(tmp_json, ec);
}

int main() {
    test_percentiles_and_within_budget_math();
    test_scale_sweep_recommendation_and_no_3d_cap();
    test_cancellation_restore_and_reset();
    test_config_parsing_json_and_log_hygiene();
    std::printf("test_benchmark: all checks passed\n");
    return 0;
}
