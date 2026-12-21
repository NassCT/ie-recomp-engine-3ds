// Standalone Release-active unit tests for the 3DS Pause Menu > Controls visual diagram geometry.

#include "frontend/controls_diagram.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using namespace frontend;
using namespace frontend::pause_menu;

static bool approx(float a, float b, float eps = 1e-2f) { return std::fabs(a - b) <= eps; }

static void check_inside(const DiagramRect &inner, const DiagramRect &outer, float eps = 1e-3f) {
    CHECK(inner.w > 0.0f && inner.h > 0.0f);
    CHECK(inner.x >= outer.x - eps);
    CHECK(inner.y >= outer.y - eps);
    CHECK(inner.right() <= outer.right() + eps);
    CHECK(inner.bottom() <= outer.bottom() + eps);
}

static bool point_on_rect_border(const DiagramPoint &p, const DiagramRect &r, float eps = 0.25f) {
    const bool in_x = p.x >= r.x - eps && p.x <= r.right() + eps;
    const bool in_y = p.y >= r.y - eps && p.y <= r.bottom() + eps;
    if (!in_x || !in_y) return false;
    const bool on_lr = std::fabs(p.x - r.x) <= eps || std::fabs(p.x - r.right()) <= eps;
    const bool on_tb = std::fabs(p.y - r.y) <= eps || std::fabs(p.y - r.bottom()) <= eps;
    return on_lr || on_tb;
}

static bool ortho_segments_intersect(DiagramPoint a0, DiagramPoint a1, DiagramPoint b0, DiagramPoint b1,
                                     float eps = 1e-3f) {
    const float ax0 = std::min(a0.x, a1.x), ax1 = std::max(a0.x, a1.x);
    const float ay0 = std::min(a0.y, a1.y), ay1 = std::max(a0.y, a1.y);
    const float bx0 = std::min(b0.x, b1.x), bx1 = std::max(b0.x, b1.x);
    const float by0 = std::min(b0.y, b1.y), by1 = std::max(b0.y, b1.y);
    return ax0 <= bx1 + eps && ax1 >= bx0 - eps && ay0 <= by1 + eps && ay1 >= by0 - eps;
}

static bool segment_enters_rect(DiagramPoint p0, DiagramPoint p1, const DiagramRect &r, float eps = 1e-2f) {
    const float x0 = std::min(p0.x, p1.x), x1 = std::max(p0.x, p1.x);
    const float y0 = std::min(p0.y, p1.y), y1 = std::max(p0.y, p1.y);
    return x0 < r.right() - eps && x1 > r.x + eps && y0 < r.bottom() - eps && y1 > r.y + eps;
}

static void test_visibility_threshold() {
    for (float u : {0.72f, 1.0f, 1.25f, 1.45f}) {
        CHECK(!calc_3ds_diagram_layout(0.0f, 0.0f, 0.0f, u).visible);
        CHECK(!calc_3ds_diagram_layout(10.0f, 20.0f, (kDiagramMinWidthCss - 1.0f) * u, u).visible);
        CHECK(calc_3ds_diagram_layout(10.0f, 20.0f, kDiagramMinWidthCss * u, u).visible);
        CHECK(calc_3ds_diagram_layout(10.0f, 20.0f, 700.0f * u, u).visible);
        // a wide panel keeps the console to a modest size
        const DiagramLayout wide = calc_3ds_diagram_layout(0.0f, 0.0f, 1600.0f * u, u);
        CHECK(wide.stage.w <= kDiagramMaxWidthCss * u + 0.01f);
        CHECK(wide.stage.h <= 440.0f * u);
    }
}

static void test_complete_control_coverage() {
    const DiagramLayout lay = calc_3ds_diagram_layout(24.0f, 40.0f, 686.0f, 1.0f);
    CHECK(lay.visible);

    int seen[CONTROL_COUNT] = {};
    int left_count = 0, right_count = 0;
    float prev_left_y = -1e9f, prev_right_y = -1e9f;

    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const DiagramCallout &c = lay.callouts[i];
        CHECK(c.control >= 0 && c.control < CONTROL_COUNT);
        seen[c.control]++;
        if (c.side == DiagramSide::Left) {
            left_count++;
            CHECK(c.badge.y > prev_left_y);
            prev_left_y = c.badge.bottom();
        } else {
            right_count++;
            CHECK(c.badge.y > prev_right_y);
            prev_right_y = c.badge.bottom();
        }
    }

    CHECK(left_count == 10);
    CHECK(right_count == 8);
    for (int ctrl = 0; ctrl < CONTROL_COUNT; ++ctrl) {
        CHECK(seen[ctrl] == 1);
        const DiagramCallout *found = lay.find_callout(ctrl);
        CHECK(found != nullptr && found->control == ctrl);
    }
    CHECK(lay.find_callout(-1) == nullptr);
    CHECK(lay.find_callout(CONTROL_COUNT) == nullptr);
}

static void test_bounds_aspect_and_zero_overlaps() {
    struct Case {
        float ox, oy, avail_w, u;
    };
    const Case cases[] = {
        {0.0f, 0.0f, 500.0f, 1.0f},
        {32.0f, 80.0f, 686.0f, 1.0588f},
        {16.0f, 40.0f, 360.0f, 0.72f}, // exact 500 * 0.72 threshold
        {48.0f, 64.0f, 998.0f, 1.45f},
        {0.0f, 0.0f, 1600.0f, 1.0f},   // wide window: clamped cleanly and centered
    };

    for (const Case &tc : cases) {
        const DiagramLayout lay = calc_3ds_diagram_layout(tc.ox, tc.oy, tc.avail_w, tc.u);
        CHECK(lay.visible);
        CHECK(lay.stage.w > 0.0f && lay.stage.h > 0.0f);
        CHECK(lay.stage.x >= tc.ox - 1e-3f);
        CHECK(lay.stage.right() <= tc.ox + tc.avail_w + 1e-3f);

        // Shell and screen containment + exact 3DS screen aspect ratios (5:3 top, 4:3 bottom)
        check_inside(lay.lid, lay.stage);
        check_inside(lay.base, lay.stage);
        check_inside(lay.top_bezel, lay.lid);
        check_inside(lay.top_screen, lay.top_bezel);
        check_inside(lay.bottom_bezel, lay.base);
        check_inside(lay.bottom_screen, lay.bottom_bezel);

        CHECK(approx(lay.top_screen.w / lay.top_screen.h, 5.0f / 3.0f, 1e-3f));
        CHECK(approx(lay.bottom_screen.w / lay.bottom_screen.h, 4.0f / 3.0f, 1e-3f));

        constexpr float kSkew = 0.3249f;
        for (int i = 0; i < CONTROL_COUNT; ++i) {
            const DiagramCallout &a = lay.callouts[i];
            check_inside(a.hotspot, lay.stage);
            check_inside(a.badge, lay.stage);

            // Slanted badge corners must also remain inside the stage and outside the console shell.
            const float slant_pad = a.badge.h * 0.5f * kSkew;
            const DiagramRect slanted_box = {a.badge.x - slant_pad, a.badge.y, a.badge.w + slant_pad * 2.0f, a.badge.h};
            check_inside(slanted_box, lay.stage);
            CHECK(!diagram_rects_overlap(slanted_box, lay.lid));
            CHECK(!diagram_rects_overlap(slanted_box, lay.base));

            // Hotspots never overlap either screen or the hinge bar.
            CHECK(!diagram_rects_overlap(a.hotspot, lay.top_screen));
            CHECK(!diagram_rects_overlap(a.hotspot, lay.bottom_screen));
            CHECK(!diagram_rects_overlap(a.hotspot, lay.hinge));

            // Pairwise zero-overlap checks across all hotspots and all badges.
            for (int j = i + 1; j < CONTROL_COUNT; ++j) {
                const DiagramCallout &b = lay.callouts[j];
                CHECK(!diagram_rects_overlap(a.hotspot, b.hotspot));
                CHECK(!diagram_rects_overlap(a.badge, b.badge));
            }
        }
    }
}

static void test_leader_lines_anchors_and_zero_crossings() {
    const DiagramLayout lay = calc_3ds_diagram_layout(20.0f, 30.0f, 686.0f, 1.0f);
    CHECK(lay.visible);

    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const DiagramCallout &a = lay.callouts[i];
        CHECK(a.line_count >= 2 && a.line_count <= 6);

        // Start point attaches cleanly to the facing edge of its callout badge.
        const float expected_x = (a.side == DiagramSide::Left) ? a.badge.right() : a.badge.x;
        CHECK(approx(a.line[0].x, expected_x, 0.15f));
        CHECK(approx(a.line[0].y, a.badge.cy(), 0.15f));

        // End point attaches to the border of its hotspot.
        CHECK(point_on_rect_border(a.line[a.line_count - 1], a.hotspot, 0.25f));

        for (int p = 0; p < a.line_count; ++p) {
            CHECK(lay.stage.contains(a.line[p].x, a.line[p].y));
        }

        // Every segment is strictly orthogonal, non-degenerate, and clear of both screens.
        for (int p = 0; p + 1 < a.line_count; ++p) {
            const DiagramPoint u = a.line[p], v = a.line[p + 1];
            const float dx = std::fabs(u.x - v.x);
            const float dy = std::fabs(u.y - v.y);
            CHECK((dx < 1e-3f && dy > 0.5f) || (dy < 1e-3f && dx > 0.5f));
            CHECK(!segment_enters_rect(u, v, lay.top_screen));
            CHECK(!segment_enters_rect(u, v, lay.bottom_screen));
        }

        // No two distinct callouts' leader lines intersect anywhere.
        for (int j = i + 1; j < CONTROL_COUNT; ++j) {
            const DiagramCallout &b = lay.callouts[j];
            for (int pa = 0; pa + 1 < a.line_count; ++pa) {
                for (int pb = 0; pb + 1 < b.line_count; ++pb) {
                    if (ortho_segments_intersect(a.line[pa], a.line[pa + 1], b.line[pb], b.line[pb + 1])) {
                        std::fprintf(stderr, "Leader line crossing: control %d seg %d vs control %d seg %d\n",
                                     a.control, pa, b.control, pb);
                        std::abort();
                    }
                }
            }
        }
    }
}

int main() {
    test_visibility_threshold();
    test_complete_control_coverage();
    test_bounds_aspect_and_zero_overlaps();
    test_leader_lines_anchors_and_zero_crossings();
    std::printf("test_controls_diagram: all checks passed\n");
    return 0;
}
