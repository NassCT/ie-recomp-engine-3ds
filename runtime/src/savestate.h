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
bool rewind_enabled();
// Once per game frame (the frontend's frame clock): captures a state every `every` frames, or
// while `held` goes one state back each frame. Returns false while held when nothing is left.
bool rewind_frame(bool held);
// a line for the log about the states kept
void rewind_log();

// A message for the player once a request is done ("Slot 2 saved"), "" when none; taken once.
std::string take_message();
// true once after a state was loaded (savestate or rewind): the frontend restarts its sound
bool take_loaded();
// true when a save or load waits for its safe point
bool pending();

} // namespace savestate
