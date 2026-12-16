// Standalone Release-active unit tests for 3DS screen layout geometry and touch mapping (3DS-57).

#include "frontend/screen_layout.h"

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

static bool approx(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

static void check_rect_in_canvas(const Rect &r, float cw, float ch) {
    CHECK(r.w > 0.0f && r.h > 0.0f);
    CHECK(r.x >= -1e-4f && r.y >= -1e-4f);
    CHECK(r.x + r.w <= cw + 1e-4f);
    CHECK(r.y + r.h <= ch + 1e-4f);
}

static void test_hybrid_geometry_across_widescreen_shapes() {
    struct Case {
        const char *shape;
        float top_w;
        float expected_w;
        float expected_h;
        bool swap;
    };
    const Case cases[] = {
        {"16:10", 400.0f, 576.0f, 360.0f, false},
        {"16:9",  400.0f, 640.0f, 360.0f, false},
        {"16:9",  428.0f, 640.0f, 360.0f, false},
        {"21:9",  400.0f, 840.0f, 360.0f, false},
        {"21:9",  560.0f, 840.0f, 360.0f, false},
        {"off",   400.0f, 640.0f, 360.0f, false},
        {"16:10", 400.0f, 576.0f, 360.0f, true},
        {"16:9",  428.0f, 640.0f, 360.0f, true},
        {"21:9",  560.0f, 840.0f, 360.0f, true},
    };

    for (const Case &c : cases) {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.widescreen_shape = c.shape;
        in.top_width = c.top_w;
        in.swap_screens = c.swap;

        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, c.expected_w));
        CHECK(approx(r.h, c.expected_h));
        CHECK(r.shown[0] && r.shown[1]);
        CHECK(!r.framed);
        CHECK(approx(r.alpha[0], 1.0f) && approx(r.alpha[1], 1.0f));

        // Both screens strictly within the canvas and strictly non-overlapping.
        check_rect_in_canvas(r.rect[0], r.w, r.h);
        check_rect_in_canvas(r.rect[1], r.w, r.h);
        CHECK(!rects_overlap(r.rect[0], r.rect[1]));

        const int big = c.swap ? 1 : 0;
        const int small = 1 - big;
        CHECK(r.first == big);
        // Primary on left, secondary on right with clean positive horizontal gap.
        CHECK(r.rect[big].x + r.rect[big].w < r.rect[small].x);
        CHECK(r.rect[big].h > r.rect[small].h);
        // Bottom edges aligned.
        CHECK(approx(r.rect[big].y + r.rect[big].h, r.rect[small].y + r.rect[small].h));

        // Exact aspect ratio preserved for BOTH screens (zero distortion).
        const float top_aspect = r.rect[0].w / r.rect[0].h;
        const float bot_aspect = r.rect[1].w / r.rect[1].h;
        CHECK(approx(top_aspect, c.top_w / float(SCREEN_HEIGHT), 1e-3f));
        CHECK(approx(bot_aspect, float(BOTTOM_WIDTH) / float(SCREEN_HEIGHT), 1e-3f));
    }
}

static void test_hybrid_touch_mapping_exactness() {
    struct WinCase {
        const char *shape;
        float top_w;
        float win_w;
        float win_h;
        bool swap;
    };
    const WinCase cases[] = {
        {"16:9",  428.0f, 1920.0f, 1080.0f, false},
        {"16:10", 400.0f, 1280.0f, 800.0f,  false},
        {"21:9",  560.0f, 2560.0f, 1080.0f, false},
        {"21:9",  560.0f, 3440.0f, 1440.0f, false},
        // Letterboxed 5:4 window presenting 16:9 Hybrid canvas
        {"16:9",  428.0f, 1280.0f, 1024.0f, false},
        // Swapped: large bottom screen on the left, small top screen on the right
        {"16:9",  428.0f, 1920.0f, 1080.0f, true},
    };

    for (const WinCase &c : cases) {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.widescreen_shape = c.shape;
        in.top_width = c.top_w;
        in.swap_screens = c.swap;

        const ScreenLayoutResult layout = compute_screen_layout(in);
        const Rect &top_r = layout.rect[0];
        const Rect &bot_r = layout.rect[1];

        // Logical-space checks: corners, center, and near-edge precision on bottom screen.
        float tx = -1.0f, ty = -1.0f;
        CHECK(map_touch(layout, bot_r.x, bot_r.y, tx, ty));
        CHECK(approx(tx, 0.0f, 1e-2f) && approx(ty, 0.0f, 1e-2f));

        CHECK(map_touch(layout, bot_r.x + bot_r.w * 0.5f, bot_r.y + bot_r.h * 0.5f, tx, ty));
        CHECK(approx(tx, float(BOTTOM_WIDTH) * 0.5f, 1e-2f) && approx(ty, float(SCREEN_HEIGHT) * 0.5f, 1e-2f));

        // 1 ULP inside right/bottom edge must still map cleanly into [0, 320) x [0, 240).
        const float edge_x = std::nextafter(bot_r.x + bot_r.w, bot_r.x);
        const float edge_y = std::nextafter(bot_r.y + bot_r.h, bot_r.y);
        CHECK(map_touch(layout, edge_x, edge_y, tx, ty));
        CHECK(tx >= float(BOTTOM_WIDTH - 1) && tx < float(BOTTOM_WIDTH));
        CHECK(ty >= float(SCREEN_HEIGHT - 1) && ty < float(SCREEN_HEIGHT));

        // Top screen center, gap between screens, and outside canvas must never register as touch.
        CHECK(!map_touch(layout, top_r.x + top_r.w * 0.5f, top_r.y + top_r.h * 0.5f, tx, ty));
        const Rect &left_r = c.swap ? bot_r : top_r;
        const Rect &right_r = c.swap ? top_r : bot_r;
        CHECK(!map_touch(layout, (left_r.x + left_r.w + right_r.x) * 0.5f, layout.h * 0.5f, tx, ty));
        CHECK(!map_touch(layout, -1.0f, -1.0f, tx, ty));
        CHECK(!map_touch(layout, layout.w, layout.h, tx, ty));

        // Full window-pixel -> letterbox -> bottom-screen pipeline.
        const float scale = std::min(c.win_w / layout.w, c.win_h / layout.h);
        const float vp_x = (c.win_w - layout.w * scale) * 0.5f;
        const float vp_y = (c.win_h - layout.h * scale) * 0.5f;
        const float wx_center = vp_x + (bot_r.x + bot_r.w * 0.25f) * scale;
        const float wy_center = vp_y + (bot_r.y + bot_r.h * 0.75f) * scale;
        CHECK(map_window_touch(layout, c.win_w, c.win_h, wx_center, wy_center, tx, ty));
        CHECK(approx(tx, float(BOTTOM_WIDTH) * 0.25f, 0.25f));
        CHECK(approx(ty, float(SCREEN_HEIGHT) * 0.75f, 0.25f));

        // Window click in the top screen never hits touch.
        const float wx_top = vp_x + (top_r.x + top_r.w * 0.5f) * scale;
        const float wy_top = vp_y + (top_r.y + top_r.h * 0.5f) * scale;
        CHECK(!map_window_touch(layout, c.win_w, c.win_h, wx_top, wy_top, tx, ty));

        // Letterbox bar click rejected when window aspect differs from canvas aspect.
        if (vp_y > 2.0f) {
            CHECK(!map_window_touch(layout, c.win_w, c.win_h, c.win_w * 0.5f, 1.0f, tx, ty));
        }
    }
}

static void test_other_layouts_and_pip() {
    // Stacked: vertical non-overlapping
    {
        ScreenLayoutInput in;
        in.layout = "stacked";
        in.top_width = 428.0f;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, 428.0f) && approx(r.h, 480.0f));
        CHECK(!rects_overlap(r.rect[0], r.rect[1]));
        CHECK(approx(r.rect[0].y, 0.0f) && approx(r.rect[1].y, 240.0f));
        float tx = 0, ty = 0;
        CHECK(map_touch(r, r.rect[1].x + 160.0f, r.rect[1].y + 120.0f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.1f) && approx(ty, 120.0f, 0.1f));
    }

    // Side by side: equal height, non-overlapping
    {
        ScreenLayoutInput in;
        in.layout = "side-by-side";
        in.top_width = 400.0f;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, 724.0f) && approx(r.h, 240.0f));
        CHECK(!rects_overlap(r.rect[0], r.rect[1]));
        CHECK(approx(r.rect[0].h, 240.0f) && approx(r.rect[1].h, 240.0f));
    }

    // Single with PiP enabled/disabled and top-screen PiP occlusion when swapped
    {
        ScreenLayoutInput in;
        in.layout = "single";
        in.top_width = 428.0f;
        in.pip = false;
        const ScreenLayoutResult hidden = compute_screen_layout(in);
        CHECK(hidden.shown[0] && !hidden.shown[1]);
        float tx = 0, ty = 0;
        CHECK(!map_touch(hidden, 200.0f, 120.0f, tx, ty));

        in.pip = true;
        in.pip_spot = "custom";
        in.pip_x = 95.0f;
        in.pip_y = 95.0f;
        in.pip_size = 36;
        const ScreenLayoutResult shown = compute_screen_layout(in);
        CHECK(shown.shown[0] && shown.shown[1] && shown.framed);
        check_rect_in_canvas(shown.rect[1], shown.w, shown.h);
        CHECK(map_touch(shown, shown.rect[1].x + shown.rect[1].w * 0.5f, shown.rect[1].y + shown.rect[1].h * 0.5f, tx,
                        ty));

        // Swapped single: top screen PiP occludes touch on the bottom screen directly beneath it.
        in.swap_screens = true;
        in.pip_spot = "top-left";
        const ScreenLayoutResult swapped = compute_screen_layout(in);
        CHECK(swapped.first == 1 && swapped.framed && swapped.shown[0]);
        CHECK(!map_touch(swapped, swapped.rect[0].x + 2.0f, swapped.rect[0].y + 2.0f, tx, ty));
        CHECK(map_touch(swapped, swapped.rect[1].x + swapped.rect[1].w - 4.0f,
                        swapped.rect[1].y + swapped.rect[1].h - 4.0f, tx, ty));
    }
}

int main() {
    test_hybrid_geometry_across_widescreen_shapes();
    test_hybrid_touch_mapping_exactness();
    test_other_layouts_and_pip();
    std::printf("test_screen_layout: all checks passed\n");
    return 0;
}
