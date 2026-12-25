# The game's texts and pictures drawn sharper

The game font is a setting of Pause › Display. The HD textures left the menu on 2026-12-24 (owner): off, code kept,
`NTR_REDRAWN=1` shows them.

| Setting | `[video]` | What |
|---|---|---|
| Game font | `text_font = ds`, `game_hd` (at the start), `sharp` | The letters of the game's texts: the console's pixels, the game's own letters as clean outlines, or the font of the menus |
| HD textures | none (`NTR_REDRAWN=1`) | Icons, frames, portraits, characters and scenery drawn up to eight times larger with smooth outlines. Off keeps their own pixels |

The keys and their values are those of the DS games. `NTR_TEXT_FONT=ds|game_hd|sharp` and `NTR_REDRAWN=1|0` win over them, to
compare. A file from before, with `interface = original` and no `text_font`, keeps the console's letters.

- Code: `runtime/src/video/redraw.{h,cpp}` (the drawing, no game data), used by `video/gpu/gpu.cpp` when it uploads a
  texture; `video/letters.{h,cpp}` (the texts) and `video/picture_words.{h,cpp}` (the names kept as pictures).
  Tests: `test_redraw`, `test_letters`.
- Switches: `pica::set_text_look` and `pica::set_redrawn_textures`, at any time (called by `set_pictures`, `frontend/sdl.cpp`).
- Nothing is stored or shipped: a picture is redrawn from the player's cartridge when the game uses it.

## The texts

The game writes a text as one small rectangle for each letter, cut out of a sheet of its font (`FONT8`, `FONT12`,
`BCFNT`). Before a batch goes to the graphics card, `write_letters` (`gpu.cpp`) replaces these rectangles:

- The file of the font is found around the sheet in memory; its `CMAP` tells which letter each cell is, its pixels how
  tall a capital is, where the foot of a line is and where the ink of each letter starts and ends.
- **`game_hd`**: the game's font was made from outlines close to those of **Inter** (free font, SIL OFL). When a font is read,
  `Tracer` finds for each letter where its outline, drawn on the cell's pixels, gives the cartridge's picture again: its place,
  its width, and for a sign its foot and its height too. A letter too far from its picture stays the game's (Ø and Đ, ‰, †).
  Each letter goes where the game's is. The game moves its pen by whole pixels, which leaves uneven holes in a word: a
  letter is moved by less than one pixel of the font to even them, from the ones before it only, so nothing moves while a text appears.
- **`sharp`**: the letters are put together into words by their place (the game draws those of a sheet together, not in the
  order of the text). Each word is written in Barlow Semi Condensed Medium (`frontend/ui/fonts_embedded.h`), with the font's own
  spacing, then squeezed or stretched (0.8 to 1.12) to end where the game's ends.
- Each letter is drawn from its curves at the size it has on the screen, on whole pixels, in an atlas of 1024 × 1024.
- Colours, order, clipping, speed and pages stay the game's: only the corners and the picture of a rectangle change. A
  letter our font lacks (Japanese, the drawings of buttons) or that leans stays the game's.

`FONT12T` is the same font with a black edge of one pixel, in 4 bits a colour: its light part is fitted the same way, and the edge
is drawn around ours.

Texts that are pictures are written again too, with either font other than the console's; the rest of these pictures keeps its pixels
unless HD textures are on. The names of the special techniques are pictures of 128 × 16 made when the game was built (`IE3-IMAGES.md`): the buttons
of a duel show them. `picture_words` reads one letter by letter, by the hash of each shape (`picture_letters.inc`), and
writes it again in Barlow Semi Condensed Bold, the nearest to these letters, with its colours, its shadow and its outline; a badge after it stays. On Team
Ogre Attacks! (English, French, German) 2363 of 2406 are read, and those of nearly all special tactics; the others (words that touch, « Up a tree! ») are only
redrawn. On its Spanish and Italian cartridge 3,664 of the 3,669 names (techniques and teams) are read.

The names of the teams are pictures as well, in five sizes: before a match, over a formation, at the foot of the screen, on the
scoreboard and in a penalty shoot-out. They have one outline, of one or two pixels, and no shadow under the letters; over a
formation the outline has a shadow itself. The same code reads them: 3088 of 3098 in the same three languages (four of the
others are empty). `Name::drop` and `Name::reach` say how they are drawn.

Whole sentences are pictures too: the order over the buttons of a duel (a sheet of 19 lines) and « Oui » / « Non ».
`picture_lines` knows such a sheet by its hash and holds the text of its lines; their width, colours and shading are read in
the picture. That is for French; the others have their lines in `picture_labels` (below).

The words inside the pictures of the menus (buttons, titles, lists, names of the stadiums) are in `picture_labels`: a table
(`picture_labels.inc`, about 19,300 lines in 5,500 pictures, French, English, German, Spanish and Italian, for the three versions of IE3) says for each picture, by its hash,
where a word is, its colours, on which sides its outline or shadow is and how wide its strokes are. The letters and what is
around them are taken out (the nearest pixel of the row fills the hole), then written in the game's font. The big names of the techniques
and of the special tactics, shown during their scenes, are in the same table (1,848 pictures, `reach`: an outline wider than a
pixel); those of the techniques have `stroke` 0: Barlow, as on the buttons. So are « Avantage final » and the name of the team
over the total of a duel (1,129 pictures; `drop`: the outline has a shadow), and the digits (about 80 sheets: levels, FP and TP,
prices, score, time, stats, duels; each digit keeps its cell), "Niv." / "Lv." and the small « Avantage » of a duel, in Barlow too. The help
(415 pages, about 2,940 lines) has smoothed letters over a picture: `soft`. What has a share of the letters' colour (a fifth of the way
from the one behind, `ground`; with an outline, what is on the way from the outline to the letters) is taken out with the pixels around it, the row goes on from one side of the hole to the other, and the colours come from the table. The small
screens shown inside these pages mostly keep their pixels. The tails of « g » and « p » are shortened to the room
the game's have, so none reaches the next button of its sheet. The letters of the
badges ("GK", "PR", "Max"), whose strokes are more than 0.3 times as wide as a capital is tall, are widened up to 1.5 times. The titles drawn as logos ("BUT !",
"Victoire !", "Remplacement", the badge "TS" that fills up in a match, the balloons over the players) are `logo` lines: their whole place is
emptied, or painted in the colour `ground`, then the words are written in Barlow in the colours of the table, one for each row, leaning by `lean`,
with a second outline (`rim`, `rim_reach`) under the letters of all the lines of the picture. Three outlines are two lines of the same words; letters that overlap are a line each.

Left in pixels: the score on the board with lamps, the words with a key in them (`CONTROL-WORDS.md`), Japanese, the numbers drawn with a brush
(the levels of the techniques), "GAME OVER", "Verrou" / "Coffre" and the names carved in stone (drawn over a picture), the few vertical words,
the notices about the other cartridges and the pages on the link between consoles, and the small screens inside the help, which are photographs of a screen, partly hidden.
With the console's own font (`text_font = ds`) the words keep their own letters, whatever the textures are (`hd_textures` only smooths them).

All this is drawn with the 3D, so its size is that of the 3D: at twice the console's size and then enlarged to the window, it
looks blurred. With a font other than the console's, or with HD textures, the automatic 3D resolution starts at x4 instead of x2 (`auto_start_scale`, `sdl.cpp`); a PC
that does not keep up goes down from there.

## How a picture is redrawn

At each corner of a pixel, the colours along the two diagonals tell which way an outline goes, and whether it is at 45
degrees, flatter or steeper; the corner is then cut along that line. This is the rule of the « xBR » family of enlargers,
written here from its description. A corner that does not go on as a slanted line on one side at least is left alone, so
frames keep their square corners and an « i » keeps its dot (IE3 stretches its DS pictures by 1.25: a cut there shows).
Transparent counts as a colour; its hidden one is replaced by a neighbour's, as the linear filter would let it show.

## What is redrawn

| Texture | Times larger |
|---|---|
| up to 16,384 pixels (128 × 128) | 8 |
| up to 65,536 pixels (256 × 256) | 6 |
| up to 262,144 pixels (512 × 512) | 2 |
| larger, or less than 4 pixels high or wide | left as it is |
| RGB8 or RGB565 from 65,536 pixels up: the pictures of a video | left as it is |

A picture from a texture pack comes first, then the ones with the player's controls (`CONTROL-WORDS.md`), which are
written over the redrawn picture. The software renderer does not redraw. The last redrawn pictures are kept (128 MB), as the
steps of a character follow each other in one place. If the graphics card has no memory for one, the originals come back.

The small screen shown in a corner is first halved when it is drawn at less than half its size, whatever the choice: a
linear filter alone skipped some of its pixels, and its small names could not be read.

During the 3D scenes of a match the game hides its small screen with a black rectangle over the last picture: it counts as
an empty screen (`black_veil`, `gpu.cpp`), so its frame goes away until the scene ends.

## Measured

60 seconds of the same match, 2026-12-24, on a machine without a graphics card: the same frames per second (24.8 to 30);
memory 951 → 1178 MB (with 96 MB kept instead of 64, before the pictures of 8 times). The longest wait for pictures, when a duel's scene loads, goes from
61 to 127 ms.
