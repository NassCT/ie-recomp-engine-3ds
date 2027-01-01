// What the port's own pages share (docs/NATIVE-PAGES.md): one of the game's screens keeps running behind the page, which
// takes its buttons and its stylus and hands the window what to draw. team_page.cpp, items_page.cpp and those after them
// say what each page does.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <mutex>
#include <string>
#include <utility>

#include "call_game.h"
#include "game_memory.h"
#include "kernel/kernel.h"

namespace game::native {

constexpr uint32_t kModule = 0x00C6B000u; // where the game's main module is
constexpr uint32_t kRepeated = 0x08B1E388u; // the buttons pressed, those that repeat while held too

// How a screen was asked for: by the field's menu, or for another use (a player to choose...). While kNoScreens is not
// 0, the game opens none of the player's screens from it. The last two: which screen it goes back to.
constexpr uint32_t kAsked = 0x08B41D18u, kNoScreens = kAsked + 279, kFromFormation = kAsked + 289, kFromFriends = kAsked + 290;

inline const GameMemory memory;

// How light the game's touch screen is, 0 while all black or white; from kFading, the other's.
constexpr uint32_t kFading = 0x08B48920u; // not 0 while the light changes, which its screens wait for; the touch screen's at +8
constexpr uint32_t kLight = 2; // from each: how far it is from its own light, -256 all black, 256 all white
inline float light(uint32_t fading = kFading + 8) { return 1 - std::min(std::abs(float(int16_t(memory.u16(fading + kLight)))) / 256, 1.0f); }

// Whether the light or one of the pictures still moves, which the game's menus wait for.
inline bool moving() {
    constexpr uint32_t kBox = 0x08B1E2C0u; // -> the pictures that move
    const uint32_t box = memory.u32(kBox);
    return memory.u8(kFading) || memory.u8(kFading + 8) || (box && (memory.u32(box + 0x404) || memory.u32(box + 0x40C) || memory.u32(box + 0x414) || memory.u32(box + 0x41C)));
}

inline void write16(uint32_t at, uint32_t v) {
    const uint16_t half = uint16_t(v);
    std::memcpy(mem::ptr(at), &half, 2);
}
inline void write8(uint32_t at, uint32_t v) { *mem::ptr(at) = uint8_t(v); }

// In one of the game's modes, where the first is set, Equipment opens only with the second.
inline bool equipment_opens() { return !memory.u8(0x08B40A7Au) || memory.u8(0x08B40ADFu); }

struct Game {
    Ctx *ctx;
    uint32_t operator()(uint32_t address, std::initializer_list<uint32_t> args) const { return call_game(ctx, address, args); }
};
void sound(const Game &game, uint32_t number); // of the game's; 0: none
// The game's text of a number, in its language; the `line`th of those that follow it, each ended by a 0.
std::string text(const Game &game, uint16_t number, int line = 0);

constexpr int kFadeFrames = 6;
float darkness(int frames, int leaving); // 1: black. `frames` since the page opened, `leaving` before it closes

struct Input {
    uint16_t pressed = 0, repeated = 0; // this game gives SELECT as START; the page gets both
    int area = -1; // the mouse's or the keyboard's, one a frame
};

// Whether the pages take the place of the game's screens: from the next time one opens, or once it is back in its plain
// list. From any thread.
// `look`: the menus' theme. With one, the pages that have them (Where::themed) are on, whatever `value` is.
void set_on(bool value, int look = 0);
int look(); // 0: no theme, 1: the arcade one, 2: one with cards
bool is_on(); // all of them

// A screen of the game with a page in front of it.
class Screen {
public:
    struct Where {
        uint32_t cls; // its class: the table of its functions
        uint32_t opening, frame, closing, keys, touch; // of these, those the page looks at
        uint32_t size; // what the page reads of it
        uint32_t ready; // its state once its lists are filled
        uint32_t others = 0; // a bit for each of its states under 32 where it shows a list of its own: there it stays the game's
        uint32_t aside = ~0u; // its state while it shows something else, a message: the page waits behind it
        uint32_t state = 0x10, state_size = 4; // where its state is; what it does within that state comes next
        uint32_t plain = 0; // what it does while none of its own menus is open; ~0: whatever is there
        uint32_t passing = 0; // a bit for each state it only goes through, between two questions: the page stays lit there
        bool themed = false; // its page is drawn in the themes too (frontend/themes.h)
        // The game's screen keeps its own menu, from the state `ready` on: the page shows it, says what buttons it gets
        // (gives) and exists in the themes alone.
        bool live = false;
    };
    explicit Screen(const Where &where) : where_(where) {}
    virtual ~Screen() = default;

    void install(); // before the game starts
    // From the window's thread.
    void press(int area); // one for each of the page's next frames, in order
    bool behind(); // the game says something in front of the page, which waits

protected:
    // All on the game's thread.
    virtual bool wanted(uint32_t) const { return true; } // for this use of the screen
    virtual bool stays(uint32_t) const { return true; } // false: the game's own from now on, while it is open
    virtual bool in_plain(uint32_t) const { return true; } // `plain`, for a screen that says it another way
    enum class News : uint8_t { None, Loaded, Opened }; // another state of the game was loaded; the page has just opened
    virtual void frame(const Game &game, uint32_t screen, News news, const Input &in) = 0; // the screen is ready
    virtual void show(bool dark) = 0; // to the window; dark: nothing yet, or no longer
    virtual uint32_t gives(uint32_t, const Input &) { return 0; } // of a `live` one: the buttons for the game's menu, once a frame
    virtual void opens() {} // before the game does
    virtual void closed() {}
    virtual void loaded() {} // another state of the game
    bool back() const { return back_; } // opened again after one of the player's screens

    std::mutex lock_; // over what the window reads
    void now_shown(); // under it
    bool still_shown() const;

private:
    static bool on_call(Ctx *ctx, uint32_t address, RecompFn);
    bool offered() const; // set_on
    bool asks(uint32_t screen) const;
    bool is_ready(uint32_t state) const { return where_.live ? state >= where_.ready : state == where_.ready; }
    uint32_t state(uint32_t screen, uint32_t which = 0) const;
    void hide();
    void leave();
    bool run(Ctx *ctx, uint32_t screen, bool opening);
    int next_area();

    const Where where_;
    uint32_t screen_ = 0; // 0: closed
    bool open_ = false, back_ = false;
    bool begun_ = false; // the page has had a frame since the screen opened
    bool aside_ = false; // the page leaves the screen alone for now
    uint32_t pressed_ = 0, loads_ = 0;
    bool shown_ = false, behind_ = false;
    int shown_at_ = 0;
    std::deque<int> areas_;
};

template <class View> class PageScreen : public Screen {
public:
    using Screen::Screen;
    // From the window's thread. False: the page is not open.
    bool shown(View &out) {
        std::lock_guard lk(lock_);
        if (!still_shown()) return false;
        out = view_;
        return true;
    }

protected:
    virtual void describe(View &v) = 0;

private:
    void show(bool dark) final {
        if (dark) {
            now_ = {};
            now_.dark = 1;
        } else {
            describe(now_);
        }
        std::lock_guard lk(lock_);
        std::swap(view_, now_);
        now_shown();
    }
    View view_, now_; // its room is kept from one picture to the next
};

} // namespace game::native
