// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
//
// What a gamepad holds, between SDL's events and the game.
//
// View + Menu pressed together (Share + Options, - and +) open the pause menu and close it: Steam, and Windows with its
// Game Bar, keep the Xbox / PS / Home button for themselves. Neither button reaches the game then. The first
// one waits kWaitMs for the other before it counts; a press let go before the game saw it counts all the same.
// With L and R held too, the four go to the game.
//
// A button still held when a menu closes (the one that closed it) is for nobody until it is let go, nor one held since
// before the gamepad was opened (the press that started the game from the launcher, or woke the gamepad).
#pragma once
#include <algorithm>
#include <cstdint>
#include <initializer_list>

namespace frontend {

class PadHolds {
public:
    static constexpr uint64_t kWaitMs = 50, kTapMs = 60; // a tap let go sooner: held this long
    static constexpr uint64_t kOpeningMs = 500;           // a gamepad says within this what it holds already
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
            if (waits(b) && together && (p->down & bit) && !(p->hidden & bit) && !p->seen[b == Start]) p->tap_until[b == Start] = ms + kTapMs;
            p->down &= ~bit, p->hidden &= ~bit;
            return false;
        }
        if (waits(b) && !(p->down & bit)) p->since[b == Start] = ms, p->tap_until[b == Start] = 0, p->seen[b == Start] = false;
        p->down |= bit;
        if (ms < p->opening_until) p->hidden |= bit & kChoices;
        constexpr uint32_t both = 1u << Back | 1u << Start, shoulders = 1u << LeftShoulder | 1u << RightShoulder;
        if (!together || !(bit & both) || (p->down & both) != both || (p->down & shoulders) == shoulders || (p->hidden & both)) return false;
        p->hidden |= both;
        return true;
    }
    // The engine has just opened this gamepad.
    void opened(uint32_t pad, uint64_t ms) {
        if (Pad *p = find(pad, true)) p->opening_until = ms + kOpeningMs;
    }
    void unplugged(uint32_t pad) {
        if (Pad *p = find(pad, false)) *p = {};
    }
    // A menu closes: the buttons that choose and go back are ignored until they are let go. Not the D-pad: the player walks on.
    void hide_held() {
        for (Pad &p : pads_) p.hidden |= p.down & kChoices, p.tap_until[0] = p.tap_until[1] = 0;
    }
    // Whether the game sees `b`, which SDL says is down or not.
    bool shown(uint32_t pad, int b, bool down, uint64_t ms) {
        Pad *p = find(pad, false);
        if (!p || b < 0 || b >= kCount) return down;
        if (down && (p->hidden & 1u << b)) return false;
        if (!waits(b) || !together) return down;
        const int i = b == Start;
        if (down) {
            if ((p->down & 1u << b) && ms - p->since[i] < kWaitMs) return false;
            return p->seen[i] = true;
        }
        if (!p->tapped(i, ms)) return false;
        if (!p->seen[i]) p->seen[i] = true, p->tap_until[i] = std::max(p->tap_until[i], ms + kTapMs / 2); // a late frame
        return true;
    }
    // What shown() says changes by itself: ask again at each frame, once more when it has settled, however late.
    bool waiting(uint64_t ms) {
        bool ask = false;
        for (Pad &p : pads_) {
            if (!p.id || p.asked) continue;
            ask = true;
            p.asked = true;
            for (const int b : {int(Back), int(Start)})
                if ((p.down & ~p.hidden & 1u << b && ms - p.since[b == Start] < kWaitMs) || p.tapped(b == Start, ms)) p.asked = false;
        }
        return ask;
    }

private:
    static constexpr uint32_t kChoices = 1u << South | 1u << East | 1u << West | 1u << North | 1u << Back | 1u << Start;
    static bool waits(int b) { return b == Back || b == Start; }
    struct Pad {
        uint32_t id = 0, down = 0, hidden = 0;
        uint64_t since[2] = {}, tap_until[2] = {}, opening_until = 0; // View, Menu
        bool seen[2] = {}; // by the game, since its last press
        // Let go too soon for the game, which has it now: for kTapMs, and until a frame sees it, up to a second.
        bool tapped(int i, uint64_t ms) const { return ms < tap_until[i] + (seen[i] || !tap_until[i] ? 0 : 1000 - kTapMs); }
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
