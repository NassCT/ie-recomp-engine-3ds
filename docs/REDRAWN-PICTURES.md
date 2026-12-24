# The game's own pictures drawn again (« Original HD »)

The original interface, with the same layout, but sharp: letters, icons, frames, portraits, characters and scenery are
drawn four times larger with smooth outlines, instead of having their pixels enlarged into squares. It is one of the
three choices of « Game interface » (original, original HD, new; `[video] interface = original_hd`), which also sets the 3D
resolution to Auto when it was 1 or 2.

- Code: `runtime/src/video/redraw.{h,cpp}` (the drawing, no game data), used by `video/gpu/gpu.cpp` when it uploads a
  texture. Test: `test_redraw`.
- Switch: `pica::set_redrawn_textures(bool)`, at any time (called by `set_screens`, `frontend/sdl.cpp`); `NTR_REDRAWN=1` or `0` wins over it.
- Nothing is stored or shipped: a picture is redrawn from the player's cartridge when the game uses it.

## How

At each corner of a pixel, the colours along the two diagonals tell which way an outline goes, and whether it is at 45
degrees, flatter or steeper; the corner is then cut along that line. This is the rule of the « xBR » family of enlargers,
written here from its description. A corner that does not go on as a slanted line on one side at least is left alone, so
frames keep their square corners and an « i » keeps its dot (IE3 stretches its DS pictures by 1.25: a cut there shows).
Transparent counts as a colour; its hidden one is replaced by a neighbour's, as the linear filter would let it show.

## The letters

The text is not a picture cut in pixels any more: it is written with a real font. The game draws its text from sheets of
small letters (`FONT12`, `FONT8`, `RUBI8` and the outlined `FONT12T`, BCFNT files it keeps whole in memory), at 1.17 times
their size, so the outlines above still left it soft. When the graphics card gets such a sheet, `video/letters.{h,cpp}`
finds the font around it in memory (its `CFNT` header is a whole number of sheets before), reads which letter each cell
holds, and draws it with **Inter Medium** (SIL OFL 1.1, Latin letters only, in `letters_font.h`), whose drawing is close
to the game's. Each letter takes the exact place and size of the game's one, to a part of a pixel: rows, widths and pages
do not change. Japanese and symbols keep the outlines above. A mod's own font works the same way. Test: `test_letters`.

Names that the game has as pictures (techniques, the scoreboard, menus' titles) are not text and are only redrawn.

## What is redrawn

| Texture | Times larger |
|---|---|
| up to 65,536 pixels (256 × 256) | 4 |
| up to 262,144 pixels (512 × 512) | 2 |
| larger, or less than 4 pixels high or wide | left as it is |
| RGB8 or RGB565 from 65,536 pixels up: the pictures of a video | left as it is |

A picture from a texture pack comes first, then the ones with the player's controls (`CONTROL-WORDS.md`), which are
written over the redrawn picture. The software renderer does not redraw. The last redrawn pictures are kept (64 MB), as the
steps of a character follow each other in one place. If the graphics card has no memory for one, the originals come back.

The small screen shown in a corner is first halved when it is drawn at less than half its size, whatever the choice: a
linear filter alone skipped some of its pixels, and its small names could not be read.

During the 3D scenes of a match the game hides its small screen with a black rectangle over the last picture: it counts as
an empty screen (`black_veil`, `gpu.cpp`), so its frame goes away until the scene ends.

## Measured

60 seconds of the same match, 2026-12-24, on a machine without a graphics card: the same frames per second (24.8 to 30);
memory 951 → 1178 MB (with 96 MB kept instead of 64). The longest wait for pictures, when a duel's scene loads, goes from
61 to 127 ms.
