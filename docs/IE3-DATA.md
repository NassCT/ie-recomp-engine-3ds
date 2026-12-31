# Inazuma Eleven 3 game data: players and special techniques

What is understood of IE3's game tables, and `tools/ie3_data.py`, the IE3 counterpart of the DS
engine's `ie1_data.py` / `ie2_data.py` (export to JSON, changes written back as a mod, seeded
randomizer). Owner's rule (2026-12-20): what IE1 and IE2 have, IE3 gets.

The tables are files of `archive_op.fa`, the Level-5 `B123` archive of the RomFS (see
[`MODS.md`](MODS.md), "Level-5 archives"): `<lang>/<tree>/data_iz/logic/<table>`. *Team Ogre
Attacks!* (`AXGP`, `AXGZ`) plays the `inazuma3_ogre` tree, *Bomb Blast* and *Lightning Bolt* the
`inazuma3` tree. The `logic/` tables are stored raw (not `SSZL`).

Worked out on the English, French and German *Team Ogre Attacks!* cartridge (`CTR-P-AXGP`), from
the tables and from 59 real saves of the story (prologue to chapter 4).

Places, chests, players to recruit, shops and items: see [`IE3-WORLD.md`](IE3-WORLD.md).

## The tool

```sh
python3 tools/ie3_data.py ls        <your dump.3ds>            # the logic tables
python3 tools/ie3_data.py export    <your dump.3ds> ie3.json   # players and techniques
python3 tools/ie3_data.py apply     <your dump.3ds> edits.json <data>/mods/my-mod
python3 tools/ie3_data.py randomize <your dump.3ds> <data>/mods/randomizer --seed 42
```

- It reads the player's own decrypted dump directly (NCSD → NCCH → RomFS → `B123`), in well
  under a second, without unpacking the 1 GB archive. An encrypted dump is refused.
- `apply` takes a JSON with only what changes, by record number (`"id"`), for example
  `{"players": [{"id": 10, "kick99": 99, "techniques": [{"id": 143}]}], "techniques": [{"id": 143, "power": 60}]}`.
  Every other byte of the tables stays as the cartridge has it. It writes the changed tables as
  `include/<lang>/<tree>/data_iz/logic/<table>` for every language of the cartridge (or only
  `--lang`), plus `mod.ini` (`game = AXGP`…) and `ie3_data.json` (the changes).
- `randomize --seed N`: the same seed always gives the same mod. Players keep names and
  positions; each one-player technique is swapped for another of the same kind (a keeper keeps
  catches) with no repeat, at the same learning level; elements are drawn again; FP, TP and the
  seven stats move by −20 % to +25 % (level 1 and level 99 together); techniques' power by
  −15 % to +20 %. `--no-elements`, `--no-techniques`, `--no-stats`, `--no-power` keep a part.
- The mod holds tables from the player's own cartridge: it is for their computer, not for sharing.
- What a save already holds is not changed by a data mod: the special techniques a player has
  already learnt and his level are in the save. New learning (levels) and the stats computed from
  the level follow the mod.

## `unitbase.dat`: players (104 bytes)

Same layout as read by the launcher's editor (`src-tauri/src/editor_3ds.rs`): full name (0x00,
28 bytes) and short name (0x1C, 16 bytes) per language, Japanese name (0x2C), experience curve
(0x4C, `lvup_exp.dat`), 1 boy / 2 girl (0x5A), position in the high nibble of 0x5D (2 GK, 4 DF,
6 MF, 8 FW), element (0x62: 1 wind, 2 wood, 3 fire, 4 earth). 2,582 records; `unitno.dat` gives
each record's uid (the number the saves and teams use).

## `unitstat.dat`: stats and special techniques (72 bytes, hidden)

2,582 records, in `unitbase.dat`'s order, the same in every language of a tree. Each byte is
hidden like the names of `item.dat`: **stored = rotl2(value) ^ 0xAD** (a zero reads 0xAD), so
**value = rotr2(stored ^ 0xAD)**, and the fields sit at scattered offsets. Every field is one
byte (the 22 offsets left out below always read 0: high bytes and padding).

| Offset | Field | How it was found |
|---|---|---|
| 1, 5 | FP at level 1, at level 99 | Mark Evans 47 → 125; his save at level 10 shows 54 FP |
| 3, 9 | TP at level 1, at level 99 | Mark Evans 94 → 135; 98 TP at level 10 |
| 15, 16 | Kick, level 1 and 99 | checked in game |
| 29, 10 | Body | checked in game |
| 25, 32 | Control | checked in game |
| 27, 18 | Guard | checked in game |
| 35, 30 | Speed | checked in game |
| 41, 42 | Stamina | checked in game |
| 37, 38 | Guts | checked in game |
| 11, 7 | growth curve of FP, of TP (0 to 5) | the game's code, then its screen (below) |
| 17, 21, 31, 23, 39, 43, 33 | growth curve of Kick, Body, Control, Guard, Speed, Stamina, Guts | same |
| 49 + 40 × 256 | special technique 1 (`command.dat` id) | the saves: each player's first technique |
| 51 + 52 × 256 | special technique 2 | |
| 57 + 44 × 256 | special technique 3 | |
| 59 + 60 × 256 | special technique 4 | |
| 45, 47, 53, 55 | level each technique is learnt at (1: from the start; 100: not by level) | the saves: every technique with level ≤ the player's level is learnt, none above |
| 46, 48, 56, 58 | the stage each technique starts at (0: the first; 2, 3 or 5: already V2, V3 or L5) | the game's code (`ina_main3ogre` `+0x26EA4`): never one the technique does not have (`command.dat` 0x14), or the game stops |
| 61, 63, 64, 65, 67, 69, 71 | other values | 63, 71, 67, 65 are the 4 bytes a save copies at player offset 0x60 (`unitstat_aux` of `ie3_save.py`) |

**The offsets are scattered because the game shuffles the record.** Reading one, `ina_main3ogre`
(`+0x18B138`) undoes the hiding of each byte, then swaps the first and last bytes of every group of 3,
then of 5, then of 7, then of 2. What it reads after that is a plain record, and gives every offset above:
FP at 0x00 and TP at 0x08 (level 1, level 99: 2 bytes each, then the curve), Kick, Body, Guard, Control,
Speed, Guts, Stamina from 0x10 (4 bytes each: level 1, level 99, curve, 0), the techniques from 0x2C
(4 bytes each: id on 2 bytes, level, flag; the game's order is 1, 3, 2, 4 of the table above).

**Growth curves**: `<tree>/data_iz/logic/status_up.dat`, twelve rows of 104 bytes, the last six empty. A
curve is a row; its byte `level - 1` is a percentage of the way from the level 1 value to the level 99 one:

    value = level1 + (level99 - level1) * row[level - 1] / 100     (rounded down, then the training is added)

| Curve | Level 10 | Level 25 | Level 50 | Level 75 | 100 % at level |
|---|---|---|---|---|---|
| 0 and 1 | 12 % | 31 % | 63 % | 95 % | 79 |
| 2 | 14 % | 36 % | 72 % | 100 % | 69 |
| 3 (early) | 17 % | 42 % | 85 % | 100 % | 59 |
| 4 | 11 % | 28 % | 56 % | 84 % | 89 |
| 5 (late) | 10 % | 25 % | 50 % | 75 % | 99 |

Checked in the game (2026-12-24, headless): eight players of a chapter 3 save put at level 50 (Mark, Nathan,
Jack, St'berg, Jude, Axel, Xavier, Froste); the 72 values of the Friends screen are those of the formula
(Mark's Control has 1 point of training more).

**Checked in the game** (2026-12-22, headless, chapter 3 save, Mark Evans at level 10): a mod
writing the same value at level 1 and 99 — FP 111, TP 99, and 11, 22, 33, 44, 55, 66, 77 at the
pairs (15, 16), (41, 42), (25, 32), (27, 18), (35, 30), (29, 10), (37, 38) — shows on the Friends
screen FP 54/111, TP 98/99, Kick 11, Stamina 22, Control 34 (33 + the 1 point of training the save
holds), Guard 44, Speed 55, Body 66, Guts 77. The current FP and TP stay the save's.

The pairs (level 1, level 99) were matched by correlation over the 2,374 named players; the
technique id bytes by checking that every id is a technique of `command.dat` (all 2,352 non-empty
ones are, for the right pairing only), and against the 59 saves (912 recruited players): each
player's learnt techniques are exactly those of his record with a level at or below his own, plus,
for 86 of them, techniques of level 100 learnt from the story or a manual; none is missing and no
other is learnt.

## `command.dat`: special techniques (36 bytes)

512 records; the record number is the technique id. Same fields as IE2's 28-byte records
(`IE2-DATA.md` of the DS engine), four bytes later from 0x10:

| Offset | Size | Field |
|---|---|---|
| 0x00 | 1 | Kind: 1–4 the plain actions; 5 dribble, 6 block, 7 shoot, 8 catch, 9 skill |
| 0x04 | 2 | TP it costs (God Hand 22) |
| 0x06 | 1 | Power, 1 byte (God Hand 11, Majin The Hand 36, Mugen The Hand 80; highest in the game 150) |
| 0x07 | 1 | Unknown, kept as is (non-zero on 40 techniques, 34–38 on the « Plus » skills) |
| 0x08 | 1 | Element: 1 wind, 2 wood, 3 fire, 4 earth |
| 0x0A | 1 | Partners: 0 alone, 1 one (Dragon Tornado), 2 two (Triple God Hand) |
| 0x0B | 1 | What a partner must have (as IE2: 0x0E a technique, 0x17 nothing…) |
| 0x0C | 2 | The partner's technique (Dragon Tornado: 143, Fire Tornado) |
| 0x13 | 1 | Shoot icons (as IE2 0x0F) |
| 0x14 | 1 | How it evolves: its group in `lvup_command.dat` (below); 0: it does not |
| 0x18 | 2 | Name: index in `command.STR` (× 32 bytes) |
| 0x1A | 2 | Description: index in `command.STR` |
| 0x1C | 4 | ? (a different number for each: the animation?) |

`command.dat` differs between languages only where the text indexes differ; `apply` changes the
same fields in each.

## `lvup_command.dat`: how the techniques evolve (41 bytes)

`<tree>/data_iz/logic/lvup_command.dat`, not translated. One record a group (byte 0, the 0x14 of
`command.dat`), then for stage 2 and each next one the uses it needs and the power it adds (255: no more
stages). The game's code (`ina_main3ogre` `+0x18613C` for the stage, `+0x8E490` for the power) compares
them with the uses the save keeps for each technique (`+0x44` of a player), and announces the evolution
when a use reaches the next stage (`+0x144C2C`).

| Group | Shown as | Uses (power added) |
|---|---|---|
| 1 | L2 to L5 | 20 (+3), 40 (+8), 60 (+12), 90 (+16) |
| 2 | L2 to L5 | 15 (+2), 35 (+6), 55 (+10), 80 (+14) |
| 3 | L2 to L5 | 20 (+4), 45 (+10), 70 (+14), 100 (+18) |
| 101, 201 | +1 and +2, V2 and V3 | 9 (+3), 27 (+10) |
| 102, 202 | same | 6 (+2), 21 (+8) |
| 103, 203 | same | 15 (+5), 33 (+12) |

Checked on the game's Special Moves screen, at the limits: Fist of Justice L5 at 90, Super Sumo Stomp V3
at 21, Meteor Blade V3 at 27 and Eternal Blizzard still V2 at 26, The Wall +2 at 33, Fire Tornado +2 at
21, Flurry Dash nothing at 5. The power added goes to the technique's own (its byte 0x06) before the statistics are mixed in
(`+0x111F14`). Measured on one shot loaded again and again: Fire Tornado of the same player at the same place is worth 75
with no use, 76 with 6 and 86 with 21, against 149 for the keeper.

## `team.pkb`: teams (352 bytes)

534 records (`team.pkh` starts with "PackNum" and lists the team numbers). IE2's 320-byte records
(`IE2-DATA.md`) with 36 places instead of 32; the header fields keep their offsets:

| Offset | Size | Field |
|---|---|---|
| 0x00 | 32 | Name ("Inazuma National", "Raimon"…) |
| 0x20 | 2 | Team number (`number` in the export) |
| 0x22 | 2 | Formation (most teams 1 or 2) |
| 0x24 | 2 | ? (0x68 for most, as IE2) |
| 0x26 | 2 | Kits (first record in `wearset.dat`, as IE2) |
| 0x2C | 2 | ? (1) |
| 0x2E | 2 | Captain: a player uid (0 for 317 of the 534 teams) |
| 0x30 | 2 × 2 | Boots, items of `item.dat`: the field players', then the keeper's |
| 0x34 | 2 | Gloves: an item of `item.dat` |
| 0x36 | 4 | ? |
| 0x40 | 8 × 36 | The places: player uid (2 bytes, 0: empty), shirt number (1), place (1, 1 to 36), two bytes not known (0–10, 0–27), 0 (2) |

`ie3_data.py` exports every team (`teams[]`: name, number, formation, kit, captain, boots,
boots2, gloves, players with uid and shirt) and `apply` writes the fields a team of the JSON gives;
`players` replaces the list of places (at most 36; a new place is numbered as the game does).

**Checked in the game** (2026-12-22): with every team renamed `MODDED TEAM <record>`, a random 4v4
battle at Raimon Gate (chapter 3 save) shows « MODDED TEAM 0 » against « MODDED TEAM 151 » (The
Comeback Kids, whose players Forker, Lakeman, DeVille and Charmers came on). A changed list of
players is written and tested on synthetic tables but not yet seen in a match: the next battle of
that test was a « Gathering » team, a name that is not in `team.pkb`.

### Names: text and pictures

A technique's name is its `command.STR` record (the index at `command.dat` 0x18, 32 bytes);
`apply` writes it when a technique of the JSON has `"name"`. Names are written and read in the
game's letters, as the launcher's editor does: ASCII (0x7B is `ß`), the European letters at
0xA1–0xDF (`é` is 0xBA: the bytes Shift-JIS keeps for half-width katakana; the cartridge's
`font/CodeTable.bin` pairs them) and two-byte Shift-JIS for the rest (`’` is 0x81 0x66). Older
exports showed those bytes as Latin-1 (`Ùclair pulvºrisant`); they now read `Éclair pulvérisant`.

Some screens do not write these names: they show pictures made when the game was built (the
techniques in the menus, the teams on the « VS » screen, the scoreboard and the penalty screen).
`apply` redraws those pictures for every renamed technique and team (`--no-pictures` to skip):
see [`IE3-IMAGES.md`](IE3-IMAGES.md).

## Formations, matches, match rules, shops and items

The launcher's editor reads and changes these (`src-tauri/src/editor_3ds_tables.rs`); `tools/ie3_data.py` does not yet.
`fmt.pkb` and `games.dat` are one for every language (`<tree>/data_iz/logic/`), the others are per language. `item.dat`,
`shop.dat` and `ShopName.dat` are in [`IE3-WORLD.md`](IE3-WORLD.md).

| Table | Records | Layout |
|---|---|---|
| `fmt.pkb` | 64 × 1568 | As Inazuma Eleven 2's: name (Shift-JIS) at 5, 11 places of 136 bytes from 0x40 (role, then points of two s32 from +8, 0 to 4095). Roles: 1 goalkeeper, 2 and 5 defenders, 3, 6, 7 and 8 midfielders, 4 forward (read from the names, "4-4-2"…; which wide or deep place each one is, is not checked). Formations 50 to 64 are those of matches of four |
| `games.dat` | 1025 × 48 (512 in the tree `inazuma3`) | As Inazuma Eleven 2's up to 0x0B and from 0x10. In between: u16 at 0x0C (not known), the half the match starts in at **0x0E**, the opponent filter at **0x0F** (0x0C and 0x0D on DS) |
| `gamerule.dat` | 256 × 72 | As Inazuma Eleven 2's; every 4th record is used |
| `itemsortlist.dat` | u16 each | The order of the items in the game's lists. A shop that sells an item missing from it shows an empty line at 0 |

The match being played: its `games.dat` record is copied to `0x08B3D97C`, its rule to `0x08B3D9AC`.

Checked in the game (Team Ogre Attacks!, match 8 of the story, 2026-12-25), each beside the same match without the change:

- opponent (0x00): another team, its badge, name and players; level (0x03): the same players from FP 73 to 116 with 60 for 11;
  field (0x04): grass for earth; the places of the formation at the kick-off;
- first half (rule 0x08) of 600: it ends at 11:58 on the clock, as on DS a little after the ten minutes;
- a shop's goods and an item's price: bought at the new price.

**The script of a match (0x14) belongs to its opponent.** The scenes of a story match name players of the team: with another
opponent the game stops at the kick-off (a null player at `ina_main3ogre+0x3a8d8`). With `0x0206F390`, the script of the 145
friendly matches, the same match is played (`0x0206F3F4` for matches of four).

Checked with a mod saved by the launcher's editor (match 19, the Devil Army Z, 2026-12-31), each beside the match without it:

- music (0x12): 35 for 37 loads `P35.SMD` in place of `P37.SMD`. The titles are in `bgm_collection.bin` (Team Ogre Attacks! alone
  has it): 144 bytes a track, its name (`P35`) in the first 16, then its title;
- the length of the rule (0x08) is that of **both** halves: with 600 for 1800, the first ends at 10:47 and the second at 12:15
  (31:50 and more than 21:56 without the mod). Extra time ended at 15:38: 0x0A (900) is probably its length;
- a formation's place moved with the editor: the player starts there at the kick-off;
- a team's boots (`team.pkb` 0x30): other boots take 16 off the kick of the ten field players and add 18 to their speed; the
  keeper's stats do not change;
- another opponent with the script of the friendly matches (`0x0206F390`): Orpheus comes on, up to the kick-off.

- the half the match starts in (0x0E) at 2: the board says « 2nd » at the kick-off;
- the objective « lead by 1 » for both sides: the match stops at the first goal, at 8:16;
- the second boots (`team.pkb` 0x32) are the **keeper's**: his kick and speed change, no other player's; so do the gloves (0x34),
  with his guard (59 to 50);
- what an item gives back (`item.dat`): mineral water at 1 in place of 25 gives 1 FP.

- « hold out » (kind 7) and « take the ball » (kind 8), on match 19 (rule 16). Lead, and steal, end the match at once; hold is
  won only when the time is up. With the flags of the story rule (0x3F) a match one side holds went on to extra time and
  the shoot-out, whose result decided it. Without 0x04, 0x08 (extra time, its two halves) and 0x10 (shoot-out) it ends
  at the end of the second half, won by the side that held, even at 0-1. The game's own rules with a hold have none of the
  three; the launcher's editor clears them (when both sides hold nobody wins by time, so they stay). Steal 2: the match
  stopped at the second ball taken, for either side;
- the filter of the opponent (`games.dat` 0x0F): at 0, a player already in the club is left out of the rival team
  and his place on the pitch stays empty, so they start with ten (Scott Banyan put in team 63); at 1 he plays on both sides.

The code: `has_won` at `ina_main3ogre+0x194758`, what follows a half at `+0x174BC4`, the filter at `+0x1094C` (5th argument).
