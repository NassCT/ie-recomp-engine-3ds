# The game's own pictures drawn again (« Original HD »)

The original interface, with the same layout, but sharp: its texts are written again in a real font, and icons, frames,
portraits, characters and scenery are drawn up to eight times larger with smooth outlines, instead of having their
pixels enlarged into squares. It is one of the
three choices of « Game interface » (original, original HD, new; `[video] interface = original_hd`), which also sets the 3D
resolution to Auto when it was 1 or 2.

- Code: `runtime/src/video/redraw.{h,cpp}` (the drawing, no game data), used by `video/gpu/gpu.cpp` when it uploads a
  texture; `video/letters.{h,cpp}` (the texts) and `video/picture_words.{h,cpp}` (the names kept as pictures).
  Tests: `test_redraw`, `test_letters`.
- Switch: `pica::set_redrawn_textures(bool)`, at any time (called by `set_screens`, `frontend/sdl.cpp`); `NTR_REDRAWN=1` or `0` wins over it.
- Nothing is stored or shipped: a picture is redrawn from the player's cartridge when the game uses it.

## The texts

The game writes a text as one small rectangle for each letter, cut out of a sheet of its font (`FONT8`, `FONT12`,
`BCFNT`). Before a batch goes to the graphics card, `write_letters` (`gpu.cpp`) replaces these rectangles:

- The file of the font is found around the sheet in memory; its `CMAP` tells which letter each cell is, its pixels how
  tall a capital is, where the foot of a line is and where the ink of each letter starts and ends.
- The letters are put together into words by their place (the game draws those of a sheet together, not in the order of
  the text). Each word is written in Barlow Semi Condensed Medium (`frontend/ui/fonts_embedded.h`), with the font's own
  spacing, then squeezed or stretched (0.8 to 1.12) to end where the game's ends.
- Each letter is drawn from its curves at the size it has on the screen, on whole pixels, in an atlas of 1024 × 1024.
- Colours, order, clipping, speed and pages stay the game's: only the corners and the picture of a rectangle change. A
  letter our font lacks (Japanese, the drawings of buttons) or that leans stays the game's.

The names of the special techniques are pictures of 128 × 16 made when the game was built (`IE3-IMAGES.md`): the buttons
of a duel show them. `picture_words` reads one letter by letter, by the hash of each shape (`picture_letters.inc`), and
writes it again in Barlow Semi Condensed Bold with its colours, its shadow and its outline; a badge after it stays. On Team
Ogre Attacks! (English, French, German) 2363 of 2406 are read; the others (words that touch, « Up a tree! ») are only
redrawn. Spanish and Italian: the accents they alone have are not known yet.

Whole sentences are pictures too: the order over the buttons of a duel (a sheet of 19 lines) and « Oui » / « Non ».
`picture_lines` knows such a sheet by its hash and holds the text of its lines; their width, colours and shading are read in
the picture. Only the French ones for now.

All this is drawn with the 3D, so its size is that of the 3D: at twice the console's size and then enlarged to the window, it
looks blurred. In « Original HD » the automatic 3D resolution starts at x4 instead of x2 (`auto_start_scale`, `sdl.cpp`); a PC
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
