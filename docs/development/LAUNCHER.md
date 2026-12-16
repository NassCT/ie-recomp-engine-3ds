# Launcher integration (plan)

How the [IE Recomp launcher](https://github.com/NassCT/ie-recomp) will prepare and start Inazuma Eleven 3 from the
player's own `.3ds`, as it does for the DS games. Nothing here is written in the launcher yet.

## What the player does

1. Adds a decrypted dump of a cartridge they own (*Dump cart (trimmed)*, then *Decrypt file* in GodMode9).
2. Clicks Play. The first time, the launcher builds the game on their PC (a few minutes), then starts it.

The game stays a single entry in the launcher; the region and the language come from the dump.

## Recognising the dump

| Check | How | Message when it fails |
|---|---|---|
| it is a 3DS cartridge image | `NCSD` magic at 0x100 | "This file is not a 3DS cartridge dump." |
| it is decrypted | NCCH flags of partition 0: `NoCrypto` (flags[7] bit 2) | "This dump is encrypted. Decrypt it with GodMode9 (Decrypt file)." |
| it is a version we know | title ID and product code against `config/ie3_eur/dumps.json` | "This version of Inazuma Eleven 3 is not supported yet." |
| it is complete | size of partition 0 and the RomFS against the NCCH header | "The dump is cut short. Dump the cartridge again." |

`dumps.json` gives the game (`ie3_eur`), the cartridge (*Team Ogre Attacks!*, *Bomb Blast*, *Lightning Bolt*) and
its languages, for the launcher's labels (region and language always shown).

## Building on the player's PC

The same steps as `docs/development/DEVELOPMENT.md`, run by the launcher with the kit:

```text
ctrx --code-only <dump> <game>/extracted            code.bin, exheader, CRO modules (about 7 MB)
recomp emit <game>/extracted <game>/generated       about 200 MB of C (24,000 functions)
cmake + ninja with the downloaded compiler           the game executable (about 27 MB)
```

- The kit carries `ctrx`, `recomp`, the runtime sources (or a prebuilt runtime library) and CMake/Ninja. The
  compiler comes separately, as for the DS games; the portable versions carry a fixed kit.
- The generated C and the objects are deleted once the build works (about 300 MB at the peak with this
  repository's build); the extracted code is kept to rebuild after an engine update.
- The RomFS is not extracted: the runtime reads it from the dump (1.6 GB). The launcher therefore keeps the path of
  the dump, or copies the dump into the game folder if the player prefers.
- The build is checked like the DS one: the module's hash is recorded, and an engine update that changes the
  recompiler rebuilds it.

## Starting the game

`clockwork --play --data-dir <data> --config <ini> --shots-dir <shots> --module-dir <modules> <dump>`, with the
settings file of the version and the data folder of the launcher:

| File | Contents |
|---|---|
| `ie3ogre.ini` (then `ie3bomb.ini`, `ie3spark.ini`) | the same sections as the DS games: `[video]`, `[audio]`, `[game]`, `[ui]`, `[keyboard]`, `[gamepad]`; control changes are propagated to existing sibling IE3 INI files in the same folder |
| `saves/<stem>/save/` | the game's save data (flushed on write, `ControlArchive`, and clean exit), copied into the launcher's safety copies |
| `sysdata/shared_font.bin` | the system font: searched in `<data>/sysdata/`, next to the executable, and in `<kit>/sysdata/` |

Defaults follow the project's choices (full screen, VSync Auto, widescreen Auto with 16:9 and 21:9, 3D resolution x2
with Auto option, volume 35, English UI, …). Clockwork's own launcher, auto-updater, and third-party online services
are disabled when running in IE Recomp mode.

## Engine-side status

Implemented:
1. IE Recomp INI configuration (`ie3ogre.ini`, `ie3bomb.ini`, `ie3spark.ini`), atomic saves, control propagation across
   sibling IE3 versions, and CLI/env overrides (`--data-dir` / `NTR_DATA_DIR`, `--config` / `NTR_CONFIG`,
   `--shots-dir` / `NTR_SHOTS_DIR`, `--module-dir` / `IE3_MODULE_DIR`, `NTR_RESTART_EXIT_CODE`).
2. IE Recomp in-game pause menu (Dear ImGui, EN/FR/IT/JA, display/audio/controls/general settings, keyboard and
   gamepad rebinding including trigger axes, kernel + audio pause, restart/quit).
3. Always-on Discord Rich Presence via local IPC (without fake party/join buttons, with socket timeouts and backoff).
4. 3DS kit packaging (`tools/kit.py`, checked by `tools/check_package.py` and uploaded as CI artifacts in `build.yml`).

Still to write:
1. Game-memory area detection for Discord `set_place` and story-flag addresses for achievements.
2. Launcher-side integration in `NassCT/ie-recomp` (3DS dump validation, kit-driven build, IE3 settings page).
3. Release workflow publishing the kit, after the owner's go-ahead.
