// What the touch controls do on the screen shown now (a trial: NTR_TRIALS=1): each button of the phone layout says it under
// its letter, in the town, in its menu, in a dialogue and in a match. The buttons keep their places and their work: only the words change,
// and never the word of a button that a finger holds. The same as in the DS games' engine (touch_words.h).
//
// Free of SDL and of the game, as phone_controls.h: sdl.cpp says what the game shows and draws the words.
// Tested by runtime/tests/test_phone_words.cpp.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cstring>

#include "phone_controls.h"

namespace frontend::phone {

// The words by control, in English (the interface translates them); null: none, the button has its letter alone.
using Words = std::array<const char *, size_t(Control::Count)>;

struct WordScene {
    bool talking = false;  // the dialogue box is open
    bool choosing = false; // with answers
    bool menu = false;     // the lists of the field's menu, drawn by the game: over ours there are no touch controls
    bool field = false;    // the town, and the player walks
    bool b_walks = false;  // the game's setting: B held walks, instead of running
};

// A hint of a match (game/button_play.h) in a word that a round button has room for; the others are short already.
inline const char *short_word(const char *hint) {
    static constexpr const char *kShort[][2] = {
        {"Continue", "Next"},          {"Switch player", "Switch"},   {"Go for the ball", "Ball"},
        {"Next to the ball", "Near"}, {"Away from the ball", "Far"}, {"Move a player", "Move"},
        {"Techniques", "Tech."},
    };
    for (const auto &s : kShort)
        if (hint && std::strcmp(s[0], hint) == 0) return s[1];
    return hint;
}

// `match`: what the buttons do on the screens that playing with the buttons knows, none elsewhere.
inline Words words_of(const WordScene &scene, const Words &match) {
    Words out{};
    if (scene.talking) {
        out[size_t(Control::A)] = scene.choosing ? "Choose" : "Next";
    } else if (std::any_of(match.begin(), match.end(), [](const char *w) { return w != nullptr; })) {
        std::transform(match.begin(), match.end(), out.begin(), short_word);
    } else if (scene.menu) {
        out[size_t(Control::A)] = "Choose";
        out[size_t(Control::B)] = "Back";
    } else if (scene.field) {
        out[size_t(Control::A)] = "Talk";
        out[size_t(Control::B)] = scene.b_walks ? "Walk" : "Run";
        out[size_t(Control::X)] = "Menu";
    }
    return out;
}

// The control a hint names, Count for none.
inline Control control_named(const char *name) {
    static constexpr std::pair<const char *, Control> kNames[] = {
        {"A", Control::A}, {"B", Control::B}, {"X", Control::X},          {"Y", Control::Y},
        {"L", Control::L}, {"R", Control::R}, {"SELECT", Control::Select}};
    for (const auto &[text, control] : kNames)
        if (std::strcmp(text, name) == 0) return control;
    return Control::Count;
}

// The words as they are drawn: a new one waits until the game has stayed there (a match changes hands many times a second),
// then the old one fades and it appears. Times in seconds, from any clock.
class ShownWords {
public:
    static constexpr double kSettle = 0.15, kFade = 0.12;
    struct Word {
        const char *text = nullptr;
        float alpha = 0; // 0 to 1
    };

    void update(double now, const Words &wanted, const Pad &pad) {
        const float step = last_ < 0 || now < last_ ? 1.0f : float((now - last_) / kFade);
        last_ = now;
        for (size_t i = 0; i < all_.size(); i++) {
            One &one = all_[i];
            if (!same(one.wanted, wanted[i])) one.wanted = wanted[i], one.since = now;
            if (same(one.shown.text, one.wanted)) {
                one.shown.alpha = one.shown.text ? std::min(1.0f, one.shown.alpha + step) : 0;
                continue;
            }
            if (pad.pressed(Control(i)) || now - one.since < kSettle) continue;
            one.shown.alpha -= step;
            if (one.shown.text && one.shown.alpha > 0) continue;
            one.shown = {one.wanted, 0};
        }
    }
    const Word &operator[](Control c) const { return all_[size_t(c)].shown; }

private:
    static bool same(const char *a, const char *b) { return a == b || (a && b && std::strcmp(a, b) == 0); }
    struct One {
        Word shown;
        const char *wanted = nullptr;
        double since = 0;
    };
    std::array<One, size_t(Control::Count)> all_{};
    double last_ = -1;
};

} // namespace frontend::phone
