# Inazuma Eleven 3 (Europe, Nintendo 3DS) — Six-Edition Parity Reference

Structural engineering reference for the six European retail 3DS cartridges recognized by `ie3_eur` (`runtime/src/frontend/games.h`, [`config/ie3_eur/dumps.json`](../config/ie3_eur/dumps.json)). All figures below come from live recompilation and headless boot-to-Chapter-1 verification across all six cartridges. No game data, ROM bytes, or extracted assets are stored here.

## Cartridge matrix

| Product code | Edition (EN title) | Region · Languages | Title / Program ID | ExHeader code | `iz::PACKAGE` | Engine / INI stem | Save filename | `code.bin` functions | RomFS size |
|---|---|---|---|---|---:|---|---|---:|---:|
| `CTR-P-AXGP` | Team Ogre Attacks! | EUR · EN / FR / DE | `00040000000F7F00` | `BOEJ` | `5` | `ie3ogre` | `ina3O_save.dat` | `9,597` | `1634.1 MiB` |
| `CTR-P-AXGZ` | Team Ogre Attacks! | EUR · EN / ES / IT | `00040000000F8000` | `BOEJ` | `5` | `ie3ogre-esit` | `ina3O_save.dat` | `9,594` | `1635.3 MiB` |
| `CTR-P-AXBP` | Bomb Blast | EUR · EN / FR / DE | `00040000000F7B00` | `BEZJ` | `4` | `ie3bomb` | `ina3B_save.dat` | `9,597` | `1632.1 MiB` |
| `CTR-P-AXBZ` | Bomb Blast | EUR · EN / ES / IT | `00040000000F7C00` | `BEZJ` | `4` | `ie3bomb-esit` | `ina3B_save.dat` | `9,595` | `1632.5 MiB` |
| `CTR-P-AXSP` | Lightning Bolt | EUR · EN / FR / DE | `00040000000F7D00` | `BE8J` | `3` | `ie3spark` | `ina3S_save.dat` | `9,597` | `1632.0 MiB` |
| `CTR-P-AXSZ` | Lightning Bolt | EUR · EN / ES / IT | `00040000000F7E00` | `BE8J` | `3` | `ie3spark-esit` | `ina3S_save.dat` | `9,595` | `1632.4 MiB` |

Verified SHA-1 hashes of trimmed, decrypted dumps are recorded in [`config/ie3_eur/dumps.json`](../config/ie3_eur/dumps.json).

## Shared memory layout and bit-identical CRO modules

Every European IE3 cartridge shares the same executable address map and identical dynamic modules:

- **Static `.code` & `.bss`**: `.code` spans `0x00100000–0x002c7000` (`0x1c7000` bytes), `.bss` extends to `0x00443fec`, main thread entry point is `0x00100000`, stack size `0x14000`, main thread priority `0x30`.
- **Static CRS module (`static.crs`)**: mapped at `0x00fdc000`, exporting `1,387` symbols across all 6 editions.
- **`ina_menu.cro`** (**bit-identical across all 6 cartridges**): `657` recompiled functions, loaded at `0x00fbf000` (`data 0x08b66310`, `bss 0x08b66a50`, fixed size `0x17000`), unloaded cleanly before transitioning to the main game module.
- **`ina_main3ogre.cro`** (**bit-identical across all 6 cartridges**, ~3.59 MiB): `14,062` recompiled functions, loaded at `0x00c6b000` (`data 0x08b1e000`, `bss 0x08b21f7c`, fixed size `0x2f7000`).

### Engineering implication for runtime hooks

Because `ina_menu.cro` and `ina_main3ogre.cro` are byte-for-byte identical and load at the exact same virtual addresses (`0x00fbf000` and `0x00c6b000`) with identical `.data`/`.bss` bases across all 6 European cartridges, any story-flag reader, chapter/area detector (Discord Rich Presence), or gameplay achievement hook targeting `ina_main3ogre.cro` automatically applies to all 6 editions without per-cartridge offset tables.

## Three `code.bin` layouts and per-edition module isolation

While the two CRO modules are shared, `code.bin` exists in **three distinct binary layouts**:

1. **`En / Fr / De` group (`AXGP`, `AXBP`, `AXSP`)**: `9,597` recompiled functions. Across *Team Ogre Attacks!*, *Bomb Blast*, and *Lightning Bolt*, only 6 bytes differ inside `code.bin`: the edition package identifier (`iz::PACKAGE`: `5` = Ogre, `4` = Bomb Blast, `3` = Lightning Bolt) and the corresponding save filename constant (`ina3O_save.dat`, `ina3B_save.dat`, `ina3S_save.dat`).
2. **`AXGZ` (*Team Ogre Attacks!* `En / Es / It`)**: `9,594` recompiled functions (`iz::PACKAGE = 5`, `ina3O_save.dat`).
3. **`AXBZ` / `AXSZ` (*Bomb Blast* and *Lightning Bolt* `En / Es / It`)**: `9,595` recompiled functions (`iz::PACKAGE = 4` / `3`, `ina3B_save.dat` / `ina3S_save.dat`).

### Engineering implication for module compilation

Because `code.bin` differs both between language packs (`*P` vs `*Z`) and in edition-specific constants (`iz::PACKAGE` and save filename), each edition must still compile and load its own isolated native game module (`ie3_eur.{so,dll,dylib}` under its per-edition directory in the launcher). During local multi-edition builds, content-addressed object caches can share the compiled `cro_ina_menu` and `cro_ina_main3ogre` object files across all 6 editions.

## Configuration, save, and font isolation

- **INI settings (`ie3*.ini`)**: each cartridge stem maps to its own INI file (`ie3ogre.ini`, `ie3ogre-esit.ini`, `ie3bomb.ini`, `ie3bomb-esit.ini`, `ie3spark.ini`, `ie3spark-esit.ini`). Control bindings and button-icon preferences propagate automatically across existing sibling IE3 INI files (`runtime/src/frontend/ie_config.cpp`).
- **Saves & achievements**: each stem writes under `<data>/saves/<stem>/save/ina3{O,B,S}_save.dat` alongside `<data>/saves/<stem>/achievements.json`.
- **Shared font fallback**: all 6 editions boot with the built-in clean-room SIL OFL 1.1 shared font fallback (`129 KiB` at `0x18000000`) when no external `shared_font.bin` is supplied.

## Headless live-verification summary

All 6 cartridges were exercised with the 43-step scripted boot-to-Chapter-1 harness across console languages `fr` (`AXGP`, `AXBP`), `es` (`AXGZ`, `AXSZ`), `it` (`AXBZ`), and `de` (`AXSP`):

- **6 / 6 passed (`43 / 43` steps, `0` crashes, `0` timeouts)**: each cartridge displayed its localized title logo, accepted New Game and name entry, initialized its version-specific `ina3{O,B,S}_save.dat`, and reached its edition-specific Chapter 1 opening sequence.
- **Log hygiene (`0` false positives)**: across all 6 runs (20 log lines each), zero lines matched RecompLauncher's Troubleshoot scanner trigger words.
- **Trigger-timing observations tracked for follow-up**:
  - `ina_main3ogre.cro` loads during boot before title-screen input, meaning CRO-load triggers alone cannot distinguish title screen from active Chapter 1 gameplay.
  - Save archive formatting pre-allocates a zero-filled `ina3{O,B,S}_save.dat` on initial setup before the player writes a real save slot.
