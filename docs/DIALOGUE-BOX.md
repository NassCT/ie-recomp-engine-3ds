# The dialogue box

The story's dialogues in a box of ours, drawn over the window at its real resolution, the same as in IE1 and IE2: who
speaks, their face, the text and the answers. There is no setting: it comes with our own interface, or with a theme (below).

## What it is

The game still runs its own box: the speed of the letters, the pages, the cursor, the sounds and the script are the
cartridge's. Only the drawing changes.

- **Read.** `game/dialogue_view.cpp` reads the window's object each time the game draws its sprites: the name, the page
  (rows, colours, letters shown so far), the answers and the one chosen, the pixels of the face.
- **Left out of the picture.** `game/hidden_sprites.cpp` passes over the sprites of the box in the game's own drawing
  functions, from the first picture to the last. A page or a face that cannot be read for a moment does not bring it
  back: the port's keeps what it had, and only after half a second (30 pictures) is the game's shown, until it closes
  (`Turn`). `NTR_INTERFACE_AUDIT=1` logs each picture in which the game's own is drawn. The game's memory is as it was after each call, so quick saves and the
  rewind know nothing of it. Any other part of the display the port draws itself can add its sprites
  (`hidden_sprites::add_source`).
- **Drawn.** `frontend/dialogue_box.h`, in the colours, corners and slant of `frontend/look.h`, over the touch screen
  (the one the towns are on). While the game is stopped (pause, menu) a picture of the box taken then is shown: drawing
  it again would take the menu's clicks and keys.
- **The badge.** A key with a bolt on the bottom right corner, always there: blue while the letters come or an answer is
  asked, orange and blinking when a button goes on, with that button above it. Its brightness is that of the game's arrow.
- **Answers.** In the game they are only pictures, seven in all; their words are in `dialogue_view.cpp`, known by the
  content of the texture. A plate each, the chosen one yellow with its button. A click or the stylus on one is given to
  the game as the stylus on its own; the places of the game's answers, which are not seen, are not clickable.

`NTR_DIALOGUE_BOX=0` keeps the game's box, to compare.

## In a theme

With the modern menus, `frontend/themed_dialogue.h` draws the same box in the colours and letters of the theme's pages (`NATIVE-PAGES.md`), as in
the DS games' engine, also when our own interface is off. During a match (`button_play::in_match`), on a phone and in the second window
the theme changes nothing. On the light theme the game's coloured words are darkened to be read (`themed_talk_ink`).

Looks (Nass, 2027-01-01): the character is cut by the lower edge of the box (the empty rows under some faces are measured and left
out, `themed_talk_bust`) and stands out at the top; the answers have no frame around them, close to each other and to the box; the
answers, the name and the box have slightly round corners, except in Arcade, which is all squares.

Seen on 2027-01-01, in French: the four themes (face, name, text, two answers), the badge lit, a click on an answer, the pause during a
dialogue; without a theme, the game's own box. Not seen: a match's box with a theme, other shapes than 16:9, a real gamepad or touch screen.

## Where the game's box stays

- An answer picture or a face that is not known (a mod's, for the answers).
- The touch screen in the second window or not shown, a goal replay, a run without a window.

A photo (photo mode) and the picture of a quick save made during a dialogue have no box at all: they take the game's
picture. A screenshot has ours.

## In memory

Addresses of the running game (`ina_main3ogre.cro` at `0x00C6B000`). Window = events manager `0x08B2BC0C` + `0x26B4`.

| What | Where |
|---|---|
| Flags | window +0x08: 1 there, 2 open, 4 waits for a button, 0x10 and 0x40 opening, 0x100 choosing |
| Texture of "Yes / No" | +0x24 |
| Sprites: name, arrow, faces and answers; box; ruby; text | +0x2E, +0x30, +0x34F8, +0x34FC (s16) |
| Textures of the name and of the text | +0x32, +0x3500 (s16) |
| The whole line, in the bytes of the game's font | +0x3508 |
| Step of the printer | +0x370D: 1 starts, 3 writes, 4 has written |
| Letters of the page, letters shown | +0x3712, +0x3714 (s16) |
| Answers: texture, how many, chosen | +0x6724, +0x6728, +0x6729 |
| List of the sprites (`game/sprites.h`) | `*0x08B1E220`: textures at +8 (60 bytes each), sprites at +0x20 (32 bytes, parts of 0xAC) |
| Parts of the main sprite | 1 name, 2 tab, 3 arrow, 6-9 first face, 10-13 second face, 14 answers |
| Letters | `*0x002B24E0` +0x18 is the start of what stands for the DS's video memory; there, at the texture's place, 32 bytes a letter: "GTSH", x, y, +0x10 the letter in UTF-8 (a European one as a narrow katakana, `game/european_letters.h`), +0x14 its colour |
| Drawing functions, called through pointers | `0x0016F654` the sprites' pictures (a layer of its own), `0x00163DFC` the letters of a part (r4), `0x0016330C` the colour under a part (r4) |

Of two faces the brightest is who speaks. The face is 16 colours, a picture and what is put over it (eyes, mouth), with
colours in its own file or in a texture of their own. A part's depth is at +0x24 (the greatest in front): the players and
the managers are a head, then a body behind it.
