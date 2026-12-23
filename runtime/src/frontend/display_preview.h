// The Display page's preview of the picture (as on the DS games): the part of it that needs neither the
// window nor the game. sdl.cpp keeps the frame the menu opened on, draws it again with the settings chosen
// and shows a part of it pixel for pixel.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>

namespace frontend::preview {

struct Point {
    float x = 0.5f, y = 0.5f; // fractions of the picture
};
struct Box {
    int x = 0, y = 0, w = 0, h = 0; // pixels
};

// The part of a `width` x `height` picture shown in a view of `view_w` x `view_h`, around `at`: whole
// pixels, never past an edge. A picture smaller than the view is shown whole.
inline Box part(int width, int height, int view_w, int view_h, Point at) {
    Box b;
    b.w = std::clamp(view_w, 0, std::max(width, 0));
    b.h = std::clamp(view_h, 0, std::max(height, 0));
    b.x = std::clamp(int(at.x * float(width)) - b.w / 2, 0, std::max(width - b.w, 0));
    b.y = std::clamp(int(at.y * float(height)) - b.h / 2, 0, std::max(height - b.h, 0));
    return b;
}

// `at` moved by (dx, dy) pixels, kept where the view still moves (else a drag past an edge would have to be
// undone before the picture follows again).
inline Point moved(int width, int height, int view_w, int view_h, Point at, float dx, float dy) {
    auto axis = [](int size, int view, float from, float by) {
        if (size <= 0 || view >= size) return 0.5f;
        const float half = float(view) / 2 / float(size);
        return std::clamp(std::clamp(from, half, 1 - half) + by / float(size), half, 1 - half);
    };
    return {axis(width, view_w, at.x, dx), axis(height, view_h, at.y, dy)};
}

} // namespace frontend::preview
