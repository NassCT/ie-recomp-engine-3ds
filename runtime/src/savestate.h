#pragma once
// Savestates (numbered slots in <data>/savestates/<stem>-slot<N>.state) and rewind.
//
// Copyright (c) 2026 NassCT. The same behaviour, slots, files and rewind as the savestates of
// IE Recomp's DS engine (ie-recomp-engine, runtime/src/savestate.cpp, MIT).
#include <cstdint>
#include <string>
#include <vector>

namespace savestate {

constexpr int SLOTS = 6;       // the player's slots, 1..SLOTS (as the DS engine)
constexpr int REWIND_EVERY = 4; // game frames between two rewind states

// sets the file names' stem ("ie3ogre") and hooks the safe point into the kernel
void init(const std::string &stem);

// Requests from the frontend (any thread), carried out at the next safe point of the game.
void request_save(int slot);
void request_load(int slot);
// what the session log hears of (frontend/session.h): a slot saved or loaded, the rewind held or let go
enum class Event { Saved, Loaded, RewindHeld, RewindReleased };
void set_event_hook(void (*hook)(Event what, int slot));
bool delete_slot(int slot);
// Before the program ends: the slots saved a moment ago are written (they are on the side).
void finish_writes();

// The phone puts the game away and may end the program (IE3_RESUME=1 only; nothing offers it yet). The
// game as it is now goes to a file of its own, never a slot, which the next start uses up. Called before
// the game is paused; waits `wait_ms` for a safe point. True when the file is on the disk.
bool resume_keep(int wait_ms);
// The game is back, or the player starts anew: before it runs again. False when the file stays there.
bool resume_forget();

// What the pause menu's Savestates page shows for a slot.
struct SlotInfo {
    std::string text;      // "" when empty; otherwise when it was saved, or why it can't be loaded
    bool loadable = false;
    std::string thumbnail; // its picture (PNG), "" when none
    std::string place;     // where it was saved, "" when unknown
};
SlotInfo describe(int slot);
// the file a slot's picture goes to (the frontend writes it after a save)
std::string thumbnail_path(int slot);

// Rewind: keeps up to `seconds` of states in memory, one every `every` game frames.
void rewind_configure(bool enabled, int seconds, int every);
// How much memory the states kept take at most, past the newest: a phone with little of it keeps less.
void rewind_set_budget(size_t bytes);
bool rewind_enabled();
// Once per game frame (the frontend's frame clock): captures a state every `every` frames, or
// while `held` goes one state back each frame. Returns false while held when nothing is left.
bool rewind_frame(bool held);
// a line for the log about the states kept
void rewind_log();

// Goal replays (frontend/goal_replay.h). Each rewind state is tagged with the game frame given
// here when it is taken (the frontend's count, without replayed frames).
void rewind_tag_now(int tag);
int rewind_newest_tag();          // -1 when none
std::vector<int> rewind_tags();   // the kept states' tags, oldest first
// At the next safe point: copies of the kept states from the first one tagged `from_tag` or
// later are made (the rewind memory stays as it is), the state now is kept whole, and the first
// copy is loaded. A step loads the next copy; the end loads back the state from before.
void replay_request_begin(int from_tag);
void replay_request_step();
void replay_request_end();
bool replay_running();       // from the begin's load to the end's
int replay_loaded_tag();     // the tag of the copy loaded last; -2 when the begin failed
int replay_next_tag();       // the tag of the next copy, -1 at the last one
uint32_t replay_loads();     // counts the loads (begin, steps, end, a failed begin)

// A message for the player once a request is done ("Slot 2 saved"), "" when none; taken once.
std::string take_message();
// true once after a state was loaded (savestate or rewind): the frontend restarts its sound
bool take_loaded();
// counts the states loaded, rewind and replays too: what a hook learned before one may not hold after it
uint32_t loads();
// true when a save or load waits for its safe point
bool pending();

// How many times the game started again from its boot state (it does after a story match lost).
uint32_t restarts();

} // namespace savestate
