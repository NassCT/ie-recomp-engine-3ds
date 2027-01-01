// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
//
// What a gamepad holds, between SDL's events and the game.
//
// View + Menu pressed together (Share + Options, - and +) open the pause menu and close it: Steam, and Windows with its
// Game Bar, keep the Xbox / PS / Home button for themselves. Neither button reaches the game then. Menu waits kWaitMs
// for View before it counts, as it opens a screen of the games; View, which they do not use, does not wait; a press let go sooner counts all the same.
// With L and R held too, the four go to the game.
//
// A button still held when a menu closes (the one that closed it) is for nobody until it is let go.
#pragma once
#include <cstdint>

namespace frontend {

class PadHolds {
public:
    static constexpr uint64_t kWaitMs = 50, kTapMs = 60; // a tap let go sooner: held this long
    // SDL_GamepadButton
    enum : int { South = 0, East, West, North, Back, Guide, Start, LeftShoulder = 9, RightShoulder = 10, kCount = 32 };

    // False: the player gave View or Menu alone to the pause menu, which then opens it by itself.
    bool together = true;

    // SDL says a button went down or up. True: this press makes View + Menu, the pause menu's.
    bool button(uint32_t pad, int b, bool down, uint64_t ms) {
        Pad *p = find(pad, true);
        if (!p || b < 0 || b >= kCount) return false;
        const uint32_t bit = 1u << b;
        p->asked = false;
        if (!down) {
            if (b == Start && (p->down & bit) && !(p->hidden & bit) && ms - p->since < kWaitMs) p->tap_until = ms + kTapMs;
            p->down &= ~bit, p->hidden &= ~bit;
            return false;
        }
        if (b == Start && !(p->down & bit)) p->since = ms, p->tap_until = 0;
        p->down |= bit;
        constexpr uint32_t both = 1u << Back | 1u << Start, shoulders = 1u << LeftShoulder | 1u << RightShoulder;
        if (!together || !(bit & both) || (p->down & both) != both || (p->down & shoulders) == shoulders || (p->hidden & both)) return false;
        p->hidden |= both;
        return true;
    }
    void unplugged(uint32_t pad) {
        if (Pad *p = find(pad, false)) *p = {};
    }
    // A menu closes: the buttons that choose and go back are ignored until they are let go. Not the D-pad: the player walks on.
    void hide_held() {
        for (Pad &p : pads_) p.hidden |= p.down & (1u << South | 1u << East | 1u << West | 1u << North | 1u << Back | 1u << Start), p.tap_until = 0;
    }
    // Whether the game sees `b`, which SDL says is down or not.
    bool shown(uint32_t pad, int b, bool down, uint64_t ms) const {
        const Pad *p = const_cast<PadHolds *>(this)->find(pad, false);
        if (!p || b < 0 || b >= kCount) return down;
        if (down && (p->hidden & 1u << b)) return false;
        if (b != Start) return down;
        if (!together) return down;
        return down ? !(p->down & 1u << Start) || ms - p->since >= kWaitMs : ms < p->tap_until;
    }
    // What shown() says changes by itself: ask again at each frame, once more when it has settled, however late.
    bool waiting(uint64_t ms) {
        bool ask = false;
        for (Pad &p : pads_) {
            if (!p.id || p.asked) continue;
            ask = true;
            p.asked = !((p.down & ~p.hidden & 1u << Start && ms - p.since < kWaitMs) || ms < p.tap_until);
        }
        return ask;
    }

private:
    struct Pad {
        uint32_t id = 0, down = 0, hidden = 0;
        uint64_t since = 0, tap_until = 0;
        bool asked = true; // since the last press or release, and what it changes later
    };
    Pad *find(uint32_t id, bool add) {
        for (Pad &p : pads_)
            if (p.id == id) return &p;
        if (add)
            for (Pad &p : pads_)
                if (!p.id) return p.id = id, &p;
        return nullptr;
    }
    Pad pads_[8];
};

} // namespace frontend
