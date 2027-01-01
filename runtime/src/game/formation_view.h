// The game's "Formation" screen as one page of the window (docs/NATIVE-PAGES.md): the team in its places on the pitch and
// on the bench, the formations the club owns, each with its own small pitch, and its special tactics. What the page shows
// and what a click on it is; formation_page.cpp keeps it, by the rules of formation_rules.h. The same page as in the DS
// games' engine, which have no tactics.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "team_pitch.h"
#include "team_view.h"

namespace game {

constexpr int kFormPlaces = 16, kFormEleven = 11;    // the goalkeeper's first, then the bench
constexpr int kFormColumns = 5, kFormRows = 2, kFormShown = kFormColumns * kFormRows; // the formations, shown at once
constexpr int kFormOptions = 6;                      // formations, tactics, key player, equipment, techniques, items

// The page's areas.
enum FormationArea {
    kFormPrevious = 0x0B, kFormNext = 0x0C, // the wheel
    kFormBack = 0x34, kFormLetGo = 0x35, kFormOk = 0x36, kFormOptionsOpen = 0x37, kFormShapes = 0x38,
    kFormOption = 0x40,  // + line of the menu
    kFormTactic = 0x60,  // + line of the tactics
    kFormPick = 0x100,   // + place
    kFormDrag = 0x120,   // + place: the mouse takes the player who is there
    kFormOver = 0x140,   // + place: over this one
    kFormDrop = 0x160,   // + place
    kFormMenu = 0x180,   // + place: the menu of who is there
    kFormSet = 0x200,    // + line of the formations
    kFormLook = 0x300,   // + line: the mouse is over it, the pitch shows it
};

enum class FormMode { Team, Carry, Shapes, Options, Tactics };

// A place on a formation's small pitch, from our goal (x 0) to the attack (x 1), and across (y 0 to 1).
struct FormSpot {
    float x = 0, y = 0;
};

struct FormShape {
    int item = 0; // 0: no line
    std::string name;
    FormSpot at[kFormEleven];
    int players = kFormEleven;
};

struct FormTactic { // of the whole team, used in a match with the team's own TP
    std::string name, words;
    int kind = 0; // 1 attack and defense, 2 attack, 3 defense, 4 a kick
    int cost = 0;
};

struct FormationView {
    bool ready = false;
    float dark = 0;
    FormMode mode = FormMode::Team;
    bool four = false;                  // the team of the battles: the first four places, no bench
    std::string title;                  // the menu's word for it, for that team
    TeamPlayer players[kFormPlaces];    // uid 0: nobody
    int fp[kFormPlaces] = {}, fp_max[kFormPlaces] = {};
    bool refuses[kFormPlaces] = {};     // the carried player cannot go there
    bool locked[kFormPlaces] = {};      // the story keeps this one where they are
    int key = -1;                       // the place of the key player
    int place = 0, carried = -1;
    bool dragged = false;
    team::Formation now, next;          // the team's, and the one looked at
    bool changes = false;               // the two differ
    int strength[3] = {}, strength_after[3] = {}; // of the defense, the midfield, the attack: our own reckoning
    std::string name, about;            // of the formation shown
    FormShape shown[kFormShown];
    int count = 0, scroll = 0, line = 0, current = -1; // lines: the one looked at, the team's
    int option = 0, options = kFormOptions;
    bool can[kFormOptions] = {};        // which of them the game lets through
    std::vector<FormTactic> tactics;    // the team's
    int tactic = 0;                     // the one looked at
    int team_tp = 0, team_tp_max = 0;
    float moved = 0;                    // two have just changed places, 1 to 0
    int swapped[2] = {-1, -1};
    bool refused = false;               // the game does not let this team leave the page
};

} // namespace game
