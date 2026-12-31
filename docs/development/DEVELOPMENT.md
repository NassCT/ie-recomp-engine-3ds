# Development

The 3DS engine of IE Recomp: Inazuma Eleven 3 (Europe) by static recompilation, built on
[Clockwork](https://github.com/watchmakerers/clockwork). This page is for people working on the engine. Players
use the [IE Recomp launcher](https://github.com/NassCT/ie-recomp).

## Branches

- `dev` receives every change and the pull requests.
- `main` holds the published versions. It is moved forward from `dev` (fast-forward) at each release, only with
  the project owner's go-ahead.
- Never force-push. Commits follow Conventional Commits, in English, with a `Roadmap: X.Y` line (the roadmap lives
  in [NassCT/ie-recomp-projet](https://github.com/NassCT/ie-recomp-projet)).

## Repository layout

| Path | Contents |
|---|---|
| `tools/ctrx` | Rust: unpacks a decrypted dump (`.3ds`, `.cxi`, `.cia`): exheader, `code.bin`, RomFS; `--code-only` keeps just the code and the CRO/CRS/CRR modules |
| `tools/recomp` | Rust: the static recompiler (ARM/Thumb to C) for `code.bin` and each CRO module |
| `runtime/` | C++20: kernel, HLE services, PICA200, DSP, frontend (SDL3), launcher UI (Dear ImGui) |
| `runtime/module` | what a game's generated C is linked with to make its module |
| `config/ie3_eur` | the accepted dumps (`dumps.json`) and frame-hash checkpoints (`checkpoints.json`) |
| `tools/tests` | Python tests (no dump needed); the Rust unit tests are in the crates (`cargo test`) |
| `tools/check_package.py` | refuses game data in a package or in the repository (`--git`), and a Windows program that needs a library a PC may not have (`MSVCP140.dll`, `VCRUNTIME140.dll`: the C and C++ runtimes are inside our programs) |
| `tools/check_hashes.py` | checks a run's frame hashes against the checkpoints |
| `tools/check_audio.py` | checks a run's sound from its WAV dump: level, silence, spectrum, length, skips |
| `docs/clockwork` | the upstream project's design notes (Yo-kai Watch), kept for reference |
| `dump/`, `build/` | your dump and everything made from it: ignored by git, never committed |

This engine targets `ie3_eur` (Clockwork's legacy Yo-kai Watch targets, updater, GameBanana, relay and Youmakai
Network modules have been removed).

## Building

```sh
cargo build --release
target/release/ctrx --code-only dump/ie3.3ds build/extracted-ie3
target/release/recomp emit build/extracted-ie3 build/generated-ie3_eur
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release        # -DIE3_EUR_GENERATED_DIR=<dir> for another folder
cmake --build build --target ie3_eur
./build/ie3_eur --play dump/ie3.3ds
```

The generated C is about 200 MB (9,600 functions for `code.bin`, 14,000 for `ina_main3ogre`, 650 for `ina_menu`),
and a full build takes a few minutes. The runtime reads the RomFS straight from the dump and synthesizes a
clean-room SIL OFL 1.1 shared font fallback in memory (`runtime/src/hle/shared_font.cpp`). An optional
player-supplied `shared_font.bin` placed in `<data>/sysdata/shared_font.bin` still overrides the fallback if
present. See [`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md) for the structural comparison across all 6 European
cartridges.

## Architecture

### Recompiler (`tools/recomp`)

1. **Discovery** (`discover.rs`): it follows the code from the entry point, the CRS exports and each module's
   exports and relocations, and splits it into functions.
2. **Emission** (`emit.rs`): one C function per guest function. Guest calls become C calls, `bx lr` becomes a
   return, and indirect calls go through `recomp_call_indirect`, which looks the address up. Backward branches
   carry `RECOMP_PREEMPT(ctx)`, so a loop that waits for another thread gives way to a higher-priority one.
3. **CRO modules** (`cro.rs`): each module is compiled as if it were loaded at 0. Its addresses are file offsets
   and BSS goes after the file. The generated C writes them as `(recomp_cro_base_<module> + offset)`.
   - The relocations inside the module are applied at 0, so that pointers to code in its data lead to functions.
   - Import slots are "dynamic": they are never folded into direct calls, since the loader fills them at run time.
   - `cro_lookup.c` lists each module's functions for `cro::lookup`.
4. **Level-5 tasks** (`tasks.rs`): the game's task system switches stacks between tasks, which C calls cannot
   follow. Its functions are recognized by their instructions (RunAll, Yield, YieldSaving, Exit) and replaced
   with calls to `recomp_task`.

### Runtime (`runtime/src`)

- **Memory** (`memory.cpp`): the 4 GiB guest space is one host reservation, committed lazily; a guest address is
  an offset in it.
- **Kernel** (`kernel/`):
  - each guest thread has a host thread, with one running at a time in priority order; its recompiled code runs
    on a fiber of one pool reserved at a fixed address (`kernel/fiber.cpp`, x86-64, Win64 through
    `fiber_win64.asm` for MSVC, AArch64). An SVC switches back to the host thread's own stack (the "gate",
    `host_main` in `kernel.cpp`), which handles it there: the fibers hold nothing but guest frames;
  - mutexes, events, semaphores, timers and address arbiters;
  - `ControlMemory`, including MAP and UNMAP, which copy because guest memory has no aliases;
  - `preempt_pending` is set when a thread that outranks the running one becomes ready; `RECOMP_PREEMPT` reads it.
- **HLE services** (`hle/`): `srv`, `apt`, `fs`, `gsp`, `hid`, `cfg`, `ptm`, `dsp`, `ldr:ro` and others,
  answered natively.
- **CRO loading** (`hle/cro.cpp`, `hle/ldr_ro.cpp`), ported from Zakuro:
  1. LoadCRO rebases the module at the address the game maps it to, applies its relocations and links its
     imports and exports with the modules already loaded (by name, by index and anonymously);
  2. it binds `__aeabi_atexit` to the static module's `nnroAeabiAtexit_`;
  3. it hands the module's base to the recompiled code (`recomp_cro_base_<module>`);
  4. UnloadCRO undoes all of this.
- **Tasks** (`hle/task.cpp`): each Level-5 task runs on a fiber of the same pool, with the guest stack pointer
  and registers saved and restored as the game expects; the tasks live with their guest thread.
- **Quick saves and rewind** (`savestate.cpp`, the DS engine's behaviour): six slots in
  `<data>/savestates/<stem>-slot<N>.state` (with a `.png` picture and a `.txt` place), LZ-compressed.
  - A state is taken or loaded at the *safe point*: the running guest thread about to resume its guest code
    (kernel lock held), every other thread new, done with its last SVC, or blocked in a wait whose result the
    kernel writes when it ends (`complete_wait`). A thread inside a service, the GPU or the DSP mixer makes the
    request wait for the next safe point (`kernel::can_save`).
  - It holds guest memory, the fiber stacks, the tasks, every service (`Service::state`; per-session ones such as
    open files by `dynamic_kind`), the CRO modules, the PICA registers and shader, the DSP voices and the kernel
    (threads, objects by number, handles, memory map, named periodic timers, clock).
  - Loading retires every guest thread (its host thread throws `kernel::Retired` at its next wake-up and ends)
    and starts new host threads that resume the loaded fibers. Pointers into the executable, the game module,
    guest memory and the stack region are moved when those sit elsewhere in this run. A state carries a build
    fingerprint: another build refuses it.
  - Rewind keeps a state every 4 VBlanks (`savestate::REWIND_EVERY`) for 10 to 120 s: the newest guest memory page
    by page, and for the older states the changed pages as XOR runs (`savestate_codec.h`), within 256 MiB.
  - `state save N`, `state load N` and `rewind <n>g` drive them in a `YW2_CONTROL` session;
    `tools/ie3_play/state_check.py` checks that a loaded state goes on exactly as the saved one.
  - **Goal replays** (`frontend/goal_replay.{h,cpp}`): each rewind state is tagged with the game
    frame it was taken at (`rewind_tag_now`, the window's count without replayed frames), and the input of each game
    frame is logged (two minutes). `replay_request_begin` (at the safe point) copies the newest rewind state and walks
    the backward deltas down to the start, keeping each step forward (changed pages are XOR runs, the same both ways),
    keeps the state now whole and loads the first copy; the frontend gives the game the logged input and asks for the
    next copy each time its frame comes (every 4 frames), then `replay_request_end` loads the state from before.
    Rewind captures pause meanwhile; slow motion is `kernel::set_slow`. Photo mode does not use this: it
    plays the GPU work of its frame again (`video/gx_capture.{h,cpp}`, free camera and larger photos).
    Window-side test hooks: `NTR_PHOTO_FRAME` / `NTR_PHOTO_OUT` / `NTR_PHOTO_SIZE` / `NTR_PHOTO_LOOK` /
    `NTR_PHOTO_SHOT` / `NTR_PHOTO_VIEW` (`yaw,pitch,forward,zoom`), `NTR_REPLAY_GOAL`, `NTR_REPLAY_AT`, `NTR_REPLAY_AFTER_GOAL`, `NTR_REPLAY_HASHES` (game frame,
    `g` or `r`, hash of each top frame drawn by the CPU), `NTR_QUIT_AT`, `NTR_QUIT_AFTER_REPLAY`.
- **The game restarting itself** (APT `DoApplicationJump` to its own title, `hle/apt.cpp`): Inazuma Eleven 3 does it
  after a lost story match, to go back to its title screen. A console ends the process and starts the title again;
  here the process goes on (the launcher watches it):
  - at the very first safe point, before the game's first instruction and with every service registered, a
    *boot state* is kept in memory (about 10 MiB);
  - `PrepareToDoApplicationJump` (0x31) notes the target (flags 2: the game itself), `DoApplicationJump` (0x32) to
    the game itself sets `kernel::restart_on_exit`, and `GetProgramIdOnApplicationJump` (0x33) answers both titles;
  - the game then calls `svcExitProcess`: its thread is parked and the boot state is loaded at once, or at the next
    safe point of any thread, like a quick save. Memory, threads, services, CRO modules, GPU and sound go back to
    boot; files on disk (the player's game saves) stay as they are, as they are not part of a state. The console's
    clock goes on (`kernel::write_datetime`) and rewind starts over.
  - A jump to another title cannot be done: the game ends as before when it exits.
- **PICA200** (`video/`):
  - `pica.cpp` reads the command lists;
  - `shader.cpp` runs the vertex shaders;
  - drawing goes either to a software rasterizer (`raster.cpp`) or to SDL_GPU (`gpu/`, Vulkan or Direct3D 12).
- **DSP** (`audio/dsp_hle.cpp`, `hle/dsp.cpp`): the DSP firmware's interface, mixed on the CPU and played
  through SDL audio.
  - Inazuma Eleven 3 mixes its music, effects and voices on the CPU (Level-5's Procyon sound driver; the streams
    are `.SAD` files) into a ring of 1920 samples per channel. Voices 0 and 1 play it, looping, in PCM16. A few
    effects play straight from DSP-ADPCM buffers.
  - Each audio frame (160 samples) interrupts the game's sound thread, which answers by writing the next frame,
    with a new frame counter. When two frames go by without an answer, the game loses a lap of the ring and the
    music skips 1920 samples. So the frame clock (`Dsp::pump`) waits for the answer to the previous frame. It
    checks eight times a frame and catches up after a wait, so it keeps real time while the game keeps up. After
    100 ms with no answer (loading, or before the game uses the DSP) it goes on without one.
  - `RECOMP_TRACE=dsp` logs the voices' settings and, every 2000 frames, the time they took and the waits.
- **Frontend** (`frontend/`): the SDL3 window, input, launcher, settings and frame dumps.

## Testing

```sh
cargo test --workspace                                   # CRO parser and the other unit tests
python3 -m unittest discover -s tools/tests -t tools     # Python tests
python3 tools/check_package.py --git                     # no game data tracked
```

### Environment variables (headless runs)

| Variable | Effect |
|---|---|
| `YW2_HEADLESS=1` | no window, software renderer |
| `YW2_DUMP_FRAMES=dir:n` | writes `top_<i>.png` and `bottom_<i>.png` every n frames; `dir:n:from-to`: only of those frames |
| `YW2_FRAME_HASHES=file[:n]` | writes `<top\|bottom> <frame> <hash>` every n frames (default 300): a 64-bit FNV-1a of the screen |
| `YW2_PRESS=a@600,touch:160:118@900` | presses buttons or touches the bottom screen at given frames |
| `YW2_CONTROL=dir` | plays the commands appended to `dir/cmd`, one a line (see below); works with no window |
| `YW2_FIXED_CLOCK=1` | the game's own clock, for tests: a run gives the same frames whatever the machine's load (see below) |
| `YW2_DUMP_AUDIO=file.wav` | writes everything the DSP plays to a WAV file (stereo, 16-bit, 32728 Hz) |
| `XDG_DATA_HOME` | the data folder (`<dir>/yw2-recomp`: saves, `sysdata`) |

### Session logs, history and input recordings

As on the DS engine (its `runtime/src/diag.cpp`), each run of the game is a session named after its start time
(`YYYY-MM-DD_HH-MM-SS`, local time), with its files under `logs/` in the data folder (the launcher's data folder,
shared with the DS games); the 20 newest sessions are kept (`runtime/src/frontend/session.h`):

| File | Contents |
|---|---|
| `logs/sessions/<session>.log` | every line the engine logged, prefixed with the game frame and the time (`    123 14:03:22\| ...`); lines logged before the game starts are written first |
| `logs/history.txt` | never pruned: `[session] start` and `end` lines of the player's sessions (not of headless or scripted runs) |
| `logs/replays/<session>.txt` | the player's input, one range per change, keyed on the HID update (60 a second): `<from>-<to>:A+UP+CIRCLE@x,y+TOUCH@x,y` |
| `logs/replays/<session>.sav` | the save the session began with (`ina3*_save.dat`) |
| `logs/replays/<session>.head-ie4` and `<session>.game-ie4` | both files of a GO save (restore as `head.ie4` and `game.ie4`) |

What the log holds besides the engine's own lines: `[session]` lines (start with version, game, mods and save;
the game's saves, savestates, pause menu, rewind, `screen: <place>`; the end line with the duration, frames, reason,
game saves, seconds with FPS drops, hangs and last place), `[perf]` (each second with frames over their time),
`[audio]` (each second the sound ran out; the totals at the end) and `[watchdog]` (no frame for 5 s, with the guest
threads as `[dump]` lines, then "frames are coming again"). Normal lines never use the words RecompLauncher's
troubleshooting page takes for a failure (`tools/tests/test_log_hygiene.py`), and the log names no account or
player.

`NTR_PACING_LOG=1` (the launcher's standard diagnostic switch) or `YW2_AUDIO_LOG=1` enables the optional audio
summaries every five seconds of reporting. The older `[pacing] audio:` totals are cumulative, with the queue minimum
from that period. The extra `[pacing] audio detail:` line reports the actual wall-clock window, count of source queue
observations and min/mean/max depth in milliseconds, normal producer submission gaps and absolute deviation from the
preceding chunk's nominal duration (mean/max), plus underrun, shortfall, refill and drop increments. A pause,
rewind, fast-forward, invalid queue reading or device change breaks the interval; unknown observations are `n/a`.
`shortfall_ms` is the duration of source samples requested beyond the queued amount during genuine underruns, not
recorded audible silence or physical output latency. The audio control algorithm and defaults do not change.

A crash (a signal on Linux, an unhandled exception on Windows, `runtime/src/main.cpp`) writes its report to stderr
and to the session log: the fault (guest address, or host exception), `host pc` (module+offset, with the nearest
symbol or export, or the recompiled guest function), the guest thread, then `host frame N` lines from the faulting
frame (`addr2line -f -C -e <module> <offset>` on Linux; the `.pdb` on Windows), and last the line
`[session] end … reason: crashed`. The start line's version comes from `version.txt` beside the executable or one
folder up (the kit's `bin/`), else from the `VERSION` the executable was built from (the launcher runs a copy of
`clockwork` from its `game/` folder).

| Variable | Effect |
|---|---|
| `NTR_LOG_FILE=path` | the session log goes there instead (empty: no log file) |
| `NTR_LOG_MAX_BYTES=n` | the log's size ceiling (16 MiB by default) |
| `NTR_RECORD=1` | also records the input of a headless or scripted run |
| `NTR_REPLAY=file` | plays a recording back in place of the player's input |

To replay a session: copy `<session>.sav` as the save of a spare data folder
(`saves/<stem>/save/ina3O_save.dat` for *Team Ogre Attacks!*). For GO, copy both `<session>.head-ie4`
and `<session>.game-ie4` to `saves/<stem>/save/head.ie4` and `game.ie4` respectively. Then run
`NTR_REPLAY=logs/replays/<session>.txt clockwork --play --data-dir <spare folder> <dump>`. With `YW2_FIXED_CLOCK=1`
for both the recorded run and the replay, the replay is exact: checked on 2026-12-20 with a headless run recorded
from the title screen to the field (boot, then walking), its replay gave the same top and bottom screen hashes at the
same frame. A player's session runs on the real clock, so its replay follows the same input on the same HID updates,
but the game's timing can differ: it shows what was pressed, not always the same frames. A savestate load or a rewind
ends the recording (what follows cannot be replayed from the start).

### Frame-hash checkpoints

The game's threads run against the clock, so the frame at which a screen appears changes a little from one run to
the next. A checkpoint is therefore a pair of hashes of a still screen that must appear **by** a given frame.

```sh
YW2_HEADLESS=1 YW2_FRAME_HASHES=build/hashes.txt timeout 100 ./build/ie3_eur --play dump/ie3.3ds
python3 tools/check_hashes.py config/ie3_eur/checkpoints.json build/hashes.txt
```

Use a fresh data folder for these runs, never a real save. Checkpoints hold only hashes, never pictures of the game.

### Fixed clock

By default the system clock is real time. On a slow or busy machine the game falls behind it, and its flow changes:
the opening movie (decoded by the game's own code) plays in full, is cut short or is skipped. With
`YW2_FIXED_CLOCK=1` the clock is the game's:
- it moves on by 1 µs at each SVC and by 40 CPU ticks at each loop turn of the game's code (every backward branch
  calls `recomp_preempt`);
- the timers (VBlank, HID, DSP frames, the game's waits) fire where the running thread is: at its SVCs and loop
  turns;
- when every thread waits, the clock jumps to the next timer;
- rendering takes no time on it, and the GPU keeps the CPU (as with `YW2_GPU_HOLD_CPU`), so the threads run in the
  same order every time.

Three runs at once on a busy machine gave the same frame hashes, bit for bit, and the full opening (title screen at
frame 6848). The game never falls behind, so a run takes as long as the machine needs: about 2 minutes headless on a
busy machine for the 1 min 54 s of game time to the title screen. The sound written by `YW2_DUMP_AUDIO` follows the same
clock.

### Scripted play

`YW2_CONTROL` plays commands one after the other; `tools/ie3_play.py` runs a script of them with a new data
folder and checks where the game got to.

```sh
python3 tools/ie3_play.py config/ie3_eur/scripts/name_entry.txt --dump dump/ie3.3ds --out build/play
```

| Command | Effect |
|---|---|
| `hold a+up 30` | holds buttons (`a b x y l r start select up down left right`, `cup cdown cleft cright` for the circle pad) |
| `tap 160 120 3g` | touches the bottom screen at (x, y) |
| `wait 60` | waits |
| `until bottom <hash> 900` | waits until the screen's hash (as in `YW2_FRAME_HASHES`) is this one; a time-out fails the script |
| `until? …`, then `? <command>` | the same wait without failing: the `?` lines run only if it timed out |
| `mark <name>` | writes both screens' hashes to `dir/marks` |
| `shot <name>` | saves `dir/<name>.png` (both screens with no window) |
| `log <text>` | writes a line to the log |
| `poke 8B40F66 2` | writes a byte of the game's memory (hex address, hex byte); a speedrun is assisted from then on |
| `wshot <name>` | with a window: saves the window as shown, the speedrun timer and notices included |
| `menu <page> <name>` | with a window: opens the pause menu on a page (`NTR_UI_PAGE`'s names: `general`, `speedrun`, `match`…), saves it as `<name>.png`, closes it |

- A number of frames counts VBlanks (60 a second). With `g` after it (`3g`), it counts the frames the game drew.
  On a slow machine the game draws fewer frames than VBlanks (about 15 a second headless on a busy machine), and its
  menus count their own frames.
- `ie3_play.py` adds `expect <mark> <top|bottom> <hash>`, `type <x0> <y0> <dx> <dy> <letters>` (keys of the name
  keyboard) and `tap-until <x> <y> <screen> <hash> <tries>` (taps again while the screen does not change).
- Scripts hold coordinates and hashes, never pictures. The screenshots stay in `--out`.

### Touch

The game's menus take a touch only once they have read it in two of their frames. The HID service therefore holds
a touch for at least three frames the game draws (buffer swaps), and a lift for at least two, or 0.4 s at most
(`TouchLatch` in `hle/hid.cpp`). Without it, a quick click on a slow machine (the game at 15 frames a second) fell
between two frames, and a scripted tap of two frames was lost one time in three. With it, 62 taps of a single
VBlank all typed their letter.

### Sound

The test machines have no sound card: the run writes its sound to a WAV file, and `tools/check_audio.py` checks it.

```sh
YW2_HEADLESS=1 YW2_DUMP_AUDIO=build/run.wav YW2_FRAME_HASHES=build/hashes.txt timeout 120 ./build/ie3_eur --play dump/ie3.3ds
python3 tools/check_audio.py build/run.wav --hashes build/hashes.txt
```

- It prints the level every 5 seconds, the share of silence and the spectrum (energy per band, centroid).
- It fails when the sound is silent, too quiet, clipped, a bare tone, or much shorter or longer than the run's
  frames.
- `--reference piece.wav --at <seconds>` (with numpy) lines the run up with a recording of the same piece, in
  windows of 2 seconds, and reports each skip or repeat. Make the reference from your own dump (the title music
  is `en/inazuma3_ogre/data_iz/sound/TITLE.SAD`, Procyon ADPCM) and keep it in `build/`.

What the checks found on *Team Ogre Attacks!* (December 2026, headless, on a busy machine):
- the Level-5 jingle, the opening song and the title music follow the game's files (correlation 0.98 to 0.99 in
  each 2-second window);
- before the frame clock waited for the game, the music skipped 1920 samples every few seconds; with it, 42
  seconds of title music play without a skip;
- with a loaded machine the game's flow changes: the opening may play in full, be cut short, or be skipped
  straight to the title screen. The frame-hash checkpoints still pass. The cause: the game decodes the movie
  itself and gives up on it when it falls behind real time, as a slow console would. `YW2_FIXED_CLOCK` makes
  test runs independent of it.

## Launcher

[`LAUNCHER.md`](LAUNCHER.md) is the plan for preparing and starting the game from the IE Recomp launcher.

## CI

- `build.yml` builds the tools (with clippy), the runtime (`clockwork`), the standalone C++ tests, and the 3DS kit on Linux (building SDL3 from a SHA-256 verified official release tarball, cached) and Windows. macOS runs only when the repository variable `MACOS_KIT` is `true`.
- `tests.yml` runs `cargo test --workspace`, standalone C++ unit tests (`CLOCKWORK_TESTS_ONLY=ON`), Python tests (including `test_ci_and_docs.py`, `test_i18n_glossary.py`, `test_log_hygiene.py`, and `test_shaders_msl.py`), and `check_package.py --git` on Linux and Windows.
- `release.yml` publishes the 3DS kit (see [Release](#release)).
- No workflow reads game data.

## Release

The 3DS kit is published in the releases of the public launcher repository, `NassCT/ie-recomp`, under its own tag
series `game3ds-vX.Y.Z` (the DS kits use `game-vX.Y.Z`, the launcher `launcher-vX.Y.Z`). The launcher downloads it from
there, checks it against `sha256sums.txt`, and installs it into `<local>/kit-3ds/`.

1. Write the notes of the new version in `release-notes/<lang>.md`, in the six languages (`en`, `fr`, `it`, `ja`,
   `es`, `de`), with the same entries; `python3 tools/release_notes.py --check` must answer `OK`.
2. Set `VERSION` and move the CHANGELOG's « Non publié » section under the version.
3. Optional dry run: start *Release* by hand (workflow_dispatch). It builds the kits and uploads them, with
   `sha256sums.txt` and the notes, as the `ie-recomp-kits-3ds` artifact; nothing is published.
4. Push the tag `vX.Y.Z` (equal to `VERSION`). `release.yml` runs `build.yml` (tools, runtime, tests, `tools/kit.py`,
   `tools/check_package.py`; Linux and Windows, macOS only with the repository variable `MACOS_KIT`), names the kits
   `ie-recomp-kit-3ds-<version>-<system>-<arch>.zip` (`windows-x86_64`, `linux-x86_64`, `macos-arm64`), writes
   `sha256sums.txt`, and creates the release `game3ds-vX.Y.Z` with `--latest=false` (the launcher stays "latest").
   A version already public is left as it is.

Publishing needs the repository secret `IE_RECOMP_PUBLISH_TOKEN` (the same name as in the DS engine: a token with
"Contents: write" on `NassCT/ie-recomp` only). A release is published only with the owner's go-ahead.
