# Inazuma Eleven 3 (3DS, Europe) — Save Format & Live RAM Reference

Complete technical specification of the Nintendo 3DS European *Inazuma Eleven 3* save image (`ina3{O,B,S}_save.dat`) and the fixed live-memory layout of `ina_main3ogre.cro`. Every offset and invariant below has been verified live on `CTR-P-AXGP` with a full in-game load and re-save round-trip (`0x11F1 == 0x00` clean) and shares the same schema across all six European cartridges ([`EDITIONS-IE3.md`](EDITIONS-IE3.md)).

Reference implementations (zero external dependencies, MIT):
- C++ runtime parser & RAM sampler: `runtime/src/frontend/ie3_save.h`, `runtime/src/frontend/ie3_save.cpp` (`runtime/tests/test_ie3_save.cpp`).
- Python CLI & editing library: [`tools/ie3_save.py`](../tools/ie3_save.py) (`tools/tests/test_ie3_save.py`).
- Friends' teams: [`tools/ie3_friends.py`](../tools/ie3_friends.py) (`tools/tests/test_ie3_friends.py`).

No real save file, ROM data, or personal player data is included in this repository. All multi-byte integers are **little-endian**.

## Per-edition save paths

Each European cartridge writes a single 64 KiB save file inside `<data>/saves/<stem>/save/`:

| Cartridge | Product code | Engine / INI stem | Save filename |
|---|---|---|---|
| *Team Ogre Attacks!* (EN / FR / DE) | `CTR-P-AXGP` | `ie3ogre` | `ina3O_save.dat` |
| *Team Ogre Attacks!* (EN / ES / IT) | `CTR-P-AXGZ` | `ie3ogre-esit` | `ina3O_save.dat` |
| *Bomb Blast* (EN / FR / DE) | `CTR-P-AXBP` | `ie3bomb` | `ina3B_save.dat` |
| *Bomb Blast* (EN / ES / IT) | `CTR-P-AXBZ` | `ie3bomb-esit` | `ina3B_save.dat` |
| *Lightning Bolt* (EN / FR / DE) | `CTR-P-AXSP` | `ie3spark` | `ina3S_save.dat` |
| *Lightning Bolt* (EN / ES / IT) | `CTR-P-AXSZ` | `ie3spark-esit` | `ina3S_save.dat` |

All three filenames share the exact same 65,536-byte (`0x10000`) binary schema and `"INAZUMA_ELEVEN3\0"` magic.

## Rule #1: Body Master vs Summary Mirror

> **IMPORTANT — Read before writing any save editor**
>
> 1. **Summary (`0x0040–0x00C7`) is a display mirror, NOT live gameplay state.** The game reads Summary **only** to render the **Title → Continue** save card. Only a single `u32` at `0x00A8` (`summary_state_u32`) is copied into live gameplay RAM (`0x08B1E300`).
> 2. **Body (`0x00C8–0x5A67`) is the authoritative master for all live gameplay.** Specifically, Body Block 1 (`0x00C8–0x11F3`, `0x112C` bytes) is copied verbatim into live RAM at `0x08B40B10` (fixed delta `+0x08B40A48`). Editing only Summary changes the Continue card but does nothing in-game; editing only Body changes gameplay while leaving the Continue card stale.
> 3. **Mandatory editor checklist:**
>    - Update **both** the Body master and its Summary mirror whenever editing a mirrored field (`prestige_points`, `player_name`, `team_name`, `play_frames`, `chapter`, `area_id`, `summary_aux_u32`, `party_face_uids`). Note that `friendship_points` (`0x04EC`) exists in **Body only**.
>    - Recompute `summary.team_level` (`0x0055`) as `(sum + n // 2) // n` (integer mean, halves rounded up) over the levels of all non-zero player UIDs in `lineup_story` (`0x3C74`).
>    - Keep the runtime anti-tamper buffer `0x11E0–0x11F3` clean (`0x11F1 == 0x00`); never write to it, and verify it stays zero after edits.
>    - Recompute all **four IEEE CRC32 checksums** in the exact dependency order below.

## File layout & 4-CRC32 integrity

Standard file size: **65,536 bytes (`0x10000`)**. On first boot, formatting the save archive initially creates a zero-filled 65,536-byte file (or a formatted empty header with `slot_active = 0`) until the player performs a real in-game save (`slot_active = 1`).

| Region | Byte range | Size (bytes) | Protected by |
|---|---|---:|---|
| **Header** | `0x0000–0x003F` | `64` (`0x0040`) | `header_crc` at `0x0000` over `0x0004–0x003F` (`60` B / `0x003C`) |
| **Summary** | `0x0040–0x00C7` | `136` (`0x0088`) | `summary_crc` at `0x0040` over `0x0044–0x00C7` (`132` B / `0x0084`) |
| **Body** | `0x00C8–0x5A67` | `22,944` (`0x59A0`) | `body_crc` at `0x0044` over `0x00C8–0x5A67` (`22,944` B / `0x59A0`) |
| **Extra** | `0x5A68–0xFC6F` | `41,480` (`0xA208`) | `extra_crc` at `0x0094` over `0x5A68–0xFC6F` (`41,480` B / `0xA208`, when `has_extra != 0`) |
| **Trailing padding** | `0xFC70–0xFFFF` | `912` (`0x0390`) | Not covered by CRC |

### Checksum algorithm & recomputation order

All four checksums use standard **IEEE 802.3 CRC32** (reflected polynomial `0xEDB88320`, initial value `0xFFFFFFFF`, final XOR `0xFFFFFFFF` — identical to Python's `zlib.crc32(buf) & 0xFFFFFFFF`).

Because the Summary block (`0x0044–0x00C7`) embeds both `body_crc` (`0x0044`) and `extra_crc` (`0x0094`), recomputation **must** follow this exact order:

1. If `u8[0x0025]` (`has_extra`) `!= 0`, compute CRC32 over `0x5A68–0xFC6F` (`0xA208` B) and write it to `0x0094`.
2. Compute CRC32 over `0x00C8–0x5A67` (`0x59A0` B) and write it to `0x0044`.
3. Compute CRC32 over `0x0044–0x00C7` (`0x0084` B) and write it to `0x0040`.
4. Compute CRC32 over `0x0004–0x003F` (`0x003C` B) and write it to `0x0000`.

Validation semantics (`frontend::ie3_save::parse` and `tools/ie3_save.py`):
- Reject files smaller than `0x10000` (or `!= 0x10000` in the editor CLI), mismatched magic, `schema_version != 0x24`, `record_offset != 0x40`, or failing `header_crc`.
- `slot_active == 0`: valid formatted empty slot (`valid = true`, `is_empty() = true`; Summary/Body/Extra CRCs are not required, and gameplay editing is refused).
- `slot_active == 1`: active save; requires `header_crc_ok && summary_crc_ok && body_crc_ok && extra_crc_ok` (`is_active() = true`), plus `format_magic == 0x19150A04`, `summary_plus_body_size == 0x5A28`, `extra_size == 0xA208` (when `has_extra != 0`), and clean `u8[0x11F1] == 0x00` in `tools/ie3_save.py`.
- Any other `slot_active` value (such as `2` = corrupt): rejected (`valid = false`).

## Complete binary offset tables

### Header (`0x0000–0x003F`, 64 B)

| Offset | Size | Type | Field | Notes |
|---|---:|---|---|---|
| `0x0000` | 4 | `u32` | `header_crc` | IEEE CRC32 of `0x0004–0x003F` (`0x003C` B) |
| `0x0004` | 16 | `char[16]` | `magic` | Exact ASCII string `"INAZUMA_ELEVEN3\0"` |
| `0x0014` | 4 | `u32` | `save_count` | Monotonic save write counter |
| `0x0018` | 4 | `u32` | `schema_version` | Expected constant `0x24` |
| `0x001C` | 4 | `u32` | `record_offset` | Expected constant `0x40` (Summary start offset) |
| `0x0024` | 1 | `u8` | `slot_active` | `0` = empty, `1` = active, `2` = corrupt |
| `0x0025` | 1 | `u8` | `has_extra` | Non-zero when the Extra region (`0x5A68–0xFC6F`) is active and verified via `extra_crc` |

### Summary (`0x0040–0x00C7`, 136 B — Title → Continue card mirror)

| Offset | Size | Type | Field | Body master | Notes |
|---|---:|---|---|---|---|
| `0x0040` | 4 | `u32` | `summary_crc` | — | IEEE CRC32 of `0x0044–0x00C7` (`0x0084` B) |
| `0x0044` | 4 | `u32` | `body_crc` | — | IEEE CRC32 of `0x00C8–0x5A67` (`0x59A0` B) |
| `0x0048` | 4 | `u32` | `format_magic` | — | Constant `0x19150A04` |
| `0x004C` | 4 | `u32` | `summary_plus_body_size` | — | Constant `0x5A28` (`0x0088` Summary + `0x59A0` Body) |
| `0x0050` | 4 | `u32` | `play_frames` | `0x04F0` | Total play time in frames (60 frames/s) |
| `0x0054` | 1 | `u8` | `chapter` | `0x051E` | Current story chapter (`1`–`10`; `> 10` = Story Complete / Post-game) |
| `0x0055` | 1 | `u8` | `team_level` | Computed | `(sum + n // 2) // n` over non-zero UIDs in `lineup_story` (`0x3C74`) |
| `0x0056` | 1 | `u8` | `active_party_count` | Computed | Count of non-zero UIDs in `lineup_story` (`0x3C74`) |
| `0x0057` | 1 | `u8` | `roster_count` | Computed | Total recruited players (non-zero `player_uid` in `0x11F8–0x3C27`) |
| `0x0058` | 4 | `u32` | `prestige_points` | `0x04E8` | Prestige points, clamped `0..999,999` (`0x000F423F`) |
| `0x005C` | 24 | `u8[24]` | `player_name` | `0x04C8` | Hybrid EU/Shift-JIS string (NUL-terminated, max 23 payload B + NUL) |
| `0x0074` | 23 | `u8[23]` | `team_name` | `0x3C28` (32 B) | Hybrid EU/Shift-JIS string (NUL-terminated, max 22 payload B + NUL; `area_id` starts at `0x008B`) |
| `0x008B` | 1 | `u8` | `area_id` | `0x0500` | Current overworld area ID |
| `0x0090` | 4 | `u32` | `summary_aux_u32` | `0x04F8` | Mirrored auxiliary state word |
| `0x0094` | 4 | `u32` | `extra_crc` | — | IEEE CRC32 of `0x5A68–0xFC6F` (`0xA208` B; checked when `has_extra != 0`) |
| `0x0098` | 4 | `u32` | `extra_size` | — | Constant `0xA208` (`41,480` B) |
| `0x00A0` | 8 | `u16[4]` | `party_face_uids` | `0x3CB4` | Up to 4 player UIDs shown as portrait icons on the Continue card |
| `0x00A8` | 4 | `u32` | `summary_state_u32` | — | **Only** Summary field copied into live gameplay RAM (`0x08B1E300`) |

### Body Block 1: Inventory, Currencies, Counters & Anti-Tamper (`0x00C8–0x11F7`)

The `0x112C`-byte slice `0x00C8–0x11F3` maps directly into `ina_main3ogre.cro` live RAM at `0x08B40B10` (fixed address delta **`+0x08B40A48`**).

| Offset | Live RAM VA | Size | Type | Field | Notes |
|---|---|---:|---|---|---|
| `0x00C8` | `0x08B40B10` | 1,024 | `u8[1024]` | `inventory` | Item quantity `0..99` indexed by `item_id` (`0..1023`) |
| `0x04C8` | `0x08B40F10` | 24 | `u8[24]` | `player_name` | Hybrid EU/Shift-JIS string (mirrored to Summary `0x005C`) |
| `0x04E8` | `0x08B40F30` | 4 | `u32` | `prestige_points` | Prestige points, clamped `0..999,999` (mirrored to Summary `0x0058`) |
| `0x04EC` | `0x08B40F34` | 4 | `u32` | `friendship_points` | Friendship points, clamped `0..999,999` (**Body-only**, not in Summary) |
| `0x04F0` | `0x08B40F38` | 4 | `u32` | `play_frames` | Total play time in frames at 60 fps (mirrored to Summary `0x0050`) |
| `0x04F8` | `0x08B40F40` | 4 | `u32` | `summary_aux_u32` | Auxiliary state word (mirrored to Summary `0x0090`) |
| `0x0500` | `0x08B40F48` | 1 | `u8` | `area_id` | Current overworld area ID (mirrored to Summary `0x008B`) |
| `0x051E` | `0x08B40F66` | 1 | `u8` | `chapter` | Current chapter (`1`–`10`; `> 10` = Post-game; mirrored to Summary `0x0054`) |
| `0x0564` | `0x08B40FAC` | 4 | `u32` | `battles_4v4_played` | Cumulative 4v4 battles played |
| `0x0568` | `0x08B40FB0` | 4 | `u32` | `battles_4v4_won` | Cumulative 4v4 battles won |
| `0x057A` | `0x08B40FC2` | 1 | `u8` | `overworld_party_count` | Number of players visible in the overworld party (`1..4`) |
| `0x0608` | `0x08B41050` | 2 | `u16` | `matches_11v11_won` | Cumulative 11v11 matches won |
| `0x0BA6` | `0x08B415EE` | 1 | `u8` | `sound_mode` | Audio output mode: `0` = Speakers, `1` = Headphones |
| `0x11E0` | `0x08B41C28` | 20 | `u8[20]` | `anti_tamper_buf` | Runtime anti-tamper buffer (`0x11E0–0x11F3`); **`0x11F1 == 0x00`** indicates a clean save. Its bits say what no longer matched the game's own checksum: 1 the players, 2 the Prestige, 4 the Friendship, 8 the inventory. The game ORs them into the save and only looks at them to refuse some entries of a list (`ina_main3ogre` `+0x15E480`), not in the story |

### Body Block 2: 100 Recruited Player Slots (`0x11F8–0x3C27`)

Contains **100 fixed-size slots** of **`0x6C` (108) bytes** each (`100 × 108 = 10,800` B / `0x2A30` B). Slot `k` (`0..99`) starts at `0x11F8 + k * 0x6C`. A slot is **empty if and only if `u16[+0x04] == 0`**.

> **WARNING — Non-intuitive trained stat byte ordering (`+0x4F..+0x55`)**
>
> The seven trained stat bonus bytes do **NOT** follow the common on-screen pairing order! Live-verified byte layout:
> - `+0x4F`: `trained_kick`
> - `+0x50`: `trained_body`
> - **`+0x51`: `trained_guard`** *(Guard — **NOT** Control!)*
> - **`+0x52`: `trained_control`** *(Control — **NOT** Guard!)*
> - `+0x53`: `trained_speed`
> - **`+0x54`: `trained_guts`** *(Guts — **NOT** Stamina!)*
> - **`+0x55`: `trained_stamina`** *(Stamina — **NOT** Guts!)*
>
> Swapping `+0x51`/`+0x52` or `+0x54`/`+0x55` silently edits the wrong stat in-game.

| Offset | Size | Type | Field | Notes |
|---|---:|---|---|---|
| `+0x00` | 4 | `u32` | `xp` | Cumulative experience points |
| `+0x04` | 2 | `u16` | `player_uid` | Unique player ID (`0` = empty slot) |
| `+0x06` | 2 | `u16` | `goals_scored` | Total goals scored by this player |
| `+0x0A` | 2 | `u16` | `games_played` | Total matches/battles played |
| `+0x0E` | 2 | `u16` | `wear_kit_id` | Equipped kit / wear item ID |
| `+0x10` | 2 | `u16` | `equip_boots` | Equipped boots item ID |
| `+0x12` | 2 | `u16` | `equip_accessory_1` | Equipped accessory / bracelet slot 1 item ID |
| `+0x14` | 2 | `u16` | `equip_accessory_2` | Equipped accessory / pendant slot 2 item ID |
| `+0x16` | 2 | `u16` | `equip_slot_3` | **Always cleared on load** — GK gloves are stored in the Team Header (`0x3C5C` / `0x3C72`), not per-player |
| `+0x18` | 2 | `u16` | `trained_fp_bonus` | Bonus max FP from training |
| `+0x1A` | 2 | `u16` | `trained_tp_bonus` | Bonus max TP from training |
| `+0x1C` | 24 | `u16[6][2]` | `coop_move_partners` | 2 partner player UIDs for each of the 6 special move slots (`6 × 2 × u16`) |
| `+0x34` | 2 | `u16` | `current_fp` | Current Fitness Points (FP) |
| `+0x36` | 2 | `u16` | `current_tp` | Current Technical Points (TP) |
| `+0x38` | 12 | `u16[6]` | `special_moves` | 6 Hissatsu / special move IDs (`0` = empty) |
| `+0x44` | 6 | `u8[6]` | `move_evolution_uses` | How many times each of the 6 special moves was used (stops at 255); the move evolves at the counts of `lvup_command.dat` ([IE3-DATA.md](IE3-DATA.md)) |
| `+0x4A` | 1 | `u8` | `level` | Current player level (`1..99`); changing this requires recomputing `summary.team_level` (`0x0055`) |
| `+0x4B` | 1 | `u8` | `school` | Number of the player's school or team, as in `usearch.dat` `+0x2A` (equal for the 100 players of a full save). Not the level he joined at: the save does not keep it |
| `+0x4F` | 1 | `u8` | `trained_kick` | Trained Kick bonus |
| `+0x50` | 1 | `u8` | `trained_body` | Trained Body bonus |
| `+0x51` | 1 | `u8` | `trained_guard` | **Trained Guard bonus (NOT Control!)** |
| `+0x52` | 1 | `u8` | `trained_control` | **Trained Control bonus (NOT Guard!)** |
| `+0x53` | 1 | `u8` | `trained_speed` | Trained Speed bonus |
| `+0x54` | 1 | `u8` | `trained_guts` | **Trained Guts bonus (NOT Stamina!)** |
| `+0x55` | 1 | `u8` | `trained_stamina` | **Trained Stamina bonus (NOT Guts!)** |
| `+0x56` | 1 | `u8` | `state_byte_56` | Internal player state byte |
| `+0x57` | 1 | `u8` | `shirt_number` | Squad shirt number |
| `+0x58` | 1 | `u8` | `roster_order` | Display / sort order in roster |
| `+0x5A` | 2 | `u16` | `player_flags` | Player status / recruitment bitflags |
| `+0x5D` | 1 | `u8` | `training_count` | Cumulative special training counter |
| `+0x5F` | 1 | `u8` | `stat_init_flag` | Non-zero once base stats have been initialized |
| `+0x60` | 4 | `u8[4]` | `unitstat_aux` | Auxiliary per-unit stat bytes |

### Body Block 3: Team Header & 5 Lineups (`0x3C28–0x3D23`, 252 B)

| Offset | Size | Type | Field | Notes |
|---|---:|---|---|---|
| `0x3C28` | 32 | `u8[32]` | `team_name` | Hybrid EU/Shift-JIS string (mirrored to Summary `0x0074`, 23 B) |
| `0x3C48` | 2 | `u16` | `team_id` | Team identifier |
| `0x3C4A` | 2 | `u16` | `formation_id` | Active formation ID |
| `0x3C4E` | 2 | `u16` | `kit_wearset_id` | Team kit / wearset ID |
| `0x3C56` | 2 | `u16` | `captain_uid` | Team captain player UID |
| `0x3C58` | 2 | `u16` | `default_field_boots` | Default boots ID for outfield players |
| `0x3C5A` | 2 | `u16` | `default_gk_boots` | Default boots ID for goalkeeper |
| `0x3C5C` | 2 | `u16` | `team_gloves_id` | Team goalkeeper gloves item ID |
| `0x3C55` | 1 | `u8` | `team_crest` | Crest; `0` = none; 101 to 124 are those the player chooses from |
| `0x3C70` | 2 | `u16` | `connect_formation_id` | Formation of the Connect team |
| `0x3C72` | 2 | `u16` | `active_gloves_id` | Active goalkeeper gloves item ID |
| `0x3C74` | 32 | `u16[16]` | `lineup_story` | Active 16-slot story squad UIDs (`0` = empty); drives `summary.team_level` (`0x0055`) and `active_party_count` (`0x0056`) |
| `0x3C94` | 32 | `u16[16]` | `lineup_battle` | 16-slot 4v4 / battle squad UIDs |
| `0x3CB4` | 16 | `u16[4]` + `u16` + `u8[4]` (+ 2 B) | `overworld_party_4` | `0x3CB4`: 4 overworld party UIDs (mirrored to Summary `0x00A0` `party_face_uids`); `0x3CBC`: auxiliary `u16`; `0x3CBE`: `u8[4]` display order |
| `0x3CC4` | 32 | `u16[16]` | `lineup_connect_1` | Wireless / Connect squad 1 UIDs |
| `0x3CE4` | 32 | `u16[16]` | `lineup_connect_2` | Wireless / Connect squad 2 UIDs |
| `0x3D04` | 32 | `u16[16]` | `lineup_connect_3` | Wireless / Connect squad 3 UIDs |

### Remaining Body & Extra Blocks (`0x3D24–0xFFFF`)

| Range | Size (bytes) | Block | Notable offsets |
|---|---:|---|---|
| `0x3D24–0x4343` | `1,568` (`0x0620`) | Map characters | Overworld NPC / map character state |
| `0x4344–0x4943` | `1,536` (`0x0600`) | Overworld actors | Active scene actor records |
| `0x4944–0x521F` | `2,268` (`0x08DC`) | Location, objective & map | `0x4D4C` `map_label` (e.g. `mr02b05_mn`), `0x4D8C` `location_name` (NUL-terminated hybrid EU/Shift-JIS, read window 64 B), `0x4DCE` `objective` (64 B, hybrid EU/Shift-JIS), `0x4E8C` `map_id` (e.g. `mr02b05`) |
| `0x5220–0x5A2B` | `2,060` (`0x080C`) | Story & quest flags | `0x5220` chest flags, a bit a chest (its number in `treasurebox.dat`, set = opened); `0x54A0` (live `0x08B2E004`) the script variables, `i32` each: variable *n* of the scripts is at `0x54A0 + 4 × (n − 65536)`. Known: `65541` = `0x54B4` `story_step` (`< 10100` = Prologue; `>= 10000` = active story), `65547` endings seen, `65588` password characters beaten (a bit each), `65598` robots of the ultimate dream tournament already there (a bit each) |
| `0x5A2C–0x5A67` | `60` (`0x003C`) | Sound state | `0x5A2C`, `0x5A2E`: `u16` sound banks loaded on the map, `0x5A30`: `u16` music, each the file number in `data_iz/sound/sound.pkb` + 1 (0 = none), bit 15 set = taken from the second archive; `0x5A32` `u16`, `0x5A34` `u32`: how the music plays. End of Body CRC range (`body_crc` ends at `0x5A67`) |
| `0x5A68–0xFC6F` | `41,480` (`0xA208`) | Extra block | Teams received by StreetPass (next section). Protected by `extra_crc` at `0x0094` when `has_extra != 0` |
| `0xFC70–0xFFFF` | `912` (`0x0390`) | Trailing padding | Outside all 4 CRCs |

**A save moved from Team Ogre Attacks! to Bomb Blast or Lightning Bolt can hang on load.** Bomb and Lightning have a second
sound archive (`sound_sb.pkb`, 6 files); Ogre has only `sound.pkb` and sometimes sets bit 15 for one of its files, which it
ignores. Bomb and Lightning then look for a file that the second archive does not have, and wait for it for ever (seen on 2 of
117 Ogre saves). It is how the game itself reads the save: clear bit 15 of `0x5A2C`, `0x5A2E` and `0x5A30` and fix the CRCs.

### Extra block: teams received by StreetPass (`0x5A68–0xFC6F`)

The « StreetPass Challenge » page keeps the teams of the players met, to play them later without a network. Read and
written by [`tools/ie3_friends.py`](../tools/ie3_friends.py) (`tools/tests/test_ie3_friends.py`), which can also put
the team of another save there. Offsets from `0x5A68`:

| Offset | Size | Content |
|---|---:|---|
| `+0x0000` | 4 | `u32` version, `2`. The game reads the block only with this value |
| `+0x0004` | 2 | `u16` teams met so far (« Challenges ») |
| `+0x0008` | 20 × `0x7D0` | the teams. Places 1–10: « Recently received teams »; 11–20: « Favourite teams » |
| `+0x9C48` | 20 × `0x28` | the figures of each team's player (« Play Records ») |
| `+0x9F68` | 4 × `0x1C` | the player's own tournaments (below) |
| `+0x9FD8` | 20 × `0x1C` | the tournament sent by each player met |

A team (`0x7D0` bytes; « from » = where the sender's game takes it in its own save):

| Offset | Type | Content | From |
|---|---|---|---|
| `+0x00` | `u8` | `1` when the place is taken | |
| `+0x01` | `u8` | chapter | `0x051E` |
| `+0x02` | `u8` | mean level of the players sent | |
| `+0x03` | `u8` | area | `0x0500` |
| `+0x04` | `u32` | play time, in frames | |
| `+0x08` | `u32` | prestige | |
| `+0x0C` | `u16` | matches that player won against received teams | `0x04F8` |
| `+0x0E` | `u8` | `1` once this team was beaten (the winner's `0x04F4` and `0x04F8` go up by 1) | |
| `+0x10` | `u16` | « Challenges »: teams that player met | extra `+0x04` |
| `+0x12` | `u16` | « Friends »: players recruited to date | bits set in the `0x148` bytes at `0x0784` |
| `+0x20`, `+0x38` | 20 bytes each | player's name, twice | |
| `+0x50` | 64 bytes | description, cut (128 bytes in memory) | `0x0588` |
| `+0x90`, `+0x92` | `u16` each | two item ids, drawn at random by level. Probably gifts, but a match won against a team with items 20 and 30 gave neither | |
| `+0x95` | `u8` | bit 0: « Ogre » badge; bit 1: a tournament came along; bit 2: already looked at | |
| `+0x96` | `u16` | not identified | `0x1048` |
| `+0x98` | 16 × `0x6C` | the players, as in the roster (`0x11F8`) | |
| `+0x758` | `0x4C` bytes | team header, with `+0x22` (story formation) and `+0x48` (Connect formation) swapped; a name that starts with « Inazuma Jap » is cut to « Inazuma » | `0x3C28` |
| `+0x7A4` | `u16[16]` | line-up, player ids | `0x3CC4` (Connect team 1) |
| `+0x7C4` | 12 bytes | special tactics owned, a bit each | |

A record (`0x28` bytes): `+0x00` the 3 best scorers (`u16` player, `u16` goals), `+0x0C` the 3 most used players
(player, matches), `+0x18` hours, `+0x1A` minutes, `+0x1C` 4v4 battles (`0x0564`), `+0x1E` matches won (`0x0608`),
`+0x20` players recruited to date, `+0x22` (`u8`) players in the team, then three `u8` percentages: `+0x23` duels won
(`0x3C6C` won, `0x3C6E` lost), `+0x24` binder, `+0x25` strips.

A match is only offered against a **favourite** (code at module `+0x216840`: the button does nothing in the first tab;
START moves a team to the second). The game also wants the place taken, and 11 players or more, all known, none twice, all
in the line-up (`+0x122F80`, `+0x12D85C`). One's own side needs a team name, an emblem (`u8` at `0x3C55`, `0` = none)
and 11 players in the team chosen.

What the game does not check in a received team (tried in Team Ogre Attacks! on a test save):

| Value | Effect |
|---|---|
| formation 0, or 50 to 64 (matches of four: 55 tried) | the opponent has nobody on the pitch |
| formation `0xFFFF`; gloves 1024 or more (`item.dat` has 1024 records; 1023 is fine) | the game stops |
| crest that no player can choose (20, 200) | no picture |
| all techniques of its players at `0xFFFF` | the match starts, then the screen stays black in the second half (one try) |
| kit, boots, captain, team number, a player's equipment at `0xFFFF` | nothing seen up to the kick-off |

The launcher refuses a team file with any of these but the captain and the team number. When a team is taken from a save,
an unknown formation becomes 1 and an unknown crest 101; the rest is refused, by the tool too. Formations of eleven players are 1 to
49 (`fmt.pkb`).

A tournament (`0x1C` bytes; written by the module at `+0x252B34`, read at `+0x24EA60` and `+0x24F228`):

| Offset | Size | Field |
|---|---|---|
| `+0x00` | `u8` | bits 3 to 7: the cup, 1 to 16 (`0` = « None »); bits 1 and 2: which of its three names (`TournamentNameNN.dat`, `0x20` bytes each); bit 0: « FP TP Auto Rec. » (FP and TP given back) |
| `+0x01` | 7 × `u8` | the opponents, `0` to `15` in `TournamentTeamNN.dat` (16 × 8 bytes: `u16` team, then its level at `+5`) |
| `+0x08` | 3 × `u8` | the prizes, `0` to `15` in `TournamentItemNN.dat` (16 × 12 bytes) |
| `+0x0B` | 17 bytes | name of the player who made it, ended by a zero |

The game empties a place with a value outside these ranges (`+0x11998C`; seen with a false cup, name, opponent and prize), but
shows a maker's name without its zero past its box. The tool and the launcher send the first tournament of a
player that has only such values; the game asks which one, and where it keeps the answer was not found. It stays
with the team; for one put straight among the favourites (always, in the launcher), it also goes in the first free place of
the player's own tournaments, which the game itself offers when a received team becomes a favourite. Seen in Team Ogre Attacks!: the cup, its seven teams and the friend's name, in « Set Your
Connect Team ». A friend's tournament was played to its end (three matches, the
score helped by the robot): « Victory! », « Tournaments Won 1 », one item won; it stays in the list, can be played again, and is
still in the save.

**Bomb Blast and Lightning Bolt have no tournaments.** The `Tournament*.dat` files and the texts of the tournament mode are only in the
`inazuma3_ogre` tree. A team that comes with a tournament was tried in both: it shows, goes to the favourites without a question about the
tournament; in Bomb Blast, « Set Your Connect Team » offers none either, a whole match against that team was played, and the save
keeps the tournament's bytes, which do no harm (seen after the match). A Team Ogre Attacks! save opened in Bomb Blast beside the
tournament maid still shows her, since the save holds the characters of the map: she says nothing and the game goes on.

In memory, the block is a buffer whose pointer is at `0x08B41CFC`; a team takes `0x810` bytes there (`0x40` more after
`+0x90`: the rest of the description). Code, as offsets in `ina_main3ogre`: save `0x1777B8`, load `0x1D294`, one's own
team made for sending `0x1C158`, reception `0x12395C`.

**How it was checked** (Team Ogre, English, Linux, 2026-12-31, on copies of saves):

- the team made by the tool from a save was compared with the one the game itself makes from the same save, ready to
  send: the players, header, line-up, names and description are the same bytes. What differs: the taken mark, the live play time, the two
  items, the tactics bits, and the binder and strips percentages. The tool leaves the last three at 0. When the friend has no
  Connect team 1, it takes the story's team instead, which the game does not do;
- the game loads the save, lists the team, shows its card, line-up, players and records, and writes the block back
  unchanged;
- three matches were played to the end against it (0-1, then 3-2 twice, the score helped by the test bot): right name, emblem and line-up on the screens before the match and on
  the scoreboard. The game then saved, and started again at the title screen by itself. A team put directly among the favourites (place 11) is offered for a match too.

Not seen: a team that came from a real console, the other cartridges.

## Hybrid EU / Shift-JIS text encoding

String fields (`player_name`, `team_name`, `location_name`, `objective`, and `opponent_team_name` in RAM) are NUL-terminated fixed-width byte buffers decoded into UTF-8 and trimmed of leading/trailing ASCII whitespace by `frontend::ie3_save::decode_ie3_text` (and symmetrically decoded/encoded by `tools/ie3_save.py`):

1. **`0x00`**: string terminator.
2. **`0x7B` ↔ `ß` (`U+00DF`)**: verified in European `code.bin`, ASCII byte `0x7B` (`'{'`) stores the German sharp s (`ß`). A literal `'{'` encodes as the two-byte Shift-JIS sequence `0x81 0x6F`.
3. **`0x20–0x7E` (excluding `0x7B`)**: standard printable ASCII.
4. **`0xA1–0xDF` (`EU_CHARSET_HIGH`)**: Level-5's single-byte European accented character table (matching `kEuCharsetHigh` in `ie3_save.cpp` and `EU_CHARSET_HIGH` in the IE Recomp launcher):

| High nibble | `+0` | `+1` | `+2` | `+3` | `+4` | `+5` | `+6` | `+7` | `+8` | `+9` | `+A` | `+B` | `+C` | `+D` | `+E` | `+F` |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `0xA_` | — | `Ù` | `Ú` | `Û` | `Ü` | `¿` | `Í` | `Ï` | `Ð` | `Ñ` | `Ò` | `Ó` | `Ô` | `Õ` | `Ö` | `Ø` |
| `0xB_` | *(none)* | `à` | `á` | `â` | `ã` | `ä` | `œ` | `æ` | `ç` | `è` | `é` | `ê` | `ë` | `ì` | `í` | `î` |
| `0xC_` | `ï` | `ð` | `ñ` | `ò` | `ó` | `ô` | `õ` | `ö` | `„` | `ù` | `ú` | `û` | `ü` | `ý` | `€` | `ÿ` |
| `0xD_` | `À` | `Á` | `Â` | `Ã` | `Ä` | `Œ` | `Æ` | `Ç` | `È` | `É` | `Ê` | `Ë` | `Ì` | `Î` | `Ý` | `¡` |

5. **Two-byte Shift-JIS sequences** (lead byte `0x81–0x9F` or `0xE0–0xFC`, trailing byte non-zero):
   - **`0x81 xx`**: fullwidth punctuation and symbols (`0x40` space, `0x41`/`0x43` `,`, `0x42`/`0x44` `.`, `0x45` `·`, `0x46` `:`, `0x47` `;`, `0x48` `?`, `0x49` `!`, `0x51` `_`, `0x5B` `ー`, `0x5C` `—`, `0x5D`/`0x7C` `-`, `0x5E` `/`, `0x60` `~`, `0x63` `…`, `0x65`/`0x66` `'`, `0x67`/`0x68` `"`, `0x69`/`0x6A` `()`, `0x6D`/`0x6E` `[]`, `0x6F`/`0x70` `{}`, `0x75`/`0x76` `「」`, `0x7B` `+`, `0x7E` `×`, `0x81` `=`, `0x93` `%`, `0x94` `#`, `0x95` `&`, `0x96` `*`, `0x97` `@`).
   - **`0x82 xx`**: fullwidth ASCII digits (`0x4F–0x58` → `0–9`), uppercase (`0x60–0x79` → `A–Z`), lowercase (`0x81–0x9A` → `a–z`), and Hiragana (`0x9F–0xF1` → `U+3041–U+3093`).
   - **`0x83 xx`**: Katakana (`0x40–0x7E` → `U+30A1–U+30DF`, `0x80–0x96` → `U+30E0–U+30F6`).
6. Control bytes and unrecognized values are skipped on decode so output is always valid UTF-8; unencodable characters are rejected on encode to prevent silent data corruption.

## CLI & Python library (`tools/ie3_save.py`)

[`tools/ie3_save.py`](../tools/ie3_save.py) is a pure-stdlib Python library and CLI with parity to the DS `ie1_save.py` tool. It never overwrites its input file, verifies all 4 CRCs and `0x11F1 == 0x00` before editing, writes both Body and Summary mirrors, recomputes `summary.team_level` (`0x0055`), and updates all 4 IEEE CRC32 checksums in order:

```sh
# Verify structure, anti-tamper byte (0x11F1 == 0x00), and all 4 IEEE CRC32s
python3 tools/ie3_save.py ina3O_save.dat --check

# Print full parsed save metadata, Body/Summary sync status, team, inventory, and roster as JSON
python3 tools/ie3_save.py ina3O_save.dat --info

# List all recruited players (level, XP, FP/TP, trained stats, moves)
python3 tools/ie3_save.py ina3O_save.dat --players

# Edit currencies, names, inventory, sound mode, and player stats into a new output file
python3 tools/ie3_save.py ina3O_save.dat -o edited.dat \
  --prestige 5000 --friendship 1500 \
  --player-name "Mark" --team-name "Inazuma" \
  --item 16=10 --sound headphones \
  --player 1:level=25,xp=12000,kick=10,guard=15,control=12,guts=8,stamina=9
```

## Fixed live RAM addresses (`ina_main3ogre.cro`)

As documented in [`EDITIONS-IE3.md`](EDITIONS-IE3.md), `ina_main3ogre.cro` is **byte-for-byte identical across all six European cartridges** and always maps to the exact same guest virtual addresses:

- Module base: `0x00C6B000`
- `.data` base (`kVaDataBase`): `0x08B1E000`
- `.bss` base (`kVaBssBase`): `0x08B21F7C`
- Body Block 1 live mirror base: `0x08B40B10` (copies save `0x00C8–0x11F3`, delta `+0x08B40A48`)
- Guarded read window end (`kVaBssGuardEnd`): `0x08B42000` (all pages in `[0x08B1E000, 0x08B42000]` are checked as committed before sampling; minimum window size is `0x23052` bytes)

| Guest VA | Offset from `0x08B1E000` | Size / Type | Field | Notes |
|---|---:|---|---|---|
| `0x08B1E300` | `+0x00300` | `u32` | `summary_state_u32` | Copied from Summary `0x00A8` on load |
| `0x08B1E465` | `+0x00465` | `u8` | `scene_id` | Current scene manager ID (see table below) |
| `0x08B1E466` | `+0x00466` | `u8` | `pending_scene_id` | Non-zero while transitioning between scenes |
| `0x08B2E018` | `+0x10018` | `i32` | `story_step` | Live story step (`< 10100` = Prologue; `>= 10000` = active story) |
| `0x08B37F08` | `+0x19F08` | `u8[64]` | `location_name` | Current map/area string (hybrid EU/Shift-JIS) |
| `0x08B3D730` | `+0x1F730` | `u8[23]` | `opponent_team_name` | Current opponent team name (hybrid EU/Shift-JIS) |
| `0x08B3D9B2` | `+0x1F9B2` | `u16` | `match_flags` | Bit `0x4000` (`kMatchFlag4v4Bit`): `1` = 4v4 battle, `0` = 11v11 match |
| `0x08B40AE8` | `+0x22AE8` | `u8` | `home_score` | Player's live score during an 11v11 match |
| `0x08B40AE9` | `+0x22AE9` | `u8` | `away_score` | Opponent's live score during an 11v11 match |
| `0x08B40B10` | `+0x22B10` | `u8[0x112C]` | Body Block 1 base | Direct live copy of save `0x00C8–0x11F3` (delta `+0x08B40A48`) |
| `0x08B40F66` | `+0x22F66` | `u8` | `live_chapter` | Active chapter (`1`–`10`; `> 10` = Post-game; save `0x051E`) |
| `0x08B40FB0` | `+0x22FB0` | `u32` | `battles_4v4_won` | Live 4v4 battle victory count (save `0x0568`) |
| `0x08B41050` | `+0x23050` | `u16` | `matches_11v11_won` | Live 11v11 match victory count (save `0x0608`) |

`0x08B3D6DD`/`0x08B3D6DE` also hold a score, in the match's logic object, but it lags the real one: it misses
goals (a 6-5 match read 6-4 there). The presence and the play tools read `0x08B40AE8`/`0x08B40AE9`. In a 4v4 battle
both pairs stay at 0-0 (seen in a battle won by the first goal): its score is kept somewhere else, not found yet.

### Scene manager IDs (`0x08B1E465`)

| Value | Constant | Meaning |
|---:|---|---|
| `1` | `kSceneTitle` | Title screen |
| `2` | `kScenePlay` | Active 11v11 match or 4v4 battle |
| `3` | `kSceneAdventure` | Overworld / story exploration |
| `4` | `kSceneLogo` | Boot / Level-5 logo |
| `5` | `kSceneCard` | Card / status view |
| `6` | `kSceneEndroll` | Ending credits |
| `7` | `kSceneWifiSetting` | Wireless settings |
| `8` | `kSceneWifiDownload` | Wireless download |
| `9` | `kSceneBinder` | Binder / encyclopedia |

## Runtime usage (achievements & Discord Rich Presence)

- **Achievements (`config/ie3_eur/achievements/achievements.json`, 32 achievements / 585 pts)**: the frontend polls the `ina_main3ogre.cro` RAM window at 10 Hz (`sdl.cpp`) and validates real saves on disk via `parse_file()` (`achievements.cpp`). Story and match unlocks (`kickoff_story`, `first_4v4_win`, `first_11v11_win`, `chapter_02`–`chapter_10`, and `story_finished` with `"type": "win"`) are strictly gated against `kSceneTitle`, `kSceneLogo`, and mid-transition frames (`pending_scene_id != 0`), and `first_save` requires an active 4-CRC32-valid save (`slot_active == 1`). The six key story matches (`win_australia`, `asia_champions`, `win_england`, `win_usa`, `win_italy`, `win_brazil`) each end a chapter, so they unlock from the chapter that follows (`kStoryMatchMilestones`); `first_11v11_win` also unlocks from chapter 3, because the 11v11 counter (`0x1050`) does not count story matches (it stays 0 on real saves after the wins over Australia, Qatar and Korea). Team level (`level_25`/`50`/`99`, Summary `0x0055`) and roster size (`members_30`/`50`/`100`, `0x0057`, 100 slots at most) unlock from a written save only.
- **Discord Rich Presence & `RL_SESSION` (`runtime/src/frontend/discord.cpp`)**: translates live RAM state into localized 6-language presence text (`en`, `fr`, `it`, `ja`, `es`, `de`) covering the Title screen, Prologue or Chapter 1–10 with the current area name, live 4v4 Battles and 11v11 Matches with opponent and score, Credits (`kSceneEndroll`), and Post-game (`live_chapter > 10`).
