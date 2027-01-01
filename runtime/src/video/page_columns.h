// The columns of the touch screen that a page of the game, or the pitch of a match, draws on. Some pages (Special Moves in Inazuma Eleven 3) stop
// three columns before the edge, and what is left there is black: a window that carries the page's edges on beside it
// (frontend/page_surround.h) has to start from the last column drawn.
#pragma once

#include <algorithm>
#include <cmath>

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

// A page of Inazuma Eleven GO opened during a match (Items, in a time-out): the game still draws the pitch in 3D, whole
// under the page. Its background and the bar of its buttons tell it: pictures, each from one side to the other.
class CoveredScene {
public:
    void world() { background_ = bar_ = false; } // a 3D draw: what came before is under it
    void add(float xlo, float xhi, float ylo, float yhi, bool picture) {
        if (!picture || ylo > -0.999f || yhi < 0.999f || ylo < -1.05f || yhi > 1.05f || xlo > -0.999f) return;
        background_ |= xhi >= 0.999f;
        bar_ |= xhi < 0.0f;
    }
    bool finish() {
        const bool covered = background_ && bar_;
        world();
        return covered;
    }

private:
    bool background_ = false, bar_ = false;
};

// A card of help in Inazuma Eleven 3 (« Transfer 1/4 »): one picture as large as the touch screen, drawn over the town
// with nothing after it but veils. What the top screen shows then is the town's map, which would hide its words.
class HelpCard {
public:
    void world() { world_ = true, card_ = false; } // a 3D draw
    // `picture`: textured; `w`, `h`: its texture's size
    void add(float xlo, float xhi, float ylo, float yhi, bool picture, int w, int h) {
        const bool all = xlo <= -0.999f && xhi >= 0.999f && ylo <= -0.999f && yhi >= 0.999f;
        const bool exact = xlo >= -1.001f && xhi <= 1.001f && ylo >= -1.001f && yhi <= 1.001f;
        if (all && exact && picture && std::max(w, h) >= 320 && std::min(w, h) >= 240) card_ = world_;
        else if (!all || (picture && std::max(w, h) > 16)) card_ = false; // words, a button: not a card alone
    }
    bool finish() {
        const bool card = card_;
        world_ = card_ = false;
        return card;
    }

private:
    bool world_ = false, card_ = false;
};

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
