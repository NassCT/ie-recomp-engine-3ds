// The rules of the port's own page for the game's "Save" screen (save_page.cpp): what a button does at each step. No memory
// of the game here, so that they are tested alone (test_save_rules). The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "save_view.h"
#include "team_rules.h"

namespace game::save {

using enum game::team::Key;

enum : int { kSoundOk = 1, kSoundBack = 4, kSoundNo = 9, kSoundSaved = 0x13 };
constexpr int kReadFrames = 30; // the second question cannot be answered sooner: a double click does not

struct Page {
    SaveStep step = SaveStep::Ready;
    bool started = false; // the game's routine was called, its end is waited for
    int waited = 0;       // frames at this step
};

struct Result {
    int sound = 0; // the game's number
    bool leave = false;
};

inline void go(Page &p, SaveStep step) { p = {step}; }

// `further`: the save has more than this game, or is another player's.
inline Result press(Page &p, uint16_t keys, bool further) {
    const bool yes = keys & kA, no = !yes && keys & kB;
    if (!yes && !no) return {};
    switch (p.step) {
        case SaveStep::Ready:
        case SaveStep::Failed:
            if (no) return {kSoundBack, true};
            go(p, further && p.step == SaveStep::Ready ? SaveStep::Asking : SaveStep::Writing);
            return {kSoundOk};
        case SaveStep::Asking:
            if (yes && p.waited < kReadFrames) return {};
            go(p, yes ? SaveStep::Writing : SaveStep::Ready);
            return {yes ? kSoundOk : kSoundBack};
        case SaveStep::Writing: return {};
        case SaveStep::Saved: return {kSoundBack, true};
    }
    return {};
}

inline Result click(Page &p, int area, bool further) {
    if (area == kSaveDo) return p.step == SaveStep::Saved ? Result{} : press(p, kA, further);
    if (area == kSaveBack) return press(p, kB, further);
    return {};
}

// What the game's routines answer: 0 done, and only for the second one 1 not yet. `refused`: the file could not be written,
// which the game does not say.
inline void answered(Page &p, int32_t result, bool starting, bool refused = false) {
    if (starting && result == 0) p.started = true;
    else if (starting || (result != 0 && result != 1) || (result == 0 && refused)) go(p, SaveStep::Failed);
    else if (result == 0) go(p, SaveStep::Saved);
}

} // namespace game::save
