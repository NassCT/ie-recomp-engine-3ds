# IE Recomp engine 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 Languages: **English** · [Français](README.fr.md)

A native PC port of **Inazuma Eleven 3** (Nintendo 3DS, Europe: *Bomb Blast*, *Lightning Bolt* and *Team Ogre
Attacks!*) by **static recompilation**. The game's ARM code is translated to C ahead of time, both the main
program and the CRO modules, and compiled for the PC. The 3DS's system services, GPU (PICA200) and sound (DSP)
are reimplemented around it. No emulator, no 3DS firmware.

This is the 3DS engine of the IE Recomp project. **The launcher is [IE Recomp](https://github.com/NassCT/ie-recomp)**.
The Nintendo DS games (Inazuma Eleven 1 and 2) have their own engine.

> [!IMPORTANT]
> **The game is not included.** This repository holds no game data and no game code. Bring your own decrypted
> dump of a cartridge you own: the game is unpacked, recompiled and compiled on your PC. This is a non-profit fan
> project with no affiliation to LEVEL-5 or Nintendo.

> [!NOTE]
> **Early work (0.1.0, not released).** All **6 European cartridges** (*Team Ogre Attacks!*, *Bomb Blast*, and
> *Lightning Bolt*, both En/Fr/De and En/Es/It editions) boot and run with sound through the Level-5 logo, title
> screen, New Game, name entry, and the first scene of Chapter 1 — with zero external `shared_font.bin` required
> (clean-room SIL OFL fallback font synthesized in memory).
>
> Key engine features already in place:
> - **Video & PICA200**: ×3.15–×3.47 bit-exact PICA200 software rasterizer optimization, Vulkan/D3D12 SPIR-V and native **Metal MSL 2.3** shaders with hardened GPU fallback, Widescreen (`Auto`, `16:10`, `16:9`, `21:9`, `Off`), fixed (`×1`–`×4`) and dynamic `Auto` 3D resolution, integrated **3D Performance Benchmark** (`--benchmark` / Pause menu), `30`/`60` fps cap, `LCD` filter, mouse-draggable PiP, and **Second Window Mode** (`second_window`);
> - **Audio & Comfort**: adaptive `AudioPacer` with anti-click fade ramps and RecompLauncher-safe logs, ×2–×10 **Fast-Forward** (`R2` / `Tab` hold, `F2` toggle) with HUD badge, and non-blocking async **`F12` PNG screenshots**;
> - **Pause Menu & Controls**: IE Recomp in-game pause menu in **6 languages** (EN / FR / IT / JA / ES / DE) with per-option help lines, an **interactive 3DS controls diagram**, and multi-binding keyboard/controller mappings (triggers & sticks);
> - **Achievements & Ecosystem**: local **Achievements** tab and sliding unlock notifications backed by atomic JSON persistence plus optional RecompLauncher `RL_SESSION` integration, always-on Discord Rich Presence over local IPC, launcher CLI/INI integration (`ie3*.ini` across all 6 editions), and kit packaging (`tools/kit.py`).
>
> Screenshots will come with the first release.

## Accepted dumps

| Game | Languages | Product code | Title ID | Progress |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Ogre Attacks! (Europe) | En / Fr / De | `CTR-P-AXGP` | `00040000000F7F00` | Chapter 1 first scene |
| Inazuma Eleven 3: Team Ogre Attacks! (Europe) | En / Es / It | `CTR-P-AXGZ` | `00040000000F8000` | Chapter 1 first scene |
| Inazuma Eleven 3: Bomb Blast (Europe) | En / Fr / De | `CTR-P-AXBP` | `00040000000F7B00` | Chapter 1 first scene |
| Inazuma Eleven 3: Bomb Blast (Europe) | En / Es / It | `CTR-P-AXBZ` | `00040000000F7C00` | Chapter 1 first scene |
| Inazuma Eleven 3: Lightning Bolt (Europe) | En / Fr / De | `CTR-P-AXSP` | `00040000000F7D00` | Chapter 1 first scene |
| Inazuma Eleven 3: Lightning Bolt (Europe) | En / Es / It | `CTR-P-AXSZ` | `00040000000F7E00` | Chapter 1 first scene |

The full list with verified SHA-1 hashes is in [`config/ie3_eur/dumps.json`](config/ie3_eur/dumps.json).

To get your dump:
1. Dump the cartridge with GodMode9 (*Dump cart (trimmed)*).
2. If the dump is encrypted, decrypt it (*Decrypt file*).
3. Put it in `dump/`.

Other languages: [Français](README.fr.md).

## Building

<details>
<summary><b>Build steps</b></summary>

Requirements: Rust, CMake 3.24+, Ninja, a C/C++ compiler (Clang, GCC or MSVC) and SDL3.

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

Everything in `build/` and `dump/` stays on your PC. [`docs/development/DEVELOPMENT.md`](docs/development/DEVELOPMENT.md)
covers the architecture, the environment variables and the frame-hash checkpoints.

</details>

## Documentation

| Document | Contents |
|---|---|
| [Development](docs/development/DEVELOPMENT.md) | layout, recompiler, runtime, HLE services, PICA200, DSP, CRO loading, tests |
| [Launcher integration](docs/development/LAUNCHER.md) | CLI/INI contract, SIL OFL shared font fallback, kit build, and IE Recomp launcher integration |
| [Clockwork's design notes](docs/clockwork/ARCHITECTURE.md) | the upstream project's architecture and plan |
| [Changelog](CHANGELOG.md) | what changed (in French) |
| [Third-party code](THIRD_PARTY.md) | Clockwork, Zakuro, ctrnative, Dear ImGui, SIL OFL 1.1 fonts & libraries |

## Contributing

- Never commit any of these:
  - dumps;
  - unpacked files (RomFS, ExeFS, `code.bin`, `.cro`);
  - generated C;
  - saves or savestates.

  `.gitignore` blocks the common cases, and `tools/check_package.py --git` checks.
- Branches: `dev` receives the work and pull requests; `main` holds the published versions.
- Feedback and bug reports go to the [IE Recomp Discord](https://discord.gg/wWQhqh8KJU).

## Credits

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT): this engine starts from its
  static recompiler, dump unpacker and runtime.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT): the CRO module loader and `ldr:ro`, ported to C++.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT): the reference for running Inazuma
  Eleven 3's modules.
- [SDL3](https://libsdl.org) and [Dear ImGui](https://github.com/ocornut/imgui).
- Thanks to matheus2x, whose Inazuma Eleven 3 work started the IE Recomp project.

## Legal notice

The engine's code is under the [MIT License](LICENSE). Clockwork's copyright line is kept, and the ported code
keeps its authors' notices ([`THIRD_PARTY.md`](THIRD_PARTY.md)).

*Inazuma Eleven* and its characters belong to LEVEL-5 Inc. You need a legitimate copy of the game to play. The
recompiled game (generated C, game modules and executables) contains the game's code. It is for personal use only
and must not be distributed.
