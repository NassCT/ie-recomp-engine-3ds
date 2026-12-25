// Standalone Release-active unit tests for pica::AutoResolution (3DS-62) and VSync-aware work
// accounting. Uses unconditional CHECK(...) assertions so tests stay active under -DNDEBUG.

#include "frontend/auto_res_feeder.h"
#include "video/res_auto.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

constexpr uint64_t kMs = 1'000'000ull;
constexpr uint64_t kPeriod60 = 16'666'667ull; // 60 fps budget
constexpr uint64_t kPeriod30 = 33'333'333ull; // 30 fps budget

// Drives `ar` across `windows` averaging windows (each 0.5 s = 30 frames at 60 Hz), returning
// the number of scale changes observed.
int drive_windows(pica::AutoResolution &ar, uint64_t &now, int windows, uint64_t work_ns, uint64_t scaled_ns,
                  bool drew_3d, uint64_t period_ns = kPeriod60, int forced_shown_scale = 0) {
    int changes = 0;
    const int frames_per_win = 32; // > 0.5 s at 16.67 ms per frame
    for (int w = 0; w < windows; w++) {
        for (int f = 0; f < frames_per_win; f++) {
            now += kPeriod60;
            const int shown = forced_shown_scale > 0 ? forced_shown_scale : ar.scale();
            if (ar.frame(now, work_ns, scaled_ns, drew_3d, shown, period_ns)) changes++;
        }
    }
    return changes;
}

void test_startup_settle_and_step_up() {
    pica::AutoResolution ar;
    uint64_t now = 100 * pica::AutoResolution::kSecond;
    ar.configure(now, pica::AutoResolution::kStartScale);
    CHECK(ar.scale() == 2);

    // During the initial 5 s startup settle, even massive overload or headroom changes nothing.
    int ch = drive_windows(ar, now, 9, 25 * kMs, 20 * kMs, true);
    CHECK(ch == 0);
    CHECK(ar.scale() == 2);

    // Move past startup settle + cooldown, then feed comfortable 3D frames (2 ms total, 1 ms scaled).
    // Predicted x3 work = 1 + 1 * 9/4 = 3.25 ms (<< 70 % of 16.67 ms = 11.67 ms).
    now += 2 * pica::AutoResolution::kSecond;
    // Wait until after 10 s cooldown from configure() and 10 consecutive 3D windows (~5 s).
    ch = drive_windows(ar, now, 12, 2 * kMs, 1 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 3);

    // Must not jump immediately to x4 before the 10 s cooldown elapses.
    ch = drive_windows(ar, now, 10, 2 * kMs, 1 * kMs, true);
    CHECK(ch == 0);
    CHECK(ar.scale() == 3);

    // After cooldown + 10 3D windows with headroom, steps up to x4.
    ch = drive_windows(ar, now, 15, 2 * kMs, 1 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 4);

    // Then x6 and x8 one at a time, and never above.
    ch = drive_windows(ar, now, 30, 1 * kMs, 1 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 6);
    ch = drive_windows(ar, now, 60, 1 * kMs, 1 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 8);
}

void test_2d_only_windows_never_promote() {
    pica::AutoResolution ar;
    uint64_t now = 10 * pica::AutoResolution::kSecond;
    ar.configure(now, 2);
    now += pica::AutoResolution::kCooldownNs + pica::AutoResolution::kSecond;

    // 40 windows of pure 2D menus (drew_3d = false) must never step up the 3D scale.
    int ch = drive_windows(ar, now, 40, 1 * kMs, 1 * kMs, false);
    CHECK(ch == 0);
    CHECK(ar.scale() == 2);
}

void test_step_down_spike_floor_and_backoff() {
    pica::AutoResolution ar;
    uint64_t now = 10 * pica::AutoResolution::kSecond;
    ar.configure(now, 4);
    CHECK(ar.scale() == 4);
    now += pica::AutoResolution::kStartSettleNs + pica::AutoResolution::kSecond;

    // A short 2-window spike (> 90 % of 16.67 ms = 15 ms) must NOT drop resolution.
    int ch = drive_windows(ar, now, 2, 18 * kMs, 16 * kMs, true);
    CHECK(ch == 0);
    CHECK(ar.scale() == 4);

    // One healthy window resets the over-budget streak.
    ch = drive_windows(ar, now, 1, 8 * kMs, 6 * kMs, true);
    CHECK(ch == 0);
    CHECK(ar.scale() == 4);

    // Three consecutive over-budget windows (1.5 s) drop x4 down to predicted <= 70 %, floored at x2.
    // work = 18 ms, scaled = 16 ms -> rest = 2 ms.
    // predicted(3) = 2 + 16 * 9/16 = 11.0 ms (<= 11.67 ms) -> picks x3.
    ch = drive_windows(ar, now, 3, 18 * kMs, 16 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 3);

    // Now overload x3 badly (work = 25 ms, scaled = 22 ms -> rest = 3 ms):
    // predicted(2) = 3 + 22 * 4/9 = 12.78 ms (> 11.67 ms), floored at x2 on first drop!
    now += pica::AutoResolution::kSettleNs + kPeriod60;
    ch = drive_windows(ar, now, 3, 25 * kMs, 22 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 2);

    // x2 -> x1 requires 8 consecutive over-budget windows (4 s), NOT 3!
    now += pica::AutoResolution::kSettleNs + kPeriod60;
    ch = drive_windows(ar, now, 5, 22 * kMs, 20 * kMs, true);
    CHECK(ch == 0);
    CHECK(ar.scale() == 2);

    ch = drive_windows(ar, now, 4, 22 * kMs, 20 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 1);
}

void test_anti_oscillation_block_and_retry_margin() {
    pica::AutoResolution ar;
    uint64_t now = 10 * pica::AutoResolution::kSecond;
    ar.configure(now, 3);
    now += pica::AutoResolution::kStartSettleNs + pica::AutoResolution::kSecond;

    // Force x3 to fail down to x2 -> x3 is blocked for 30 s and gets stricter 60 % retry threshold.
    int ch = drive_windows(ar, now, 3, 17 * kMs, 15 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 2);

    // Even with huge headroom, x3 must NOT be retried during the 30 s block window.
    ch = drive_windows(ar, now, 40, 2 * kMs, 1 * kMs, true); // ~20 s
    CHECK(ch == 0);
    CHECK(ar.scale() == 2);

    // Feed 64.5 % predicted windows continuously past the 30 s block expiry (rest = 4 ms, scaled = 3 ms
    // -> predicted(3) = 4 + 3 * 9/4 = 10.75 ms = 64.5 % of 16.67 ms, between 60 % retry and 70 % normal).
    // Must stay at x2 because x3 previously failed and requires <= 60 %!
    ch = drive_windows(ar, now, 30, 7 * kMs, 3 * kMs, true); // ~15 s (total ~35 s > 30 s block)
    CHECK(ch == 0);
    CHECK(ar.scale() == 2);

    // With <= 60 % predicted work (e.g. work = 5 ms, scaled = 2 ms -> predicted(3) = 3 + 4.5 = 7.5 ms = 45 %),
    // x3 is finally retried cleanly!
    ch = drive_windows(ar, now, 12, 5 * kMs, 2 * kMs, true);
    CHECK(ch == 1);
    CHECK(ar.scale() == 3);
}

void test_restart_and_shown_scale_mismatch() {
    pica::AutoResolution ar;
    uint64_t now = 10 * pica::AutoResolution::kSecond;
    ar.configure(now, 3);
    now += pica::AutoResolution::kStartSettleNs + pica::AutoResolution::kSecond;

    // Frames tagged with a different shown_scale (in-flight frame from old scale) are ignored.
    int ch = drive_windows(ar, now, 10, 25 * kMs, 22 * kMs, true, kPeriod60, /*forced_shown_scale=*/2);
    CHECK(ch == 0);
    CHECK(ar.scale() == 3);

    // Two over-budget windows followed by restart() (pause/focus/FF) clears the streak.
    ch = drive_windows(ar, now, 2, 20 * kMs, 18 * kMs, true);
    CHECK(ch == 0);
    ar.restart(now);
    ch = drive_windows(ar, now, 2, 20 * kMs, 18 * kMs, true);
    CHECK(ch == 0);
    CHECK(ar.scale() == 3);
}

void test_vsync_aware_work_accounting() {
    uint64_t work = 0, scaled = 0;

    // Healthy 60 Hz VSync frame: present_elapsed is ~16.67 ms (normal VSync wait), pica work is 3 ms.
    // Must NOT treat VSync idle wait as render overload!
    pica::effective_auto_work_ns(3 * kMs, 2 * kMs, 1 * kMs, 500'000ull, 16'600'000ull, 16'666'667ull, kPeriod60,
                                 /*hw_vsync=*/true, work, scaled);
    CHECK(work == 3'500'000ull);
    CHECK(scaled == 2'500'000ull);

    // Overloaded 60 Hz VSync frame: missed VBlank (33.3 ms elapsed > 1.25 * 16.67 ms).
    // Must report the genuine GPU stall!
    pica::effective_auto_work_ns(3 * kMs, 2 * kMs, 1 * kMs, 500'000ull, 33'000'000ull, 33'333'333ull, kPeriod60,
                                 /*hw_vsync=*/true, work, scaled);
    CHECK(work == 33'333'333ull);
    CHECK(scaled == 32'333'333ull);

    // Non-VSync frame: include SDL_RenderPresent duration directly without waiting on VBlank.
    pica::effective_auto_work_ns(4 * kMs, 3 * kMs, 1 * kMs, 1 * kMs, 9 * kMs, 16'666'667ull, kPeriod60,
                                 /*hw_vsync=*/false, work, scaled);
    CHECK(work == 9 * kMs);
    CHECK(scaled == 8 * kMs);

    // 30 fps cap with VSync: 33.3 ms elapsed is nominal (not > 1.25 * 33.3 ms).
    pica::effective_auto_work_ns(5 * kMs, 4 * kMs, 1 * kMs, 1 * kMs, 33 * kMs, kPeriod30, kPeriod30,
                                 /*hw_vsync=*/true, work, scaled);
    CHECK(work == 6 * kMs);
    CHECK(scaled == 5 * kMs);
}

void test_high_refresh_auto_resolution_feeder() {
    // 1) 240 Hz monitor with a 60 fps overloaded guest (4 host ticks per guest frame, 18 ms GPU work
    //    vs 16.67 ms 60 Hz budget). Without guest-frame gating, 3 empty ticks per guest frame diluted
    //    average work by 4x (~4.5 ms) and kept AutoResolution stuck at x4 forever.
    {
        pica::AutoResolution ar;
        frontend::AutoResolutionFeeder feeder;
        uint64_t now = 10 * pica::AutoResolution::kSecond;
        ar.configure(now, 4);
        feeder.reset(0, 0);
        now += pica::AutoResolution::kStartSettleNs + pica::AutoResolution::kSecond;

        constexpr uint64_t kTick240 = 4'166'667ull; // 240 Hz host tick
        uint64_t serial = 0;
        int top_frames = 0;
        int changes = 0;
        for (int host_tick = 0; host_tick < 4 * 120; ++host_tick) {
            now += kTick240;
            const bool guest_done = (host_tick % 4) == 0;
            if (guest_done) {
                ++serial;
                ++top_frames;
            }
            pica::FrameTiming ft{};
            ft.serial = serial;
            ft.work_ns = 18 * kMs;
            ft.scaled_ns = 16 * kMs;
            ft.cmd_ns = 2 * kMs;
            ft.scale = ar.scale();
            ft.drew_3d = true;
            if (feeder.observe(ar, now, ft, top_frames, ar.scale(), /*pre_present_ns=*/200'000ull,
                               /*sdl_total_present_ns=*/400'000ull, /*present_elapsed_ns=*/kTick240, kPeriod60,
                               /*hw_vsync=*/false)) {
                ++changes;
            }
        }
        CHECK(changes == 1);
        CHECK(ar.scale() == 3);
    }

    // 2) 144 Hz monitor running a healthy 30 fps 3D game (~5 host ticks per guest frame, 4 ms work
    //    against 33.33 ms 30 fps budget) promotes cleanly from x2 to x3 after cooldown.
    {
        pica::AutoResolution ar;
        frontend::AutoResolutionFeeder feeder;
        uint64_t now = 10 * pica::AutoResolution::kSecond;
        ar.configure(now, 2);
        feeder.reset(0, 0);
        now += pica::AutoResolution::kCooldownNs + pica::AutoResolution::kSecond;

        constexpr uint64_t kTick144 = 6'944'444ull; // 144 Hz host tick
        uint64_t serial = 0;
        int top_frames = 0;
        int changes = 0;
        for (int host_tick = 0; host_tick < 5 * 220; ++host_tick) {
            now += kTick144;
            const bool guest_done = (host_tick % 5) == 0;
            if (guest_done) {
                ++serial;
                ++top_frames;
            }
            pica::FrameTiming ft{};
            ft.serial = serial;
            ft.work_ns = 4 * kMs;
            ft.scaled_ns = 2 * kMs;
            ft.cmd_ns = 1 * kMs;
            ft.scale = ar.scale();
            ft.drew_3d = true;
            if (feeder.observe(ar, now, ft, top_frames, ar.scale(), /*pre_present_ns=*/300'000ull,
                               /*sdl_total_present_ns=*/600'000ull, /*present_elapsed_ns=*/kTick144, kPeriod30,
                               /*hw_vsync=*/false)) {
                ++changes;
            }
        }
        CHECK(changes == 1);
        CHECK(ar.scale() == 3);
    }

    // 3) Genuine GPU VBlank stall occurring on a skipped host tick is retained in pending_stall_ns
    //    and applied on the next guest frame so AutoResolution still drops scale when VSync stalls.
    {
        pica::AutoResolution ar;
        frontend::AutoResolutionFeeder feeder;
        uint64_t now = 10 * pica::AutoResolution::kSecond;
        ar.configure(now, 4);
        feeder.reset(0, 0);
        now += pica::AutoResolution::kStartSettleNs + pica::AutoResolution::kSecond;

        uint64_t serial = 0;
        int top_frames = 0;
        int changes = 0;
        for (int guest = 0; guest < 110; ++guest) {
            // Skipped host tick sees a 35 ms VSync stall (> 1.25 * 16.67 ms).
            now += kPeriod60 / 2;
            pica::FrameTiming idle_ft{};
            idle_ft.serial = serial;
            idle_ft.work_ns = 3 * kMs;
            idle_ft.scaled_ns = 2 * kMs;
            idle_ft.cmd_ns = 1 * kMs;
            idle_ft.scale = ar.scale();
            idle_ft.drew_3d = true;
            CHECK(!feeder.observe(ar, now, idle_ft, top_frames, ar.scale(), 200'000ull, 35 * kMs, 35 * kMs, kPeriod60,
                                  /*hw_vsync=*/true));
            CHECK(feeder.pending_stall_ns == 35 * kMs);

            // Next tick delivers the completed guest frame with small CPU-side work; the carried
            // stall still drives the step-down.
            now += kPeriod60 / 2;
            ++serial;
            ++top_frames;
            pica::FrameTiming done_ft = idle_ft;
            done_ft.serial = serial;
            if (feeder.observe(ar, now, done_ft, top_frames, ar.scale(), 200'000ull, 16 * kMs, kPeriod60, kPeriod60,
                               /*hw_vsync=*/true)) {
                ++changes;
            }
            CHECK(feeder.pending_stall_ns == 0);
        }
        CHECK(changes >= 1);
        CHECK(ar.scale() < 4);
    }
}

// A game slowed down to 8 pictures a second by a 3D scale too large: the console shows each of them seven or eight times,
// so the renderer looks half idle. Measured in IE3 with the software renderer, on two cores, at x2.
void test_slow_pictures_step_down() {
    const auto play = [](pica::AutoResolution &ar, uint64_t &now, int seconds, uint64_t cmd_ns, uint64_t scaled_at_x1) {
        frontend::AutoResolutionFeeder feeder;
        feeder.judge_pictures = true;
        feeder.reset(0, 0);
        pica::FrameTiming ft{};
        for (int tick = 1; tick <= seconds * 60; tick++) {
            now += kPeriod60;
            const uint64_t scaled = scaled_at_x1 * uint64_t(ar.scale() * ar.scale());
            const int every = scaled + cmd_ns > 60 * kMs ? 8 : scaled + cmd_ns > 30 * kMs ? 4 : 2;
            ft.work_ns = ft.scaled_ns = ft.cmd_ns = 0;
            if (tick % every == 0) {
                ft.serial++, ft.scale = ar.scale(), ft.drew_3d = true;
                ft.work_ns = scaled + cmd_ns, ft.scaled_ns = scaled, ft.cmd_ns = cmd_ns;
            }
            feeder.observe(ar, now, ft, tick, ar.scale(), 500'000ull, kPeriod60, kPeriod60, kPeriod60, /*hw_vsync=*/true);
        }
    };
    uint64_t now = 10 * pica::AutoResolution::kSecond;
    pica::AutoResolution ar;
    ar.configure(now, 2);
    play(ar, now, 15, 4 * kMs, 17 * kMs); // 72 ms a picture at x2, 21 ms at x1
    CHECK(ar.scale() == 1);
    play(ar, now, 120, 4 * kMs, 17 * kMs); // and x2 is not tried again: it would not fit
    CHECK(ar.scale() == 1);

    // a processor with the time for it goes up, one step at a time
    pica::AutoResolution fast;
    now = 10 * pica::AutoResolution::kSecond;
    fast.configure(now, 1);
    play(fast, now, 15, 1 * kMs, 2 * kMs);
    CHECK(fast.scale() == 2);
    play(fast, now, 60, 1 * kMs, 2 * kMs);
    CHECK(fast.scale() == 3); // 33 ms a picture at x4

    // slow for something else than the 3D scale: a lower one would not help
    pica::AutoResolution other;
    now = 10 * pica::AutoResolution::kSecond;
    other.configure(now, 2);
    play(other, now, 30, 28 * kMs, 1 * kMs);
    CHECK(other.scale() == 2);

    // `count` pictures of 15 ms (x2) for each one shown, on a 20 Hz screen; then one of 28 ms, drawn by a graphics card
    const auto held = [](bool judge, uint64_t count, uint64_t picture_ns) {
        pica::AutoResolution ar;
        uint64_t now = 10 * pica::AutoResolution::kSecond;
        ar.configure(now, 2);
        frontend::AutoResolutionFeeder feeder;
        feeder.judge_pictures = judge;
        feeder.reset(0, 0);
        pica::FrameTiming ft{};
        for (int tick = 1; tick <= 20 * 20; tick++) {
            now += 50 * kMs;
            ft.serial += count, ft.scale = ar.scale(), ft.drew_3d = true;
            ft.work_ns = count * picture_ns, ft.scaled_ns = ft.work_ns - kMs, ft.cmd_ns = kMs;
            feeder.observe(ar, now, ft, tick, ar.scale(), 500'000ull, 50 * kMs, 50 * kMs, 50 * kMs, /*hw_vsync=*/true);
        }
        return ar.scale() == 2;
    };
    CHECK(held(true, 2, 15 * kMs));
    CHECK(held(false, 1, 30 * kMs));
    CHECK(!held(true, 1, 30 * kMs));
}

} // namespace

int main() {
    test_startup_settle_and_step_up();
    test_2d_only_windows_never_promote();
    test_step_down_spike_floor_and_backoff();
    test_anti_oscillation_block_and_retry_margin();
    test_restart_and_shown_scale_mismatch();
    test_vsync_aware_work_accounting();
    test_high_refresh_auto_resolution_feeder();
    test_slow_pictures_step_down();
    std::printf("test_res_auto: ok\n");
    return 0;
}
