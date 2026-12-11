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

`ie3_eur --play <dump>`, with the settings file of the version and the data folder of the launcher:

| File | Contents |
|---|---|
| `ie3ogre.ini` (then `ie3bomb.ini`, `ie3spark.ini`) | the same sections as the DS games: `[video]`, `[audio]`, `[game]`, `[mods]`, `[ui]`, `[keyboard]`, the gamepad; the controls are copied into the files of the same game |
| `saves/` | the game's save data (`games/<title ID>/save` today), copied into the launcher's safety copies |
| `sysdata/shared_font.bin` | the system font: the player's own (dumped from their 3DS), or a free stand-in |

Defaults follow the project's choices (full screen, VSync Auto, widescreen Auto, 3D resolution x2, volume 35, …).
Clockwork's own launcher (ImGui) is not shown when the IE Recomp launcher starts the game.

## Still to write in the engine

1. Read `ie3ogre.ini` instead of Clockwork's settings file (a table of the keys that change name).
2. The pause menu of the DS engine (`ntr-ui`) instead of Clockwork's ImGui menu, with a single copy of Dear ImGui.
3. Discord presence (always on) with the area's name read from the game's memory, and achievements from the save's
   story flags (addresses to find).
4. A release workflow that makes the kit, after the owner's go-ahead.

Estimate: 3 to 4 weeks for the engine side, then 1 to 2 weeks in the launcher (dump check, build, settings page).
