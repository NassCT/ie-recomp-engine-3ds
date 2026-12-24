# Inazuma Eleven 3 game data: places, chests, players to recruit and shops

Read by the launcher's wiki (`src-tauri/src/world/ie3.rs`). All paths are in `archive_op.fa`: `T` is
`inazuma3_ogre/data_iz/` (Team Ogre Attacks!) or `inazuma3/data_iz/` (Lightning Bolt, Bomb Blast), `F` is
`<language>/T`. Counted on the European English/French/German Team Ogre Attacks! cartridge; the other
two versions were looked at only through the `inazuma3` tree that this cartridge also holds.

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

- `shop.dat`: 64 bytes a shop, 32 items (0: none). `ShopName.dat`: a line a shop, CR LF; `0` for the lines
  without a shop.
- `BinderData_AREA.dat`: 44 bytes a line: u16 group, u16 area number, name (32 bytes).
- `usearch.dat`: 44 bytes a line: the player's number at 0x24, a price line at 0x26 (as 0x2C on DS: a line, from
  1, of `ScoutData.dat` and `HeadhuntData.dat`: u16 count, then level and cost), the area number at 0x28.
  **Not checked in the game**: 247 of the 438 players who wait somewhere have line 10 (level 4, cost 10) and no
  area, which looks like a default. `JinmyakuLV.dat` (u16 count, then player and level) has 155 players, from
  level 4 to 36; the 93 of them on line 201 have other levels there than that line's.
- `item.dat`: 44 bytes, every byte hidden as the name's are (`rotl6(b ^ 0xAD)`):

| Offset | What |
|---|---|
| 32 | kind, as on DS (1 drink, 2 food, 3 meal, 12 key, 14 formation, 15 manual, 17 tactic, 21 shirt, 22 boots, 23 gloves, 24 bracelet, 25 pendant); 18 a tactic that is a special technique; 9 tickets, maps and other things |
| 31, 34 | value, low and high byte: the technique of a manual (373 of 377 have its very name, the 4 others a shortened one or an unnamed technique) |
| 35, 30 | price, low and high byte: every item sold has a round one (10 to 30,000) |

## Characters of the story

The first argument of 0x305A is the character: a player's number, or from about 1000 on a passer-by, who has no
name in `unitbase.dat`. The scripts 3502xxxx (one a map, numbered like the map's 3504xxxx) place those who stand
there, between two values of the story's progress (variable 65541, chapter × 10,000): only 12 of them have a name.
The scripts 3201 to 3211 place the characters of the scenes, chapter by chapter, but 1,746 of these records name no
map before them, so where each happens is not known from the script alone.

## Areas of the maps

The first number of a map (`mrNN…`) and its line of `BinderData_AREA.dat`, from the areas of the players who
wait there: 02, 19 → 1; 20 → 2; 09 to 15 → 3 to 9; 21 → 11; 22 → 12; 23 → 13; 25 → 14; 26 → 15; 24 → 16;
27 → 17; 28 → 18; 29 to 33 → 21 to 25. From the names of the places: 01, 07 → 1; 16 → 27 (Fuji); 34 → 28
(Mount Magnitude). The others (03, 08, 17, 35, 88, 99) have none that is known.
