# Inazuma Eleven 3 (3DS, Europe) — Save Format & Live RAM Reference

Technical specification of the Nintendo 3DS European *Inazuma Eleven 3* save image (`ina3{O,B,S}_save.dat`) and the fixed live-memory layout of `ina_main3ogre.cro`. Everything documented here is verified across all six European cartridges ([`EDITIONS-IE3.md`](EDITIONS-IE3.md)) and implemented with zero external dependencies in `runtime/src/frontend/ie3_save.h` and `runtime/src/frontend/ie3_save.cpp` (covered by `runtime/tests/test_ie3_save.cpp`).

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

## File layout & 4-CRC32 integrity

Minimum and standard file size: **65,536 bytes (`0x10000`)**. On first boot, formatting the save archive initially creates a zero-filled 65,536-byte file (or a formatted empty header with `slot_active = 0`) until the player performs a real in-game save (`slot_active = 1`).

| Region | Byte range | Size (bytes) | Protected by |
|---|---|---:|---|
| **Header** | `0x0000–0x003F` | `64` (`0x0040`) | `header_crc` at `0x0000` over `0x0004–0x003F` (`60` B / `0x003C`) |
| **Summary** | `0x0040–0x00C7` | `136` (`0x0088`) | `summary_crc` at `0x0040` over `0x0044–0x00C7` (`132` B / `0x0084`) |
| **Body** | `0x00C8–0x5A67` | `22,944` (`0x59A0`) | `body_crc` at `0x0044` over `0x00C8–0x5A67` (`22,944` B / `0x59A0`) |
| **Extra** | `0x5A68–0xFC6F` | `41,480` (`0xA208`) | `extra_crc` at `0x0094` over `0x5A68–0xFC6F` (`41,480` B / `0xA208`, when `has_extra != 0`) |
| **Trailing padding** | `0xFC70–0xFFFF` | `912` (`0x0390`) | Not covered by CRC |

### Checksum algorithm & recomputation order

All four checksums use standard **IEEE 802.3 CRC32** (reflected polynomial `0xEDB88320`, initial value `0xFFFFFFFF`, final XOR `0xFFFFFFFF` — identical to Python's `zlib.crc32`).

Because the Summary block (`0x0044–0x00C7`) contains both `body_crc` (`0x0044`) and `extra_crc` (`0x0094`), recomputation must follow this order:

1. If `has_extra != 0`, compute CRC32 over `0x5A68–0xFC6F` (`0xA208` B) and write it to `0x0094`.
2. Compute CRC32 over `0x00C8–0x5A67` (`0x59A0` B) and write it to `0x0044`.
3. Compute CRC32 over `0x0044–0x00C7` (`0x0084` B) and write it to `0x0040`.
4. Compute CRC32 over `0x0004–0x003F` (`0x003C` B) and write it to `0x0000`.

Validation semantics in `frontend::ie3_save::parse`:
- Reject files smaller than `0x10000` (or larger than `4 MiB` in `parse_file`), mismatched magic, `schema_version != 0x24`, `record_offset != 0x40`, or failing `header_crc`.
- `slot_active == 0`: valid formatted empty slot (`valid = true`, `is_empty() = true`; Summary/Body/Extra CRCs are not required).
- `slot_active == 1`: active save; requires `header_crc_ok && summary_crc_ok && body_crc_ok && extra_crc_ok` (`is_active() = true`).
- Any other `slot_active` value (such as `2` = corrupt): rejected (`valid = false`).

## Offset tables

### Header (`0x0000–0x003F`)

| Offset | Size | Type | Field | Notes |
|---|---:|---|---|---|
| `0x0000` | 4 | `u32` | `header_crc` | IEEE CRC32 of `0x0004–0x003F` (60 B) |
| `0x0004` | 16 | `char[16]` | `magic` | Exact ASCII string `"INAZUMA_ELEVEN3\0"` |
| `0x0014` | 4 | `u32` | `save_count` | Monotonic save write counter |
| `0x0018` | 4 | `u32` | `schema_version` | Expected constant `0x24` |
| `0x001C` | 4 | `u32` | `record_offset` | Expected constant `0x40` (Summary start offset) |
| `0x0024` | 1 | `u8` | `slot_active` | `0` = empty, `1` = active, `2` = corrupt |
| `0x0025` | 1 | `u8` | `has_extra` | Non-zero when the Extra region (`0x5A68–0xFC6F`) is populated and verified via `extra_crc` |

### Summary (`0x0040–0x00C7`)

| Offset | Size | Type | Field | Notes |
|---|---:|---|---|---|
| `0x0040` | 4 | `u32` | `summary_crc` | IEEE CRC32 of `0x0044–0x00C7` (132 B) |
| `0x0044` | 4 | `u32` | `body_crc` | IEEE CRC32 of `0x00C8–0x5A67` (22,944 B) |
| `0x0050` | 4 | `u32` | `play_frames` | Total play time in frames (60 frames/s) |
| `0x0054` | 1 | `u8` | `chapter` | Current story chapter (`1`–`10`; `> 10` = Story Complete / Post-game) |
| `0x0055` | 1 | `u8` | `team_level` | Team level shown on the load screen |
| `0x0056` | 1 | `u8` | `active_party_count` | Number of players in the active squad |
| `0x0057` | 1 | `u8` | `roster_count` | Total recruited players |
| `0x0058` | 4 | `u32` | `prestige_points` | Prestige points |
| `0x005C` | 24 | `u8[24]` | `player_name` | Hybrid EU/Shift-JIS string (NUL-terminated, max 24 B) |
| `0x0074` | 23 | `u8[23]` | `team_name` | Hybrid EU/Shift-JIS string (NUL-terminated, max 23 B) |
| `0x0094` | 4 | `u32` | `extra_crc` | IEEE CRC32 of `0x5A68–0xFC6F` (41,480 B; checked when `has_extra != 0`) |

### Body (`0x00C8–0x5A67`)

| Offset | Size | Type | Field | Notes |
|---|---:|---|---|---|
| `0x0568` | 4 | `u32` | `battles_4v4_won` | Cumulative 4v4 battles won |
| `0x0608` | 2 | `u16` | `matches_11v11_won` | Cumulative 11v11 matches won |
| `0x4D8C` | 64 | `u8[64]` | `location_name` | Current map/area name (hybrid EU/Shift-JIS, max 64 B) |
| `0x54B4` | 4 | `i32` | `story_step` | Story progression ID (`< 10100` = Prologue; `>= 10000` = active story) |

## Hybrid EU / Shift-JIS text encoding

String fields (`player_name`, `team_name`, `location_name`, and `opponent_team_name` in RAM) are NUL-terminated fixed-width byte buffers decoded into UTF-8 and trimmed of leading/trailing ASCII whitespace by `frontend::ie3_save::decode_ie3_text`:

1. **`0x00`**: string terminator.
2. **`0x7B` → `ß` (`U+00DF`)**: verified in European `code.bin`, ASCII byte `0x7B` (`'{'`) stores the German sharp s (`ß`).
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
6. Control bytes and unrecognized values are skipped so the resulting string is always valid UTF-8.

## Fixed live RAM addresses (`ina_main3ogre.cro`)

As documented in [`EDITIONS-IE3.md`](EDITIONS-IE3.md), `ina_main3ogre.cro` is **byte-for-byte identical across all six European cartridges** and always maps to the exact same guest virtual addresses:

- Module base: `0x00C6B000`
- `.data` base (`kVaDataBase`): `0x08B1E000`
- `.bss` base (`kVaBssBase`): `0x08B21F7C`
- Guarded read window end (`kVaBssGuardEnd`): `0x08B42000` (all pages in `[0x08B1E000, 0x08B42000]` are checked as committed before sampling; minimum window size is `0x23052` bytes)

| Guest VA | Offset from `0x08B1E000` | Size / Type | Field | Notes |
|---|---:|---|---|---|
| `0x08B1E465` | `+0x00465` | `u8` | `scene_id` | Current scene manager ID (see table below) |
| `0x08B1E466` | `+0x00466` | `u8` | `pending_scene_id` | Non-zero while transitioning between scenes |
| `0x08B2E018` | `+0x10018` | `i32` | `story_step` | Live story step (`< 10100` = Prologue; `>= 10000` = active story) |
| `0x08B37F08` | `+0x19F08` | `u8[64]` | `location_name` | Current map/area string (hybrid EU/Shift-JIS) |
| `0x08B3D6DD` | `+0x1F6DD` | `u8` | `home_score` | Player's live score during a match or 4v4 battle |
| `0x08B3D6DE` | `+0x1F6DE` | `u8` | `away_score` | Opponent's live score during a match or 4v4 battle |
| `0x08B3D730` | `+0x1F730` | `u8[23]` | `opponent_team_name` | Current opponent team name (hybrid EU/Shift-JIS) |
| `0x08B3D9B2` | `+0x1F9B2` | `u16` | `match_flags` | Bit `0x4000` (`kMatchFlag4v4Bit`): `1` = 4v4 battle, `0` = 11v11 match |
| `0x08B40F66` | `+0x22F66` | `u8` | `live_chapter` | Active chapter (`1`–`10`; `> 10` = Post-game) |
| `0x08B40FB0` | `+0x22FB0` | `u32` | `battles_4v4_won` | Live 4v4 battle victory count |
| `0x08B41050` | `+0x23050` | `u16` | `matches_11v11_won` | Live 11v11 match victory count |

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

- **Achievements (`config/ie3_eur/achievements/achievements.json`, 20 achievements / 335 pts)**: the frontend polls the `ina_main3ogre.cro` RAM window at 10 Hz (`sdl.cpp`) and validates real saves on disk via `parse_file()` (`achievements.cpp`). Story and match unlocks (`kickoff_story`, `first_4v4_win`, `first_11v11_win`, `chapter_02`–`chapter_10`, and `story_finished` with `"type": "win"`) are strictly gated against `kSceneTitle`, `kSceneLogo`, and mid-transition frames (`pending_scene_id != 0`), and `first_save` requires an active 4-CRC32-valid save (`slot_active == 1`).
- **Discord Rich Presence & `RL_SESSION` (`runtime/src/frontend/discord.cpp`)**: translates live RAM state into localized 6-language presence text (`en`, `fr`, `it`, `ja`, `es`, `de`) covering the Title screen, Prologue or Chapter 1–10 with the current area name, live 4v4 Battles and 11v11 Matches with opponent and score, Credits (`kSceneEndroll`), and Post-game (`live_chapter > 10`).
