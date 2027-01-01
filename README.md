# IE Recomp engine 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 **English** · [Français](README.fr.md) · [Italiano](docs/lang/README.it.md) · [日本語](docs/lang/README.ja.md) · [Español](docs/lang/README.es.md) · [Deutsch](docs/lang/README.de.md)

<p align="center">
  <img src="docs/media/compare-ie3-future-3ds.webp" width="240" alt="Future Street on Nintendo 3DS: 2D minimap on the 400×240 top screen, 3D street on the 320×240 bottom screen">
  <img src="docs/media/compare-ie3-future-recomp.webp" width="513" alt="The same scene in IE Recomp 3DS: crisp 3D ×2 widescreen 16:9 filling the window with the minimap in picture-in-picture">
  <br><sub><b>Left:</b> Nintendo 3DS (×1, both screens as on the console). <b>Right:</b> the same scene in the port: 3D ×2, crisp pixel textures, widescreen 16:9 with picture-in-picture.</sub>
</p>

A native PC port of **Inazuma Eleven 3** (Nintendo 3DS, Europe: *Team Ogre Attacks!*, *Bomb Blast*, and *Lightning Bolt*) by **static recompilation**. The game's ARM code — both the main executable and its CRO modules — is translated to C ahead of time and compiled natively for PC. The 3DS system services, GPU (PICA200), and sound processor (DSP) are reimplemented around it. No emulator, no 3DS firmware.

This repository hosts the 3DS engine of the IE Recomp project. **To play, get the [IE Recomp launcher](https://github.com/NassCT/ie-recomp/releases/latest)** ([repository](https://github.com/NassCT/ie-recomp)). The Nintendo DS games (*Inazuma Eleven* and *Inazuma Eleven 2*) have their own engine.

> [!IMPORTANT]
> **The game is not included.** This repository holds no game data and no game code. Bring your own decrypted dump of a cartridge you own: the game is unpacked, recompiled, and compiled locally on your PC. This is a non-profit fan project with no affiliation to LEVEL-5 or Nintendo.

<p align="center">
  <img src="docs/media/compare-ie3-ch1-3ds.webp" width="185" alt="Chapter 1 (Mark's Street) on Nintendo 3DS at original ×1 resolution">
  <img src="docs/media/compare-ie3-ch1-recomp.webp" width="575" alt="Chapter 1 (Mark's Street) in IE Recomp 3DS: sharp 3D ×2 widescreen 16:9 alongside the top minimap in Hybrid layout">
  <br><sub>Chapter 1 (Mark's Street): Nintendo 3DS (×1) and the port in <b>Hybrid</b> layout (3D ×2, crisp pixel textures, 16:9 bottom screen alongside the 5:3 map).</sub>
</p>

> [!NOTE]
> **First release: `0.1.0`.** All **6 European cartridges** (*Team Ogre Attacks!*, *Bomb Blast*, and *Lightning Bolt* — both `EN / FR / DE` and `EN / ES / IT` editions) are live-verified with DSP audio through the Level-5 logo, localized title screen, New Game, name entry, save initialization, and the opening scenes of Chapter 1, with zero external `shared_font.bin` required (clean-room SIL OFL 1.1 fallback synthesized in memory). The story of *Team Ogre Attacks!* (`EN / FR / DE`) has been played from the start to its end credits.
>
> Key features already in place:
> - **Video & PICA200:** dynamic **Widescreen** (`Auto`, `16:10`, `16:9`, `21:9`, `Off`) targeting the bottom 3D screen during exploration/matches and automatically promoting the top screen in dynamic widescreen for 3D Hissatsu animations and cutscenes (keeping 2D menus centered in 4:3 with exact touch mapping), crisp pixel textures by default (`smooth_textures = false`), Early-Z opaque Vulkan / **Metal MSL 2.3** GPU shaders with persistent buffers, fast block ETC1 and bit-exact software fallback, `×1`–`×4` or dynamic `Auto` **3D resolution**, built-in **3D benchmark** (`--benchmark`), `30`/`60` fps cap, `LCD` filter, movable **Picture-in-picture** that auto-hides when blank in Single-screen layout, and **Second Window Mode**.
> - **Audio, runtime & comfort:** bounded PCM16 streaming decode with 4-tap Catmull-Rom DSP resampling, click-free adaptive `AudioPacer` (67 ms boot target, overflow fade tails), coalesced GSP VBlank IRQs, lock-free CRO indirect-call cache and unlocked GSP/Y2R transfers, ×2–×10 **Fast-forward** (`R2` / `Tab` hold, `F2` toggle), and async **`F12` PNG screenshots**.
> - **Pause menu & controls:** DS-parity two-column gamepad **Pause menu** in **6 languages** (EN / FR / IT / JA / ES / DE) with `LB`/`RB` page switching, confirmation dialogs, per-option help lines, an **interactive 3DS controls diagram**, and keyboard/controller multi-bindings.
> - **Achievements, Discord & mods:** **32 achievements (585 pts)** in 6 languages with live 10 Hz RAM polling, 4-CRC32 save validation (`ina3{O,B,S}_save.dat`), atomic JSON saves and optional RecompLauncher `RL_SESSION`; always-on rich Discord Rich Presence over local IPC (Title screen, Prologue / Chapter 1–10 + location, live 4v4 Battle / 11v11 Match score, Credits, Post-game); **HD texture pack** and RomFS mod support (`hd/textures/`, `textures/`, `[mods] enabled`); launcher CLI/INI integration across all 6 editions (`ie3*.ini`) and kit packaging (`tools/kit.py`).

## Accepted dumps (6 verified European cartridges)

| Cartridge title | Region · Languages | Product code | Title ID | Status |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Ogre Attacks! | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Playable** (story played to its end) |
| Inazuma Eleven 3: Team Ogre Attacks! | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Playable** (played: opening scenes of Ch. 1) |
| Inazuma Eleven 3: Bomb Blast | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Playable** (played: opening scenes of Ch. 1) |
| Inazuma Eleven 3: Bomb Blast | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Playable** (played: opening scenes of Ch. 1) |
| Inazuma Eleven 3: Lightning Bolt | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Playable** (played: opening scenes of Ch. 1) |
| Inazuma Eleven 3: Lightning Bolt | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Playable** (played: opening scenes of Ch. 1) |

Each European cartridge uses its original title for the active cartridge language (*Les Ogres attaquent !* / *Feu Explosif* / *Foudre Céleste* in FR; *Team Oger greift an!* / *Explosion* / *Kettenblitz* in DE; *¡La amenaza del Ogro!* / *Fuego Explosivo* / *Rayo Celeste* in ES; *Ogre all'attacco!* / *Fuoco Esplosivo* / *Lampo Folgorante* in IT). Verified SHA-1 hashes live in [`config/ie3_eur/dumps.json`](config/ie3_eur/dumps.json); structural parity across all 6 editions is documented in [`docs/EDITIONS-IE3.md`](docs/EDITIONS-IE3.md).

To prepare your dump from your own cartridge:
1. Dump the cartridge with GodMode9 (*Dump cart (trimmed)*).
2. If encrypted, decrypt it (*Decrypt file*).
3. Place it in `dump/`.

<a id="controls"></a>
<details>
<summary><b>Default controls</b></summary>

| 3DS | Keyboard (QWERTY positions) | Controller |
|---|---|---|
| Circle Pad | `W A S D` | Left stick |
| D-pad | Arrow keys | D-pad |
| `A` / `B` / `X` / `Y` | `V` / `C` / `X` / `Z` | Face buttons by position (Nintendo layout) |
| `L` / `R` · `ZL` / `ZR` | `Q` / `E` · `1` / `3` | Shoulders · Triggers |
| Start / Select | `Enter` / `Shift` or `Backspace` | Start / Back |
| Touch screen | Mouse on the bottom screen | — |

Pause menu: `Esc`. Fast-forward: `Tab` (hold), `R2` (hold), or `F2` (toggle). Rewind: `R` or `L2` (hold). Quick save / quick load: `F5` / `F9` in the chosen slot (`F6` / `F7` pick it, six slots with their pictures in `Pause menu › Quick saves`). Swap screens: `F4`. Fullscreen: `F11`. Screenshot: `F12`. Everything can be remapped from `Pause menu › Controls` (including the interactive 3DS diagram), the launcher, or `ie3*.ini`.

</details>

## Building

<details>
<summary><b>Build steps</b></summary>

Requirements: Rust, CMake 3.24+, Ninja, a C/C++ compiler (Clang, GCC, or MSVC), and SDL3.

```sh
cargo run --release -p ctrx -- --code-only dump/ie3.3ds build/extracted-ie3   # code.bin, exheader, CRO modules
cargo run --release -p recomp -- emit build/extracted-ie3 build/generated-ie3_eur
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target ie3_eur
./build/ie3_eur --play dump/ie3.3ds

ctest --test-dir build --output-on-failure               # C++ unit tests (no dump needed)
cargo test --workspace                                   # Rust unit tests (no dump needed)
python3 -m unittest discover -s tools/tests -t tools     # Python tests (no dump needed)
python3 tools/check_package.py --git                     # no game data in the repository
```

Everything in `build/` and `dump/` stays local on your PC. [`docs/development/DEVELOPMENT.md`](docs/development/DEVELOPMENT.md) covers the architecture, environment variables, and frame-hash checkpoints.

</details>

## Documentation

| Document | Contents |
|---|---|
| [Development](docs/development/DEVELOPMENT.md) | repository layout, recompiler, runtime, HLE services, PICA200, DSP, CRO loading, tests |
| [Launcher integration](docs/development/LAUNCHER.md) | CLI/INI contract, SIL OFL shared font fallback, 3DS kit build, and IE Recomp launcher integration |
| [IE3 6-edition parity](docs/EDITIONS-IE3.md) | verified structural parity across all 6 European cartridges (`code.bin`, CRO modules, `iz::PACKAGE`, saves) |
| [The player's controls in the game's words](docs/CONTROL-WORDS.md) | dialogues, tutorials and menus name the keys or the gamepad's buttons instead of the stylus |
| [Playing the matches with the buttons](docs/BUTTON-PLAY.md) | run, pass, shoot, duels and techniques from the keyboard or a gamepad, through the game's own functions |
| [Save files](docs/SAVE-FILES.md) | our own readable `.iesave` (history, repair), with the console's `.dat` kept next to it; `tools/ie_save.py` |
| [IE3 save format & RAM](docs/IE3-SAVE.md) | 65,536-byte 4-CRC32 `ina3{O,B,S}_save.dat` schema, EU/Shift-JIS text encoding, and fixed `ina_main3ogre.cro` RAM addresses |
| [Closed Nintendo Network](docs/CLOSED-SERVICES.md) | What « Update? » gave (32 things, 60 players), and how the port answers without a connection |
| [The game's own pictures drawn again](docs/REDRAWN-PICTURES.md) | the original interface, sharp: outlines redrawn four times larger from the player's cartridge |
| [IE3 soft shadows](docs/IE3-SOFT-SHADOWS.md) | `[video] lighting = soft` or `full`, a trial: less light where surfaces are close, then the sun on walls and players, with both renderers |
| [IE3 techniques](docs/IE3-TECHNIQUES.md) | the pictures of a special technique's film out and back as a mod: `tools/ie3_technique.py` |
| [IE3 name pictures](docs/IE3-IMAGES.md) | the technique and team names the game shows as pictures; `tools/ie3_images.py` export, import, and new names drawn in the game's style |
| [IE3 game data](docs/IE3-DATA.md) | players' stats and special techniques (hidden `unitstat.dat` decoded), `command.dat`, `team.pkb`; `tools/ie3_data.py` export, mod and seeded randomizer |
| [Mods & HD texture packs](docs/MODS.md) | dumping textures (`YW2_DUMP_HD=1`), `hd/textures/` and `textures/` layouts, `mod.ini`, launcher `.zip` & `[mods] enabled` integration, GPU LRU/filtering |
| [Clockwork's design notes](docs/clockwork/ARCHITECTURE.md) | upstream project architecture and plan (reference) |
| [Changelog](CHANGELOG.md) | detailed change history (in French) |
| [Third-party code](THIRD_PARTY.md) | Clockwork, Zakuro, ctrnative, Dear ImGui, stb, SIL OFL 1.1 fonts, SDL3, and Rust crates |

## Contributing

- Never commit dumps, extracted files (RomFS, ExeFS, `code.bin`, `.cro`), generated C, saves, or quick saves. `.gitignore` blocks common paths and `tools/check_package.py --git` verifies tracked files.
- Branches: `dev` receives development work and pull requests; `main` holds published releases.
- Feedback and bug reports: [IE Recomp Discord](https://discord.gg/wWQhqh8KJU).

## Credits

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT): base static recompiler, dump unpacker, and runtime.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT): CRO module loader and `ldr:ro` service, ported to C++.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT): reference for running Inazuma Eleven 3's CRO modules.
- [SDL3](https://libsdl.org) (zlib License) and [Dear ImGui](https://github.com/ocornut/imgui) (MIT).
- Thanks to matheus2x, whose Inazuma Eleven 3 work started the IE Recomp project.

## Legal notice

The engine's code is under the [MIT License](LICENSE). Clockwork's copyright line is kept, and ported or bundled third-party components keep their respective notices ([`THIRD_PARTY.md`](THIRD_PARTY.md)). The screenshots in `docs/media/` show LEVEL-5's game.

*Inazuma Eleven* and its characters belong to LEVEL-5 Inc. You need a legitimate copy of the game to play. Recompiled game artifacts (generated C, game modules, and game executables) contain the game's code: they are strictly for personal use and must not be distributed.
