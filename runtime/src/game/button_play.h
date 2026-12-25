// The matches without the touch screen: what a stylus does there, from the keyboard or a gamepad,
// through the game's own functions (docs/BUTTON-PLAY.md). The same buttons as in the DS games.
//
// This part is the logic alone: it reads the game's memory through a small interface and says what
// the game should be asked to do, so the unit tests drive it without the game. button_play_hook.cpp
// runs it from the game's own input functions.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace game::button_play {

// The buttons as the game holds them (the console's own bits; the circle pad also sets 28-31).
enum Button : uint32_t {
    kA = 1u << 0,
    kB = 1u << 1,
    kSelect = 1u << 2,
    kStart = 1u << 3,
    kRight = 1u << 4,
    kLeft = 1u << 5,
    kUp = 1u << 6,
    kDown = 1u << 7,
    kR = 1u << 8,
    kL = 1u << 9,
    kX = 1u << 10,
    kY = 1u << 11,
    kDirections = kRight | kLeft | kUp | kDown | 0xF0000000u,
};

// Start and Select are one button for the game: both reach it as kStart. Which one it was comes from the
// console's buttons (the last one held: the game may read a short press after it ended).
struct StartSelect {
    bool select = false;
    bool is_select(uint32_t console) {
        if (console & kStart) select = false;
        else if (console & kSelect) select = true;
        return select;
    }
};
constexpr uint32_t split_select(uint32_t game, bool select) {
    return select && (game & kStart) ? (game & ~uint32_t(kStart)) | kSelect : game;
}

struct Pad {
    uint32_t held = 0, down = 0; // down: pressed on this frame
    float x = 0, y = 0;          // the circle pad, -1..1, y towards the bottom of the screen
};

class Memory {
public:
    virtual ~Memory() = default;
    virtual bool readable(uint32_t address, uint32_t size) const = 0;
    virtual uint8_t u8(uint32_t address) const = 0;
    virtual uint16_t u16(uint32_t address) const = 0;
    virtual uint32_t u32(uint32_t address) const = 0;
};

// A touch area of the bottom screen, in the screen's 320 x 240 pixels, both ends included.
struct Area {
    int id = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    int cx() const { return (x0 + x1) / 2; }
    int cy() const { return (y0 + y1) / 2; }
};

// What the game is asked for on this frame.
struct Action {
    enum Kind { None, Run, Kick, Press, Move, Command, Path } kind = None;
    int player = -1;            // Run, Move, Path
    bool first = false;         // Path: his drawn run is forgotten, else a place is added to it
    int place = -1;             // Command: in the game's list (match_view.h)
    int32_t world_x = 0, world_z = 0; // Run, Kick, Path: a place of the field (20.12)
    int x = 0, y = 0;           // Press: the point (320 x 240). Move: where the stylus holds him (field units; the view may
                                // still move before the game looks at it)
};

enum class Screen { None, Play, Choice };

struct Hint {
    const char *button; // "A", "B", "X", "Y", "L", "R", "SELECT"
    const char *text;   // English, the key of the interface's translations
};

// What the frontend shows: the player the buttons move, the area they would press, the hints.
struct View {
    Screen screen = Screen::None;
    bool marker = false;
    int player = -1; // the one they move on the field, a roster id
    int marker_x = 0, marker_y = 0;
    bool target = false; // the team-mate a pass would go to
    int target_x = 0, target_y = 0;
    bool choice = false;
    bool tap = false; // the game waits for a tap anywhere, which A gives
    Area area{};
    std::vector<Hint> hints{};
};

struct Result {
    uint32_t taken = 0; // buttons the game must not see on this frame
    uint32_t given = 0; // buttons it sees held although they are not
    Action action{};
    View view{};
    std::string log{};  // a line for the log, when a button did something
};

// The areas shown now on the bottom screen, one an id (the largest).
std::vector<Area> read_areas(const Memory &m);

// The placement shows the rival's substitutions, and goes on with a tap anywhere once they have been up for a moment.
constexpr bool shows_change(uint32_t state) { return state == 8 || state == 9; }

class Logic {
public:
    // One frame of the game, on its input. `scene` is the play manager.
    Result frame(const Memory &m, uint32_t manager, const Pad &pad);
    void reset() {
        const bool way = second_way;
        *this = Logic{};
        second_way = way;
    }

    // The second way to play a match, as in the DS games ([game] button_style; docs/BUTTON-PLAY.md): our player is picked
    // by himself and stops with the direction, the team-mate a pass goes to is shown, L stops the match to draw the runs.
    bool second_way = false;
    bool stopped() const { return orders_; } // the match waits for the orders

private:
    void tactics(const std::vector<Area> &areas, const Pad &pad, Result &out);
    bool choose(const std::vector<Area> &areas, uint32_t key, const Pad &pad, Result &out, bool in_action,
                int first = -1);

    struct Moment; // what open play has read of this frame
    void open_play(const Moment &now, const Pad &pad, Result &out);
    void pick_defender(const Moment &now, bool aimed);
    void give_orders(const Moment &now, const Pad &pad, Result &out);

    void field_choice(const Memory &m, const Pad &pad, Result &out);

    // The placement: true when the buttons moved a player (R held), and the screen's own buttons are not chosen from.
    bool place(const Memory &m, const Pad &pad, bool look, Result &out);

    int placed_ = -1;     // the player R moves at the placement, a roster id
    struct {
        int player = -1, left = 0; // a player going next to the ball or away from it, and the steps left
        double x = 0, z = 0;
    } going_;
    int selected_ = -1;   // the player the buttons move, a roster id
    int chase_ = 0;       // frames left of "go for the ball"
    int still_ = 0;       // frames without a move on the field: the game waits for a kick
    uint64_t places_ = 0;
    uint32_t choices_ = 0; // which set of areas `choice_` belongs to
    int choice_ = 0;
    bool steered_ = false; // a direction was held on the last frame

    int hand_ = 0;         // frames left of a choice made with X
    uint32_t tried_ = 0;   // the players X has picked during it (bits)
    int ran_ = -1;         // the player running where the direction points: he stops with it
    int target_ = -1;      // the team-mate a pass goes to
    bool orders_ = false, l_down_ = false;
    int l_frames_ = 0, steer_frames_ = 0;
    bool drawing_ = false; // A held during the orders: the end of the run being drawn, the last place given to the game
    uint32_t drawn_ = 0;      // the players given a run during the orders (bits)
    bool keep_runs_ = false;  // the orders just ended with something still held
    double pen_x_ = 0, pen_z_ = 0, point_x_ = 0, point_z_ = 0;
};

} // namespace game::button_play
