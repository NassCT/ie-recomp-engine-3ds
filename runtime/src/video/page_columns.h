// The columns of the touch screen that a page of the game, or the pitch of a match, draws on. Some pages (Special Moves in Inazuma Eleven 3) stop
// three columns before the edge, and what is left there is black: a window that carries the page's edges on beside it
// (frontend/page_surround.h) has to start from the last column drawn.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace pica {

class PageColumns {
public:
    // The box of one 2D draw, in clip space: `x` along the screen's height, `y` along its width, 1 on the left.
    void add(float xlo, float xhi, float ylo, float yhi) {
        if (whole_ || xlo > -0.98f || xhi < 0.98f) return; // not the background: it does not go from top to bottom
        if (ylo <= -0.999f && yhi >= 0.999f) { // over everything: the background when it comes first, else a veil
            whole_ = !any_;
            return;
        }
        ylo_ = any_ ? std::min(ylo_, ylo) : ylo, yhi_ = any_ ? std::max(yhi_, yhi) : yhi;
        any_ = true;
    }
    // At the end of the picture: its first column and the one after its last whole one, of 320 (the smooth
    // edge of a larger picture is left out). Only a few columns can miss.
    void finish(float &left, float &right) {
        left = 0.0f, right = 320.0f;
        if (any_ && !whole_) {
            const float from = 160.0f - yhi_ * 160.0f, to = 160.0f - ylo_ * 160.0f;
            if (from > 0.0f && from <= kMost) left = std::ceil(from + 0.5f);
            if (to < 320.0f && to >= 320.0f - kMost) right = std::floor(to - 0.5f);
        }
        *this = {};
    }

private:
    static constexpr float kMost = 8.0f;
    bool any_ = false, whole_ = false;
    float ylo_ = 0.0f, yhi_ = 0.0f;
};

// A page of Inazuma Eleven GO over a match: Items, in a time-out, and before the kick-off the two teams' names, then their
// players. The game still draws the pitch in 3D, whole under the page. A picture from edge to edge tells it, that either
// nothing shows through (`solid`) or that has the bar of a page's buttons, one more picture from one side to the other.
class CoveredScene {
public:
    void world() { background_ = bar_ = solid_ = false; } // a 3D draw: what came before is under it
    void add(float xlo, float xhi, float ylo, float yhi, bool picture, bool solid = false) {
        if (!picture || !across(xlo, ylo, yhi)) return;
        background_ |= xhi >= 0.999f;
        solid_ |= xhi >= 0.999f && solid;
        bar_ |= xhi < 0.0f;
    }
    // Whether a draw may be the background: only then is its picture worth looking at.
    static bool whole(float xlo, float xhi, float ylo, float yhi) { return across(xlo, ylo, yhi) && xhi >= 0.999f; }
    bool finish() {
        const bool covered = background_ && (bar_ || solid_);
        world();
        return covered;
    }

private:
    static bool across(float xlo, float ylo, float yhi) {
        return ylo <= -0.999f && yhi >= 0.999f && ylo >= -1.05f && yhi <= 1.05f && xlo <= -0.999f;
    }
    bool background_ = false, bar_ = false, solid_ = false;
};

// Whether nothing shows through a picture of the touch screen's 320 x 240, in a texture of 512 x 256 or 256 x 512: read at
// some thirty places, all in the picture whichever corner it starts from. `format`: the 3DS's, of which RGB8, RGB565 and
// ETC1 have no alpha; any other than RGBA8 is not looked into.
inline bool solid_picture(const uint8_t *texels, uint32_t width, uint32_t height, uint32_t format) {
    if (format == 1 || format == 3 || format == 12) return true;
    if (!texels || format != 0 || std::max(width, height) != 512 || std::min(width, height) != 256) return false;
    for (uint32_t along = 24; along < 40; along += 3) // tiles of 8 x 8
        for (uint32_t across = 2; across < 30; across += 5) {
            const uint32_t tile = width == 512 ? across * 64 + along : along * 32 + across;
            if (texels[tile * 64 * 4] != 255) return false; // alpha comes first
        }
    return true;
}

// The same for the pitch of a match, wider than the 4:3 picture: beside a touchline it can end before the edge of a wide
// window. Left as they are without one.
class SceneColumns {
public:
    void add(float ylo, float yhi) {
        ylo_ = std::min(ylo_, ylo), yhi_ = std::max(yhi_, yhi);
    }
    void finish(float &left, float &right) {
        if (ylo_ < yhi_) left = std::ceil(160.0f - yhi_ * 160.0f + 0.5f), right = std::floor(160.0f - ylo_ * 160.0f - 0.5f);
        *this = {};
    }

private:
    float ylo_ = 1e9f, yhi_ = -1e9f;
};

} // namespace pica
