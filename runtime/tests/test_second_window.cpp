// Standalone Release-active unit tests for 3DS Second Window Mode (roadmap 2.5.c).

#include "frontend/ie_config.h"
#include "frontend/screen_layout.h"
#include "frontend/second_window.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using namespace frontend;

static bool approx(float a, float b, float eps = 1e-2f) { return std::fabs(a - b) <= eps; }

static void test_screen_assignment_and_main_layout() {
    // a quick load takes the GPU's picture away: its size (800x480) stays, the pixels are an older 400x240 or none
    CHECK(second_win::has_frame_pixels(size_t(400) * 240 * 4, 400, 240));
    CHECK(!second_win::has_frame_pixels(size_t(400) * 240 * 4, 800, 480));
    CHECK(!second_win::has_frame_pixels(0, 400, 240));
    CHECK(!second_win::has_frame_pixels(1 << 20, 0, 240));

    CHECK(second_win::primary_screen(false) == 1);
    CHECK(second_win::secondary_screen(false) == 0);
    CHECK(second_win::primary_screen(true) == 0);
    CHECK(second_win::secondary_screen(true) == 1);

    // Native (320), 16:10 (384), 16:9 (428), and 21:9 (560) bottom-screen widths
    for (float bot_w : {320.0f, 384.0f, 428.0f, 560.0f}) {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.second_window = true;
        in.top_width = 400.0f;
        in.bottom_width = bot_w;
        in.swap_screens = false;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, bot_w));
        CHECK(approx(r.h, float(SCREEN_HEIGHT)));
        CHECK(!r.shown[0] && r.shown[1]);
        CHECK(r.first == 1 && !r.framed);
        CHECK(approx(r.rect[1].x, 0.0f) && approx(r.rect[1].y, 0.0f));
        CHECK(approx(r.rect[1].w, bot_w) && approx(r.rect[1].h, float(SCREEN_HEIGHT)));

        // Swapped: main window shows full 400x240 top screen only
        in.swap_screens = true;
        const ScreenLayoutResult sw = compute_screen_layout(in);
        CHECK(approx(sw.w, float(TOP_WIDTH)));
        CHECK(approx(sw.h, float(SCREEN_HEIGHT)));
        CHECK(sw.shown[0] && !sw.shown[1]);
        CHECK(sw.first == 0 && !sw.framed);
        CHECK(approx(sw.rect[0].w, float(TOP_WIDTH)) && approx(sw.rect[0].h, float(SCREEN_HEIGHT)));
    }

    // Layout alias strings also trigger second-window main layout
    for (const char *alias : {"second_window", "second-window", "separate"}) {
        CHECK(second_win::is_second_window_layout_alias(alias));
        ScreenLayoutInput in;
        in.layout = alias;
        in.bottom_width = 428.0f;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, 428.0f) && !r.shown[0] && r.shown[1]);
    }
    CHECK(!second_win::is_second_window_layout_alias("hybrid"));
    CHECK(!second_win::is_second_window_layout_alias("single"));
}

static void test_initial_size_and_aspect_fit() {
    int w = 0, h = 0;
    // Standard 1080p display, 2x scale top screen (400x240 -> 800x480)
    second_win::initial_size(0, 400.0f, 2, 1920, 1080, w, h, 428.0f);
    CHECK(w == 800 && h == 480);

    // Clamped to 80% of small monitor while preserving 5:3 aspect ratio
    second_win::initial_size(0, 400.0f, 4, 800, 600, w, h, 428.0f);
    CHECK(w <= 640 && h <= 480);
    CHECK(approx(float(w) / float(h), 400.0f / 240.0f, 0.02f));

    // Swapped: bottom screen in 16:9 widescreen (428x240 at 2x -> 856x480)
    second_win::initial_size(1, 400.0f, 2, 1920, 1080, w, h, 428.0f);
    CHECK(w == 856 && h == 480);

    // Letterboxed & pillarboxed fit_single_screen
    const Rect pillar = second_win::fit_single_screen(1280.0f, 720.0f, 320.0f, 240.0f);
    CHECK(approx(pillar.h, 720.0f) && approx(pillar.w, 960.0f));
    CHECK(approx(pillar.x, 160.0f) && approx(pillar.y, 0.0f));

    const Rect letter = second_win::fit_single_screen(640.0f, 800.0f, 320.0f, 240.0f);
    CHECK(approx(letter.w, 640.0f) && approx(letter.h, 480.0f));
    CHECK(approx(letter.x, 0.0f) && approx(letter.y, 160.0f));
}

static void test_second_window_touch_mapping() {
    float tx = -1.0f, ty = -1.0f;

    // Default (not swapped): second window displays top screen, so touches on second window are rejected
    CHECK(!second_win::map_second_window_touch(1280.0f, 720.0f, 640.0f, 360.0f, false, false, tx, ty));
    CHECK(!second_win::map_second_window_touch(1280.0f, 720.0f, 640.0f, 360.0f, false, true, tx, ty));

    // Swapped: second window holds bottom screen (4:3 320x240 inside 1280x720 -> [160, 1120) x [0, 720))
    CHECK(second_win::map_second_window_touch(1280.0f, 720.0f, 640.0f, 360.0f, true, false, tx, ty, 320.0f));
    CHECK(approx(tx, 160.0f, 0.2f) && approx(ty, 120.0f, 0.2f));

    // Top-left corner of active screen area
    CHECK(second_win::map_second_window_touch(1280.0f, 720.0f, 160.0f, 0.0f, true, false, tx, ty, 320.0f));
    CHECK(approx(tx, 0.0f, 0.1f) && approx(ty, 0.0f, 0.1f));

    // Just inside bottom-right corner
    CHECK(second_win::map_second_window_touch(1280.0f, 720.0f, 1119.9f, 719.9f, true, false, tx, ty, 320.0f));
    CHECK(tx >= 319.0f && tx < 320.0f);
    CHECK(ty >= 239.0f && ty < 240.0f);

    // Pillarbars rejected without clamp_outside
    CHECK(!second_win::map_second_window_touch(1280.0f, 720.0f, 80.0f, 360.0f, true, false, tx, ty, 320.0f));
    CHECK(!second_win::map_second_window_touch(1280.0f, 720.0f, 1200.0f, 360.0f, true, false, tx, ty, 320.0f));

    // Active drag clamping maps outside points cleanly to nearest edge
    CHECK(second_win::map_second_window_touch(1280.0f, 720.0f, 10.0f, -20.0f, true, true, tx, ty, 320.0f));
    CHECK(approx(tx, 0.0f, 0.1f) && approx(ty, 0.0f, 0.1f));
    CHECK(second_win::map_second_window_touch(1280.0f, 720.0f, 1400.0f, 900.0f, true, true, tx, ty, 320.0f));
    CHECK(tx >= 319.9f && tx < 320.0f && ty >= 239.9f && ty < 240.0f);

    // Widened 16:9 bottom screen (428x240) in 856x480 second window: center -> 160, side margins clamp
    CHECK(second_win::map_second_window_touch(856.0f, 480.0f, 428.0f, 240.0f, true, false, tx, ty, 428.0f));
    CHECK(approx(tx, 160.0f, 0.2f) && approx(ty, 120.0f, 0.2f));
    CHECK(second_win::map_second_window_touch(856.0f, 480.0f, 20.0f, 240.0f, true, false, tx, ty, 428.0f));
    CHECK(approx(tx, 0.0f, 0.1f));
    CHECK(second_win::map_second_window_touch(856.0f, 480.0f, 836.0f, 240.0f, true, false, tx, ty, 428.0f));
    CHECK(tx >= 319.9f && tx < 320.0f);
}

// 428 x 240 is 0.3 percent wider than 16:9: it fills such a window, its edges under the window's own.
static void test_full_hd_has_no_black_line() {
    for (const auto &[w, h] : {std::pair{1920.0f, 1080.0f}, {2560.0f, 1440.0f}, {3840.0f, 2160.0f}, {1366.0f, 768.0f}}) {
        CHECK(fills_window(w, h, 428.0f, 240.0f));
        float x = -1.0f, y = -1.0f;
        CHECK(window_to_logical(w, h, 428.0f, 240.0f, 0.0f, 0.0f, x, y) && approx(x, 0.0f, 0.01f) && approx(y, 0.0f, 0.01f));
        CHECK(window_to_logical(w, h, 428.0f, 240.0f, w - 0.5f, h - 0.5f, x, y) && x > 427.5f && y > 239.5f);
    }
    CHECK(fills_window(1920.0f, 1200.0f, 384.0f, 240.0f));
    CHECK(!fills_window(1920.0f, 1200.0f, 428.0f, 240.0f));
    CHECK(!fills_window(1920.0f, 1080.0f, 384.0f, 240.0f));
    CHECK(!fills_window(3440.0f, 1440.0f, 560.0f, 240.0f));
    const Rect bars = canvas_in_window(1920.0f, 1080.0f, 320.0f, 240.0f);
    CHECK(approx(bars.x, 240.0f, 0.01f) && approx(bars.w, 1440.0f, 0.01f) && approx(bars.h, 1080.0f, 0.01f));
}

static void test_touch_router_focus_and_dismiss() {
    ScreenLayoutInput in;
    in.second_window = true;
    in.top_width = 400.0f;
    in.bottom_width = 428.0f;
    in.swap_screens = false;
    const ScreenLayoutResult main_normal = compute_screen_layout(in);

    second_win::TouchRouter router;
    float tx = 0.0f, ty = 0.0f;

    // Default: second window shows top screen -> no touch
    CHECK(!router.map_window_point(2, 1, 2, main_normal, 856.0f, 480.0f, 800.0f, 480.0f, 400.0f, 240.0f, false, true,
                                   tx, ty));
    CHECK(!router.dragging());

    // Default: main window shows widened bottom screen (428x240 in 856x480) -> exact touch + starts drag
    // Logical x = 54 + 80 = 134 -> window x = 268, logical y = 180 -> window y = 360
    CHECK(router.map_window_point(1, 1, 2, main_normal, 856.0f, 480.0f, 800.0f, 480.0f, 268.0f, 360.0f, false, true,
                                  tx, ty));
    CHECK(approx(tx, 80.0f, 0.2f) && approx(ty, 180.0f, 0.2f));
    CHECK(router.dragging() && router.drag_window_id == 1);

    // Drag outside main window -> clamps cleanly
    CHECK(router.map_window_point(1, 1, 2, main_normal, 856.0f, 480.0f, 800.0f, 480.0f, 1000.0f, -30.0f, false, true,
                                  tx, ty));
    CHECK(tx >= 319.9f && tx < 320.0f && approx(ty, 0.0f, 0.1f));

    // Release clears drag
    CHECK(!router.map_window_point(1, 1, 2, main_normal, 856.0f, 480.0f, 800.0f, 480.0f, 428.0f, 240.0f, false, false,
                                   tx, ty));
    CHECK(!router.dragging());

    // Swapped: touch goes to second window (widened bottom 428x240 in 856x480)
    in.swap_screens = true;
    const ScreenLayoutResult main_swapped = compute_screen_layout(in);
    CHECK(!router.map_window_point(1, 1, 2, main_swapped, 800.0f, 480.0f, 856.0f, 480.0f, 400.0f, 240.0f, true, true,
                                   tx, ty));
    CHECK(router.map_window_point(2, 1, 2, main_swapped, 800.0f, 480.0f, 856.0f, 480.0f, 428.0f, 240.0f, true, true,
                                  tx, ty));
    CHECK(approx(tx, 160.0f, 0.2f) && approx(ty, 120.0f, 0.2f));
    CHECK(router.dragging() && router.drag_window_id == 2);

    // Closing second window clears drag state safely
    router.on_window_closed(2);
    CHECK(!router.dragging());

    // Focus tracking across both windows
    second_win::FocusState focus;
    CHECK(focus.any());
    focus.set_secondary_open(true);
    focus.set_primary(false);
    CHECK(!focus.any());
    focus.set_secondary(true);
    CHECK(focus.any());
    focus.set_secondary_open(false);
    CHECK(!focus.any());
    focus.set_primary(true);
    CHECK(focus.any());

    // Dismiss fallback returns cleanly to hybrid single-window mode
    bool sec = true;
    std::string lay = "stacked";
    second_win::apply_dismiss_fallback(sec, lay);
    CHECK(!sec && lay == "hybrid");
}

static void test_ini_second_window_round_trip() {
    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3 - Team Ogre Attacks!"));
    IeConfigValues def = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(!def.second_window);
    CHECK(def.layout == "hybrid");

    // Enabling second_window persists [video] second_window = true while keeping layout valid for launcher
    def.second_window = true;
    store_ie_values(ini, def);
    const std::string saved = ini.serialize();
    CHECK(saved.find("second_window = true\n") != std::string::npos);
    CHECK(saved.find("layout = hybrid\n") != std::string::npos);

    IniFile reloaded;
    reloaded.parse(saved);
    IeConfigValues r = load_ie_values(reloaded, 16.0f / 9.0f, 60.0f);
    CHECK(r.second_window);
    CHECK(r.layout == "hybrid");

    // Legacy / alias layout = separate or layout = second_window activates second_window
    for (const char *alias : {"second_window", "separate"}) {
        IniFile al;
        al.parse(std::string("[video]\nlayout = ") + alias + "\n");
        IeConfigValues v = load_ie_values(al, 16.0f / 9.0f, 60.0f);
        CHECK(v.second_window);
        CHECK(v.layout == "hybrid");
    }
}

static void test_resize_and_frame_dim_guards() {
    CHECK(second_win::valid_frame_dims(400, 240));
    CHECK(second_win::valid_frame_dims(1600, 960));
    CHECK(second_win::valid_frame_dims(16384, 16384));
    CHECK(!second_win::valid_frame_dims(0, 240));
    CHECK(!second_win::valid_frame_dims(400, 0));
    CHECK(!second_win::valid_frame_dims(-1, 240));
    CHECK(!second_win::valid_frame_dims(400, -10));
    CHECK(!second_win::valid_frame_dims(16385, 240));

    CHECK(second_win::can_present_window(false, 800, 480, 800, 480));
    CHECK(!second_win::can_present_window(true, 800, 480, 800, 480));
    CHECK(!second_win::can_present_window(false, 0, 480, 800, 480));
    CHECK(!second_win::can_present_window(false, 800, 0, 800, 480));
    CHECK(!second_win::can_present_window(false, 800, 480, 0, 480));
    CHECK(!second_win::can_present_window(false, 800, 480, 800, 0));
    CHECK(!second_win::can_present_window(false, -1, 480, 800, 480));
}

int main() {
    test_screen_assignment_and_main_layout();
    test_initial_size_and_aspect_fit();
    test_second_window_touch_mapping();
    test_full_hd_has_no_black_line();
    test_touch_router_focus_and_dismiss();
    test_ini_second_window_round_trip();
    test_resize_and_frame_dim_guards();
    std::printf("test_second_window: all checks passed\n");
    return 0;
}
