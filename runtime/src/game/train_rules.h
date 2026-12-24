// The rules of the port's own page for the training spots (train_page.cpp): what the buttons and the mouse do. No memory
// of the game here, so that they are tested alone (test_train_rules). The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

#include "list_rules.h"
#include "train_view.h"

namespace game::train {

using enum game::team::Key;
using list::kSoundBack, list::kSoundMove, list::kSoundNo, list::kSoundOk;

constexpr int kTimes = 20; // the prices of the cartridge: by how many times the player has trained
constexpr int kHurried = 12; // before and after a question: a second click is not for what is under it

constexpr bool is_spot(uint32_t spot) { return spot >= 1 && spot <= uint32_t(kTrainStats); } // a stat each, in the view's order

// What the game has now.
struct Facts {
    int money = 0;
    uint16_t players[kTrainPlayers] = {}; // 0: nobody
    int price[kTrainPlayers] = {};
    int room[kTrainPlayers] = {}; // 0: the game would refuse
};

struct Page {
    bool sure = false, yes = false;
    int player = 0;
    int quiet = 0; // frames during which the mouse waits
};

struct Result {
    int sound = 0; // the game's number
    bool leave = false;
    bool train = false; // paid for, then the page closes
};

inline int people(const Facts &f) {
    return int(std::find(std::begin(f.players), std::end(f.players), uint16_t(0)) - std::begin(f.players));
}
inline TrainWhy why(const Facts &f, int player) {
    if (!f.room[player]) return TrainWhy::Full;
    return f.money < f.price[player] ? TrainWhy::Money : TrainWhy::Fine;
}

inline void keep_in_range(Page &p, const Facts &f) {
    p.player = std::clamp(p.player, 0, std::max(people(f) - 1, 0));
    if (why(f, p.player) != TrainWhy::Fine) p.sure = false;
}

inline Result back(Page &p) {
    if (!p.sure) return {.sound = kSoundBack, .leave = true};
    p.sure = false, p.quiet = kHurried;
    return {.sound = kSoundBack};
}

inline Result confirm(Page &p, const Facts &f) {
    if (!p.sure) {
        if (!f.players[p.player] || why(f, p.player) != TrainWhy::Fine) return {.sound = kSoundNo};
        p.sure = p.yes = true, p.quiet = kHurried;
        return {.sound = kSoundOk};
    }
    if (!p.yes) return back(p);
    p.sure = false;
    return {.sound = kSoundOk, .leave = true, .train = true};
}

inline Result press(Page &p, const Facts &f, uint16_t pressed, uint16_t repeated) {
    if (pressed & kA) return confirm(p, f);
    if (pressed & kB) return back(p);
    const uint16_t keys = pressed | repeated;
    const int across = keys & kRight ? 1 : keys & kLeft ? -1 : 0, down = keys & kDown ? 1 : keys & kUp ? -1 : 0;
    if (p.sure) {
        if (!across || p.yes == (across < 0)) return {};
        p.yes = across < 0;
        return {.sound = kSoundMove};
    }
    if (!across && !down) return {};
    const int column = p.player % kTrainColumns + (down ? 0 : across), to = p.player + (down ? down * kTrainColumns : across);
    if (column < 0 || column >= kTrainColumns || to < 0 || to >= people(f)) return {};
    p.player = to;
    return {.sound = kSoundMove};
}

// The mouse on one of the page's areas (TrainArea).
inline Result click(Page &p, const Facts &f, int area) {
    if (p.quiet) return {};
    if (area >= kTrainPick && area < kTrainPick + people(f)) {
        if (p.sure) return {};
        p.player = area - kTrainPick;
        return confirm(p, f);
    }
    switch (area) {
        case kTrainOk: return p.sure ? Result{} : confirm(p, f);
        case kTrainBack: return back(p);
        case kTrainYes: case kTrainNo:
            if (!p.sure) return {};
            p.yes = area == kTrainYes;
            return confirm(p, f);
        default: return {};
    }
}

} // namespace game::train
