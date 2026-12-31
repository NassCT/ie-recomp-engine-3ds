// The transfers of the game's terminal as one page of the window (docs/NATIVE-PAGES.md): which team, then which of its
// players, and what they cost. What the page shows and what a click on it is; transfer_page.cpp reads it.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "emblem_view.h"
#include "team_view.h"

namespace game {

constexpr int kTransferRows = 6; // of teams in a column: the pages of the game's list
constexpr int kTransferPlayers = 8; // at most

enum class TransferStep {
    Teams, TeamSure, // which team; this one?
    Players, // which player
    Invite, Pay, // this one? at this price?
    Again, // another search: in the same team, in another
    Said // the game says what comes next, and leaves after a press
};

enum TransferArea : int {
    kTransferOk = 1, kTransferBack, kTransferYes, kTransferNo,
    kTransferChoice = 0x10, // + the line of the menu of another search
    kTransferLine = 0x20, // + the team, or the player, then the two lines after the players
};

struct TransferTeam {
    std::string name;
    Emblem emblem;
    bool open = false; // it has players for us
};

struct TransferView {
    bool ready = false;
    float dark = 0;
    TransferStep step = TransferStep::Teams;
    bool free = false; // it waits for the player
    std::string words; // what the game says
    int friendship = 0;

    std::vector<TransferTeam> teams;
    int line = 0; // the chosen team or player
    bool yes = false;
    int choice = 0; // the chosen line of the menu of another search

    bool players = false; // the second screen
    TransferTeam from; // the team they are from
    std::vector<TeamPlayer> list;
    TeamView sheet; // of the chosen player, when `known`
    bool known = false;
    int cost = 0;
};

} // namespace game
