// The game's "Friends" screen as one page of the window (docs/NATIVE-PAGES.md): the players, their portraits, stats and
// techniques, drawn at the window's resolution (frontend/team_page.h). This is what the page shows and what a click on it
// is; team_page.cpp keeps it, by the rules of team_rules.h.
//
// It is a page of the port's own, made for a window and a mouse, the same as in the DS games' engine: the match's team on
// the pitch in its formation, the bench beside it, the reserve under them, sorted, filtered and searched as the player
// likes, and a player changes place by being dragged there. What may be done to the team is the game's.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace game {

constexpr int kTeamPlaces = 116, kTeamPlayers = 16;     // places: the team's, then the reserve's
constexpr int kTeamEleven = 11, kTeamBench = kTeamPlayers - kTeamEleven;
constexpr int kTeamColumns = 16, kTeamRows = 3;         // the reserve's grid, and its rows shown at once
constexpr int kTeamShown = kTeamColumns * kTeamRows;
// The page of the menus' themes has the team in a list instead of on the pitch: `across` a row, or read downwards in
// columns; and the reserve beside it. By look: the native page's own, the arcade lines, the cards.
struct TeamGrid {
    int across = 0; // 0: on the pitch, the reserve under it
    bool down = false;
    int columns = kTeamColumns, rows = kTeamRows;
};
constexpr TeamGrid kTeamGrids[3] = {{}, {2, true, 1, 8}, {4, false, 1, 4}};
constexpr int kTeamSearchMost = 12;                     // letters
constexpr int kTeamNumbers = 20, kTeamNumberColumns = 5; // the shirts' numbers, as the page lays them out

// How the reserve is sorted: its usual order, then the lines of the panel. The stats follow kTeamByStat in the sheet's
// order.
enum TeamSort : uint8_t { kTeamUsual, kTeamByName, kTeamByLevel, kTeamByPosition, kTeamByElement, kTeamByFp, kTeamByTp, kTeamByStat, kTeamSorts = kTeamByStat + 7 };

// The panel that sorts and filters: the sorts, the four positions, the four elements, then everything shown again.
enum TeamArrange { kTeamArrangePosition = kTeamSorts, kTeamArrangeElement = kTeamArrangePosition + 4, kTeamArrangeAll = kTeamArrangeElement + 4, kTeamArranges };

// The panel of line-ups: the best team by our reckoning, the ones the player keeps, the team as it was before.
enum TeamLineups { kTeamBalanced, kTeamAttacking, kTeamDefending, kTeamKept, kTeamUndo = kTeamKept + 3, kTeamLineups };

// The page's areas.
enum TeamArea {
    kTeamPrevious = 0x0B, kTeamNext = 0x0C,  // the wheel: a row of the reserve
    kTeamYes = 0x1A, kTeamNo = 0x1B,
    kTeamBack = 0x34, kTeamOk = 0x36,
    kTeamOption = 0x40,         // + line of the player's menu
    kTeamArrangeOpen = 0x4F,
    kTeamArrangeItem = 0x50,    // + TeamSort or TeamArrange
    kTeamSearch = 0x70, kTeamSearchEnd, kTeamSearchClear, kTeamErase,
    kTeamCarry = 0x78, kTeamLetGo,
    kTeamLineupsOpen = 0x7A,
    kTeamLineup = 0x80,         // + line of the panel of line-ups (TeamLineups): done
    kTeamLineupSave = 0x90,     // + 0 to 2: the team is kept there
    kTeamLineupOver = 0xA0,     // + line: the mouse is on it, the pitch shows it
    kTeamWear = 0xC0,           // + 0 to 19: the chosen player wears this number
    kTeamScroll = 0x100,        // + the first row shown
    kTeamPick = 0x1000,         // + place: chosen, or where the carried player goes
    kTeamMenu = 0x1100,         // + place: its menu
    kTeamDrag = 0x1200,         // + place: the mouse takes it, goes over another one, lets it go there
    kTeamOver = 0x1300,
    kTeamDrop = 0x1400,
    kTeamOrder = 0x1500,        // + place: the carried player changes place there in the team's list, as on the game's screen
    kTeamWalker = 0x1600,       // + 0 to 3: the chosen player walks with the hero in this one's place
    kTeamType = 0x10000,        // + a letter typed in the search (Unicode)
};

// What the page is doing.
enum class TeamMode { List, Options, Arrange, Typing, Confirm, Carry, CannotMove, TooFew, Walk, Lineups, Number };

// The lines of the player's menu.
enum TeamOptions { kTeamEquipment, kTeamTechniques, kTeamItems, kTeamWalk, kTeamNumber, kTeamExclude, kTeamOptions };

using TeamPicture = std::shared_ptr<const std::vector<uint32_t>>;  // kTeamPictureSize squared, RGBA bytes
constexpr int kTeamPictureSize = 64 * 6;

struct TeamPlayer {
    int uid = 0;  // 0: an empty place
    std::string name;
    int position = 0;  // 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
    int level = 0;
    bool captain = false, walking = false;  // on the field with the hero
    bool key = false;                       // needed by the story: cannot be excluded
    bool locked = false;                    // cannot be moved for now
    bool refuses = false;                   // while another one is carried: cannot go here
    int element = 0;                        // 1 wind, 2 wood, 3 fire, 4 earth
    bool arriving = false;                  // a line-up is tried on: was not at this spot
    int gain = 0;                           // while another one is carried: what the team wins or loses there
    bool rated = false;                     // `gain` is known
    int value = 0;                          // what the reserve is sorted by, when it is a number
    int number = 0;                         // on the shirt
    uint32_t picture_id = 0;                // changes with the picture
    TeamPicture picture;
};

struct TeamTechnique {
    std::string name;
    int kind = 0;  // 1 dribble, 2 block, 3 shot, 4 save, 5 skill
    int cost = 0;
    int element = 0;          // as a player's
    std::string grown;        // how far it has, as the game writes it; empty at first
    char sign = 0;            // the game's letter after its name: B, C or L
};

struct TeamView {
    bool ready = false;  // false: the screen is opening, only the ground is drawn
    float dark = 0;      // opening or closing, 1: black
    TeamMode mode = TeamMode::List;
    int place = 0, carried = -1;  // -1: nobody is carried
    bool dragged = false;         // by the mouse
    int option = 0, line = 0;     // of the player's menu, of the panel
    int sort = 0, position = 0, element_shown = 0;  // the filters: 0 all
    bool reversed = false, yes = false, can_move = false, can_exclude = false;
    std::string search;
    int swapped[2] = {-1, -1};  // two places that have just changed players
    float fresh = 0;            // how lately, 1 to 0
    TeamGrid grid;
    TeamPlayer team[kTeamPlayers];
    int slot[kTeamPlayers] = {};  // who is where: the eleven of the formation, then the bench; places of `team`, -1: nobody
    uint32_t formation = 0;       // its number; its name, and where its spots are (team_pitch.h)
    std::string formation_name, team_name;
    uint8_t role[kTeamEleven] = {}, across[kTeamEleven] = {}, back[kTeamEleven] = {};
    int strength[3] = {}, strength_after[3] = {};  // of the defense, the midfield, the attack: our own reckoning
    struct Lineup {
        bool on = false;  // can be used
        std::string formation;  // it was kept with
    } lineups[kTeamLineups];
    int missing = 0;  // of the line-up tried on: who is no longer there, or cannot move
    int wearer[kTeamNumbers] = {};  // who has each shirt's number: a place of the team, -1: nobody
    std::string walkers[4];
    bool can_walk = false, can_replace[4] = {};
    int reserve = 0, found = 0, scroll = 0, rows = 0;  // players of the reserve, those the filters keep, in rows
    TeamPlayer shown[kTeamShown];                      // from the row `scroll`
    int shown_place[kTeamShown] = {};
    TeamPlayer chosen;
    bool compared = false;  // with the carried player: `other` holds their stats
    int other[7] = {};
    std::string carried_name;
    TeamPlayer carried_player;
    int other_fp = 0, other_tp = 0;
    std::vector<TeamTechnique> other_techniques;
    // The chosen player.
    std::string full_name, profile, boots, accessories[2];
    int element = 0;  // 1 wind, 2 wood, 3 fire, 4 earth
    bool girl = false;
    int number = 0, fp = 0, fp_max = 0, tp = 0, tp_max = 0, stats[7] = {};
    uint32_t experience = 0;
    std::vector<TeamTechnique> techniques;
    int unknown = 0;  // techniques still to learn
};

}  // namespace game
