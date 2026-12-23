# The player's own controls in the game's words

Inazuma Eleven 3 speaks of a stylus and a touch screen, and shows the A, B, X, Y, L and R of a 3DS. Played with a
keyboard or a gamepad ([`BUTTON-PLAY.md`](BUTTON-PLAY.md)), these words are wrong. They are replaced by the player's own
controls, as in the DS games (`docs/features/CONTROL-WORDS.md` of the DS engine): same look, same words, no setting.

| Where | The game | Here |
|---|---|---|
| Dialogues (22 lines, in each of the cartridge's three languages) | "slide the stylus across the Touch Screen", "press the X Button" | a sentence of ours, with the key or the button |
| "Get your stylus ready!" before a match | a picture | what each control does in a match |
| Tutorial cards that name the stylus or a button | a picture | a card of ours: the controls, one or two sentences |
| Match messages ("Touch to kick the ball!", "…to cancel the pass") | a part of a picture | the same place, our words |
| Round A, B, X, Y and the L and R of the menus' tabs | a part of a picture | the key or the button |
| "Do not turn the power off", the run setting | a part of a picture | our words |

The names follow **the device used last** and **its mapping** (Pause › Controls): keys, or the buttons of an Xbox,
PlayStation or Nintendo gamepad (Pause › Controls › button icons). A click or a finger on the game is the stylus: the
originals come back, until the next key or button. The right button of the mouse, which moves the small screen, does not
count. A line of dialogue takes the names of the moment it appears.

## How the originals are known

By a fingerprint, never by their text or a copy of them:

- `runtime/src/game/control_words_data.inc`: 66 sentences of ours, each with the fingerprint of the line it replaces
  (its letters, whatever the rows). French says "tu", German "du".
- `runtime/src/game/control_words_pictures.inc`: the hash of 320 textures (the one the HD textures use) and where a
  control is in each. Written by `tools/ie3_control_words.py` from your own dump; `--check` says if it is up to date.

So **what a mod or a translation changed is never replaced**: its fingerprint is another one. An HD texture of a mod also
wins over ours. Ours win over the AI-upscaled ones.

## Dialogues

The game copies a whole line in its talk window, cut in rows and pages, before it starts to write it (step 1 of its
printer). The line is replaced there (`button_play_hook.cpp`, `write_controls`), and cut again in rows with the widths
given by the game's own function and font. The game then writes our letters as its own: speed, pages and the arrow
do not change. When a control has no name (bound to nothing) or a letter is not in the game's font, the original stays.

| What | Address (`ina_main3ogre.cro` at `0x00C6B000`) |
|---|---|
| Talk window (in the manager of the events, `0x08B2BC0C`) | +0x26B4 |
| Its text, 0x200 bytes; width of a row (256, for 300 pixels in the frame); rows of a page | +0x3508; +0x371E; +0x3720 |
| Width of a letter (font, letter; one more pixel between two); the font | `0x00DDFE18`; pointer at `0x08B1E0B0` |

## Pictures

When a renderer decodes a texture of the table it asks `game/control_words` for ours, and shows the original until it is
there (one frame). The window's thread makes it (`frontend/control_art.cpp`): the original with each of its pixels as a
square, our keys, buttons and cards drawn over it with the menu's fonts, by a small rasteriser (`control_raster.h`), since a
texture has no window to be drawn in. The graphics card gets it 2 to 4 times larger, for sharp letters; the software
renderer at its own size.

## What stays as it is

- The hand that shows where to touch, and the D-pad drawn beside the L and R tabs.
- Lines of dialogue that only use the word "touch" as a way of speaking.
- The Spanish and Italian cartridge: its files were not at hand, so its originals are not in the tables and stay.

## Tests

`test_control_words` (Linux and Windows, no dump) and `tools/tests/test_ie3_control_words.py`.
