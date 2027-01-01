# Inazuma Eleven 3 game data: places, chests, players to recruit and shops

Read by the launcher's wiki (`src-tauri/src/world/ie3.rs`). All paths are in `archive_op.fa`: `T` is
`inazuma3_ogre/data_iz/` (Team Ogre Attacks!) or `inazuma3/data_iz/` (Lightning Bolt, Bomb Blast), `F` is
`<language>/T`. Counted on the European English/French/German Team Ogre Attacks! cartridge. The archive
is `archive_bp.fa` in Bomb Blast and `archive_sp.fa` in Lightning Bolt. The European English/French/German cartridges
of these two hold **the same files, byte for byte** (19,489 of the 19,501 in the archive), except their opening and
story videos, the music of the opening and of the credits, and an icon: the program tells them apart, by its version
number (4 and 3, see `EDITIONS-IE3.md`). Read from either one, the places, players, chests, items and shops are
therefore the same: 224 places, 2,352 players, 283 chests, 50 shops. What changes is in "The two versions" below.

The formats are those of the DS games (the DS engine's `docs/modding/WORLD.md`), with these differences.

## Packs

- `F script/eve` and `F script/evet` have the `PackNum` header, then entries of 12 bytes (number, start, size).
- `T script/mr`, `T script/mrobj` (`mr_sb` and `mrobj_sb` in the `inazuma3` tree) and `T map2d/map2d` have
  **no header**: entries of 16 bytes (CRC-32 of the file's name, start, size, one more word), sorted by it.
  The names are `<map>.mbld`, `<map>obj.dat` and `<map>_mn.pac_` (LZ10). The pack `mr` also has the list of
  the 3D models of each map, under a name that is not known.

## Scripts (`SSD`)

Same records as on DS. The strings follow the script itself, after a header of **4 bytes**: u16 record,
u8 argument, u8 size (header included).

| What | Where |
|---|---|
| Name and scale of a map | `eve` 3504xxxx, opcode 0x4037: argument 2 `<map>_mn`, 3 the name, 3 to 6 origin x, y and scale x, y |
| Exits | `.mbld` 0x4027 (arguments 0 and 2: x, z), and areas (0x4020) used (0x4021) as doors (6) |
| Chests | `.mbld` areas used as 4; `<map>obj.dat` as on DS; `T script/treasurebox.dat`, number × 16: u16 item, u16 count |
| Shops | `.mbld` areas used as **8**: the second argument, 4NN, opens the script 350704NN, which opens the shop NN (0x4089) |
| Edges of the place | `.mbld` areas used as 10 |
| Where a player waits | `eve` 33000000 + the player's number (`unitno.dat`): record 0x305A whose first argument is a variable; x and z are arguments 2 and 4, the map is the last string naming one before it |

336 maps have a name, 358 chests hold something, 438 players wait somewhere (one spot each).

## Tables (`F logic/`)

- `shop.dat`: 70 bytes a shop, 35 items (0: none), 50 shops (64 bytes and 32 items on DS). `ShopName.dat`: a line
  a shop, CR LF; `0` for the lines without a shop.
- `BinderData_AREA.dat`: 44 bytes a line: u16 group, u16 area number, name (32 bytes).
- `usearch.dat`: 44 bytes a line: the player's number at 0x24, a price line at 0x26 (as 0x2C on DS), the area
  number at 0x28. The three ways to recruit have a table each, all three seen in the game (Team Ogre Attacks!,
  2026-12-24):
  - **Transfer** (the terminal of the dormitory): the price line is a line, from 1, of `HeadhuntData.dat` (u16
    count, then level and cost). Line 10 is level 5 and 60 Friendship Points: a player of that line showed 5 and
    60, cost 60 and joined at level 5.
  - **Relations map** (the other terminal): the level is the player's in `JinmyakuLV.dat` (u16 count, then player
    and level: 155 players, from level 4 to 36). Two players at level 8 cost 65 points each; where the price comes
    from is not known. The player then waits in a place, and may ask for up to three short matches in a row.
  - **Capsule machines**: `CapsulePoint.dat`, 36 bytes a machine (name, then level). A player of machine 1 joined
    at its level, 8.
  - **Teams of the transfers**: `HeadhuntList.dat` (not per language), 64 lines of 4 bytes, the team for version 0 then for
    version 1, 0 after the last. The save opens a team at `0x08B40A60` + 0x4F0 (a bit a team; file: 0x508), set by the script opcode
    `0x4068`; its neighbour `0x40C9` sets "met" (+0x4F8). In every version only Team D is opened by the story before its last
    chapter's matches; the other lines are opened from variables (script 39010000, not read further).
  - Byte 0x2B is 0x12 for every player who waits somewhere through one of the two terminals; on those lines 0x26 is the
    price line. In Team Ogre Attacks! the 247 transfers all have line 10; the relations map's players have 201 or 251,
    which are not their price; 25 others have 252 or 254, not understood. The lines from 215 on of `HeadhuntData.dat` are all (5, 10): filler.
  - `ScoutData.dat` has the same lines as `HeadhuntData.dat` with other numbers (line 10: level 4, cost 10); no
    screen that uses it was found.
- `item.dat`: 44 bytes, every byte hidden as the name's are (`rotl6(b ^ 0xAD)`):

| Offset | What |
|---|---|
| 32 | kind, as on DS (1 drink, 2 food, 3 meal, 12 key, 14 formation, 15 manual, 17 tactic, 21 shirt, 22 boots, 23 gloves, 24 bracelet, 25 pendant); 18 a tactic that is a special technique; 9 tickets, maps and other things |
| 31, 34 | value, low and high byte: the technique of a manual (373 of 377 have its very name, the 4 others a shortened one or an unnamed technique) |
| 35, 30 | price, low and high byte: every item sold has a round one (10 to 30,000) |

## Boards of friendly matches

`PracticeGame0F.dat` to `PracticeGame9F.dat`: 34 squares of 94 bytes, 146 matches in all.

| Offset | What |
|---|---|
| 0x00 | u16: the low byte is the kind (0 start, 1 or 3 match, 2 chest), the high byte the page |
| 0x02 | u16 number, then x, y, z on the page and the number of the opposing team (s16 each) |
| 0x0C | 32 bytes: the name (match), or the first reward (chest); the second one follows |
| 0x50 | s16: the number of the match, the square before (none: -1), up to three squares after |
| 0x5A | s16: the condition in the high byte (1 to 4 the element of every player, 5 girls only, 6 boys only, 9 no shot technique, 10 no goalkeeper technique; the others are not named yet), then one more |

The save keeps 88 bytes a board, from body 0xCD0 (live 0x08B41718), a u16 a square: bits 0 to 4 say how far it is
(0x02 seen, 0x06 won at rank B, 0x0E at rank S), bits 5 and up count the wins. The u32 at +0x48 and the one at +0x50
of these 88 bytes have a bit a square: the squares that are open. A square whose bit is missing stays a `?`, even
when the match before it is marked as won.

| Board | Who opens it |
|---|---|
| 0 | Mr Firewill, dormitory, ground floor (`mr19i03`) |
| 1 | the 13 matches played in the towns; the robot outside the club (`mr19b01`) only shows the results |
| 2 | the robot of the headmaster's shelter (`mr07i01`) |
| 3, 4, 5 | David Evans (`mr28b01`), Inspector Smith (`mr19i07`), Julia Blaze (`mr19b03`) |
| 6 | the robots hidden in twelve places, one match each; the results are in `mr19i01` |
| 7, 8, 9 | Sonny Raimon (`mr19i04`), Lina Schiller (`mr16i07`), Lacey (`mr21i08`) |

### The two versions

Bomb Blast reads `PracticeGame<board>B.dat` and `BinderData_B.dat`, Lightning Bolt the same names with `F` (the byte at
0x08B444C0, 1 in Bomb Blast and 0 in Lightning Bolt, read in both games running). The boards 0, 3 and 4 are the same;
elsewhere (`inazuma3` tree, French names):

| Board, square | Bomb Blast | Lightning Bolt |
|---|---|---|
| 1, 16 | chest: Voile d'eau (item 782) | Voile de feu (781) |
| 2, 11 | match: Diamond Dust (team 48) | Prominence (47) |
| 2, 13 | chest: Maillot Diamond Dust (554) | Maillot Prominence (553) |
| 2, 14 | second reward: Impact nordique (748) | Éruption solaire (747) |
| 5, 24 | second reward: Grand Fenrir (199) | Feu tout-puissant (235) |
| 6, 4 | match: Armée des démons Z (team 63) | Messagers du ciel (62) |
| 6, 6 | chest: Pandémonium (508) | Panthéon (507) |
| 6, 7 | second reward: Tonnerre obscur (896) | Sainte lumière (895) |
| 7, 9 | second reward: Rayon X (249) | Mâchoires doubles (239) |
| 8, 11 | second reward: Blizzard enflammé (751) | Blizzard enflammé (749) |

The team index lists the opponent of 6, 4 in the same way (its line 67). The scripts ask for the version with the
opcode `0x40D2` (0: Lightning Bolt, 1: Bomb Blast): the last chapter's match, for one, is against the Apostles from the Sky or the
Devil Army Z; board 9 has no `B` file in this tree.

**The archives are the same** (en/fr/de cartridges of Team Ogre Attacks!, Bomb Blast and Lightning Bolt, read 2027-01-01): each holds the
`inazuma3` and the `inazuma3_ogre` trees, 19,489 files in common, the same to the byte but one menu picture a language
(`a_menu/extra_team_b.arc`), and has videos of its own (5 a language for Ogre, 4 for the two others). What a version lacks is not offered,
rather than missing.

**Team Ogre Attacks! plays both matches of the last chapter but never offers those 22 players** (3401 to 3411, 3421 to 3431): their way to
join in `usearch.dat` is 0xFC where the `inazuma3` tree has 10, team 29 (the Ogres) has the line of `HeadhuntList.dat` that was theirs, and the
scripts of the two matches lost their `0x4068`. The last lines of the 22 recruits' scripts (`script/eve`, `evet`, 33003401 to 33003431), what
the terminal says once one is paid, are in Japanese there; the `inazuma3` tree has the same texts, in the same order, translated.

`runtime/src/game/other_versions.h` puts all of it back, on trial (`NTR_TRIALS=1`, `[game] other_versions = true`): the two tables and the
scripts of the running language from the player's cartridge, under the mods, and the teams met added to the screen's two lists, not to the
save. `HeadhuntList.dat` must keep a multiple of six lines: the screen's cursor stops at what is left over on its last page, so the last
team is listed again up to 24, which the game never shows.

Seen on 2027-01-01 (Linux, a save of chapter 11; the points and the scores put in memory): an Apostle and a Devil paid, met at the port,
joined, saved. Then with the option off: the save opens, the Devil (put in the four by editing the save, as the story keeps the 16 at that
point) plays a match of four and gains levels, saved and opened again; an Apostle paid before the option was turned off still waits, plays
and joins. As with any mod, a savestate made with the option on isn't for a start with it off. A mod that brings its own `evet` must bring
`eve` with it, or those 22 scripts look for their texts at the wrong places. Not seen: Windows, a phone, the English,
Spanish and Italian edition.

Also theirs alone: 31 opponents of the friendly boards of `inazuma3` are not on those of Ogre, which has 38 of its own.

The number of shops is 50. 42 have a counter (the script 350704NN); the 8 others are sold by a character: his script
36MMMMNN (model, number) calls `0x307E` with 10, then the shop, and the map's script 3502xxxx places him. All 50 were
checked against the game or its scripts (see `ie3-annexes.md` in the project's repository).

## Characters of the story

The first argument of 0x305A is the character. A player's number is a line of `logic/unitno.dat`, whose name is in
`logic/unitbase.dat`. Every other number is a line of `logic/unitno_npc.dat` (512 u16), and the same line of
`logic/unitbase_npc.dat` (512 lines of 80 bytes) has a Japanese name at 0 and the name shown at 16, 16 bytes each: a
passer-by's is a space, `???`, or the Japanese for "undecided". No number is in both.

The scripts 3502xxxx (one a map, numbered like the map's 3504xxxx) place those who stand there, between two values of
the story's progress (variable 65541, chapter × 10,000). With both tables, 49 characters have a name, at 56 spots of
the maps that have something to see (Team Ogre Attacks!, French); a few are named by their role only: three coaches
share one name under three numbers. The spots seen in the game while checking the side content were all where the
script says.
The scripts 3201 to 3211 place the characters of the scenes, chapter by chapter, but 1,746 of these records name no
map before them, so where each happens is not known from the script alone.

## Areas of the maps

The first number of a map (`mrNN…`) and its line of `BinderData_AREA.dat`, from the areas of the players who
wait there: 02, 19 → 1; 20 → 2; 09 to 15 → 3 to 9; 21 → 11; 22 → 12; 23 → 13; 25 → 14; 26 → 15; 24 → 16;
27 → 17; 28 → 18; 29 to 33 → 21 to 25. From the names of the places: 01, 07 → 1; 16 → 27 (Fuji); 34 → 28
(Mount Magnitude). The others (03, 08, 17, 35, 88, 99) have none that is known.

## Places of the travel maps

Each place of the travel maps has a number (22 to 31 for the north of Tokyo; 31 is the secret hill, `mr02b15`). The
story opens one with `0x4054` (place, place, chapter's script), in a small function of each script; the script
35010100 says on which map and where the player lands. In the save, place *n* is open when bit (*n* − 2) is set, eight
places a byte, one byte every eight from 0x4948 (place 31: bit 5 of 0x4960). Checked for places 22 to 31 in two saves,
and by opening place 31 in a copy: the hill showed on the map and could be reached. The story opens it at step 20800;
the 100 % save used for the tests had it closed, those of chapters 5 and 6 had it open.
The screen itself, its 25 maps and their pictures: [NATIVE-PAGES.md](NATIVE-PAGES.md).

## Characters who ask for a password

Their scripts 36MMMMNN compare the word typed with a string of the script (`0x7011`), one word a language, lower case.
Variable 65588 keeps who has been told (bits 0 to 3, 6 to 9, 11 and 12) and which team has been beaten. All ten words of
the French game were typed on the game's keyboard and accepted.
