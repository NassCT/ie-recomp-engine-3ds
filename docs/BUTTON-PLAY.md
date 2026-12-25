# Playing the matches with the buttons, and the text speed

On a 3DS a match of Inazuma Eleven 3 is played with the stylus: the buttons only move the view, pause, and hold the
burning phase. Here the keyboard and the gamepad play it, with the same buttons as in the DS games
(`docs/features/BUTTON-PLAY.md` of the DS engine). It is on by default; Pause › Controls › « Play with the buttons »
(`[game] button_play = false`) gives the 3DS's way back: stylus or mouse only. The stylus and the mouse work as before
and win over the buttons on the frame they touch. `NTR_BUTTON_PLAY=0` or `1` wins over the setting, to compare.

## What the buttons do

| Where | Button | What happens | How |
|---|---|---|---|
| « Get your stylus ready! » and the other pictures of an event | A | goes on | the game's own: a stylus lifted is one more button there (`0x4000`), A gives it too |
| The teams before a match | D-pad, A | a yellow frame on Next, Info; A presses it | the screen's own touch handler |
| Placement (kick-off, set piece, time-out) | D-pad, A | a yellow frame on Start, Menu…; A presses it | the screen's own touch handler |
| Rivals' substitution | A | goes on (the console wants a touch there, and says nothing of A) | a touch in the middle, through the screen's own handler |
| Our players shown one by one, before the kick-off | A | goes on | the same |
| Placement | R held + direction | the player with the arrow moves that way; the view follows, and the game keeps its own limits | the game's function of a player held by the stylus |
| | R held + X | the next player, from left to right | (the module's choice) |
| | X / Y | our player nearest to the ball goes next to it / steps back from it | the same function |
| | L held | the D-pad moves the view | the game's own |
| Open play | circle pad or D-pad | **the player we control runs that way** (any angle on the stick, 8 ways on the D-pad) | the game's own order of a drawn run |
| | A (our ball) | pass to the team-mate in the direction held, else the best one towards the goal | the game's kick function |
| | B (our ball) | shot between the posts, with the game's shoot button when it shows one; the hint shows only when the ball is near enough | the game's kick function, or its button |
| | A (their ball) | the player we control goes for the ball | the game's own order |
| | X (their ball) | control the next of our players nearest to the ball | (the module's choice) |
| | X (our ball) | the T of the matches of 11 (team tactics); not seen working yet, the match tried has none to use | the screen's own touch handler |
| | Select | time-out, when the game offers it | the screen's own touch handler |
| | Y held | the D-pad moves the view | the game's own |
| | L or R held | the burning phase | the game's own |
| Kick-off, set piece | A | the kick, to the team-mate in the direction held | the game's kick function |
| After a goal | D-pad, A | Return to the match first, then Watch again | the screen's own touch handler |
| Duel, shot, defence, techniques | D-pad, A | a yellow frame on the commands; A takes it | the screen's own touch handler |
| | X / B | the techniques / back, when the screen has them | the screen's own touch handler |
| Strength of a shot | A, left, B | the frame starts on OK; left goes to the strengths; B goes back | the same |
| Special tactics (TS) | left / right, A, B | the next one, take the one shown, back | the same: it takes a touch where the tactic is drawn, though its list of areas has it off the screen |

That table is the **first way** (`[game] button_style = first`). The one on at the start. Open play has a second one,
below, off until chosen; every other line of the table is the same in both.

### The second way to play a match

`[game] button_style = second` (Pause › Controls › « Match with the buttons »). The same as in the DS games, whose notes say
why (`docs/features/BUTTON-PLAY.md` of the DS engine): one player moved directly, plus the match stopped for the orders.

| Button | Our ball | Their ball |
|---|---|---|
| circle pad, D-pad | the holder runs that way, and **stops when it is released** | the player with the yellow arrow, the same |
| A | pass to the team-mate under the **white arrow** (the one in the direction held) | held: he goes for the ball as long as it is held |
| B | shot | |
| X | the T of the team tactics | another player: the one in the direction held, else the next one nearest to the ball |
| **L** held, or a tap to begin and another to end | **orders**: the match waits | the same |
| Y held, Select, R held | the view, the time-out, the burning phase (L no longer starts it) | the same |

- Without the ball our player is picked by himself: the one a pass flies to, else the best placed between the ball and our
  goal, with a margin so that he does not change while the direction moves him, nor just after X.
- **Orders**: a push of the direction goes to the next player that way; A held with the direction draws his run (the green
  arrow is the game's own); B erases it; the view follows. When L ends, everybody goes.
- **The stop is the game's own.** The play scene asks itself (its virtual method +0x5C, `0x00DE26B8`) whether something has
  the screen before each part of a frame of the match (`0x00D2B8F0`, `0x00D2BEBC`, `0x00D35E38`); not 0, nobody moves and
  the clock waits, as during a dialogue. The hook answers 1 while the orders last.
- **The run drawn is the game's own**: the places are added as its stylus handler does (`0x00E06828`): kept inside the field by
  `0x00EF3FC4`, ten at most, never the last one twice, then `0x00EED184`; `0x00DF6738` forgets a run.

A yellow arrow marks the player the buttons move. A strip outside the picture says what each button does now, with the
key or the gamepad button bound to it; a window with no free place shows none rather than cover the game.

Dialogues, yes / no, the name keyboard and nearly every menu already answer to the console's buttons: nothing is changed
there (seen in the pad function of each screen's class; the capsule machine and the wireless screens were not tried).

## What makes a kick a shot

The game takes a kick as a shot only when its line goes between the posts and the ball is near enough to the goal line;
any other kick is a pass, even towards the goal, and often to nobody. Aiming behind the keeper was not enough: once he
comes out, or from a side, that line passes beside the goal. B aims at the middle of the goal, 8 units behind its line.

The words and pictures of the game that name the stylus or the console's buttons show the player's own controls:
[`CONTROL-WORDS.md`](CONTROL-WORDS.md).

## Text speed

Pause › General › **Text speed**, as in the DS games: *As in the game* (default), *Fast* (three letters a frame) or
*Instant* (each page at once). `[game] text_speed = game | fast | instant`. The game writes a page from a count it raises
on each frame (100 is one letter; negative, the whole page: what A does during a page). `game/text_speed.h` raises that
count before the game reads it; the game still writes every letter, and a page still waits for A.

## Start and Select

For the game the two are one button (it receives `8` for both). The runtime tells them apart with the console's own
buttons: Select asks for the time-out, Start stays the game's.

## How it steps in

Every screen of the game belongs to a manager, whose table of functions has one for the buttons (`0x00C9A0EC`) and one
for the stylus (`0x00C9A23C`), called one after the other on each frame. The runtime watches these two calls
(`kernel::add_call_hook`):

- before the first, `button_play.cpp` reads the match in memory, decides, and the buttons it took are removed from what
  the game receives;
- before the second, `button_play_hook.cpp` does what was decided with the game's functions, at the moment the game
  itself acts on a stylus.

Nothing is sent to the console's touch panel. A button of the picture is still given to the screen's handler as a point
(three frames, the length of a quick tap): that part remains an imitation of the stylus, inside the game.

## Addresses

`ina_main3ogre.cro` is always loaded at `0x00C6B000`, and is the same file in the six European cartridges. The match itself: [`IE3-MATCH.md`](IE3-MATCH.md).

| What | Address |
|---|---|
| Play manager, its scene for the buttons: placement, action | classes `0x00F3CCA4`; `0x00F3F250`, `0x00F3DEF8` |
| State and step of a scene | +0x0C, +0x0D |
| Kick (scene, screen x, y, field x, z, from the shoot button) | `0x00D312D8` |
| Placement: a player held by the stylus (scene, x, y in 256 x 192) | `0x00E1E4D0`; free in state 0x0E, closed while +0x31 is not 0; +0x0F touching, +0x10 the player held, +0x1C moved, +0x20 and +0x24 first point, +0x28 what is held |
| Shooting range from the goal line, in units (0: 192) | `0x08B44340` + 0xC8; 0.8 of it for a player with 0x40 at +0x8E |
| The two goals: left, top, right, bottom (20.12) | `0x08B44340` + 0xEC (top of the field), +0xFC (bottom) |
| Is a kick a shot? (its line goes between the posts, the ball is in range) | `0x00F090BC`, called by the kick |
| Start of a drawn run (match, player) | `0x00EED184`; the path at +0x34 of the player's motion, index +0x84, count +0x85 |
| Touch areas: 48 entries of 0x4C bytes | `0x08B2A6D8` + 0x24 |
| View (field = screen + view) | `0x08B1E3E4` (x), `0x08B1E3E8` (z) |

| Manager of the events (dialogues, films, tutorials), its function for the buttons | `0x08B2BC0C`, `0x00CE11BC` |
| Its talk window: flags, step of the printer, count of the letters | +0x26B4, then +0x08, +0x370D, +0x371A |
| Something to read is open (`button_play::reading`): the talk window of the events manager; the field's menu, second scene of the manager at `0x08B48980` | +0x26BC, bit 0x02; class `0x00F3E8A8`, +0x30 of class `0x00F40434` |

An area: +1 id, +3 layer (under 3: a button), +0x0C and +0x10 its place in tiles of 10 px, +0x24 to +0x30 its rectangle,
+0x34 hidden. A touch reaches a scene in the DS's 256 × 192 units, not in the 320 × 240 of the panel.

## Seen in play

2026-12-23, the selection match of chapter 1 (11 against 11), played by a script that presses the buttons and never
writes the game's memory: ten whole matches (six in Normal, four in Expert), from the kick-off to the results and the
story after them. Seen: the kick-off, passes, duels, the technique lists, shots (« Shoot », then a technique), the
keeper's choices, fouls and set pieces, the time-out, half-time and its formation screen, the goals of both teams,
« Watch again » / « Return to the match », the full-time results. The script's team scored twice, in one match (2-2),
the first time after quick loads of the same attack. Menu, before the kick-off: two players change places with the
D-pad and A (the game's own screen; no one was on the bench in that match). Not seen: the T of the team
tactics (this team has none), « Get your stylus ready! ». Seen later, asked for by hand in the match's memory: a throw-in, a
corner, a free kick, a penalty (A or B, then a corner of the goal), an extra time and a shoot-out to its end.

While a penalty of ours is set up (match + 0x1A8 is 4, the match is at `*0x08B1E0C0`) every player has the action 0x2D and
the game waits for the taker to stand still. Our run (0x19) must not replace it, even once he is on the ball, or the match
never goes on. The game's own kick (0x00D312D8) refuses in 4 and in 8, so nobody runs in either; 8 was not seen.

Without any quick load, that weak script took 1.4 goals a match in Normal (5 matches) and 2.8 in Expert (4); shots of
the rival, by our statistics: 5.8 and 8 a match.

2026-12-25, the second way, a match of 11 of the epilogue (chapter 11): the kick-off, passes and duels with A; the holder
runs with the direction and stops 7 units after it is released; L stops the match (nobody moved and the clock stayed for more
than 120 frames), a run of the holder drawn left then up shows its green arrow, and he follows it once L ends the orders.

## Tests

`test_button_play` (Linux and Windows, no dump): a made-up match in memory for each line of the table above, and the
place of the strip in the window. In the game, `NTR_BUTTON_LOG=1` writes a `buttons:` line for each thing a button did.
