// The two screens of a training spot as one page of the window (docs/NATIVE-PAGES.md): who trains the spot's stat, with
// what it costs and how far each can still go, then what the training gave. What the page shows and what a click on it
// is; train_page.cpp keeps it, by the rules of train_rules.h. The same page as in the DS games' engine.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>

#include "team_view.h"

namespace game {

constexpr int kTrainPlayers = 16, kTrainColumns = 2; // the team, on two columns
constexpr int kTrainStats = 9; // the seven stats in the sheet's order, then FP and TP: a spot each

// The page's areas.
enum TrainArea {
    kTrainYes = 0x1A, kTrainNo = 0x1B,
    kTrainBack = 0x34, kTrainOk = 0x36,
    kTrainPick = 0x100, // + place in the list: "this one?"
};

enum class TrainMode { List, Sure, Done }; // Done: what it gave
enum class TrainWhy { Fine, Money, Full }; // why not this one

struct TrainPlayer {
    TeamPlayer who;
    int stat = 0; // the spot's, now
    int room = 0; // what training can still add to it
    int price = 0;
    int lowers = -1; // the stat that goes down in exchange, once all of the player's points are given; -1: none
    TrainWhy why = TrainWhy::Fine;
};

struct TrainView {
    bool ready = false;
    float dark = 0;
    TrainMode mode = TrainMode::List;
    int stat = 0; // what is trained here
    TrainPlayer players[kTrainPlayers];
    int player = 0;
    bool yes = false;
    int money = 0;
    std::string money_word; // what the cartridge calls them
    // Done.
    TeamPlayer who;
    int before[kTrainStats] = {}, after[kTrainStats] = {};
    bool full = false; // as far as this player goes
};

} // namespace game
