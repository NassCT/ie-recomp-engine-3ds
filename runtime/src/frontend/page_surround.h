// What is around a picture that does not fill the window: a page of the game (a menu, the teams, the name's keyboard)
// is 4:3, and in a wide window it was between black bands. Its own edges are carried on instead, darker further away.
// The places and texture points only, so that it is tested without a window.
#pragma once

#include <array>
#include <cstddef>

namespace frontend {

struct SurroundPoint {
    float x, y;  // in the window
    float u, v;  // in the texture, 0 to 1
    float light; // of the texture's colour: 1 beside the picture
};

// Four points each: top left, top right, bottom right, bottom left. Empty ones have no size.
using SurroundQuad = std::array<SurroundPoint, 4>;

constexpr float kSurroundFar = 0.75f; // the light at the end of a band as wide as a third of the picture's height

struct SurroundRect {
    float x, y, w, h;
};

// The eight bands around `at` in a window of `width` by `height`, for a texture of `texels_w` by `texels_h` of which
// `part` is the picture shown there.
inline std::array<SurroundQuad, 8> page_surround(const SurroundRect &at, float width, float height, const SurroundRect &part,
                                                 float texels_w, float texels_h) {
    // The middle of the first and last texels: no other colour comes in.
    const float u0 = (part.x + 0.5f) / texels_w, u1 = (part.x + part.w - 0.5f) / texels_w;
    const float v0 = (part.y + 0.5f) / texels_h, v1 = (part.y + part.h - 0.5f) / texels_h;
    const float xs[4] = {0.0f, at.x, at.x + at.w, width}, ys[4] = {0.0f, at.y, at.y + at.h, height};
    const float us[4] = {u0, u0, u1, u1}, vs[4] = {v0, v0, v1, v1};
    auto light = [&](int column, int row) {
        const float dx = column == 0 ? at.x : column == 3 ? width - at.x - at.w : 0.0f;
        const float dy = row == 0 ? at.y : row == 3 ? height - at.y - at.h : 0.0f;
        const float away = (dx > dy ? dx : dy) / (at.h / 3.0f);
        return 1.0f - (1.0f - kSurroundFar) * (away < 0.0f ? 0.0f : away > 1.0f ? 1.0f : away);
    };
    auto point = [&](int column, int row) {
        return SurroundPoint{xs[column], ys[row], us[column], vs[row], light(column, row)};
    };
    std::array<SurroundQuad, 8> out{};
    int n = 0;
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            if (row == 1 && column == 1) continue;
            SurroundQuad &quad = out[size_t(n++)];
            if (xs[column + 1] <= xs[column] || ys[row + 1] <= ys[row]) continue;
            quad = {point(column, row), point(column + 1, row), point(column + 1, row + 1), point(column, row + 1)};
        }
    }
    return out;
}

} // namespace frontend
