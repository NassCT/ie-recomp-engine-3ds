# Modding & HD Texture Packs (Inazuma Eleven 3 — 3DS Engine)

How to create, test, and install HD texture packs and RomFS/archive mods for **Inazuma Eleven 3** in IE Recomp 3DS. Mods are applied non-destructively in memory at startup — your cartridge dump is never modified.

Reference implementation: `runtime/src/mods.h`, `runtime/src/mods.cpp`, and `runtime/src/video/gpu/gpu.cpp` (covered by `runtime/tests/test_mods.cpp`).

## Dumping textures (`YW2_DUMP_HD=1`)

To identify the hashes of the textures you want to redraw or upscale, launch the game with the **GPU renderer** enabled (`[video] api = auto`, `vulkan`, or `metal`) and `YW2_DUMP_HD=1` in the environment:

```sh
YW2_DUMP_HD=1 ./build/ie3_eur --play dump/ie3.3ds
```

When running through the `clockwork` kit binary, pass the same environment variable alongside `--data-dir`, `--config`, and `--module-dir`:

```sh
YW2_DUMP_HD=1 ./clockwork --play --data-dir <data> --config <data>/ie3ogre.ini --module-dir <modules> dump/ie3.3ds
```

Every unique PICA200 texture drawn by the game is hashed from its raw guest memory bytes (`hash_bytes()`, 64-bit address-independent hash) and written once, upright, as an RGBA PNG under:

```text
<data>/dump/textures/ie3/<16hex>_<width>x<height>_f<format>.png
```

- **Replacement naming:** place your replacement PNG inside an enabled mod's `hd/textures/` or `textures/` folder (subfolders are scanned recursively). Keep the 16-character hexadecimal hash prefix in the filename — both `<16hex>.png` and `<16hex>_<w>x<h>_f<format>.png` are matched (any `.png` whose filename is at least 20 characters long and begins with 16 valid hex digits).
- **Arbitrary resolution:** UV coordinates are relative, so replacement textures can be drawn at any size (`×2`, `×4`, etc.) matching the original aspect ratio.
- **Note on debug shortcuts:** in IE Recomp launcher mode, Clockwork debug keys (`F5`–`F10`) are disabled; always use `YW2_DUMP_HD=1` to dump HD textures. (`YW2_DUMP_TEXTURES=<dir>` is a separate software-rasterizer debugging hook that writes raw `.ppm`/`.pgm` pairs and is not used for HD packs.)

## Mod folder layouts

The engine recognizes both the **IE Recomp launcher layout** and the **legacy per-game folder layout**:

```text
<data>/
  mods/
    my-hd-pack/                          # IE Recomp launcher layout (recommended)
      mod.ini
      hd/
        textures/
          0123456789abcdef.png           # HD replacement textures (scanned recursively)
          ui/
            fedcba9876543210_64x64_f12.png
      textures/                          # Alternate texture folder (also supported)
      romfs/                             # Optional: whole RomFS file replacements
      include/                           # Optional: files patched inside Level-5 .fa archives (ARC0, B123)
      loose/                             # Optional: archive files matched by unique trailing path
      music/                             # Optional: <stream>.wav in place of the game's SAD streams
    ie3/
      legacy-pack/                       # Legacy standalone layout (scanned when no enabled filter is set)
        textures/
          0123456789abcdef.png
        disabled                         # Presence of this file disables the mod in legacy scan mode
    00040000000f7f00/                    # Optional per-Title-ID RomFS override (applied last)
      romfs/
```

### What a mod can replace

| Folder | Scope |
|---|---|
| `hd/textures/` | HD replacement PNGs in the IE Recomp launcher standard layout (recursive). |
| `textures/` | HD replacement PNGs in the classic 3DS layout (recursive). If a single mod contains both `textures/` and `hd/textures/`, `hd/textures/` is scanned second and wins on duplicate hashes. |
| `romfs/` | Full RomFS files (LayeredFS style). Any file inside `romfs/` whose relative path is not a top-level RomFS entry is also checked against Level-5 `.fa` archive paths. |
| `include/` | Files inside the game's Level-5 `.fa` archives (`ARC0`, and `B123` like IE3's `archive_op.fa`), addressed by their exact archive-relative path (case-sensitive), e.g. `include/en/inazuma3_ogre/data_iz/logic/unitbase.dat`. |
| `loose/` | Files inside `.fa` archives matched by unique trailing path (ambiguous or absent paths are skipped and logged). |
| `music/` | `<stream>.wav`: a WAV played in place of the game's SAD stream of that name (see **Music** below). |

> [!NOTE]
> Executable code files (`code.bin`, `code.ips`, `exefs`) cannot be patched by mods because ARM code is statically recompiled ahead of time. Any such file placed under `<data>/mods/<program_id>/` is ignored and logged.

## Level-5 archives (`ARC0`, `B123`)

IE3's RomFS holds one archive, `archive_op.fa` (about 1 GB, 19,504 files), in Level-5's `B123` format. The
game's tables live there, per language and per game tree: `<lang>/<tree>/data_iz/logic/<table>`, with
`<lang>` = `en`, `fr`, `de` (`es`, `it` on the `…Z` cartridges) and `<tree>` = `inazuma3_ogre` (Team Ogre
Attacks!) or `inazuma3` (Bomb Blast, Lightning Bolt). Players are `unitbase.dat` (104-byte records, the full
name in the first 28 bytes), with `unitno.dat`, `command.dat`/`command.STR` (special techniques), `item.dat`,
`lvup_exp.dat` (experience curves). A mod replaces one of them with `include/<that path>`; a `romfs/` file
whose path is not a RomFS file is looked up the same way.

Both formats share a 0x48-byte header (little-endian):

| Offset | `ARC0` and `B123` |
|---|---|
| 0x00 | magic `ARC0` or `B123` |
| 0x04 | directory table offset |
| 0x08 | directory name hash table offset (CRC-32 of each directory name, sorted) |
| 0x0C | file table offset |
| 0x10 | name table offset |
| 0x14 | data offset |
| 0x18 | directory count (u16); `B123` 0x1A: entries of the hash table (u16, 627 for 628 directories on IE3) |
| 0x1C | file count (u32) |
| 0x20 | `B123`: data offset − 0x48; 0x28–0x47: other values, left untouched |

- **`ARC0`**: each table is stored compressed (Level-5 header `size << 3 | method`). A directory is 20 bytes:
  name hash, first child, child count, first file (u16), file count (u16), where its files' names start,
  where its own name is.
- **`B123`**: the tables are stored as they are. A directory is 24 bytes: name hash (CRC-32 of its name)
  at 0x00, file count (u16) at 0x04, child count (u16) at 0x06, where its files' names start at 0x08, first
  file at 0x0C, first child at 0x10, where its own name is at 0x14 (`""` for the root, else ending with `/`).
- **Both**: a file is 16 bytes: CRC-32 of its name, its name (relative to its directory's names), its data
  offset (relative to the data start), its size. Its path is the directory name followed by the file name.
  In `archive_op.fa`, files are either `SSZL`-compressed (LZSS, ring of 4,096 bytes from 0xFEE) or stored raw
  (the `logic/` tables are raw).

**How a modded archive is served** (`runtime/src/level5.cpp`, nothing is written to disk): the RomFS overlay
serves the archive as pieces. `ARC0` (`arc0_patch`): the file table is rewritten uncompressed (method 0),
so the name table and the data move down; the new files go after the original data. `B123` (`b123_patch`):
nothing moves; only the replaced files' entries (offset, size) in the file table change, and the new files
go after the original archive, 16-byte aligned. Hashes and names stay as they are, since paths do not change.

**Compression**: a replacement can be stored raw, even where the original file is `SSZL`: the game tells
them apart by the `SSZL` magic. Checked in game (2026-12-20): `a_menu/status_t.arc` (an `SSZL` file) swapped
for its decompressed bytes shows the Friends screen as before, while 1,000 zero bytes in its place crash the
game when that screen opens.

## Game data: players, techniques, teams (`tools/ie3_data.py`)

`tools/ie3_data.py` exports the players (names, position, element, FP, TP, the seven stats, the four
special techniques and their learning levels), the special techniques (kind, TP, power, element) and
the teams of the player's own cartridge to JSON, and writes a JSON of changes back as a mod of
`include/<lang>/<tree>/data_iz/logic/` tables; `randomize --seed N` makes a seeded randomizer mod.
The formats, including the hidden `unitstat.dat`, are in [`IE3-DATA.md`](IE3-DATA.md). A renamed
technique or team is also drawn into the pictures the game shows in place of text (menus, « VS »
screen, scoreboard): `tools/ie3_images.py`, [`IE3-IMAGES.md`](IE3-IMAGES.md); it also exports a
picture as PNG and imports an edited one.

## `mod.ini` manifest

For the IE Recomp launcher to recognize, filter, and install a mod, include a `mod.ini` file at the root of the mod folder (or inside the single top-level folder of a `.zip` archive):

```ini
[mod]
name = IE3 HD Texture Pack
version = 1.0
author = Your Name
description = Redrawn menus, pitch lines, and emblems for Inazuma Eleven 3.
game = AXGP
```

### Accepted `game` codes for IE3 3DS

Use one or more comma- or space-separated 4-character cartridge codes from [`EDITIONS-IE3.md`](EDITIONS-IE3.md):

| Code | Cartridge |
|---|---|
| `AXGP` | *Inazuma Eleven 3: Team Ogre Attacks!* (`EUR · EN / FR / DE`) |
| `AXGZ` | *Inazuma Eleven 3: Team Ogre Attacks!* (`EUR · EN / ES / IT`) |
| `AXBP` | *Inazuma Eleven 3: Bomb Blast* (`EUR · EN / FR / DE`) |
| `AXBZ` | *Inazuma Eleven 3: Bomb Blast* (`EUR · EN / ES / IT`) |
| `AXSP` | *Inazuma Eleven 3: Lightning Bolt* (`EUR · EN / FR / DE`) |
| `AXSZ` | *Inazuma Eleven 3: Lightning Bolt* (`EUR · EN / ES / IT`) |

- Because all six European IE3 editions belong to the same `ie3_eur` engine group, declaring `game = AXGP` (or listing all six codes) makes the mod selectable for European IE3 3DS in the launcher while keeping it hidden from Nintendo DS games (*IE1* / *IE2*).
- **Always set `game = ...`** for 3DS mods: omitting `game` is reserved for legacy *Inazuma Eleven 2* DS mods.
- For translation packs, add `type = translation` and `language = <code>` (for example `fr`, `en`, `it`, `es`, `de`, `ja`) under `[mod]`.

## Music (`music/<stream>.wav`)

As on the DS games, a mod can play a WAV of its own in place of a music stream: `music/<stream>.wav`, where
`<stream>` is the name of one of the game's streams (upper or lower case). IE3 keeps the DS games' sound formats:
its music, jingles, voices and the videos' sound are **SAD** streams (`*.SAD`, Level-5's « sadl », stereo, 32728 Hz,
Procyon ADPCM) in `<lang>/<tree>/data_iz/sound/` (and `sound/logo_l5.SAD`, the Level-5 logo's sound). The names
are the IE2 ones: `TITLE`, the jingles `J…`, the map and match music `a3m…` (some in two parts, `a3m03a` then
`a3m03b`), the voices `V…`, the opening movie's sound `op00f`, the ending's `end00f`.

- The WAV may be PCM 8, 16, 24 or 32 bits or 32-bit float, mono or stereo, at any rate. When the game starts, it is
  resampled to 32728 Hz and encoded to a SAD once (a few seconds for a long track), for every copy of the stream
  (one per language folder), with the copy's channel count; the result is kept in `cache/music/` of the data
  folder and used again until the WAV changes.
- The game plays it itself, as its own stream: its fades, volumes, loops and the order of a track's parts stay the
  game's. A WAV shorter than the stream ends in silence where the original went on; a longer one is cut where the
  game stops the stream.
- The sound effects and the sequenced music (`.SWD`/`.SED`, `*.pkb`) cannot be replaced this way.
- The log says what happened: `mods: …/music/op00f.wav made into ….SAD (20.0 s of sound)`, then
  `mods: …/music/op00f.wav plays in place of …/op00f.SAD (3 streams)`, or `… isn't a stream of the game`.

Checked in the game (headless, with the sound written to a file): `music/LOGO_L5.wav` (a 2 s tone) plays at the
Level-5 logo and `music/op00f.wav` (20 s) during the opening movie, at the game's level, then the game goes on. As
for any mod, the music must be yours or under a licence that lets you share it.

## Mod options (`settings.json`)

As on the DS games, a mod can let the player choose between versions of what it changes. A `settings.json` beside
`mod.ini` lists the options; they show in the pause menu (Esc) › **Mods**: the list of the mods in use that have
options, then, with **Options**, the mod's own page, one row per option (B or « Back to mods » returns to the list).
The format is the DS engine's:

```json
{"settings": [{
  "id": "kits",
  "label": {"en": "Kits", "fr": "Maillots", "de": "Trikots"},
  "hint": "Which kits Raimon wears in matches",
  "default": "home",
  "options": [{"id": "home", "label": {"en": "Home", "fr": "Domicile"}},
              {"id": "away", "label": "Away"}]
}]}
```

- A label or hint is one text for every language, or an object with any of `en`, `fr`, `de`, `it`, `es`, `ja`
  (the interface language first, then English). A choice without a label shows its id.
- `default` is used until the player picks something; a missing or unknown one means the first choice.
- Option and choice ids are folder and INI names: no `/ \ = [ ] : * ? " < > |`, not `.` or `..`. A file with a
  mistake is ignored (logged as `mods: <mod>: settings.json: … (options ignored)`); the mod still applies.

The choice goes to the game's settings file (`ie3ogre.ini`), under `[mod_settings]`, by the mod's `name` in
`mod.ini` (its folder name without one), so it holds across the mod's updates:

```ini
[mod_settings]
IE3 HD Texture Pack / kits = away
```

**What a choice does on the 3DS engine:** it picks files. `options/<option id>/<choice id>/` inside the mod has the
mod's own layout (`include/`, `romfs/`, `loose/`, `textures/`, `hd/textures/`) and is applied right after the mod's
files, so where both change the same file the chosen option wins. A choice with no folder changes nothing (handy for
« Off »). Mods are applied when the game starts, so a new choice takes effect at the next start (the page says so;
« Restart » in the menu does it at once).

```text
my-kits/
  mod.ini
  settings.json
  hd/textures/...                       always used
  options/kits/home/hd/textures/...     used with « Kits: Home »
  options/kits/away/hd/textures/...     used with « Kits: Away »
```

## Launcher integration & load order

### Installing `.zip` mods in the launcher

On the IE Recomp launcher's **Mods** page, drop a mod folder or `.zip` archive onto the window (or use **Install a mod**):
- **3DS `.zip` auto-unpack:** because the 3DS engine reads unpacked mod folders, the launcher automatically extracts 3DS `.zip` packs into `<data>/mods/<id>/` (stripping a single wrapper directory around `mod.ini`, skipping symlinks, rejecting path traversal, and enforcing safety limits of `16,384` files, `1 GiB` uncompressed data, and `64 KiB` for `mod.ini`).
- **Conflict detection:** the launcher inspects `hd/textures/`, `textures/` (normalized to `hd/textures/` so cross-layout packs detect clashes), `romfs/`, and `include/`, showing which enabled mod wins when two packs touch the same asset.
- **Per-edition INI storage:** enabling or reordering mods writes `[mods] enabled = ...` into the active edition's INI file (`ie3ogre.ini`, `ie3ogre-esit.ini`, `ie3bomb.ini`, `ie3bomb-esit.ini`, `ie3spark.ini`, or `ie3spark-esit.ini`):

```ini
[mods]
enabled = base-hd-pack, custom-emblems
```

### Engine discovery precedence (`runtime/src/mods.cpp`)

At startup, the engine resolves the enabled mod list in the following priority order:

1. **`--mods <id1,id2,...>`** command-line flag (highest precedence; `--mods ""` disables all mods).
2. **`NTR_MODS`** environment variable (comma-separated list).
3. **`[mods] enabled = ...`** inside the active `ie3*.ini` file (an explicit empty `enabled =` disables all mods).
4. **Legacy folder scan** of `<data>/mods/ie3/` in alphabetical order (skipping subfolders containing a `disabled` file), used only when none of the above filters is defined.

When a filter list is active, each valid mod ID (no leading `.`, no path separators, no `..`) is looked up in `<data>/mods/ie3/<id>` first, then in `<data>/mods/<id>`, preserving the **exact listed order**. **Later mods win** when two mods replace the same texture hash or file. The tables of `…/data_iz/logic/` whose rows are known (`unitbase.dat`, `unitstat.dat`, `command.dat`, `command.STR`, `team.pkb`, `item.dat`, `shop.dat`, `games.dat`, `gamerule.dat`, `fmt.pkb`, `usearch.dat`) add up when their size is the game's: each mod brings the rows it changes, and the later one wins on the same row only.

## GPU renderer & texture filtering notes

- **Requires the `SDL_GPU` hardware renderer:** HD texture packs are loaded and sampled by the GPU renderer (`[video] api = auto`, `vulkan` on Windows/Linux, or `metal` on macOS Apple Silicon). The CPU/software PICA200 fallback (used by `api = opengl`, `api = d3d11`, or `--headless`) does not load HD texture packs.
- **Bounded LRU memory cache:** replacement PNGs are indexed recursively at startup and decoded lazily to RGBA8 inside a CPU-side LRU cache capped at **128 MiB** or **1,024 entries** (`HD_LOADED_MAX_BYTES` / `HD_LOADED_MAX_ENTRIES` in `runtime/src/video/gpu/gpu.cpp`), keeping memory usage bounded even for large multi-hundred-texture packs.
- **Linear filtering with crisp native textures (`smooth_textures = false`):** IE Recomp 3DS defaults to `[video] smooth_textures = false` so native 3DS 2D sprites and 3D textures remain crisp at ×2–×4 internal resolution. In the GPU renderer, HD replacement textures automatically retain linear filtering whenever the game requests linear sampling (`allow_linear = smooth_textures() || is_hd`), so high-resolution packs appear smooth without blurring untouched native art.
- **Diagnostics:** startup logs report `textures: <N> HD texture(s)` and `mods: <N> mod(s) on`. Enable **Diagnostic mode** (`Settings › Advanced`) to see detailed PNG decode diagnostics if a custom texture is skipped.
- **Distribution notice:** only share original artwork, redraws, or clean patches — never redistribute copyrighted textures or RomFS files extracted directly from a cartridge.
