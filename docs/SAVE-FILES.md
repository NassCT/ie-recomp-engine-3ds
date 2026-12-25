# Save files: `.iesave` and `.dat`

The game's progress is kept in a file of our own, `save/ina3O_save.iesave` (`ina3B`, `ina3S` for the other two games):
readable, checked, versioned. `ina3O_save.dat` next to it, the file a 3DS holds, is an **export** written at the same
time, byte for byte: the launcher, the save editors, other programs and older kits go on using it. It is the format of
the DS engine (`docs/modding/SAVE-FILES.md` there), with the fields of Inazuma Eleven 3.

Code: `runtime/src/game/save_file.cpp` (the format), `save_vault.cpp` (the files on the disk), `save_store.cpp` (between
them and the game's file service, `hle/fs.cpp`). What a save holds: `runtime/src/game/layout/ie3.tsv`, the table the
engine and the tools both read. How it was found: [`IE3-SAVE.md`](IE3-SAVE.md).

```sh
python3 tools/ie_save.py import ina3O_save.dat my.iesave
python3 tools/ie_save.py export my.iesave ina3O_save.dat   # the same bytes as the .dat it came from
python3 tools/ie_save.py check my.iesave
python3 tools/ie_save.py seal edited.iesave out.iesave     # after a change by hand
python3 tools/ie3_layout.py share                          # how much of a save is understood
```

A save holds its player's name: none goes into a repository.

## How a save travels

The game prepares its whole save (65,536 bytes) and hands it over in one write. The runtime takes it whole, writes both
files, and only then tells the game that it is saved; if the disk refuses, the game says so itself. A save written in
parts reaches the disk when the game closes the file. Nothing is ever written over the old save in place.

The game does not see our files (`.iesave`, `history/`) when it lists its folder. When it erases its save data, the last
save goes to the history and the history stays.

`clockwork --check-save <ina3?_save.dat>` does what the start of a game does to these files, without a game or a window:
a cut commit is finished, a damaged `.dat` taken back. It answers 0 when the save is whole after that, 1 when no good
copy was found, 3 when one was found and could not be written. The launcher's Repair uses it.

`NTR_SAVE_FORMAT=console` goes back to the `.dat` alone, written in place.

## The file

JSON in UTF-8. Numbers are whole numbers; `0x...` texts are hexadecimal.

| Key | What |
|---|---|
| `format` | `"ie-recomp-save"` |
| `version` | of the structure of the file: 1 |
| `layout` | `"ie3"`, or `"none"` (an empty save, another file): then everything is in `unread` |
| `saved_at`, `saved_by`, `engine` | when (UTC), by what (`game`, `import`, `repair`), engine version |
| `checksum` | CRC32 of the 65,536-byte image the file stands for |
| `wrong_checksums` | only for a save whose own checksums were already wrong: kept as they were |
| `state` | the fields, by name: `state.profile.prestige`, `state.story.step`, `state.players[]`... |
| `unread` | the bytes no field covers: `{"at", "in", "bytes"}` or `{"at", "in", "fill", "count"}` |

- A record that is all 0 is left out; the others carry their `slot`. Lists of flags hold the numbers of the bits set.
  `items` and `variables` hold only what is not 0.
- A text with anything but the game's one-byte letters (Japanese names) is `{"text", "bytes"}`, and the bytes count.
- A byte that is 0 and that no field covers is not written. The game's own checksums are not either: they are computed.

**Versions.** A field added to the table needs no new version: an older file has those bytes under `unread` and reads
the same. A field renamed or removed raises `kFormatVersion`. A file from a newer engine is never rewritten: the `.dat`
is used and the file is kept in the history.

## On the disk

Each file is written under a temporary name, handed to the disk (`fsync`) and renamed. A commit is four steps: a note
(`.iesave.part`: the checksum of the new save and the fingerprint of the `.dat` it replaces), our file, the `.dat`, the
note removed. Cut anywhere, the next start gets the old save or the new one, whole.

`save/history/ina3O_save.dat/` holds the last 3 complete saves (`NTR_SAVE_HISTORY`) and what was set aside (`replaced-`,
`removed-`, `damaged-` and a date; the last 20 of each kind are kept).

| When the game opens its save | What it gets |
|---|---|
| both say the same | our file |
| no `.iesave` (every older save) | the `.dat`; our file is made from it |
| the `.dat` is another save (editor, import, copy by the player) | the `.dat`; ours goes to the history |
| a commit was cut before the `.dat`, and the `.dat` is still the one it was replacing | our file; the `.dat` is written again |
| a commit was cut, and the `.dat` was changed since | the `.dat`; ours goes to the history |
| the `.dat` is held by another program for more than a second | our file; nothing is moved |
| the `.dat` is cut, full of zeros (a power cut) or its checksums are wrong, ours is right | our file; the bad `.dat` goes to the history |
| our file is cut, changed by hand or from a newer engine | the `.dat`; the file goes to the history |
| both are damaged | the newest good copy of the history |
| the `.dat` was removed (the launcher's Delete, a new game) | a new game; our file goes to the history |

## Tests

`test_save_file` (made-up and random images, cut and damaged files; give it local saves after the folder to read them
too), `test_kernel_fs` (the game's own requests on real files), `tools/tests/test_save_files.py` (the same format written
a second time in Python; `IE3_LOCAL_SAVES=<folder>` for local saves). All run on Linux and Windows in the CI, without
game data.
