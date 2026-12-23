// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
// The Display page's preview (frontend/display_preview.h): which part of the picture shows.
#include "frontend/display_preview.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace frontend::preview;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                              \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

int main() {
    // the middle, then the edges: always whole pixels inside the picture
    Box b = part(1600, 960, 400, 300, {});
    CHECK(b.x == 600 && b.y == 330 && b.w == 400 && b.h == 300);
    b = part(1600, 960, 400, 300, {0, 1});
    CHECK(b.x == 0 && b.y == 660);
    // smaller than the view: whole
    b = part(320, 240, 400, 300, {0.9f, 0.1f});
    CHECK(b.x == 0 && b.y == 0 && b.w == 320 && b.h == 240);
    b = part(0, 0, 400, 300, {});
    CHECK(b.w == 0 && b.h == 0);

    // a drag of 160 pixels is a tenth of 1600
    Point p = moved(1600, 960, 400, 300, {}, 160, 0);
    CHECK(std::fabs(p.x - 0.6f) < 1e-5f && p.y == 0.5f);
    // far past the edge, then back: the picture follows at once
    p = moved(1600, 960, 400, 300, {}, 99999, 0);
    CHECK(part(1600, 960, 400, 300, p).x == 1200);
    p = moved(1600, 960, 400, 300, p, -16, 0);
    CHECK(part(1600, 960, 400, 300, p).x == 1184);
    // nothing to move in a picture shown whole
    p = moved(320, 240, 400, 300, {0.2f, 0.2f}, 50, 50);
    CHECK(p.x == 0.5f && p.y == 0.5f);
    std::puts("test_display_preview: ok");
    return 0;
}
