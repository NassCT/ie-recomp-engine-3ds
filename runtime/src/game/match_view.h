// What a match shows, read from the game's memory, for a display of our own (docs/IE3-MATCH.md, "The match
// shown by the port"): the score, the clock, every player on the field, and, when the game waits for a command
// (a duel, a shot, a shot to block), the players face to face with every command, its cost, and why it cannot be
// taken. The list, the cost and the refusal are the game's own functions' answers, never a rule written here.
//
// This part is the reading alone, over the small interfaces of button_play.h and Calls below, so the unit tests run it
// on a made-up memory. button_play_hook.cpp runs it once a frame of a match, on the game's thread.
//
// Never shown: the rival's commands. The game does not tell them before its scene.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "button_play.h"
#include "team_view.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace game::match_view {

// The game's functions, called from inside one of its own.
class Calls {
public:
    virtual ~Calls() = default;
    virtual uint32_t call(uint32_t address, std::initializer_list<uint32_t> args) = 0;
    // 64 bytes of the game's memory for what a function writes; the same ones at each call.
    virtual uint32_t scratch() = 0;
};

constexpr int kPlayers = 32; // ids: 0-15 ours, 16-31 the rival's

struct Player {
    bool on = false;    // on the field
    int place = 0;      // of the formation, 1 to 11; the bench from 12
    bool keeper = false;
    int shirt = 0;
    int element = 0;    // 1 wind, 2 wood, 3 fire, 4 earth
    int fp = 0, fp_max = 0, tp = 0, tp_max = 0;
    float x = 0, z = 0; // world units
    uint32_t face_id = 0; // changes with the picture; 0: none yet. Put there by button_play_hook.cpp
    TeamPicture face;     // his portrait, in the shirt of the match
    std::string name;   // as the game's small screen writes it, in its own bytes (frontend::ie3_save::decode_ie3_text)
};

// Why a command cannot be taken.
enum class Refusal { None, Energy, Partners, Keeper, NotNow };

// The two other buttons of a shot on its way: to let it go, and the next of ours who could stop it or send it on.
enum class Extra { None, LetGo, NextPlayer };

struct Command {
    Extra extra = Extra::None; // then only `place` counts
    int id = 0;      // record of command.dat, its name too (cartridge_names.h)
    int place = 0;   // in the game's list: what take_command wants; for a shot on its way, the touch area of its button
    int kind = 0;    // 1-4 the plain ones, then dribble 5, block 6, shoot 7, catch 8
    int element = 0;
    int cost = 0;    // TP
    int stage = 0;   // how far a technique has evolved, from 1; 0 when it does not
    char sign = 0;   // capability marker from the native list, separate from growth and refusal
    char series = 0; // how the game writes that stage: 'L', '+' or 'V'
    int partners = 0;
    Refusal refusal = Refusal::None;
    bool technique() const { return kind >= 5; }
};

enum class Face { None, Duel, Shot, Block }; // as the game asks: 0, 1 and 2 of its own functions

// What the match waits for, when the ball is not in play.
enum class Stage {
    Other,
    Placement, // the kick-off or a set piece: our players may be moved
    TimeOut,
    Change,    // the rival's substitutions, until the player goes on
    Stats,     // the figures, at half-time and at the end
    Challenge, // who comes to play a match of four
    Replay,    // after a goal: watch its film again, or go on
    Penalties, // the shoot-out: the game still asks for the corner, ours only shows the kicks
    Reward,    // what a match won gives, and the levels gained
};

// What comes after the figures, when it is not the second half of what is being played.
enum class Next { Other, ExtraTime, Penalties };

// How the play starts again, as the game numbers it.
enum class Restart : uint8_t { None, KickOff, FreeKick, FreeKickFar, Penalty, ThrowIn, GoalKick, Corner };

struct ShootOut {
    enum class Kick : uint8_t { None, Goal, Miss };
    static constexpr int kKicks = 5;
    int goals[2] = {0, 0};
    Kick kicks[2][kKicks] = {};
    int turn = 0; // the team that kicks
};

// The words the game writes across the screen, as a picture of its own.
enum class Notice { None, HalfTime, FullTime, ExtraHalfTime, Penalties, End, ChallengeWon, ChallengeLost, Goal };

// The film of a goal: the game shows the score as it was, then the new one with the name.
struct Celebration {
    int team = 0;         // the one that scored
    bool counted = false; // the new score is shown
    int player = -1;      // a roster id, once counted
};

// The totals over the film of a duel: they turn before they stop.
struct Outcome {
    bool on = false;
    int value[2] = {0, 0}; // ours first
    int winner = -1;       // once they stopped: 0 or 1
};

struct Change {
    int out = -1, in = -1; // roster ids
};

struct Goal {
    int player = -1;  // a roster id
    int half = 0;     // 1 and 2, then 3 and 4 in extra time
    int seconds = 0;  // of that half
};

struct Figures {
    int shots = 0, techniques = 0, possession = 0; // possession: out of a hundred
    std::vector<Goal> goals;
};

struct Rival {
    int player = -1;    // a roster id
    bool fresh = false; // never met before
};

struct Reward {
    struct Member {
        int player = -1;             // a roster id
        int before = 0, level = 0;   // his level before the match, and now that the experience is being counted
        float from = 0, to = 0;      // of the way to the next level: where he was in this one, where he is
        std::vector<int> learned;    // records of command.dat (cartridge_names.h)
    };
    struct Item {
        int id = 0, kind = 0; // of the game's table; the kind and the name are put there by button_play_hook.cpp
        std::string name;
    };
    int points = 0, fair_play = 0, total = 0; // of experience, for each of ours who played: the first two make the third
    int motivation = 0, friendship = 0;
    bool counted = false; // the game has finished counting
    std::vector<Item> items;
    std::vector<Member> team;
};

constexpr int kMostCommands = 10; // 8 of the game's list and the two extra ones

struct Choice {
    Face face = Face::None;
    bool defending = false;      // the ball is theirs
    int us = -1, them = -1;      // who chooses, who he faces
    std::vector<int> ours, theirs; // everyone who takes part, the two above first
    int form[2] = {-1, -1};      // the totals the game writes over the field in a duel, ours first; -1: none
    bool waiting = false;        // the commands are on screen
    std::vector<Command> commands;
};

struct Match {
    bool on = false;         // the field is on screen
    bool scene = false;      // the field, or the 3D scene of a technique or of a shot
    bool play = false;       // the ball is in play: nothing else has the screen
    int score[2] = {0, 0};
    int seconds = 0;         // of this half; those left in a match of four
    int half = 1;            // 3 and 4 in extra time, 5 for the penalties
    bool mini = false;       // four a side
    std::string aim;         // what this match asks for to be won, in the game's bytes; often empty
    std::string team[2];     // in the game's bytes
    int team_number[2] = {0, 0}; // of team.pkb (cartridge_names.h): what the game's scoreboard shows
    Stage stage = Stage::Other;
    std::vector<button_play::Area> buttons; // the game's own under ours: kButtonGo, kButtonMenu, kButtonRun, and the two of Replay
    int button = 0;                         // the one the buttons would press, 0 for none
    bool tap = false;                       // no button: the game goes on with a tap anywhere, or A
    Restart restart = Restart::None;        // Placement
    bool kick_off = false;                  // the ball is on the middle of the field
    bool over = false;                      // Stats: of the whole match
    Next next = Next::Other;                // Stats
    Notice notice = Notice::None;
    Celebration celebration; // Notice::Goal
    Outcome outcome;         // of a duel; the players in `choice`, with no command
    float light = 1;         // of a film: 0 when the game has it black
    ShootOut shoot_out;                     // Penalties
    std::vector<Change> changes;
    std::vector<Rival> rivals; // Challenge: from the left
    Reward reward;             // Reward
    Figures figures[2];
    int holder = -1;
    float ball_x = 0, ball_z = 0;
    float view_x = 0, view_z = 0; // world units at the left and top of the touch screen
    Player player[kPlayers];
    Choice choice;
    bool film() const { return notice == Notice::Goal || outcome.on; } // over the 3D scene, not over the field
};

// The touch areas of the buttons of a placement, a time-out and the figures; running away, from a match met in the street.
constexpr int kButtonGo = 0x01, kButtonMenu = 0x02, kButtonRun = 0x03;
constexpr int kButtonAgain = 0x1A, kButtonBack = 0x1B; // Replay

// Everything above. `manager`: the play manager. Outside a match, a Match that is not `on`.
Match read(const button_play::Memory &m, Calls &game, uint32_t manager);

// The game's sprites over a film: the word and the score of a goal, the totals of a duel (ours, theirs); 0 for none.
struct FilmSprites {
    bool running = false; // a film is on
    int word = 0, score = 0;
    int totals[2] = {0, 0};
    bool goal() const { return word || score; }
};
FilmSprites film_sprites(const button_play::Memory &m, uint32_t manager);
// The match seen from above is on the small screen, in play or placed.
bool seen_from_above(const button_play::Memory &m, uint32_t manager);

// Takes the command at `place` of the list, with the game's own handler of its button: it refuses with its own sound
// what it refuses. False when the game does not wait for one, or for a shot on its way: that handler is not a function
// of its own, so the button is pressed (button_of).
bool take_command(const button_play::Memory &m, Calls &game, uint32_t manager, int place);

// The game's button of a command of a shot on its way, by its `place`; false when it is not on screen.
bool button_of(const button_play::Memory &m, int place, button_play::Area &out);

// Who came in for whom since the ball was last in play: the game's screen says it with words of its own.
class LineUps {
public:
    // Once a frame. At a Change it fills `changes`; without any (a state loaded there) the game's own screen is left on.
    void frame(Match &v);

private:
    int place_[kPlayers] = {};
    bool known_ = false;
    std::vector<Change> found_;
};

// What a match won gives. The game writes the experience of the team only when its page closes, and takes a technique
// off its list once it has said it: ours counts at its own pace until the game has done, and keeps the list.
class Rewards {
public:
    // Once a frame, after read().
    void frame(const button_play::Memory &m, uint32_t manager, Match &v);

private:
    int frames_ = 0;
    std::vector<std::vector<int>> learned_;
};

// The choice between the commands, two a row: the directions, A, B to let a shot go, and a click on one of ours.
class Chooser {
public:
    struct Result {
        uint32_t taken = 0; // buttons the game must not see
        int take = -1;      // Command::place of the one taken now
    };
    // One frame. `clicked`: the line the mouse took since the last one, -1 for none.
    Result frame(const Match &v, const button_play::Pad &pad, int clicked);
    Chooser() = default;
    int line() const { return line_; } // the one chosen, in Choice::commands

private:
    Chooser(int rest, int switched) : rest_(rest), switched_(switched) {}

    int line_ = 0;
    uint32_t shown_ = 0; // which choice the line belongs to
    bool steered_ = false;
    int rest_ = 0;       // frames before another one can be taken: the game is closing its menu
    int switched_ = 0;   // frames for the game to show the next player, once his button was taken
};

} // namespace game::match_view
