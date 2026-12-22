# IE3 name pictures

Some screens of Inazuma Eleven 3 do not write a name with the font: they show a picture of it,
made when the game was built. Renaming a special technique (`command.STR`) or a team (`team.pkb`)
with [`tools/ie3_data.py`](IE3-DATA.md) changes the screens that write text, not these. Found on
2026-12-22 while checking the launcher's editor in the game; `tools/ie3_images.py` draws new names
into the pictures, and the launcher's editor does the same (`src-tauri/src/name_pictures.rs`, the
same drawing, byte for byte).

| Folder of `<lang>/<tree>/data_iz/a_data_replace/` | File (Team Ogre Attacks!) | Shows | Size, format |
|---|---|---|---|
| `command_technique/data/` | `ie03o_command_tec_bc<id>.arc` | a special technique in the menus (red letters, grey shadow, white outline; a blue « C » badge after combination techniques) | 128 × 16, RGBA5551 |
| `command_technique/data/` | `ie03o_command_tec_bg<id>.arc` | the same when it cannot be used (grey) | 128 × 16, LA4 |
| `vs_school_name/data/` | `ie03o_vs_school_name_<number>.arc` | a team on the « VS » screen | 128 × 32, RGBA5551 |
| `score_school/data/` | `ie03o_score_school_td<number>.arc` | a team on the scoreboard (and the « VS » screen of the bottom screen) | 128 × 16, RGBA5551 |
| `pk_school_name/data/` | `ie03o_pk_school_name_t<number>.arc` | a team on the penalty screen, short (« Royal » for Royal Academy) | 64 × 16, RGBA5551 |

`<id>` is the technique's record in `command.dat` and `<number>` the team's number (`team.pkb`
0x20, unique), three digits. A picture does not always show its record's name: number 1 shows
« Raimon » (record 0 is « Inazuma National »), number 15 « Inazuma National » (record 14,
« Raimon »: the team Mark plays the chapter 2 matches with), number 14 « Veterans » (« Raimon
Veterans »). The match screens show the pictures of the record that plays, so a renamed record gets
its own pictures redrawn with its new name. Each folder also has a `parts.arc` with a `ghost01` placeholder and the
screen's layout (` QNA`). The other trees (`inazuma3`) use the prefix `ie03_`.

## Formats

- **`ARCV`** (a Level-5 container, stored `SSZL`-compressed in `archive_op.fa`): magic, file count
  (u32), total size (u32), then a 12-byte entry per file (offset, size, a hash) from 0x0C; the
  files are aligned to 0x80 and padded with 0xAC.
- **`CTPK`** (Nintendo's texture pack): count (u16) at 0x06, texture section offset at 0x08, then a
  0x20-byte entry per texture from 0x20: name offset, size, data offset (from the texture section),
  format (u32), width, height (u16), mip levels (1 here).
- **Texels**: PICA200 8 × 8 tiles left to right and top to bottom, Morton order inside a tile,
  rows from the top. RGBA5551 is `r5 g5 b5 a1` (u16); LA4 one byte, luminance in the high nibble.
  The transparent texels keep a colour (magenta, grey); a redrawn picture keeps the original's.
- The fonts are `font/FONT8.bcfnt` and `font/FONT12.bcfnt` of the archive (`CFNT`, UTF-16 map, A4
  sheets in Morton tiles; each cell has a 1-pixel border). They hold ASCII, symbols and Japanese,
  no accented letters: the pictures' lettering is close to them, bolder and taller.

A replacement can be stored raw (not `SSZL`): the game tells them apart (docs/MODS.md).

## Drawing a new name

`tools/ie3_images.py` reads the picture, finds its colours by role (the outline is the colour that
touches the transparent pixels; with a shadow, the shadow is the colour whose pixels have letter
colour up and to the left; the badge is any other colour, with its outline) and where the text is,
then draws the new name the same way:

| Kind | Font | Bold | Capitals | Outline | Shadow | Place |
|---|---|---|---|---|---|---|
| technique (red and grey) | FONT8 | +1 to the right | 8 px | 2 px | 1 px down right | left edge of the old name |
| « VS » | FONT12 | — | 12 px | 2 px | — | centred on the old name |
| scoreboard | FONT8 | +1 | 8 px | 1 px | — | centred |
| penalty | FONT8 | +1 | 8 px | 1 px | — | centred, first words only if too long |

- Letters are 1 pixel apart, a space 2 more. The font's capitals (7 and 10 pixels) are drawn 8
  and 12 tall: their first rows twice, as the game's thick top bars are; small letters keep their
  shape.
- The vertical place comes from the old name drawn the same way: its top meets the picture's.
- A name wider than the game's widest of its kind (what the screens show: 79 pixels for the
  techniques, 96 « VS », 115 scoreboard, 48 penalty, measured on the cartridge) is narrowed
  (nearest column), as the game's own long names are (« International Allstars Redux »).
- Accented letters are the bare letter with a mark of 2 to 4 pixels above (a cedilla below).
- The badge moves with the end of the name.

```sh
python3 tools/ie3_images.py ls     <your dump.3ds> --kind vs_school_name
python3 tools/ie3_images.py export <your dump.3ds> out/ --kind command_technique     # PNG, local only
python3 tools/ie3_images.py import <your dump.3ds> edited.png <archive path> <data>/mods/my-mod
python3 tools/ie3_images.py names  <your dump.3ds> edits.json <data>/mods/my-mod      # as ie3_data.py apply
python3 tools/ie3_images.py draw   <your dump.3ds> vs_school_name 1 "Royal FC" preview.png
```

`import` takes a PNG of the same size (8-bit, any colour type) and writes it back in the picture's
own format: a picture redrawn by hand. The pictures come from the player's own cartridge: a mod
that holds them is for their computer, not for sharing.

## Checked in the game (2026-12-22)

Team Ogre Attacks! (English), with `ie3_data.py apply` of every technique's name in capitals
(« Fist of Justice » as « Nass Punch ») and every team's name with « FC » after it:

- Friends › Mark › Special Moves (chapter 1 save): the menu shows « Nass Punch » in the game's
  red lettering; with the tables only (`--no-pictures`), it shows « Fist of Justice ».
- The match against Big Waves (chapter 2 save, stadium hall): the « VS » screen and the
  scoreboard show « Raimon FC » and « Big Waves FC » (records 14 and its opponent renamed); with
  the tables only, the cartridge's pictures, « Inazuma National » and « Big Waves ».

Not seen yet: the grey (`bg`) technique pictures and the penalty screen in the game.
