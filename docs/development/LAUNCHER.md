# Launcher integration

How the [IE Recomp launcher](https://github.com/NassCT/ie-recomp) inspects, builds, and starts Inazuma Eleven 3 from
the player's own `.3ds`, alongside the DS games.

## What the player does

1. Adds a decrypted dump of a cartridge they own (*Dump cart (trimmed)*, then *Decrypt file* in GodMode9).
2. Clicks Play. The first time, the launcher builds the game module on their PC (a few minutes), then starts it.

The game stays a single entry in the launcher; the region and the language come from the dump.

## Recognising and inspecting the dump

| Check | How | Message when it fails |
|---|---|---|
| it is a 3DS cartridge image | `NCSD` magic at 0x100 | "This file is not a 3DS cartridge dump." |
| it is decrypted | NCCH flags of partition 0: `NoCrypto` (flags[7] bit 2) | "This dump is encrypted. Decrypt it with GodMode9 (Decrypt file)." |
| it is a version we know | title ID and product code against `config/ie3_eur/dumps.json` | "This version of Inazuma Eleven 3 is not supported yet." |
| it is complete | size of partition 0 and the RomFS against the NCCH header | "The dump is cut short. Dump the cartridge again." |

`dumps.json` gives the game (`ie3_eur`), the cartridge (*Team Ogre Attacks!*, *Bomb Blast*, *Lightning Bolt*), and
its languages, for the launcher's labels (region and language always shown).

To inspect a dump without writing anything to disk, the launcher invokes:

```text
ctrx inspect --json <dump.3ds|dump.cxi|dump.cia>
```

JSON fields returned on stdout: `title_id`, `product_code`, `title`, `size`, `partition_size`, `code_compressed`,
`code_size`, `romfs_size`, `romfs_files`, `cro_count`, and `modules` (relative RomFS paths of CRO/CRS/CRR modules).

## Building on the player's PC & module ABI v3

The launcher runs the same pipeline as `docs/development/DEVELOPMENT.md` using the 3DS kit:

```text
ctrx --code-only <dump> <game>/extracted            code.bin, exheader, CRO modules (about 7 MB)
recomp emit <game>/extracted <game>/generated       about 200 MB of C (24,000 functions)
compile + link game module (.so / .dll / .dylib)    loaded by clockwork via --module-dir
```

- **Module ABI v3 (`CLOCKWORK_MODULE_VERSION = 3`)**: defined in `runtime/include/recomp_module.h`. A game module
  exports `clockwork_module(const ClockworkHost *host) -> const ClockworkGame *` and compiles with `sdk/module.c`,
  `sdk/arm_ops.c`, `sdk/recomp.h`, and `sdk/recomp_module.h` (ABI v3 includes exclusive-monitor tracking for
  `LDREX`/`STREX`/`CLREX` and `FPSCR` rounding modes). When the runtime and module ABI versions differ,
  `clockwork_module` returns `NULL` and the launcher rebuilds the module.
- **3DS kit (`tools/kit.py`)**: packaged with `--clockwork`, `--ctrx`, `--recomp`, repeatable `--lib <shared-lib>`
  (for bundled runtime libraries such as SDL3), repeatable `--license [NAME=]PATH` (in addition to automatic license
  discovery for bundled `lib/` libraries), optional `--version`, and `--out <dir|archive.zip>`:
  ```text
  python3 tools/kit.py --clockwork build/clockwork --ctrx target/release/ctrx \
      --recomp target/release/recomp --lib /path/to/libSDL3.so.0 --out dist/ie-recomp-kit-3ds.zip
  ```
  Archive layout (verified game-data-free by `tools/check_package.py`):
  `version.txt`, `game.txt`, `dumps.json`, `bin/{clockwork,ctrx,recomp}`, `lib/` (when `--lib` is passed),
  `sdk/{recomp.h,recomp_module.h,module.c,arm_ops.c}`, and `licenses/` (`LICENSE`, `THIRD_PARTY.md`,
  `LICENSE-imgui.txt`, `OFL-*.txt`, and notices for bundled `lib/` libraries such as `LICENSE-SDL3.txt`). The C
  compiler is downloaded separately, as for DS games; portable releases ship a pinned kit.
- Generated C and object files are deleted once linking succeeds; extracted code is kept to rebuild after an engine
  update.
- The RomFS is never extracted: the runtime reads it directly from the dump (1.6 GB).

## Starting the game

```text
clockwork --play --data-dir <data> --config <ini> --shots-dir <shots> --module-dir <modules> <dump>
```

Environment variable equivalents: `NTR_DATA_DIR`, `NTR_CONFIG`, `NTR_SHOTS_DIR`, `IE3_MODULE_DIR`, and
`NTR_RESTART_EXIT_CODE`. Process handoff/restart (`handoff::play_in`) preserves `--data-dir`, `--shots-dir`,
`--config`, `--module-dir`, and `--update`, quoting Windows arguments per `CommandLineToArgvW`. Unknown CLI flags or
missing option values exit cleanly with usage diagnostics.

| File / resource | Contents |
|---|---|
| `ie3*.ini` (`ie3ogre`, `ie3ogre-esit`, `ie3bomb`, `ie3bomb-esit`, `ie3spark`, `ie3spark-esit`) | `[video]`, `[audio]`, `[game]`, `[ui]`, `[keyboard]`, `[gamepad]` — atomic saves (`.tmp` + rename), comments/unknown keys and comma-separated multi-bindings preserved, control changes propagated across existing sibling IE3 INI files |
| `saves/<stem>/save/` | the game's save data (`ina3{O,B,S}_save.dat`, flushed on write, `ControlArchive`, and clean exit), copied into the launcher's safety copies; see [`EDITIONS-IE3.md`](../EDITIONS-IE3.md) |
| Built-in SIL OFL shared font (no `shared_font.bin` required) | clean-room in-memory 3DS BCFNT synthesizer (`shared_font.cpp`, SIL OFL); an optional player-provided `<data>/sysdata/shared_font.bin` overrides it if present |

## Settings contract (`ie3*.ini`)

Defaults match the project's rules across launcher and engines:

- **Display (`[video]`)**:
  - `fullscreen = true`, `vsync = auto` (`auto`, `on`, `off`), `fps_cap = 60` (`60` default, `unlimited` (smooth 3D past the display's rate, no vsync), or `30` for external frame
    generation tools; disables `interpolate_3d` when set to `30`).
  - `widescreen = auto` (`auto`, `16:10`, `16:9`, `21:9`, `off`). Auto thresholds match the DS engine: `< 1.50` `off`,
    `[1.50, 1.68)` `16:10` (margin `0`, native 5:3), `[1.68, 2.05)` `16:9` (margin `14`, 428 columns), `>= 2.05` `21:9`
    (margin `80`, 560 columns).
  - `layout = hybrid` (`hybrid`, `stacked`, `side-by-side`, `single`), plus `second_window = false` (independent
    bottom-screen window). **Hybrid** places the large primary screen beside the smaller secondary screen inside a
    `16:10` (`576 × 360`), `16:9` (`640 × 360`), or `21:9` (`840 × 360`) logical canvas with zero overlap, exact
    aspect-ratio preservation for both screens, and exact bottom-screen touch mapping
    (`runtime/src/frontend/screen_layout.h`). **Single** shows one large screen with an optional movable,
    scroll-resizable PiP inset (`pip`, `pip_spot`, `pip_x`, `pip_y`, `pip_size`).
  - `resolution_3d = 2` (`auto`, or fixed `1`–`4`). When set to `auto`, `pica::AutoResolution` starts at `×2` and
    dynamically adjusts `×1`–`×4` using DS-matching hysteresis (0.5 s windows, 5 s startup settle, exponential
    oscillation cooldown), displaying `Auto (×N)` in the pause menu while preserving `resolution_3d = auto` on disk
    (disabled under `YW2_FIXED_CLOCK=1`, headless mode, pause, or fast-forward).
  - `filter = nearest` (`nearest`, `lcd`; `linear` and `sharp` of older files read as `nearest`), `post_aa = off`
    (`off`, `smaa`; `fxaa` reads as `smaa`), `interpolate_3d = false`, `api = auto`
    (`auto`, `vulkan`, `d3d12`, `d3d11`, `metal`, `opengl`), `camera_zoom = 100` (with
    `zoom_starts_at`, which tells a 90 chosen by the player from the default of older files). `hud_size` and `upscaler` are gone.
- **Audio (`[audio]`)**: `volume = 35`, `mute = false`, `mute_unfocused = false`, `mono = false`, `latency = 1`
  (`0` = 50 ms, `1` = 67 ms, `2` = 100 ms). Driven by adaptive `AudioPacer` (`±0.5%` drift correction, 4–5 ms linear
  anti-click fades on pause/resume/fast-forward, mirrored underrun tail, RecompLauncher-safe telemetry logs).
- **Gameplay & UI (`[game]`, `[ui]`, `[keyboard]`, `[gamepad]`)**:
  - `language = auto` (`auto`, `en`, `fr`, `de`, `it`, `es`), `fast_forward_speed = 4` (`2..10`, `R2` / `Tab` hold and
    `F2` toggle, coupled to `kernel::set_speed`).
  - `[ui]`: `language = en` (`en`, `fr`, `it`, `ja`, `es`, `de`), `button_icons = auto`, `achievement_popups = true`.
  - Always-on Discord Rich Presence (no option to disable). Legacy third-party auto-updaters, GameBanana, relay, and
    online clients have been removed; debug hotkeys (`F5`–`F10`) are disabled in IE Recomp mode.

## Engine-side status

Implemented:
1. **CLI contract, dump inspection & configuration**: `ctrx inspect --json`, all 6 `ie3*.ini` stems (`ie3ogre`,
   `ie3ogre-esit`, `ie3bomb`, `ie3bomb-esit`, `ie3spark`, `ie3spark-esit`), atomic saves, multi-binding preservation,
   sibling control propagation, `handoff::play_in` with `CommandLineToArgvW` quoting, strict CLI parser validation,
   and `NTR_*` / `IE3_MODULE_DIR` overrides.
2. **In-memory SIL OFL shared font fallback**: zero `shared_font.bin` required to boot and play IE3 (`test_shared_font`).
3. **Adaptive `AudioPacer` & decoupled DSP**: latency-based buffering (50 / 67 / 100 ms), ±0.5% drift correction,
   4–5 ms anti-click fades, mirrored underrun tail, chunked mono/fade processing, and RecompLauncher-safe log hygiene
   (`test_audio_pacer`, `test_log_hygiene.py`).
4. **Display layouts, widescreen, Metal MSL & dynamic 3D resolution**: dedicated non-overlapping widescreen `hybrid`
   layout (`16:10`/`16:9`/`21:9`) with exact bottom-screen touch mapping (`test_screen_layout`), `stacked`/`side-by-side`/
   `single` + movable PiP, Second Window Mode (`second_window`), dynamic `resolution_3d = auto` (`test_res_auto`),
   3D benchmark (`--benchmark`), `fps_cap` 60/30, `filter = lcd`, Vulkan/D3D12 SPIR-V + native Metal MSL 2.3 shaders,
   and `video_api` selection.
5. **Pause menu & 6-language glossary alignment**: Dear ImGui IE Recomp menu in EN/FR/IT/JA/ES/DE aligned with
   `glossaire-i18n.md`, unified sorted `ui_lang_{fr,it,ja,es,de}.h` catalogues with 100% key and embedded font glyph
   coverage (`test_ui_lang`, `test_i18n_glossary.py`), per-option help lines, interactive 3DS controls diagram, yellow
   Small Screen tip, adaptive `button_icons`, and full keyboard/gamepad rebinding (triggers, sticks, secondary bindings `+`).
6. **Physical fast-forward (`×2`–`×10`) & async `F12` PNG screenshots**: `kernel::set_speed` scaling real kernel
   timers/clocks (bypassed in `YW2_FIXED_CLOCK=1`, reset on pause/exit), intermediate present skipping, click-free
   `AudioPacer` transitions, and non-blocking screenshot saving (`test_comfort`).
7. **Achievements & always-on Discord Rich Presence**: 8 local achievements in 6 languages with atomic JSON saves and
   optional `RL_SESSION` IPC (`test_achievements`), plus always-on local Discord IPC without fake `party`/`join` fields,
   UTF-8-safe clipping, 2 s I/O timeouts on Windows overlapped pipes and POSIX sockets (`EINTR`/`FD_CLOEXEC`),
   exponential retry backoff, and zero user display-name logging (`test_discord_rpc`).
8. **Core runtime, CRO & security hardening**: ABI v3 (`CLOCKWORK_MODULE_VERSION = 3`) with exclusive monitor and
   `FPSCR` rounding, hardened `ldr:ro` (`LoadCRO`/`UnloadCRO`/`LinkCRO`/`UnlinkCRO`, `.data` relocation bounds &
   mirroring, all-or-nothing `rebase`/`copy_in` rollback), shell-free `proc_exec`, coalescing 64 MiB linear allocator,
   thread/TLS reclamation, deferred GPU LCD texture retirement, and 22 standalone Release-active C++ CTests.
9. **3DS kit packaging**: `tools/kit.py` (with repeatable `--lib`, `--license`, and auto-discovered `lib/` notices),
   verified by `tools/check_package.py` and uploaded as CI artifacts in `build.yml`.

Still to write:
1. Game-memory area detection for Discord `set_place` and story-flag addresses for achievements.
2. Release workflow publishing the kit, after the owner's go-ahead.

## Android internal cartridge descriptor

The Android-only native host accepts `--play --module-dir <dir> --data-dir
<dir> --cartridge-fd <number>`, with no positional dump pathname. This must ship
with the matching Android `GameActivity`; it is not a desktop/user-facing CLI
option. The Activity hashes the complete SAF document on its existing open
read descriptor and retains that original throughout play. It offers a
separate duplicate PFD to the SDL entry, and transfers ownership only when
`takeVerifiedCartridgeFd(expectedNumber)` is called from that actual native
entry via SDL's JNI Activity access. If the entry never starts, or receives
invalid arguments, Java still owns the pending PFD and closes the object on
Activity destruction. Java never closes a detached FD by its bare number.

The native entry owns the returned descriptor, retains a duplicate for the
cartridge source, and closes the transferred descriptor (also on registration
failure). The route, header/icon inspection and game RomFS reader use the same
retained open document through bounded `pread` streams with independent logical
positions. No `/proc/self/fd` or provider pathname is reopened; no ROM is
copied. A pipe, invalid FD, unseekable document or unknown/unacceptable size
is refused. Desktop paths, including update and mod files, still use the normal
file reader. Android's restart action exits the isolated game process rather
than attempting to execute a PC binary with a transient source marker.

`test_cartridge_fd` uses only a synthetic NCCH, including cases with a removed
pathname, no pathname read permission, closed original descriptor, independent
seeks, truncation and a pipe. The Android compilation and Java ownership tests
are not a physical handset launch: confirm SDL's Activity JNI is available
before host startup, and test the original SAF providers and a game restart on
a real handset. Keep the selected document unchanged during verification/play.

## Android: local preparation (development)

The 3DS module uses the same Android app and ABI v3 as the PC-to-phone path.
The phone compiler is a separate, game-free Rust library (`libie3_prepare.so`)
that calls the existing DS kit's `ie_cc_compile` and `ie_cc_link` C API. The
app passes a seekable SAF file descriptor, a private work directory and the
verified kit fingerprint. It does not execute a downloaded tool or copy the
whole cartridge. Both program ID and product code must match one of the six
European editions, and the original image's SHA-256 is kept in `module.json`.
The game still reads the original cartridge when played.

The pipeline extracts only code, uses the same function discovery and C emitter
as the desktop, then compiles AArch64 units in the isolated compiler process
(one or two workers). C chunks are streamed and split at whole-function
boundaries to limit memory. Cancellation preserves complete objects; a cache
contains a fingerprint of every generated source, the cartridge and the kit.
Linking checks the module's ARM64 ELF, 16 KiB-compatible segments and exported
`clockwork_module` function. Only its library, manifest and optional achievement
rules are staged for the app's `ModuleStore`; no ROM, RomFS or extracted asset is
part of the module. The work files are removed after the module becomes ready.

To assemble a development extension, use the already installed Android NDK r29
and Rust `aarch64-linux-android` target (no SDK is redistributed):

```sh
export CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android24-clang"
export CARGO_TARGET_AARCH64_LINUX_ANDROID_RUSTFLAGS='-C link-arg=-Wl,-z,max-page-size=16384'
cargo build --locked --release --package ie3-phone --target aarch64-linux-android
python3 tools/phone_kit.py pack --ndk "$NDK" --out build/phone-3ds/pack
python3 tools/phone_kit.py extend --pack build/phone-3ds/pack \
    --preparer target/aarch64-linux-android/release/libie3_prepare.so \
    --ds-kit "$DS_KIT" --ds-sha256 "$DS_KIT_SHA256" --out build/phone-3ds/preparation.iekit
```

The resulting private test kit is still one pinned archive, which the app must
be built for. Its 3DS extension holds only project code, minimal C declarations
and symbol-only stubs for Android system libraries (no NDK runtime or game
content). The existing DS packs and compiler are retained. The kit builder
checks the exact pack inventory, source hashes, ELF alignment, size and hashes.

For an explicitly audited build, collect locally supplied compiler, crate and
runtime notices with `tools/phone_notices.py --help` (exact DS commit, LLVM
source, NDK, Rust toolchain, and Android-target Cargo metadata). Pass the
resulting directory as `--notices <directory>` to `phone_kit.py extend`.
The optional `licenses/INDEX.json` identifies each verbatim bounded UTF-8 notice
text by size, SHA-256, component, version, license and relative source, with
separate audit gaps and notes. No external fetch or game data is involved.
The builder rejects unindexed, mismatched, unsafe or non-text files. This is a
distribution inventory, not a license compliance finding; resolve named gaps
and review the exact final APK/kit inputs before any public release.
A physical Android handset is still required to validate local compilation,
loading, thermal behavior, controls and play; a build or synthetic test does not
establish these results.

### Validation on a real phone

Do not label the on-device workflow ready from a successful cross-build alone.
Check the following on an ARM64 Android handset using only the player's own
decrypted cartridge. The host synthetic test exercises the same C ABI and
LLVM compiler's arguments; it does not boot a game.

- **SAF source:** choose the cartridge in Downloads, reopen it after returning
  to the launcher, and try a cloud-backed document. A provider with no random
  access or memory mapping must be rejected with the local-file instruction;
  the app must not silently copy a multi-GB image. Keep the source unchanged
  until preparation and play are finished. An interrupted or disappearing
  provider can end the isolated compiler process, not the launcher.
- **Resume:** stop during extraction, generated C output, compilation and link;
  then reopen the same cartridge. Committed generated sources and objects
  can be reused. A `.o.part` file never counts as a completed object; each
  complete object is synced before atomic rename. Changed cartridge/kit hashes
  invalidate intermediate work. A ready manifest for a different engine
  version must not be reported as a successful preparation.
- **Storage and ABI:** reserve 512 MiB of free internal work space, above the
  installed kit and original cartridge. The compiler also checks room before
  each unit and before link; the available amount may change during a long
  run. Test both a 4 KiB and a 16 KiB page-size phone, and verify that the native
  module loads (the ELF check does not exercise Android's dynamic loader).
- **Memory and heat:** use one worker on lower-memory/busy/warm phones; only
  phones with adequate total and available RAM should start two. Compare the
  actual duration, temperature and battery on several devices; the compiler
  is CPU-intensive and phone throttling can change the time substantially.
  Stop/restart the preparation if Android ends its foreground service or the
  phone needs to cool down. Do not promise PC compilation times on Android.
- **Install and play:** verify the installed module and selected edition,
  launch with the same cartridge, visit both screens, make and reload a save,
  close/reopen the launcher, and install a matching update. Test the six
  supported editions separately (their header identifiers alone do not prove
  each one can be compiled and played). No generated module or screenshot
  containing extracted game files belongs in the code repository.

### Optional measured compilation-stage progress (3DS)

The phone preparer knows the exact generated C unit inventory, including the
two pack wrappers, and the total size of those source files before workers
start. The optional `ie3_prepare_local_measured` callback reports attempt 1,
completed/total units, cache hits accepted by the current checks, and
completed/total source-unit bytes. Failure or cancellation does not increment
the count. Source bytes denote complete C units, not compiler I/O, elapsed
time, ETA, or whole-game progress. Link and module publication remain
separate phases even when every unit is ready.

The original C request layout, `ie3_prepare_local` export and legacy progress
callback are unchanged. JNI can optionally call the same
`onCompileProgress(int attempt, int completed, int total, int reused,
long sourceBytesDone, long sourceBytesTotal, boolean cacheVerified)` method
as the DS preparer, returning false to stop. IE3 reports
`cacheVerified=false`: its current reuse policy checks the generated manifest
and ARM64 object header, not a fully authenticated digest of each cached
object. A label must not call those objects fully verified. An older
compiler kit supplies no measured denominator; the app must leave it unknown.

### Interrupted or rejected generated ready result (IE3)

An explicit local preparation first identifies the selected edition and hashes
its entire cartridge. The compiler checks the private generated
`work/module-<edition>` result before reusing it. A known missing/corrupt
manifest or module, an actual stored cartridge SHA mismatch, a library SHA
mismatch, or an invalid ELF must never permanently block the next preparation.
The invalid generated directory is retained under
`work/rejected-ready/<edition>/<unique>`, by a same-filesystem no-replace rename.
It is not a ready-module inventory entry. No installed module, save, cartridge,
settings or other edition's ready directory is moved, copied or deleted.
An exact usable ready result is still reused. I/O errors, unsafe symlinks,
changed entries or an ambiguous verified-kit descriptor mismatch stop safely;
no quarantine is attempted for them. An unsupported no-replace rename also
stops safely, without falling back to an overwriting rename. The archive is
not automatically purged; free space can still be required before recompiling.
An interruption after the rename leaves the original generated result retained
and a subsequent explicit preparation can proceed. Synthetic tests exercise
no overwrite, process-interruption boundaries, concurrent recovery and unsafe
paths; the Android kernel/filesystem rename behavior requires device testing.
