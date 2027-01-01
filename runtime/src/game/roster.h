// The players of the team as the game keeps them in its memory, and what its tables say of a technique, an item, a
// formation. For the port's own pages: only read here.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "button_play.h"
#include "team_pitch.h"

namespace game::roster {

using Memory = button_play::Memory;

constexpr uint32_t kMatch = 0x08B3D6C0u; // the team and its library
constexpr uint32_t kTeams = kMatch + 0x24u, kTeamSize = 0x4Cu;
constexpr uint32_t kTeamName = 0, kTeamFormation = 0x22, kTeamFour = 0x24, kTeamEmblem = 0x2D, kTeamCaptain = 0x2E; // of one of the two teams, the first ours

// A player as their sheet shows them.
struct Person {
    uint32_t entry = 0;
    uint16_t uid = 0;
    uint8_t position = 0; // 1 goalkeeper, 2 defender, 3 midfielder, 4 forward
    uint8_t element = 0; // 1 wind, 2 wood, 3 fire, 4 earth
    uint8_t number = 0, level = 0;
    bool girl = false;
    uint32_t xp = 0;
    uint16_t fp = 0, fp_max = 0, tp = 0, tp_max = 0;
    uint16_t boots = 0, accessories[2] = {}; // items
    uint16_t profile = 0; // the line of unitbase.STR
    uint16_t techniques[6] = {};
    uint8_t uses[6] = {}; // how often each was used: it grows by them
    uint16_t head = 0; // the pictures of the portrait (face2d)
    uint8_t build = 0, neck = 0;
    uint8_t expression = 0; // of the face, 0 the usual one
    bool other_shirt = false, keeps_goal = false; // either: the second of the two pictures a shirt has
};

// The entries of all our players, by their uid; entry_of looks one up, 0: not one of ours.
std::vector<std::pair<uint16_t, uint32_t>> entries(const Memory &m, bool gone = false); // gone: those who left too
uint32_t entry_of(const Memory &m, uint32_t uid);
std::optional<Person> person(const Memory &m, uint32_t entry);
std::string letters(const Memory &m, uint32_t at, size_t size); // the game's, up to a 0
std::string name(const Memory &m, uint32_t entry); // "Mark Evans"
std::string nickname(const Memory &m, uint32_t entry); // "Mark"

std::string team_name(const Memory &m, int team = 0);

// A technique of the game's table, by its number.
struct Technique {
    uint8_t kind = 0; // 1 dribble, 2 block, 3 shot, 4 save, 5 skill; 0 a plain command
    uint8_t element = 0;
    uint8_t growth = 0; // its group in lvup_command.dat, 0: it does not grow
    char sign = 0; // the game's letter after its name: B stops a shot on its way, C adds to one, L goes from afar
    uint16_t cost = 0; // TP
    uint16_t line = 0, words = 0; // of command.STR
    uint8_t partners = 0; // who do it with them, 2 at most
    uint8_t asks = 0; // of the first of them: an element, a place..., 0x51: to be one player, always the same
};
std::optional<Technique> technique(const Memory &m, uint32_t id);
uint32_t technique_at(const Memory &m, uint32_t id); // where the game has it
std::string technique_name(const Technique &t);
std::string technique_words(const Technique &t); // what the game says of it
std::string technique_stage(const Technique &t, int stage); // "L2", "+1", "V3"; nothing at the first
std::string technique_grown(const Technique &t, int uses); // as the game shows it: "L2", "+1", "V3"; nothing at first

// An item of the game's table, by its number.
struct Item {
    uint8_t kind = 0; // 1 drink, 2 food, 3 meal, 9 a map, 11 and 12 the story's things, 21 kit, 22 boots, 23 gloves, 24, 25...
    uint16_t points = 0; // what it gives back; over 0x4000, the number of what it adds to who wears it
    uint16_t price = 0, number = 0;
    uint8_t tag = 0; // what a post of the blog calls it by
    bool worn() const { return points >= 0x4000; }
};
std::optional<Item> item(const Memory &m, uint32_t id);
int item_count(const Memory &m, uint32_t id); // ours, those worn included
struct Bonus { // what a worn item adds
    int16_t stats[7] = {}; // in the sheet's order
    int16_t fp = 0, tp = 0;
};
struct Tactic { // a special tactic, by the number of its item
    uint8_t kind = 0; // 1 attack and defense, 2 attack, 3 defense, 4 a kick
    uint8_t cost = 0; // of the team's TP
    std::string name, words;
};
Tactic tactic(const Memory &m, uint32_t number);
Bonus item_bonus(const Memory &m, const Item &item);
std::string item_name(uint32_t item);
std::string item_words(uint32_t item); // what the game says of it

// Which of the game's teams its screens show: 0, unless the game says another.
uint32_t our_side(const Memory &m);
// The team that plays: who has each of its 16 spots, the first eleven on the pitch; 0: nobody.
uint32_t team_uid(const Memory &m, int spot);
uint32_t four_uid(const Memory &m, int spot); // of the four who play the battles, in their formation

std::optional<team::Formation> formation(uint32_t number); // from 1, from 101 those of the battles

// The shirt a team wears: its line in the game's list, and which of its looks.
struct Shirt {
    uint16_t line = 0;
    bool home = false;
};
Shirt shirt(const Memory &m, int team = 0);

} // namespace game::roster
