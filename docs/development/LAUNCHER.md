# Launcher integration

How the [IE Recomp launcher](https://github.com/NassCT/ie-recomp) prepares and starts Inazuma Eleven 3 from the
player's own `.3ds`, alongside the DS games.

## What the player does

1. Adds a decrypted dump of a cartridge they own (*Dump cart (trimmed)*, then *Decrypt file* in GodMode9).
2. Clicks Play. The first time, the launcher builds the game module on their PC (a few minutes), then starts it.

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

The same steps as `docs/development/DEVELOPMENT.md`, run by the launcher with the 3DS kit:

```text
ctrx --code-only <dump> <game>/extracted            code.bin, exheader, CRO modules (about 7 MB)
recomp emit <game>/extracted <game>/generated       about 200 MB of C (24,000 functions)
compile + link game module (.so / .dll / .dylib)    loaded by clockwork via --module-dir
```

- The kit (`tools/kit.py`) carries `ctrx`, `recomp`, the runtime binary (`clockwork`) with its shared libraries, and
  the module sources (`runtime/module/module.c`, `arm_ops.c`, `recomp*.h`). The compiler comes separately, as for the
  DS games; portable releases carry a fixed kit.
- The generated C and object files are deleted once the build succeeds; the extracted code is kept to rebuild after
  an engine update.
- The RomFS is not extracted: the runtime reads it directly from the dump (1.6 GB).
- The build is checked like the DS one: the module hash is recorded, and an engine update that changes the recompiler
  rebuilds it.

## Starting the game

```text
clockwork --play --data-dir <data> --config <ini> --shots-dir <shots> --module-dir <modules> <dump>
```

Environment variable equivalents: `NTR_DATA_DIR`, `NTR_CONFIG`, `NTR_SHOTS_DIR`, `IE3_MODULE_DIR`, and
`NTR_RESTART_EXIT_CODE`. Process handoff/restart (`handoff::play_in`) preserves `--data-dir`, `--shots-dir`,
`--config`, `--module-dir`, and `--update`, quoting Windows arguments per `CommandLineToArgvW`.

| File / resource | Contents |
|---|---|
| `ie3ogre.ini` (`ie3bomb.ini`, `ie3spark.ini`) | `[video]`, `[audio]`, `[game]`, `[ui]`, `[keyboard]`, `[gamepad]` — atomic saves (`.tmp` + rename), comments/unknown keys and comma-separated multi-bindings preserved, control changes propagated to existing sibling IE3 INI files |
| `saves/<stem>/save/` | the game's save data (flushed on write, `ControlArchive`, and clean exit), copied into the launcher's safety copies |
| Built-in SIL OFL shared font (no `shared_font.bin` required) | clean-room in-memory 3DS BCFNT synthesizer (`shared_font.cpp`, SIL OFL); an optional user-provided `sysdata/shared_font.bin` in `<data>/sysdata/`, next to the executable, or in `<kit>/sysdata/` overrides it if present |

Defaults follow the project's choices (fullscreen, VSync `auto`, widescreen `auto` with `16:10`, `16:9`, `21:9`, and
`off`, `fps_cap = 60` with `30` option, 3D resolution `×2` with `auto` option, pixel screen filter with `linear`,
`sharp`, and `lcd` options, volume `35`, fast-forward `×4` on `R2` / `Tab` hold and `F2` toggle, English UI,
`button_icons = auto`, `achievement_popups = true`). Third-party auto-updaters, online services, and debug hotkeys
(`F5`–`F10`) are disabled in IE Recomp mode.

## Engine-side status

Implemented:
1. **CLI contract & configuration**: `ie3ogre.ini` / `ie3bomb.ini` / `ie3spark.ini`, atomic saves, multi-binding
   preservation, sibling control propagation, `handoff::play_in` CLI propagation with `CommandLineToArgvW` quoting,
   and `NTR_*` / `IE3_MODULE_DIR` overrides.
2. **In-memory SIL OFL shared font fallback**: zero `shared_font.bin` required to boot and play IE3 (covered by
   `test_shared_font`).
3. **Adaptive `AudioPacer`**: latency-based buffering (50 / 67 / 100 ms), ±0.5% drift correction, 4–5 ms linear
   anti-click fades on pause/resume/fast-forward, mirrored underrun tail, and RecompLauncher-safe logs (`test_audio_pacer`).
4. **Pause menu & UI ergonomics**: Dear ImGui IE Recomp menu in EN/FR/IT/JA with per-option one-sentence help lines,
   yellow Small Screen tip, PiP mouse right-drag / scroll-wheel resize / right double-click reset, `16:10`/`16:9`/`21:9`
   widescreen, `fps_cap` 60/30, `filter=lcd`, `video_api`, adaptive `button_icons`, keyboard/gamepad rebinding including
   triggers, analog sticks, and secondary bindings (`+`).
5. **Fast-forward ×4**: `[game] fast_forward_speed` (`2..10`, default `4`), `R2` / `Tab` hold and `F2` toggle,
   intermediate present skipping, and zero-click `AudioPacer` fade-out/mute/fade-in transitions.
6. **Always-on Discord Rich Presence**: local IPC without fake `party`/`join` fields, UTF-8-safe clipping, 2 s I/O
   timeouts on Windows overlapped pipes and POSIX sockets (`EINTR`/`FD_CLOEXEC`), graceful retry without permanent
   lockout, and zero user display-name logging.
7. **Core runtime hardening**: thread & TLS reclamation (`3DS-01`), coalescing 64 MiB bounded linear allocator
   (`3DS-02`), deferred GPU LCD texture retirement (`3DS-07`/`3DS-09`), atomic memory/seqlock clock/FS/SOC hardening,
   and 6 standalone Release-active C++ CTests (`test_ie_config`, `test_audio_bcstm`, `test_shared_font`,
   `test_audio_pacer`, `test_linear_alloc`, `test_kernel_fs`).
8. **3DS kit packaging**: `tools/kit.py`, verified by `tools/check_package.py` and uploaded as CI artifacts in `build.yml`.

Still to write:
1. Game-memory area detection for Discord `set_place` and story-flag addresses for achievements.
2. Kernel wall-clock time scaling hook (`kernel::set_speed`) so ARM11 timers also accelerate ×N during fast-forward.
3. Release workflow publishing the kit, after the owner's go-ahead.
