// The controller's stylus cursor (frontend/stylus_cursor.h): movement, dead zone, acceleration,
// taps, the touch point and where the cursor is drawn.
#include "frontend/stylus_cursor.h"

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

using frontend::StylusCursor;

static bool near(float a, float b) { return std::fabs(a - b) < 1e-3f; }

static void test_names() {
    CHECK(StylusCursor::stick_from_name("right") == 1);
    CHECK(StylusCursor::stick_from_name("left") == 2);
    CHECK(StylusCursor::stick_from_name("off") == 0);
    CHECK(StylusCursor::stick_from_name("") == 1);
    CHECK(StylusCursor::stick_from_name(nullptr) == 1);
}

static void test_movement() {
    StylusCursor st;
    st.accelerate = false;
    st.speed = 4;
    CHECK(!st.tick(0.1f, 0.1f, false, false, 0)); // inside the dead zone: nothing moves
    CHECK(near(st.x, 160) && near(st.y, 120));
    CHECK(st.alpha(0) == 0.0f);                   // never used: hidden
    st.tick(1.0f, 0.0f, false, false, 1000);      // all the way right: 4 pixels a frame
    CHECK(near(st.x, 164) && near(st.y, 120));
    CHECK(st.alpha(1000) == 1.0f);
    CHECK(st.alpha(1000 + StylusCursor::kShownNs) == 0.0f); // fades out after 3 s
    for (int i = 0; i < 200; i++) st.tick(1.0f, -1.0f, false, false, 2000);
    CHECK(st.x < 320.0f && st.x > 319.0f); // held inside the touch screen
    CHECK(near(st.y, 0));
    CHECK(st.touch_x() == 319 && st.touch_y() == 0);
    st.stick = 0;                          // off: the stick moves nothing
    const float x = st.x;
    st.tick(-1.0f, 0.0f, false, false, 3000);
    CHECK(near(st.x, x));
}

// in widescreen, the cursor goes beside the 4:3 area: the game's point stays at its edge
static void test_beside() {
    StylusCursor st;
    st.accelerate = false;
    st.speed = 4;
    st.reach = 54;
    CHECK(st.touch_beside() == 0);
    for (int i = 0; i < 200; i++) st.tick(1.0f, 0.0f, false, false, 0);
    CHECK(st.touch_x() == 319 && st.touch_beside() == 54);
    for (int i = 0; i < 200; i++) st.tick(-1.0f, 0.0f, false, false, 0);
    CHECK(st.touch_x() == 0 && st.touch_beside() == -54);
    st.reach = 0; // widescreen turned off
    st.tick(0.0f, 0.0f, false, false, 0);
    CHECK(st.touch_x() == 0 && st.touch_beside() == 0);
}

static void test_acceleration() {
    StylusCursor slow, fast;
    slow.accelerate = false;
    fast.accelerate = true;
    // half-way: slower with the acceleration (finer aiming)
    slow.tick(0.6f, 0.0f, false, false, 0);
    fast.tick(0.6f, 0.0f, false, false, 0);
    CHECK(fast.x - 160 < slow.x - 160);
    // held all the way, it speeds up to 2.5 times
    StylusCursor held;
    held.x = 0;
    float last = 0, step = 0;
    for (int i = 0; i < 100; i++) {
        held.x = 0;
        held.tick(1.0f, 0.0f, false, false, 0);
        step = held.x - last;
    }
    CHECK(near(step, 4 * 2.5f));
}

static void test_touch_and_tap() {
    StylusCursor st;
    CHECK(st.tick(0, 0, true, false, 0)); // touch held: the stylus is down
    CHECK(!st.tick(0, 0, false, false, 0));
    int down = 0;
    for (int i = 0; i < 20; i++) down += st.tick(0, 0, false, true, 0) ? 1 : 0; // tap held: one tap only
    CHECK(down == StylusCursor::kTapFrames);
    CHECK(!st.tick(0, 0, false, false, 0));
    CHECK(st.tick(0, 0, false, true, 0)); // pressed again: another tap
}

static void test_draw_point() {
    float x = 0, y = 0;
    // a 4:3 bottom screen drawn at 2x
    CHECK(frontend::stylus_draw_point(0, 0, 100, 50, 640, 480, 0, 320, x, y));
    CHECK(near(x, 101) && near(y, 51));
    // widescreen: a 428-pixel picture whose middle 320 are the touch screen
    CHECK(frontend::stylus_draw_point(0, 0, 0, 0, 428, 240, 0, 428, x, y));
    CHECK(near(x, 54.5f));
    // a part of the picture drawn: the cursor outside it is not drawn
    CHECK(!frontend::stylus_draw_point(0, 0, 0, 0, 320, 240, 100, 320, x, y));
    CHECK(!frontend::stylus_draw_point(0, 0, 0, 0, 0, 240, 0, 320, x, y));
}

int main() {
    test_names();
    test_movement();
    test_beside();
    test_acceleration();
    test_touch_and_tap();
    test_draw_point();
    std::printf("test_stylus_cursor: ok\n");
    return 0;
}
