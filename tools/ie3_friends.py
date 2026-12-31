#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Friends' teams in an Inazuma Eleven 3 save: lists the teams received by StreetPass, and puts the team of
another save among them, as if that player had been met (docs/IE3-SAVE.md, "Teams received by StreetPass").

    python3 tools/ie3_friends.py mine.dat                                  lists the 20 places
    python3 tools/ie3_friends.py mine.dat --add friend.dat -o new.dat      adds the team of friend.dat
    python3 tools/ie3_friends.py mine.dat --remove 3 -o new.dat            empties place 3

Then, in the game: title screen, Connect, StreetPass Challenge, Received Connect Teams. A match is only played
against a team of the second tab, "Favourite teams" (places 11 to 20): START puts a received team there. The input
save is never written over. Saves are personal: never commit one.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

import ie3_save as s

# The extra block of the save (offsets from 0x5A68)
VERSION = 2            # u32 at +0: the game reads the block only when it is 2
E_COUNT = 0x04         # u16: number of teams met, sent with one's own team
E_TEAMS = 0x08         # 20 teams of 0x7D0 bytes
E_RECORDS = 0x9C48     # 20 records of 0x28 bytes: the friend's figures (play time, wins, best players)
E_OWN_CUPS = 0x9F68    # 4 tournaments of 0x1C bytes: one's own
E_CUPS = 0x9FD8        # 20 tournaments of 0x1C bytes: the one each friend sent
TEAMS, FAVOURITES, OWN_CUPS = 20, 10, 4  # the favourites are the last ten places
TEAM_SIZE, RECORD_SIZE, CUP_SIZE = 0x7D0, 0x28, 0x1C

# A team, as in the save. In memory it takes 0x810 bytes: 0x40 bytes more after +0x90, which the save leaves out.
T_USED = 0x00          # u8: 1 when the place holds a team
T_CHAPTER = 0x01       # u8
T_LEVEL = 0x02         # u8: mean level of the team
T_AREA = 0x03          # u8
T_PLAY_FRAMES = 0x04   # u32
T_PRESTIGE = 0x08      # u32
T_WON = 0x0C           # u16: matches won against received teams, 0x04F8 of the save
                       # +0x0E: 1 once that team was beaten
T_MET = 0x10           # u16: teams the friend met ("Challenges")
T_FRIENDS = 0x12       # u16: players recruited so far ("Friends")
T_NAME = 0x20          # 20 bytes: the player's name
T_PLAYER_NAME = 0x38   # the same, again
T_MESSAGE = 0x50       # 0x40 bytes
T_FLAGS = 0x95         # bit 0: can be played against, bit 1: sent a tournament, bit 2: seen already
T_AUX2 = 0x96          # u16: 0x1048 of the save
T_PLAYERS = 0x98       # 16 players of 0x6C bytes, as in the roster
T_HEADER = 0x758       # 0x4C bytes, as at 0x3C28
T_LINEUP = 0x7A4       # u16[16]: the players' ids by place, 0 when empty
H_FORMATION, H_CUP_FORMATION = 0x22, 0x48
H_CREST = 0x2D
CRESTS = range(101, 125)  # those a player chooses from; the first one for a team that has none
ELEVENS = range(1, 50)    # the formations of eleven players (fmt.pkb)
KITS, ITEMS, MOVES = 561, 1024, 512  # records of wearset.dat, item.dat, command.dat: past them the game may stop
PARTNERS, UIDS = 0x1C, 0x1000  # two partners for each technique; the game reads a player's number on 12 bits
MESSAGE_LEN, NAME_LEN, HEADER_LEN = 0x40, 0x14, 0x4C

# A record, shown by "Play Records"
R_SCORERS = 0x00       # 3 times (u16 player, u16 goals)
R_CAPPED = 0x0C        # 3 times (u16 player, u16 matches)
R_HOURS, R_MINUTES = 0x18, 0x1A
R_BATTLES = 0x1C       # u16: 4v4 battles
R_MATCHES = 0x1E       # u16: matches won
R_FRIENDS = 0x20       # u16: players recruited so far
R_ROSTER = 0x22        # u8: players in the team now
R_DUELS = 0x23         # u8: duels won, in %
                       # +0x24 and +0x25: % of the binder and of the strips, which need the cartridge: left at 0

S_MESSAGE = 0x0588
S_RECRUITED = 0x0784   # 0x148 bytes, one bit a player
S_BATTLES = 0x0564
S_MATCHES = 0x0608
H_DUELS_WON, H_DUELS_LOST = 0x44, 0x46
MIN_PLAYERS = 11


def _verify(d: bytes | bytearray) -> None:
    """An active save with its four sums right. The anti-tamper byte is let through: this tool changes nothing it
    watches, and a save that the game itself accepts can have it set."""
    res = s.check(d)
    if res["slot_active"] != 1:
        raise s.SaveError("this save is empty: save once in the game first")
    bad = [name for name, ok in res["crc_ok"].items() if not ok]
    if bad:
        raise s.SaveError(f"damaged save (wrong sum: {', '.join(bad)})")


def _extra(d: bytes | bytearray) -> int:
    """Offset of the extra block, once sure that the game reads it."""
    _verify(d)
    if not d[s.H_HAS_EXTRA] or s.u32(d, s.EXTRA_RANGE[0]) != VERSION:
        raise s.SaveError("this save has no list of received teams: save once in the game first")
    return s.EXTRA_RANGE[0]


def team_from_save(d: bytes | bytearray) -> bytearray:
    """The team a save would send: its competition line-up, or the story's when that one was never made."""
    _verify(d)
    roster = {s.u16(d, off + s.P_UID): off for _, off in s.player_slots(d)}
    for place in (s.T_LINEUP_CONNECT_1, s.T_LINEUP_STORY):
        ids = s.lineup(d, place)
        known = [uid for uid in ids if uid in roster]
        if sum(uid in roster for uid in ids[:MIN_PLAYERS]) == MIN_PLAYERS and len(set(known)) == len(known):
            break
    else:
        raise s.SaveError("the other save has no complete team of 11 players")

    t = bytearray(TEAM_SIZE)
    levels = [d[roster[uid] + s.P_LEVEL] for uid in known]
    t[T_USED] = 1
    t[T_FLAGS] = 1
    t[T_CHAPTER] = d[s.B_CHAPTER]
    t[T_LEVEL] = (sum(levels) + len(levels) // 2) // len(levels)
    t[T_AREA] = d[s.B_AREA_ID]
    struct.pack_into("<I", t, T_PLAY_FRAMES, s.u32(d, s.B_PLAY_FRAMES))
    struct.pack_into("<I", t, T_PRESTIGE, s.u32(d, s.B_PRESTIGE))
    struct.pack_into("<H", t, T_WON, s.u16(d, 0x04F8))
    struct.pack_into("<H", t, T_AUX2, s.u16(d, 0x1048))
    if d[s.H_HAS_EXTRA]:
        struct.pack_into("<H", t, T_MET, s.u16(d, s.EXTRA_RANGE[0] + E_COUNT))
    struct.pack_into("<H", t, T_FRIENDS, recruited(d))
    name = d[s.B_PLAYER_NAME:s.B_PLAYER_NAME + NAME_LEN]
    t[T_NAME:T_NAME + NAME_LEN] = name
    t[T_PLAYER_NAME:T_PLAYER_NAME + NAME_LEN] = name
    t[T_MESSAGE:T_MESSAGE + MESSAGE_LEN] = d[S_MESSAGE:S_MESSAGE + MESSAGE_LEN]

    header = bytearray(d[s.T_NAME:s.T_NAME + HEADER_LEN])
    if header.startswith(b"Inazuma Jap"):  # the game shortens the national team's name
        header[7:0x1F] = bytes(0x1F - 7)
    if header[H_CREST] not in CRESTS:
        header[H_CREST] = CRESTS[0]
    for at in (H_FORMATION, H_CUP_FORMATION):  # with one of a match of four, nobody is on the pitch
        if s.u16(header, at) not in ELEVENS:
            struct.pack_into("<H", header, at, ELEVENS[0])
    # The game always sends Connect team 1, and swaps the two formations so that its own comes first. When this tool
    # falls back on the story's team, the story's formation is already first.
    if place == s.T_LINEUP_CONNECT_1:
        a, b = s.u16(header, H_FORMATION), s.u16(header, H_CUP_FORMATION)
        struct.pack_into("<H", header, H_FORMATION, b)
        struct.pack_into("<H", header, H_CUP_FORMATION, a)
    t[T_HEADER:T_HEADER + HEADER_LEN] = header
    for i, uid in enumerate(ids):
        if uid in roster:
            struct.pack_into("<H", t, T_LINEUP + 2 * i, uid)
    for i, uid in enumerate(known):
        t[T_PLAYERS + i * s.PLAYER_SIZE:T_PLAYERS + (i + 1) * s.PLAYER_SIZE] = \
            d[roster[uid]:roster[uid] + s.PLAYER_SIZE]
    players = [T_PLAYERS + i * s.PLAYER_SIZE for i in range(len(known))]
    items = [T_HEADER + o for o in (0x30, 0x32, 0x34, 0x4A)] + [p + o for p in players for o in (0x0E, 0x10, 0x12, 0x14)]
    if s.u16(t, T_HEADER + 0x26) >= KITS or any(s.u16(t, at) >= ITEMS for at in items) \
            or any(s.u16(t, p + 0x38 + 2 * i) >= MOVES for p in players for i in range(6)) \
            or any(s.u16(t, p + o) >= UIDS for p in players for o in (s.P_UID, *range(PARTNERS, PARTNERS + 24, 2))):
        raise s.SaveError("the other save has a thing that is not in the game's tables")
    if not all(1 <= t[p + s.P_LEVEL] <= 99 for p in players) or 0 not in header[:0x20]:
        raise s.SaveError("the other save has a player's level or a team name that the game could not have written")
    return t


def cup_from_save(d: bytes | bytearray) -> bytes:
    """The first of the player's own tournaments, or nothing. The game asks which one to send."""
    if not d[s.H_HAS_EXTRA] or s.u32(d, s.EXTRA_RANGE[0]) != VERSION:
        return b""
    for i in range(OWN_CUPS):
        o = s.EXTRA_RANGE[0] + E_OWN_CUPS + i * CUP_SIZE
        cup = bytes(d[o:o + CUP_SIZE])
        # Cup 1 to 16, one of its three names, seven opponents and three prizes among its sixteen, the maker's name
        # (the game always writes its last byte as zero).
        if 1 <= cup[0] >> 3 <= 16 and cup[0] >> 1 & 3 < 3 and max(cup[1:11]) < 16 and not cup[-1]:
            return cup
    return b""


def recruited(d: bytes | bytearray) -> int:
    return sum(b.bit_count() for b in d[S_RECRUITED:S_RECRUITED + 0x148])


def record_from_save(d: bytes | bytearray) -> bytearray:
    """The figures sent with the team."""
    r = bytearray(RECORD_SIZE)
    players = [(s.u16(d, off + s.P_UID), s.u16(d, off + s.P_GOALS), s.u16(d, off + s.P_GAMES))
               for _, off in s.player_slots(d)]
    players.sort(key=lambda p: -p[2])
    for i, (uid, _, games) in enumerate(players[:3]):
        struct.pack_into("<2H", r, R_CAPPED + 4 * i, uid, min(games, 9999) if i == 0 else games)
    players.sort(key=lambda p: -p[1])  # equal goals: the one with more matches first
    for i, (uid, goals, _) in enumerate(players[:3]):
        struct.pack_into("<2H", r, R_SCORERS + 4 * i, uid, min(goals, 9999) if i == 0 else goals)
    seconds = s.u32(d, s.B_PLAY_FRAMES) // 60
    struct.pack_into("<2H", r, R_HOURS, min(seconds // 3600, 999), seconds // 60 % 60)
    struct.pack_into("<3H", r, R_BATTLES, min(s.u32(d, S_BATTLES), 9999), min(s.u16(d, S_MATCHES), 9999),
                     min(recruited(d), 9999))
    won, lost = s.u16(d, s.T_NAME + H_DUELS_WON), s.u16(d, s.T_NAME + H_DUELS_LOST)
    r[R_ROSTER] = len(players)
    r[R_DUELS] = won * 100 // (won + lost) if won + lost else 0
    return r


def teams(d: bytes | bytearray) -> list[dict]:
    """The received teams, with the number of their place (1 to 20)."""
    base = _extra(d)
    out = []
    for i in range(TEAMS):
        o = base + E_TEAMS + i * TEAM_SIZE
        if d[o + T_USED]:
            out.append({
                "place": i + 1,
                "player": s.decode_text(d[o + T_NAME:o + T_NAME + NAME_LEN]),
                "team": s.decode_text(d[o + T_HEADER:o + T_HEADER + 32]),
                "level": d[o + T_LEVEL],
                "chapter": d[o + T_CHAPTER],
                "players": [uid for uid in s.lineup(d, o + T_LINEUP) if uid],
            })
    return out


def put(d: bytearray, team: bytes | bytearray, record: bytes | bytearray, place: int | None = None,
        cup: bytes = b"") -> int:
    """Writes a team in a place: the one asked for, else that of the same player and team names, else the first empty one."""
    base = _extra(d)
    at = [base + E_TEAMS + i * TEAM_SIZE for i in range(TEAMS)]
    if place is None:
        same = [i for i, o in enumerate(at) if d[o] and _who(d, o) == _who(team, 0)]
        free = [i for i, o in enumerate(at) if not d[o]]
        if not same and not free:
            raise s.SaveError("the 20 places are taken: remove a team first")
        i = (same or free)[0]
    else:
        i = _index(place)
        if d[at[i]]:
            raise s.SaveError(f"place {place} is taken: remove its team first")
    _clear(d, base, i)
    d[at[i]:at[i] + TEAM_SIZE] = team
    o = base + E_RECORDS + i * RECORD_SIZE
    d[o:o + RECORD_SIZE] = record
    if cup:
        d[at[i] + T_FLAGS] |= 2
        o = base + E_CUPS + i * CUP_SIZE
        d[o:o + CUP_SIZE] = cup
        if i >= FAVOURITES:  # the game asks to keep it when a received team becomes a favourite
            own = [base + E_OWN_CUPS + k * CUP_SIZE for k in range(OWN_CUPS)]
            free = [o for o in own if not d[o] >> 3]
            if free and all(d[o:o + CUP_SIZE] != cup for o in own):
                d[free[0]:free[0] + CUP_SIZE] = cup
    s.fix_crcs(d)
    return i + 1


def _who(d: bytes | bytearray, o: int) -> tuple[bytes, bytes]:
    return bytes(d[o + T_NAME:o + T_NAME + NAME_LEN]), bytes(d[o + T_HEADER:o + T_HEADER + 32])


def remove(d: bytearray, place: int) -> None:
    base = _extra(d)
    _clear(d, base, _index(place))
    s.fix_crcs(d)


def _index(place: int) -> int:
    if not 1 <= place <= TEAMS:
        raise s.SaveError(f"place {place}: expected 1 to {TEAMS}")
    return place - 1


def _clear(d: bytearray, base: int, i: int) -> None:
    for start, size in ((E_TEAMS, TEAM_SIZE), (E_RECORDS, RECORD_SIZE), (E_CUPS, CUP_SIZE)):
        o = base + start + i * size
        d[o:o + size] = bytes(size)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("save", type=Path)
    ap.add_argument("--add", type=Path, metavar="SAVE", help="another player's save, whose team to add")
    ap.add_argument("--remove", type=int, metavar="PLACE")
    ap.add_argument("--place", type=int, help="where to add it, instead of the first empty place: 1 to 10 received, 11 to 20 favourites")
    ap.add_argument("-o", "--out", type=Path)
    args = ap.parse_args(argv)
    try:
        d = bytearray(args.save.read_bytes())
        if args.add or args.remove is not None:
            if args.out is None:
                raise s.SaveError("say where to write the new save, with -o")
            for source in filter(None, (args.save, args.add)):
                s._check_distinct_out(source, args.out)
                if args.out.exists() and args.out.samefile(source):
                    raise s.SaveError(f"{args.out} is the same file as {source}")
            if args.remove is not None:
                remove(d, args.remove)
            if args.add:
                friend = args.add.read_bytes()
                put(d, team_from_save(friend), record_from_save(friend), args.place, cup_from_save(friend))
            args.out.write_bytes(bytes(d))
        print(json.dumps(teams(d), ensure_ascii=False, indent=2))
    except (OSError, s.SaveError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
