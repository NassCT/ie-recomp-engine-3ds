#pragma once
// IE3's match memory (Team Ogre Attacks!, Europe; docs/IE3-MATCH.md): the roster of the match, the
// players' live records (team, formation place, position, FP and TP), the ball and who holds it, the
// match clock and the scene that says whether the ball is in open play. Read only, every frame, into
// a MatchSample (match_stats.h) for the statistics; the difficulty setting writes through the same
// map later. Header only, over a reader, for the unit tests.
//
// Addresses are those of ina_main3ogre loaded at 0x00C6B000 (data 0x08B1E000, bss 0x08B21F7C), where
// the 3DS engine always loads it for this cartridge.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include <cstdint>

#include "match_stats.h"

namespace frontend::ie3_match {

// --- globals -----------------------------------------------------------------------------------
// The roster object (a pointer to it): every player of the match by id, 0-15 the player's team,
// 16-31 the rival (4v4: 0-3 and 16-19; 11v11: 0-10 and 16-26).
inline constexpr uint32_t kVaRosterPtr = 0x08B1E390u;
inline constexpr uint32_t kRosterArray = 0x08;   // u32: the array of player pointers, by id
inline constexpr uint32_t kRosterCount = 0x18;   // u16: its size (32)
inline constexpr uint32_t kRosterPositions = 0x1C; // u32: the position records (0x20 bytes each)
inline constexpr uint32_t kRosterMotions = 0x20;   // u32: the motion records (0x90 bytes each)
inline constexpr int kRosterIds = 32;
inline constexpr int kRivalFirstId = 16;

// A player (0x98 bytes): his name in ASCII at +0x00 (16 bytes), the base FP and TP, his live records.
inline constexpr uint32_t kPlayerName = 0x00;
inline constexpr uint32_t kPlayerMatch = 0x68;    // u32: his match record (0x6C bytes)
inline constexpr uint32_t kPlayerMaxFp = 0x6C;    // u16: FP at kick-off
inline constexpr uint32_t kPlayerMaxTp = 0x6E;    // u16: TP at kick-off
inline constexpr uint32_t kPlayerPosition = 0x84; // u32: his position record
inline constexpr uint32_t kPlayerMotion = 0x88;   // u32: his motion record
// The match record (0x6C bytes)
inline constexpr uint32_t kMatchFp = 0x34;        // u16: FP now
inline constexpr uint32_t kMatchTp = 0x36;        // u16: TP now
inline constexpr uint32_t kMatchTeam = 0x56;      // s8: 0 the player's team, 1 the rival
inline constexpr uint32_t kMatchPlace = 0x57;     // u8: formation place 1-11 (1: the keeper)
// The position record (0x20 bytes): x and z on the field, 20.12 fixed point (world units)
inline constexpr uint32_t kPositionX = 0x00;
inline constexpr uint32_t kPositionZ = 0x04;
// The motion record (0x90 bytes): +0x1C the action he is doing (a code), +0x20 its countdown,
// +0x88 a counter that grows while he keeps the ball. Not needed for the statistics.
inline constexpr uint32_t kMotionAction = 0x1C;

// The ball: x, z, height (20.12), the last place, the kick's target, who holds it.
inline constexpr uint32_t kVaBall = 0x08B442E0u;
inline constexpr uint32_t kBallX = 0x00;
inline constexpr uint32_t kBallZ = 0x04;
inline constexpr uint32_t kBallHeight = 0x08;
inline constexpr uint32_t kBallHolder = 0x48;     // s32: the holder's id, -1 when nobody holds it
inline constexpr uint32_t kBallLastTouch = 0x4C;  // s32: who kicked or touched it last while nobody holds it

// The clock of a match: the frames played (u32, open play and cut-ins), 30 for a second of the scoreboard's.
inline constexpr uint32_t kVaPlayFrames = 0x08B40A60u;

// The play scene: a pointer to it, its two sub-scenes (+0x2C, +0x30) and their vtables.
inline constexpr uint32_t kVaPlayScene = 0x08B1E4D8u;
inline constexpr uint32_t kPlaySceneMain = 0x2C;
inline constexpr uint32_t kPlaySceneSub = 0x30;
inline constexpr uint32_t kVtMainPlayAction = 0x00F3DEF8u;
inline constexpr uint32_t kVtSubPlayAction11v11 = 0x00F3D9C8u;
inline constexpr uint32_t kVtSubPlayActionMini = 0x00F3F4F0u;
// The shot scenes: a shot flying to the keeper (main, seen on a shot from the kick-off spot) and the keeper's
// menu when the rival shoots at ours (second: Catch / Punch).
inline constexpr uint32_t kVtMainPlayShot = 0x00F3D6D4u;
inline constexpr uint32_t kVtSubPlayShootGK = 0x00F3D24Cu;
inline constexpr uint32_t kVtSubPlayDuel = 0x00F3E21Cu; // a duel: the commands, then what comes of them

// 20.12 fixed point to world units.
inline float fixed_to_units(int32_t v) { return float(v) / 4096.0f; }

// The goal area of a shot: in IE3's world units, the ball within this distance of the rival keeper.
inline constexpr float kShotRange = 64.0f;

// What the reader needs: readable(addr, size), u8/u16/u32(addr). Any struct with these works.
template <class Mem>
bool heap_pointer(const Mem &m, uint32_t p, uint32_t size) {
    return p >= 0x08000000u && p < 0x20000000u && m.readable(p, size);
}

// The vtables of the play scene's two sub-scenes, 0 when there is none.
template <class Mem>
void play_scenes(const Mem &m, uint32_t &main_vt, uint32_t &sub_vt) {
    main_vt = sub_vt = 0;
    if (!m.readable(kVaPlayScene, 4)) return;
    const uint32_t play = m.u32(kVaPlayScene);
    if (!heap_pointer(m, play, 0x34)) return;
    const uint32_t main = m.u32(play + kPlaySceneMain), sub = m.u32(play + kPlaySceneSub);
    if (heap_pointer(m, main, 4)) main_vt = m.u32(main);
    if (heap_pointer(m, sub, 4)) sub_vt = m.u32(sub);
}

// The ball is in open play: the match's main scene is the action and its sub-scene the 11v11 or 4v4
// play (not a duel, a shot at the keeper, a cut-in or a set piece).
inline bool open_play(uint32_t main_vt, uint32_t sub_vt) {
    return main_vt == kVtMainPlayAction && (sub_vt == kVtSubPlayAction11v11 || sub_vt == kVtSubPlayActionMini);
}

// A shot the game shows: the shot scene or the keeper's menu.
inline bool shot_scene(uint32_t main_vt, uint32_t sub_vt) {
    return main_vt == kVtMainPlayShot || sub_vt == kVtSubPlayShootGK;
}

// Fills `s` (all but the goals) from the match's memory. False when the roster or the ball can't be
// read (no match, a scene between two): `s` then holds nobody.
template <class Mem>
bool read_sample(const Mem &m, MatchSample &s) {
    if (!m.readable(kVaRosterPtr, 4) || !m.readable(kVaBall, 0x50)) return false;
    const uint32_t roster = m.u32(kVaRosterPtr);
    if (!heap_pointer(m, roster, 0x24)) return false;
    const int count = int(m.u16(roster + kRosterCount));
    const uint32_t array = m.u32(roster + kRosterArray);
    if (count <= 0 || count > kRosterIds || !heap_pointer(m, array, uint32_t(count) * 4)) return false;
    static_assert(MatchSample::kPlayers >= kRosterIds, "a MatchSample holds every id of the roster");
    int players = 0;
    for (int id = 0; id < count; ++id) {
        const uint32_t p = m.u32(array + uint32_t(id) * 4);
        if (!p || !heap_pointer(m, p, 0x98)) continue;
        const uint32_t rec = m.u32(p + kPlayerMatch), pos = m.u32(p + kPlayerPosition);
        if (!heap_pointer(m, rec, 0x6C) || !heap_pointer(m, pos, 0x20)) continue;
        const int team = int(int8_t(m.u8(rec + kMatchTeam)));
        if (team != 0 && team != 1) continue;
        s.team[id] = team;
        s.tp[id] = int(m.u16(rec + kMatchTp));
        // Formation places can change; identify the actual roster actor, not his place.
        // Retaining the player and record addresses plus the name also detects a reused slot.
        uint64_t identity = (uint64_t(p) << 32) | rec;
        for (uint32_t off = 0; off < 16; ++off) {
            const uint8_t c = m.u8(p + kPlayerName + off);
            if (!c) break;
            identity = (identity ^ c) * 1099511628211ull;
        }
        s.who[id] = identity;
        ++players;
        if (m.u8(rec + kMatchPlace) == 1 && !s.have_keeper[team]) {
            s.have_keeper[team] = true;
            s.keeper_x[team] = fixed_to_units(int32_t(m.u32(pos + kPositionX)));
            s.keeper_y[team] = fixed_to_units(int32_t(m.u32(pos + kPositionZ)));
        }
    }
    if (!players) return false;
    s.ball_x = fixed_to_units(int32_t(m.u32(kVaBall + kBallX)));
    s.ball_y = fixed_to_units(int32_t(m.u32(kVaBall + kBallZ)));
    const int holder = int(int32_t(m.u32(kVaBall + kBallHolder)));
    if (holder >= 0 && holder < count && s.team[holder] >= 0) {
        s.holder = holder;
        s.holder_team = s.team[holder];
        const uint32_t p = m.u32(array + uint32_t(holder) * 4);
        const uint32_t rec = m.u32(p + kPlayerMatch);
        s.holder_keeper = m.u8(rec + kMatchPlace) == 1;
    }
    uint32_t main_vt, sub_vt;
    play_scenes(m, main_vt, sub_vt);
    s.open_play = open_play(main_vt, sub_vt);
    // A shot: by the team of who kicked the ball last (nobody holds it while it flies to the keeper).
    const int last = int(int32_t(m.u32(kVaBall + kBallLastTouch)));
    if (shot_scene(main_vt, sub_vt) && s.holder < 0 && last >= 0 && last < count && s.team[last] >= 0)
        s.shot_team = s.team[last];
    return true;
}

} // namespace frontend::ie3_match
