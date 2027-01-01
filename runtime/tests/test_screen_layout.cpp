// Standalone Release-active unit tests for 3DS screen layout geometry and touch mapping (3DS-57).

#include "frontend/screen_layout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <tuple>
#include <vector>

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
        float bot_w;
        float expected_w;
        float expected_h;
        bool swap;
    };
    const Case cases[] = {
        {"16:10", 400.0f, 384.0f, 576.0f, 360.0f, false},
        {"16:9",  400.0f, 320.0f, 640.0f, 360.0f, false},
        {"16:9",  400.0f, 428.0f, 640.0f, 360.0f, false},
        {"21:9",  400.0f, 320.0f, 840.0f, 360.0f, false},
        {"21:9",  400.0f, 560.0f, 840.0f, 360.0f, false},
        {"off",   400.0f, 320.0f, 640.0f, 360.0f, false},
        {"16:10", 400.0f, 384.0f, 576.0f, 360.0f, true},
        {"16:9",  400.0f, 428.0f, 640.0f, 360.0f, true},
        {"21:9",  400.0f, 560.0f, 840.0f, 360.0f, true},
    };

    for (const Case &c : cases) {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.widescreen_shape = c.shape;
        in.top_width = c.top_w;
        in.bottom_width = c.bot_w;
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

        // Bottom touch screen (1) is primary/large by default; swapping makes Top (0) primary.
        const int big = c.swap ? 0 : 1;
        const int small = 1 - big;
        CHECK(r.first == big);
        // Secondary on the left by default (video.wide_side, as on DS), with a clean positive gap.
        CHECK(r.rect[small].x + r.rect[small].w < r.rect[big].x);
        // wide_side = right: primary on the left, secondary on the right, the same sizes.
        ScreenLayoutInput right_in = in;
        right_in.small_left = false;
        const ScreenLayoutResult rr = compute_screen_layout(right_in);
        CHECK(rr.rect[big].x + rr.rect[big].w < rr.rect[small].x);
        CHECK(approx(rr.rect[big].w, r.rect[big].w) && approx(rr.rect[small].w, r.rect[small].w));
        CHECK(approx(rr.rect[big].x, r.rect[small].x));
        CHECK(r.rect[big].h > r.rect[small].h);
        // Bottom edges aligned.
        CHECK(approx(r.rect[big].y + r.rect[big].h, r.rect[small].y + r.rect[small].h));

        // Exact aspect ratio preserved for BOTH screens (zero distortion).
        const float top_aspect = r.rect[0].w / r.rect[0].h;
        const float bot_aspect = r.rect[1].w / r.rect[1].h;
        CHECK(approx(top_aspect, c.top_w / float(SCREEN_HEIGHT), 1e-3f));
        CHECK(approx(bot_aspect, c.bot_w / float(SCREEN_HEIGHT), 1e-3f));
    }
}

static void test_hybrid_touch_mapping_exactness() {
    struct WinCase {
        const char *shape;
        float top_w;
        float bot_w;
        float win_w;
        float win_h;
        bool swap;
    };
    const WinCase cases[] = {
        {"off",   400.0f, 320.0f, 1280.0f, 720.0f,  false},
        {"16:10", 400.0f, 384.0f, 1280.0f, 800.0f,  false},
        {"16:9",  400.0f, 428.0f, 1920.0f, 1080.0f, false},
        {"21:9",  400.0f, 560.0f, 2560.0f, 1080.0f, false},
        {"21:9",  400.0f, 560.0f, 3440.0f, 1440.0f, false},
        // Letterboxed 5:4 window presenting 16:9 Hybrid canvas
        {"16:9",  400.0f, 428.0f, 1280.0f, 1024.0f, false},
        // Swapped: large top screen on the right, small bottom screen on the left
        {"16:9",  400.0f, 428.0f, 1920.0f, 1080.0f, true},
    };

    for (const WinCase &c : cases) {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.widescreen_shape = c.shape;
        in.top_width = c.top_w;
        in.bottom_width = c.bot_w;
        in.swap_screens = c.swap;

        const ScreenLayoutResult layout = compute_screen_layout(in);
        const Rect &top_r = layout.rect[0];
        const Rect &bot_r = layout.rect[1];
        const float margin = std::max(0.0f, (c.bot_w - float(BOTTOM_WIDTH)) * 0.5f);

        // Logical-space checks: center always maps to (160, 120), left/right edges clamp cleanly.
        float tx = -1.0f, ty = -1.0f;
        CHECK(map_touch(layout, bot_r.x, bot_r.y, tx, ty));
        CHECK(approx(tx, 0.0f, 1e-2f) && approx(ty, 0.0f, 1e-2f));

        CHECK(map_touch(layout, bot_r.x + bot_r.w * 0.5f, bot_r.y + bot_r.h * 0.5f, tx, ty));
        CHECK(approx(tx, float(BOTTOM_WIDTH) * 0.5f, 1e-2f) && approx(ty, float(SCREEN_HEIGHT) * 0.5f, 1e-2f));

        // Centered 4:3 touch area inside widened bottom screen maps 1:1 (quarter & three-quarter points).
        const float nx_quarter = (margin + 80.0f) / c.bot_w;
        CHECK(map_touch(layout, bot_r.x + bot_r.w * nx_quarter, bot_r.y + bot_r.h * 0.75f, tx, ty));
        CHECK(approx(tx, 80.0f, 0.1f) && approx(ty, 180.0f, 0.1f));

        // 1 ULP inside right/bottom edge must still map cleanly into [0, 320) x [0, 240).
        const float edge_x = std::nextafter(bot_r.x + bot_r.w, bot_r.x);
        const float edge_y = std::nextafter(bot_r.y + bot_r.h, bot_r.y);
        CHECK(map_touch(layout, edge_x, edge_y, tx, ty));
        CHECK(tx >= float(BOTTOM_WIDTH - 1) && tx < float(BOTTOM_WIDTH));
        CHECK(ty >= float(SCREEN_HEIGHT - 1) && ty < float(SCREEN_HEIGHT));

        // Widened side margins clamp cleanly to 0 and 319.9999.
        if (margin > 4.0f) {
            CHECK(map_touch(layout, bot_r.x + bot_r.w * (margin * 0.5f / c.bot_w), bot_r.y + bot_r.h * 0.5f, tx, ty));
            CHECK(approx(tx, 0.0f, 1e-3f));
            CHECK(map_touch(layout, bot_r.x + bot_r.w * ((c.bot_w - margin * 0.5f) / c.bot_w), bot_r.y + bot_r.h * 0.5f,
                            tx, ty));
            CHECK(tx >= float(BOTTOM_WIDTH) - 1e-2f && tx < float(BOTTOM_WIDTH));
            // how far beside the 4:3 area they are, in its pixels
            int16_t beside = 99;
            CHECK(map_touch(layout, bot_r.x + bot_r.w * (margin * 0.5f / c.bot_w), bot_r.y + bot_r.h * 0.5f, tx, ty, &beside));
            CHECK(std::abs(beside + margin * 0.5f) <= 1.0f);
            CHECK(map_touch(layout, bot_r.x + bot_r.w * ((c.bot_w - margin * 0.5f) / c.bot_w), bot_r.y + bot_r.h * 0.5f,
                            tx, ty, &beside));
            CHECK(std::abs(beside - margin * 0.5f) <= 1.0f);
            CHECK(map_touch(layout, bot_r.x + bot_r.w * 0.5f, bot_r.y + bot_r.h * 0.5f, tx, ty, &beside) && beside == 0);
        }

        // Top screen center, gap between screens, and outside canvas must never register as touch.
        CHECK(!map_touch(layout, top_r.x + top_r.w * 0.5f, top_r.y + top_r.h * 0.5f, tx, ty));
        // the small screen is on the left (wide_side = left, the default)
        const Rect &left_r = c.swap ? bot_r : top_r;
        const Rect &right_r = c.swap ? top_r : bot_r;
        CHECK(!map_touch(layout, (left_r.x + left_r.w + right_r.x) * 0.5f, layout.h * 0.5f, tx, ty));
        CHECK(!map_touch(layout, -1.0f, -1.0f, tx, ty));
        CHECK(!map_touch(layout, layout.w, layout.h, tx, ty));

        // Full window-pixel -> letterbox -> bottom-screen pipeline.
        const float scale = std::min(c.win_w / layout.w, c.win_h / layout.h);
        const float vp_x = (c.win_w - layout.w * scale) * 0.5f;
        const float vp_y = (c.win_h - layout.h * scale) * 0.5f;
        const float wx_pt = vp_x + (bot_r.x + bot_r.w * nx_quarter) * scale;
        const float wy_pt = vp_y + (bot_r.y + bot_r.h * 0.75f) * scale;
        CHECK(map_window_touch(layout, c.win_w, c.win_h, wx_pt, wy_pt, tx, ty));
        CHECK(approx(tx, 80.0f, 0.25f));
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
    // Stacked: vertical non-overlapping (Top above Bottom, with widened Bottom 428)
    {
        ScreenLayoutInput in;
        in.layout = "stacked";
        in.top_width = 400.0f;
        in.bottom_width = 428.0f;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, 428.0f) && approx(r.h, 480.0f));
        CHECK(!rects_overlap(r.rect[0], r.rect[1]));
        CHECK(approx(r.rect[0].y, 0.0f) && approx(r.rect[1].y, 240.0f));
        float tx = 0, ty = 0;
        CHECK(map_touch(r, r.rect[1].x + 214.0f, r.rect[1].y + 120.0f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.1f) && approx(ty, 120.0f, 0.1f));
    }

    // Side by side: equal height, non-overlapping
    {
        ScreenLayoutInput in;
        in.layout = "side-by-side";
        in.top_width = 400.0f;
        in.bottom_width = 428.0f;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, 832.0f) && approx(r.h, 240.0f));
        CHECK(!rects_overlap(r.rect[0], r.rect[1]));
        CHECK(approx(r.rect[0].h, 240.0f) && approx(r.rect[1].h, 240.0f));
    }

    // Single with Bottom primary (16:9 428x240) + Top PiP occlusion, and Swapped Single
    {
        ScreenLayoutInput in;
        in.layout = "single";
        in.top_width = 400.0f;
        in.bottom_width = 428.0f;
        in.pip = false;
        const ScreenLayoutResult main_only = compute_screen_layout(in);
        CHECK(!main_only.shown[0] && main_only.shown[1]);
        CHECK(approx(main_only.w, 428.0f) && approx(main_only.h, 240.0f));
        float tx = 0, ty = 0;
        CHECK(map_touch(main_only, 214.0f, 120.0f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.1f) && approx(ty, 120.0f, 0.1f));

        // Default single with Top PiP in top-left: Top PiP occludes touch directly beneath it.
        in.pip = true;
        in.pip_spot = "top-left";
        in.pip_size = 36;
        const ScreenLayoutResult with_pip = compute_screen_layout(in);
        CHECK(with_pip.first == 1 && with_pip.framed && with_pip.shown[0] && with_pip.shown[1]);
        check_rect_in_canvas(with_pip.rect[0], with_pip.w, with_pip.h);
        CHECK(!map_touch(with_pip, with_pip.rect[0].x + 2.0f, with_pip.rect[0].y + 2.0f, tx, ty));
        CHECK(map_touch(with_pip, with_pip.rect[1].x + with_pip.rect[1].w - 4.0f,
                        with_pip.rect[1].y + with_pip.rect[1].h - 4.0f, tx, ty));

        // Swapped single: Top is big (400x240), Bottom is movable PiP (or hidden when pip=false).
        in.swap_screens = true;
        in.pip = false;
        const ScreenLayoutResult swapped_hidden = compute_screen_layout(in);
        CHECK(swapped_hidden.shown[0] && !swapped_hidden.shown[1] && approx(swapped_hidden.w, 400.0f));
        CHECK(!map_touch(swapped_hidden, 200.0f, 120.0f, tx, ty));

        in.pip = true;
        in.pip_spot = "custom";
        in.pip_x = 95.0f;
        in.pip_y = 95.0f;
        const ScreenLayoutResult swapped_pip = compute_screen_layout(in);
        CHECK(swapped_pip.first == 0 && swapped_pip.shown[0] && swapped_pip.shown[1] && swapped_pip.framed);
        check_rect_in_canvas(swapped_pip.rect[1], swapped_pip.w, swapped_pip.h);
        CHECK(map_touch(swapped_pip, swapped_pip.rect[1].x + swapped_pip.rect[1].w * 0.5f,
                        swapped_pip.rect[1].y + swapped_pip.rect[1].h * 0.5f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.2f) && approx(ty, 120.0f, 0.2f));
    }
}

static void test_active_screen_tracker_hysteresis() {
    ActiveScreenTracker tr;
    CHECK(!tr.top_3d_focus);

    // Overworld (bottom 3D only), pure 2D (title/menus), and both-3D all stay on Bottom focus.
    CHECK(!tr.update(false, true) && !tr.top_3d_focus);
    CHECK(!tr.update(false, false) && !tr.top_3d_focus);
    CHECK(!tr.update(true, true) && !tr.top_3d_focus);

    // Single-frame Top-3D glitch must NOT promote Top (prevents transition flicker).
    CHECK(!tr.update(true, false) && !tr.top_3d_focus);
    CHECK(!tr.update(false, true) && !tr.top_3d_focus);
    CHECK(!tr.update(true, false) && !tr.top_3d_focus);
    CHECK(!tr.update(false, false) && !tr.top_3d_focus);

    // Sustained Top-3D Hissatsu (2 consecutive frames of top_3d && !bottom_3d) promotes Top.
    CHECK(!tr.update(true, false) && !tr.top_3d_focus);
    CHECK(tr.update(true, false) && tr.top_3d_focus);
    CHECK(!tr.update(true, false) && tr.top_3d_focus);

    // 1-frame and 2-frame fadeouts/flashes inside Hissatsu must NOT revert to Bottom.
    CHECK(!tr.update(false, false) && tr.top_3d_focus);
    CHECK(!tr.update(false, false) && tr.top_3d_focus);
    CHECK(!tr.update(true, false) && tr.top_3d_focus);

    // 1-frame bottom-3D glitch inside Hissatsu must NOT revert either.
    CHECK(!tr.update(false, true) && tr.top_3d_focus);
    CHECK(!tr.update(true, false) && tr.top_3d_focus);

    // Returning to Overworld / 4v4 pitch (3 consecutive bottom-3D frames) reverts to Bottom cleanly.
    CHECK(!tr.update(false, true) && tr.top_3d_focus);
    CHECK(!tr.update(false, true) && tr.top_3d_focus);
    CHECK(tr.update(false, true) && !tr.top_3d_focus);

    // Re-enter Top-3D and verify pure-2D menu exit also reverts cleanly after 3 frames.
    CHECK(!tr.update(true, false));
    CHECK(tr.update(true, false) && tr.top_3d_focus);
    CHECK(!tr.update(false, false) && tr.top_3d_focus);
    CHECK(!tr.update(false, false) && tr.top_3d_focus);
    CHECK(tr.update(false, false) && !tr.top_3d_focus);

    // reset() returns cleanly to Bottom primary.
    CHECK(!tr.update(true, false));
    CHECK(tr.update(true, false) && tr.top_3d_focus);
    tr.reset();
    CHECK(!tr.top_3d_focus && tr.streak == 0);
}

// No 3D anywhere: the screen with a picture goes big when the other is solid black (IE3's Level-5
// logo and "Now Loading" on the top screen); both black keeps the layout as it is.
static void test_active_screen_tracker_follows_the_picture() {
    ActiveScreenTracker tr;
    // logo on top, bottom black: top after 2 frames
    CHECK(!tr.update(false, false, false, true) && !tr.top_3d_focus);
    CHECK(tr.update(false, false, false, true) && tr.top_3d_focus);
    // the fade to black between logos: both black, nothing moves
    for (int i = 0; i < 6; i++) CHECK(!tr.update(false, false, true, true) && tr.top_3d_focus);
    // the opening movie on the bottom screen, top black: bottom after 3 frames
    CHECK(!tr.update(false, false, true, false) && tr.top_3d_focus);
    CHECK(!tr.update(false, false, true, false) && tr.top_3d_focus);
    CHECK(tr.update(false, false, true, false) && !tr.top_3d_focus);
    // GO: a match fades to black as it starts, under its score, and comes back: the score does not go big
    tr.reset(), tr.picture_frames = 20;
    for (int i = 0; i < 15; i++) CHECK(!tr.update(false, false, false, true) && !tr.top_3d_focus);
    CHECK(!tr.update(false, true) && !tr.top_3d_focus);
    for (int i = 0; i < 20; i++) CHECK(tr.update(false, false, false, true) == (i == 19)); // it lasts: a logo
    // (pictures that waited do not count for a scene in 3D on top)
    tr.reset();
    for (int i = 0; i < 10; i++) CHECK(!tr.update(false, false, false, true));
    CHECK(!tr.update(true, false) && tr.update(true, false) && tr.top_3d_focus);
    tr.reset(), tr.picture_frames = 2;
    // title screen, a picture on both: bottom stays
    for (int i = 0; i < 6; i++) CHECK(!tr.update(false, false, false, false) && !tr.top_3d_focus);
    // 3D still decides when there is some: bottom 3D with a black top keeps the bottom
    for (int i = 0; i < 6; i++) CHECK(!tr.update(false, true, true, false) && !tr.top_3d_focus);
    // and a black bottom does not pull the focus away from bottom 3D (3D wins over the picture rule)
    for (int i = 0; i < 6; i++) CHECK(!tr.update(false, true, false, true) && !tr.top_3d_focus);
}

static void test_dynamic_top_3d_focus_layouts() {
    float tx = 0.0f, ty = 0.0f;

    // 1. Overworld: Bottom 16:9 (428x240) big, Top 5:3 (400x240) small, touch maps 1:1 to Bottom.
    {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.small_left = false; // the primary screen on the left (wide_side = right)
        in.widescreen_shape = "16:9";
        in.top_width = 400.0f;
        in.bottom_width = 428.0f;
        in.top_3d_focus = false;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(r.first == 1 && !rects_overlap(r.rect[0], r.rect[1]));
        CHECK(r.rect[1].h > r.rect[0].h && r.rect[1].x + r.rect[1].w < r.rect[0].x);
        CHECK(approx(r.rect[1].w / r.rect[1].h, 428.0f / 240.0f));
        CHECK(approx(r.rect[0].w / r.rect[0].h, 400.0f / 240.0f));
        CHECK(map_touch(r, r.rect[1].x + r.rect[1].w * 0.5f, r.rect[1].y + r.rect[1].h * 0.5f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.1f) && approx(ty, 120.0f, 0.1f));
        CHECK(!map_touch(r, r.rect[0].x + r.rect[0].w * 0.5f, r.rect[0].y + r.rect[0].h * 0.5f, tx, ty));
    }

    // 2. Hissatsu Hybrid 16:9 & 21:9: Top big (428x240 / 560x240), Bottom small 4:3 (320x240).
    for (const auto &[shape, top_w, exp_w] :
         std::initializer_list<std::tuple<const char *, float, float>>{{"16:9", 428.0f, 640.0f},
                                                                       {"21:9", 560.0f, 840.0f}}) {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.small_left = false; // the primary screen on the left (wide_side = right)
        in.widescreen_shape = shape;
        in.top_width = top_w;
        in.bottom_width = 320.0f;
        in.top_3d_focus = true;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(approx(r.w, exp_w) && approx(r.h, 360.0f));
        CHECK(r.first == 0 && r.shown[0] && r.shown[1] && !r.framed);
        check_rect_in_canvas(r.rect[0], r.w, r.h);
        check_rect_in_canvas(r.rect[1], r.w, r.h);
        CHECK(!rects_overlap(r.rect[0], r.rect[1]));
        CHECK(r.rect[0].h > r.rect[1].h && r.rect[0].x + r.rect[0].w < r.rect[1].x);
        CHECK(approx(r.rect[0].w / r.rect[0].h, top_w / 240.0f));
        CHECK(approx(r.rect[1].w / r.rect[1].h, 320.0f / 240.0f));
        // Touch strictly maps to small Bottom rect, never to big Top rect.
        CHECK(!map_touch(r, r.rect[0].x + r.rect[0].w * 0.5f, r.rect[0].y + r.rect[0].h * 0.5f, tx, ty));
        CHECK(map_touch(r, r.rect[1].x + r.rect[1].w * 0.25f, r.rect[1].y + r.rect[1].h * 0.75f, tx, ty));
        CHECK(approx(tx, 80.0f, 0.2f) && approx(ty, 180.0f, 0.2f));
    }

    // 3. Hissatsu Single 16:9 & 21:9: Top fills canvas, Bottom is interactive PiP.
    for (float top_w : {428.0f, 560.0f}) {
        ScreenLayoutInput in;
        in.layout = "single";
        in.top_width = top_w;
        in.bottom_width = 320.0f;
        in.top_3d_focus = true;
        in.pip = true;
        in.pip_spot = "bottom-right";
        in.pip_size = 30;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(r.first == 0 && r.framed && r.shown[0] && r.shown[1]);
        CHECK(approx(r.w, top_w) && approx(r.h, 240.0f));
        CHECK(approx(r.rect[0].w, top_w) && approx(r.rect[0].h, 240.0f));
        check_rect_in_canvas(r.rect[1], r.w, r.h);
        CHECK(approx(r.rect[1].w / r.rect[1].h, 320.0f / 240.0f));
        // Top-left of Top screen misses touch; center of Bottom PiP maps cleanly to (160, 120).
        CHECK(!map_touch(r, 8.0f, 8.0f, tx, ty));
        CHECK(map_touch(r, r.rect[1].x + r.rect[1].w * 0.5f, r.rect[1].y + r.rect[1].h * 0.5f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.2f) && approx(ty, 120.0f, 0.2f));
    }

    // 4. Pure 2D screens (Title, Save select, Menus): Bottom primary 4:3 (320x240), Top small 5:3 (400x240).
    {
        ScreenLayoutInput in;
        in.layout = "hybrid";
        in.small_left = false; // the primary screen on the left (wide_side = right)
        in.widescreen_shape = "16:9";
        in.top_width = 400.0f;
        in.bottom_width = 320.0f;
        in.top_3d_focus = false;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(r.first == 1 && !rects_overlap(r.rect[0], r.rect[1]));
        CHECK(approx(r.rect[1].w / r.rect[1].h, 320.0f / 240.0f));
        CHECK(approx(r.rect[0].w / r.rect[0].h, 400.0f / 240.0f));
        CHECK(map_touch(r, r.rect[1].x + r.rect[1].w * 0.5f, r.rect[1].y + r.rect[1].h * 0.5f, tx, ty));
        CHECK(approx(tx, 160.0f, 0.1f) && approx(ty, 120.0f, 0.1f));
    }

    // 5. Manual swap_screens toggles cleanly even while top_3d_focus is active.
    for (const char *lay : {"hybrid", "single"}) {
        ScreenLayoutInput in;
        in.layout = lay;
        in.top_width = 428.0f;
        in.bottom_width = 320.0f;
        in.top_3d_focus = true;
        in.swap_screens = true;
        const ScreenLayoutResult r = compute_screen_layout(in);
        CHECK(r.first == 1); // swap_screens inverts active focus back to Bottom big
    }

    // 6. Dedicated multi-space layouts (stacked, side-by-side, second_window) are NEVER overridden by top_3d_focus.
    for (const char *lay : {"stacked", "side-by-side", "second_window"}) {
        ScreenLayoutInput a;
        a.layout = lay;
        a.top_width = 428.0f;
        a.bottom_width = 320.0f;
        a.top_3d_focus = false;
        ScreenLayoutInput b = a;
        b.top_3d_focus = true;
        const ScreenLayoutResult ra = compute_screen_layout(a);
        const ScreenLayoutResult rb = compute_screen_layout(b);
        CHECK(ra.first == rb.first && approx(ra.w, rb.w) && approx(ra.h, rb.h));
        for (int i = 0; i < 2; ++i) {
            CHECK(ra.shown[i] == rb.shown[i]);
            CHECK(approx(ra.rect[i].x, rb.rect[i].x) && approx(ra.rect[i].y, rb.rect[i].y));
            CHECK(approx(ra.rect[i].w, rb.rect[i].w) && approx(ra.rect[i].h, rb.rect[i].h));
        }
    }
}

static void test_is_rgba_solid_black() {
    CHECK(is_rgba_solid_black(nullptr, 320, 240));
    uint8_t dummy[4] = {255, 255, 255, 255};
    CHECK(is_rgba_solid_black(dummy, 0, 240));
    CHECK(is_rgba_solid_black(dummy, 320, 0));

    // All RGB=0 with alpha=255 (typical LCD frame) or alpha=0 -> solid black.
    std::vector<uint8_t> buf(64 * 64 * 4, 0);
    CHECK(is_rgba_solid_black(buf.data(), 64, 64));
    for (size_t i = 0; i < 64 * 64; ++i) buf[i * 4 + 3] = 255;
    CHECK(is_rgba_solid_black(buf.data(), 64, 64));

    // Any single lit RGB channel anywhere (probed corners/center or arbitrary interior pixel) -> not black.
    const size_t positions[] = {0, 64 * 64 / 4, 64 * 64 / 2, (64 * 64 * 3) / 4, 64 * 64 - 1, 13 * 64 + 7};
    for (size_t pos : positions) {
        for (int ch = 0; ch < 3; ++ch) {
            buf[pos * 4 + ch] = 1;
            CHECK(!is_rgba_solid_black(buf.data(), 64, 64));
            buf[pos * 4 + ch] = 0;
        }
    }
    CHECK(is_rgba_solid_black(buf.data(), 64, 64));
}

static void test_blank_pip_tracker_hysteresis() {
    BlankPipTracker tr;
    CHECK(!tr.hidden && tr.blank_streak == 0);

    // 1 solid-black frame must NOT hide (prevents 1-frame transition flicker).
    CHECK(!tr.update(true, true, false, 1) && !tr.hidden && tr.blank_streak == 1);
    CHECK(!tr.update(false, true, false, 1) && !tr.hidden && tr.blank_streak == 0);

    // 2 consecutive solid-black frames hide on frame 2; further black frames keep hidden without re-firing.
    CHECK(!tr.update(true, true, false, 1) && !tr.hidden);
    CHECK(tr.update(true, true, false, 1) && tr.hidden);
    CHECK(!tr.update(true, true, false, 1) && tr.hidden);

    // Immediate unhide (0-frame latency) on the VERY FIRST non-black frame.
    CHECK(tr.update(false, true, false, 1) && !tr.hidden && tr.blank_streak == 0);
    CHECK(!tr.update(false, true, false, 1) && !tr.hidden);

    // Never hides while user is dragging/resizing/hovering/editing PiP.
    for (int i = 0; i < 6; ++i) CHECK(!tr.update(true, true, true, 1) && !tr.hidden);
    // Once interaction stops, requires full 2-frame streak again.
    CHECK(!tr.update(true, true, false, 1) && !tr.hidden);
    CHECK(tr.update(true, true, false, 1) && tr.hidden);
    // Starting interaction while hidden unhides immediately.
    CHECK(tr.update(true, true, true, 1) && !tr.hidden);

    // Never hides outside Single layout (Stacked, Side-by-Side, Hybrid, Second Window, or pip=false).
    for (int i = 0; i < 6; ++i) CHECK(!tr.update(true, false, false, 1) && !tr.hidden);
    // Leaving Single layout while hidden unhides immediately.
    CHECK(!tr.update(true, true, false, 1));
    CHECK(tr.update(true, true, false, 1) && tr.hidden);
    CHECK(tr.update(true, false, false, 1) && !tr.hidden);

    // Switching secondary screen identity (e.g. Bottom -> Top after Hissatsu) unhides & restarts streak.
    CHECK(!tr.update(true, true, false, 1));
    CHECK(tr.update(true, true, false, 1) && tr.hidden);
    CHECK(tr.update(false, true, false, 0) && !tr.hidden);
    CHECK(!tr.update(true, true, false, 1));
    CHECK(tr.update(true, true, false, 1) && tr.hidden);
    // Even if the newly swapped screen happens to be black on frame 1, streak restarts cleanly.
    CHECK(tr.update(true, true, false, 0) && !tr.hidden && tr.blank_streak == 1);
    CHECK(tr.update(true, true, false, 0) && tr.hidden);

    tr.reset();
    CHECK(!tr.hidden && tr.blank_streak == 0 && tr.tracked_screen == -1);

    // The window waits for a second of black (30 of the game's frames): a short cut between two scenes hides nothing.
    tr.hide_frames = 30;
    for (int i = 0; i < 29; ++i) CHECK(!tr.update(true, true, false, 1) && !tr.hidden);
    CHECK(!tr.update(false, true, false, 1) && tr.blank_streak == 0);
    for (int i = 0; i < 29; ++i) CHECK(!tr.update(true, true, false, 1));
    CHECK(tr.update(true, true, false, 1) && tr.hidden);
}

static void test_hide_blank_pip_layout_and_touch() {
    float tx = 0.0f, ty = 0.0f;

    // 1. Promoted Top-3D Hissatsu in Single 16:9: hide_blank_pip hides Bottom PiP cleanly with unchanged canvas
    //    and rejects all clicks (including directly over the former Bottom PiP rect) so touch never misfires.
    {
        ScreenLayoutInput base;
        base.layout = "single";
        base.top_width = 428.0f;
        base.bottom_width = 320.0f;
        base.top_3d_focus = true;
        base.pip = true;
        base.pip_spot = "bottom-right";
        base.pip_size = 30;
        const ScreenLayoutResult shown = compute_screen_layout(base);
        CHECK(shown.first == 0 && shown.framed && shown.shown[0] && shown.shown[1]);

        ScreenLayoutInput hidden_in = base;
        hidden_in.hide_blank_pip = true;
        const ScreenLayoutResult hidden = compute_screen_layout(hidden_in);
        CHECK(hidden.first == 0 && hidden.framed && hidden.shown[0] && !hidden.shown[1]);
        CHECK(approx(hidden.w, shown.w) && approx(hidden.h, shown.h));
        CHECK(approx(hidden.rect[0].w, 428.0f) && approx(hidden.rect[0].h, 240.0f));
        // Clicking where Bottom PiP used to be or anywhere on Top must NOT register touch.
        CHECK(!map_touch(hidden, shown.rect[1].x + shown.rect[1].w * 0.5f,
                         shown.rect[1].y + shown.rect[1].h * 0.5f, tx, ty));
        CHECK(!map_touch(hidden, 214.0f, 120.0f, tx, ty));
        CHECK(!map_window_touch(hidden, 1280.0f, 720.0f, 1180.0f, 650.0f, tx, ty));
    }

    // 2. Bottom primary in Single 16:9 with blank Top PiP hidden: touches under the hidden Top PiP pass through!
    {
        ScreenLayoutInput in;
        in.layout = "single";
        in.top_width = 400.0f;
        in.bottom_width = 428.0f;
        in.top_3d_focus = false;
        in.pip = true;
        in.pip_spot = "bottom-right";
        in.pip_size = 30;
        in.hide_blank_pip = false;
        const ScreenLayoutResult shown = compute_screen_layout(in);
        CHECK(shown.first == 1 && shown.shown[0] && shown.shown[1]);
        CHECK(!map_touch(shown, shown.rect[0].x + shown.rect[0].w * 0.5f,
                         shown.rect[0].y + shown.rect[0].h * 0.5f, tx, ty));

        in.hide_blank_pip = true;
        const ScreenLayoutResult hidden = compute_screen_layout(in);
        CHECK(hidden.first == 1 && !hidden.shown[0] && hidden.shown[1]);
        CHECK(map_touch(hidden, shown.rect[0].x + shown.rect[0].w * 0.5f,
                        shown.rect[0].y + shown.rect[0].h * 0.5f, tx, ty));
    }

    // 3. Non-Single layouts NEVER hide any screen even if hide_blank_pip is true.
    for (const char *lay : {"hybrid", "stacked", "side-by-side", "second_window"}) {
        ScreenLayoutInput a;
        a.layout = lay;
        a.widescreen_shape = "16:9";
        a.top_width = 428.0f;
        a.bottom_width = 320.0f;
        a.top_3d_focus = true;
        a.pip = true;
        a.hide_blank_pip = false;
        ScreenLayoutInput b = a;
        b.hide_blank_pip = true;
        const ScreenLayoutResult ra = compute_screen_layout(a);
        const ScreenLayoutResult rb = compute_screen_layout(b);
        CHECK(ra.first == rb.first && approx(ra.w, rb.w) && approx(ra.h, rb.h));
        for (int i = 0; i < 2; ++i) {
            CHECK(ra.shown[i] == rb.shown[i]);
            CHECK(approx(ra.rect[i].x, rb.rect[i].x) && approx(ra.rect[i].y, rb.rect[i].y));
            CHECK(approx(ra.rect[i].w, rb.rect[i].w) && approx(ra.rect[i].h, rb.rect[i].h));
        }
    }
}

static void test_present_needs_even() {
    CHECK(present_needs_even(240.0f, 540.0f));   // stacked in 1080 rows: x2.25
    CHECK(present_needs_even(240.0f, 600.0f));   // x2.5
    CHECK(!present_needs_even(240.0f, 480.0f));  // whole
    CHECK(!present_needs_even(240.0f, 480.4f));  // rounding
    CHECK(!present_needs_even(480.0f, 960.0f));
    CHECK(!present_needs_even(240.0f, 240.0f));
    CHECK(!present_needs_even(720.0f, 540.0f)); // larger than its area
    CHECK(!present_needs_even(0.0f, 540.0f));
    CHECK(!present_needs_even(240.0f, 0.0f));
}

static void test_present_minifies() {
    // The inset: the 400x240 top screen drawn in about 340x200 window pixels.
    CHECK(present_minifies(400.0f, 240.0f, 340.0f, 200.0f));
    // A x4 frame (1600x960) in a 1080p screen area smaller than it.
    CHECK(present_minifies(1600.0f, 960.0f, 1440.0f, 864.0f));
    // Magnified or exact: the chosen filter stays.
    CHECK(!present_minifies(400.0f, 240.0f, 1600.0f, 960.0f));
    CHECK(!present_minifies(800.0f, 480.0f, 800.0f, 480.0f));
    CHECK(!present_minifies(800.0f, 480.0f, 799.6f, 479.6f)); // rounding is not minification
    // Degenerate sizes never switch the filter.
    CHECK(!present_minifies(0.0f, 240.0f, 100.0f, 100.0f));
    CHECK(!present_minifies(400.0f, 240.0f, 0.0f, 0.0f));
    CHECK(!present_minifies(400.0f, 240.0f, -5.0f, 10.0f));
}

static void test_present_needs_linear() {
    // Only a screen drawn smaller than its native size goes linear: the 400x240 top screen in the
    // inset (about 340x200 pixels), whatever the 3D resolution it was rendered at.
    CHECK(present_needs_linear(400.0f, 240.0f, 340.0f, 200.0f));
    CHECK(present_needs_linear(320.0f, 240.0f, 300.0f, 225.0f));
    // A x4 frame (1712x960) of the 16:9 bottom screen in a 1088x610 hybrid area, or in a 1632x915
    // window, is larger than its area but every native pixel still gets a window pixel: the
    // chosen filter stays, so sprites are not blurred.
    CHECK(present_minifies(1712.0f, 960.0f, 1088.0f, 610.0f));
    CHECK(!present_needs_linear(428.0f, 240.0f, 1088.0f, 610.0f));
    CHECK(!present_needs_linear(428.0f, 240.0f, 1632.0f, 915.0f));
    // x3 (1284 wide) in a 1280-pixel fullscreen hybrid screen: no longer a whole-frame blur.
    CHECK(present_minifies(1284.0f, 720.0f, 1280.0f, 718.0f));
    CHECK(!present_needs_linear(428.0f, 240.0f, 1280.0f, 718.0f));
    // native size exactly, or rounding: chosen filter
    CHECK(!present_needs_linear(400.0f, 240.0f, 399.6f, 239.6f));
    CHECK(!present_needs_linear(0.0f, 240.0f, 100.0f, 100.0f));
}

// As on the DS games: Widescreen on means one screen large with the other small over it (Single
// screen and its small screen); the chosen layout applies with Widescreen off or a second window.
static void test_effective_layout_follows_widescreen() {
    for (const char *layout : {"stacked", "side-by-side", "single", "hybrid"}) {
        for (const char *shape : {"16:10", "16:9", "21:9"}) CHECK(effective_screen_layout(layout, shape, false) == "single");
        CHECK(effective_screen_layout(layout, "off", false) == layout);
        CHECK(effective_screen_layout(layout, "16:9", true) == layout);
    }
    // the widescreen canvas keeps the widened large screen and a small screen over it, movable
    ScreenLayoutInput in;
    in.layout = effective_screen_layout("hybrid", "16:9", false);
    in.widescreen_shape = "16:9";
    in.bottom_width = 428.0f;
    in.pip_spot = "custom";
    in.pip_x = 10.0f;
    in.pip_y = 10.0f;
    ScreenLayoutResult r = compute_screen_layout(in);
    CHECK(r.framed && r.first == 1 && r.shown[0] && r.shown[1]);
    CHECK(approx(r.w, 428.0f) && approx(r.h, 240.0f));
    CHECK(approx(r.rect[0].x, 42.8f) && approx(r.rect[0].y, 24.0f));
}

static bool apart(const Rect &a, const Rect &b) {
    return a.x + a.w <= b.x + 1e-3f || b.x + b.w <= a.x + 1e-3f || a.y + a.h <= b.y + 1e-3f || b.y + b.h <= a.y + 1e-3f;
}

// A menu is a 4:3 page: in a wide window nothing of it is under the small screen.
static void test_small_screen_beside_a_page() {
    for (const char *shape : {"16:10", "16:9", "21:9"}) {
        for (const int size : {10, 30, 45}) {
            ScreenLayoutInput in;
            in.layout = "single";
            in.widescreen_shape = shape;
            in.pip_size = size;
            const ScreenLayoutResult r = compute_screen_layout(in);
            CHECK(approx(r.w, shape_width(shape)) && r.first == 1 && r.shown[0]);
            check_rect_in_canvas(r.rect[0], r.w, r.h);
            check_rect_in_canvas(r.rect[1], r.w, r.h);
            CHECK(apart(r.rect[0], r.rect[1]));
            CHECK(r.rect[1].w >= 320.0f * kSmallest - 1e-2f && approx(r.rect[1].w / r.rect[1].h, 4.0f / 3.0f));
            CHECK(approx(r.rect[0].w / r.rect[0].h, 400.0f / 240.0f, 1e-2f));
            float tx = 0, ty = 0; // the last button of the page answers where it is drawn
            CHECK(map_touch(r, r.rect[1].x + r.rect[1].w * 0.95f, r.rect[1].y + r.rect[1].h * 0.95f, tx, ty));
            CHECK(approx(tx, 304.0f, 0.1f) && approx(ty, 228.0f, 0.1f));

            in.hide_blank_pip = true; // no small screen: the page in the middle, whole
            const ScreenLayoutResult alone = compute_screen_layout(in);
            CHECK(approx(alone.rect[1].w, 320.0f) && approx(alone.rect[1].x, (r.w - 320.0f) / 2));
        }
    }
    ScreenLayoutInput in;
    in.layout = "single";
    in.widescreen_shape = "16:9";
    in.pip_spot = "bottom-left"; // the player's place: the page goes to the other side
    ScreenLayoutResult r = compute_screen_layout(in);
    CHECK(approx(r.rect[0].x, 4.0f) && approx(r.rect[0].h, 72.0f) && apart(r.rect[0], r.rect[1]));
    in.pip_spot = "middle-right";
    in.pip_size = 60; // too large to be avoided: nothing moves
    r = compute_screen_layout(in);
    CHECK(approx(r.rect[1].w, 320.0f) && approx(r.rect[1].x, 54.0f));
}

// A dialogue under the small screen: it goes up, and comes back after the scene.
static void test_small_screen_leaves_the_text() {
    ScreenLayoutInput in;
    in.layout = "single";
    in.widescreen_shape = "16:9";
    in.bottom_width = 428.0f;
    const Rect home = compute_screen_layout(in).rect[0];
    CHECK(home.y > 150.0f);
    in.pip_up = 1.0f;
    Rect r = compute_screen_layout(in).rect[0];
    CHECK(approx(r.x, home.x) && approx(r.y, 4.0f) && approx(r.w, home.w) && approx(r.h, home.h));
    in.pip_size = 60; // a large one gets smaller up there
    r = compute_screen_layout(in).rect[0];
    CHECK(r.y + r.h <= kReadingTop && approx(r.x + r.w, 424.0f));
    in.pip_spot = "custom"; // a place the player chose stays
    const Rect chosen = compute_screen_layout(in).rect[0];
    in.pip_up = 0.0f;
    CHECK(approx(chosen.y, compute_screen_layout(in).rect[0].y));
    in.pip_spot = "bottom-right";
    in.pip_up = 1.0f;
    in.top_3d_focus = true; // the bottom screen is the small one
    CHECK(compute_screen_layout(in).rect[1].y > 80.0f);

    constexpr float dt = 1.0f / 60.0f;
    SmallScreenLift lift;
    CHECK(!lift.update(dt, false) && lift.up() == 0.0f);
    const auto run = [&](float seconds, bool reading) {
        for (float t = 0; t < seconds; t += dt) {
            const float was = lift.up();
            lift.update(dt, reading);
            CHECK(std::fabs(lift.up() - was) < 0.15f);
        }
    };
    run(0.4f, true);
    CHECK(lift.up() == 1.0f);
    run(0.4f, false); // between two lines
    CHECK(lift.up() == 1.0f);
    run(0.2f, true);
    run(1.2f, false);
    CHECK(lift.up() == 0.0f);
    SmallScreenLift loaded;
    CHECK(loaded.update(dt, true) && loaded.up() == 1.0f);
}

// Inazuma Eleven GO: a screen that widens for its 3D, or not, moves neither the other nor itself
static void test_fixed_places() {
    for (const char *lay : {"stacked", "side-by-side", "second_window"})
        for (const char *shape : {"off", "16:10", "16:9", "21:9"}) {
            ScreenLayoutInput in;
            in.layout = lay, in.widescreen_shape = shape, in.fixed_places = true;
            const float wide[2] = {std::max(400.0f, shape_width(shape)), std::max(320.0f, shape_width(shape))};
            in.top_width = 400, in.bottom_width = 320;
            const ScreenLayoutResult a = compute_screen_layout(in);
            for (int which = 1; which < 4; which++) {
                in.top_width = which & 1 ? wide[0] : 400, in.bottom_width = which & 2 ? wide[1] : 320;
                const ScreenLayoutResult b = compute_screen_layout(in);
                CHECK(b.w == a.w && b.h == a.h && b.first == a.first);
                for (int i = 0; i < 2; i++) {
                    if (!a.shown[i]) continue;
                    CHECK(b.shown[i] && b.rect[i].y == a.rect[i].y && b.rect[i].h == a.rect[i].h);
                    CHECK(b.rect[i].x + b.rect[i].w / 2 == a.rect[i].x + a.rect[i].w / 2);
                    CHECK(b.rect[i].x >= 0 && b.rect[i].x + b.rect[i].w <= b.w);
                }
            }
        }
}

int main() {
    test_fixed_places();
    test_hybrid_geometry_across_widescreen_shapes();
    test_effective_layout_follows_widescreen();
    test_hybrid_touch_mapping_exactness();
    test_other_layouts_and_pip();
    test_active_screen_tracker_hysteresis();
    test_active_screen_tracker_follows_the_picture();
    test_dynamic_top_3d_focus_layouts();
    test_is_rgba_solid_black();
    test_blank_pip_tracker_hysteresis();
    test_hide_blank_pip_layout_and_touch();
    test_small_screen_beside_a_page();
    test_small_screen_leaves_the_text();
    test_present_needs_even();
    test_present_minifies();
    test_present_needs_linear();
    std::printf("test_screen_layout: all checks passed\n");
    return 0;
}
