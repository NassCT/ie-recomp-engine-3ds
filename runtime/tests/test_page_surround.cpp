// The page of a game in a wide window: the columns it draws on, and the bands that carry its edges on.
#include "../src/frontend/page_surround.h"
#include "../src/video/page_columns.h"

#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++; \
    } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

static void columns() {
    float left = -1, right = -1;
    pica::PageColumns page;
    page.finish(left, right); // nothing drawn
    CHECK(near(left, 0) && near(right, 320));

    // Special Moves: the background's pieces stop three columns early, a button does not, then a veil over everything.
    page.add(-1, 1, 0.15f, 1), page.add(-1, 1, 1 - 317.0f / 160, -0.13f);
    page.add(-1.02f, -0.75f, -1, -0.62f);
    page.add(-1, 1, -1, 1);
    page.finish(left, right);
    CHECK(near(left, 0) && near(right, 316));

    page.finish(left, right); // the next picture starts again
    CHECK(near(left, 0) && near(right, 320));

    page.add(-1, 1, -1, 1), page.add(-1, 1, -0.98f, 0.9f); // a background over everything, and a piece on it
    page.finish(left, right);
    CHECK(near(left, 0) && near(right, 320));

    page.add(-1, 1, -0.5f, 0.5f); // a box in the middle is no page
    page.finish(left, right);
    CHECK(near(left, 0) && near(right, 320));

    page.add(-1, 1, -1.4f, 1.4f); // past both edges
    page.finish(left, right);
    CHECK(near(left, 0) && near(right, 320));
}

static void bands() {
    using namespace frontend;
    // A page of 320 x 240 moved to the left of a 428 window, with a band on the right only.
    auto quads = page_surround({0, 0, 320, 240}, 428, 240, {0, 0, 640, 480}, 640, 480);
    int drawn = 0;
    for (const SurroundQuad &q : quads) {
        if (q[1].x <= q[0].x) continue;
        drawn++;
        CHECK(near(q[0].x, 320) && near(q[2].x, 428) && near(q[0].y, 0) && near(q[2].y, 240));
        for (const SurroundPoint &p : q) CHECK(std::fabs(p.u * 640 - 639.5f) < 0.01f); // the middle of the last texels
        CHECK(near(q[0].light, 1) && q[1].light < 1 && q[1].light >= kSurroundFar - 0.001f);
    }
    CHECK(drawn == 1);

    // Smaller, in the middle: all around, and no hole or overlap (the areas add up).
    float area = 300 * 200;
    for (const SurroundQuad &q : page_surround({50, 20, 300, 200}, 428, 240, {0, 0, 320, 240}, 320, 240)) {
        area += (q[1].x - q[0].x) * (q[2].y - q[1].y);
        for (const SurroundPoint &p : q) CHECK(p.u > 0 && p.u < 1 && p.v > 0 && p.v < 1);
    }
    CHECK(near(area, 428 * 240));

    for (const SurroundQuad &q : page_surround({0, 0, 428, 240}, 428, 240, {0, 0, 428, 240}, 428, 240)) CHECK(q[1].x <= q[0].x);
}

int main() {
    columns();
    bands();
    if (!failures) std::puts("page surround: ok");
    return failures != 0;
}
