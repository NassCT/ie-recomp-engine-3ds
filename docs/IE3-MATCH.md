# IE3's match memory

What holds a match of Inazuma Eleven 3 *Team Ogre Attacks!* (Europe, `CTR-P-AXGP`) in memory, as far as it was
measured, and what the port builds on it: the detailed **match statistics** (possession, shots, saves, passes,
balls won, techniques) of the pause menu's Match page and of the card after the final whistle, as on the DS games.
The DS engine's counterpart is `docs/modding/MATCH-AI.md` (IE2): IE3's match engine turns out to be laid out the
same way (a roster of 32 players, a place and an order per player, the ball with its holder at +0x48).

Measured on 2026-12-22 with the tools below, in two matches started from real saves:

- a **4v4** practice match (chapter 1, Raimon pitch, "FFI Trials Team A", save `ch1_before_11v11_kickoff`,
  then Silvia's "Yes");
- the **11v11** selection match (chapter 1, FFI Trials Team A against Team B, save `ch1_selection_match_day`).

The addresses are those of `ina_main3ogre` loaded at `0x00C6B000` (data `0x08B1E000`, bss `0x08B21F7C`; the
session log says it: `ldr:ro: loaded ina_main3ogre at ...`), where the engine always loads it for this cartridge.
The code is `runtime/src/frontend/ie3_match_memory.h`.

## Tools

| Tool | What it does |
|---|---|
| `NTR_WATCH=<addr>[+<size>][:r\|:w\|:rw],...` | Logs every access of the guest code to the ranges, with the recompiled guest function that made it and the value before and after a write (`NTR_WATCH_LOG=<file>`, `NTR_WATCH_MAX=<lines>`). Linux x86-64 only. The watched pages are protected; an access faults, is logged, runs alone (trap flag) and the page is protected again. Rewind's write tracking stays off meanwhile. `runtime/src/memory.cpp` |
| `tools/ie3_play/xref.py <lo> [<hi>]` | Lists the literal-pool words of `ina_main3ogre` that point into a range of its data, and the instructions that load them (from the recompiled C's comments, `--gen build/generated-ie3_eur`): who uses a global |
| `tools/ie3_play/match.py` | The bot that plays a match ([README](../tools/ie3_play/README.md)) |
| `NTR_STATS_LOG=<n>` | A `[stats]` line every n frames of a match: holder, goals, possession, shots, passes, balls won, techniques |

How the map was found: the score's struct (`0x08B40A60`) and the match manager (`0x08B3D6C0`, 933 loads) from
`xref.py`; the manager's sub-object at `0x08B3DFC4` lists the players of both teams; snapshots of the heap taken
with the game stopped (`SIGSTOP`) a few frames apart gave the places and the ball; `NTR_WATCH` on the ball's
holder gave the function that sets it (`ina_main3ogre+0x10E7B8`, the holder passed as a signed byte) and, from it,
the roster lookup (`+0x194A6C`) and the team of a player (`+0x196334`).

## The map

### Roster

`*0x08B1E390` is the roster object (vtable `0x00F41934`):

| Offset | Size | Meaning |
|---|---|---|
| +0x08 | 4 | The array of player pointers, **by id** (the ids the ball's holder uses) |
| +0x18 | 2 | Its size: 32. Ids 0-15 the player's team, 16-31 the rival (4v4: 0-3 and 16-19; 11v11: 0-10 and 16-26) |
| +0x1C | 4 | The position records (below), one after the other |
| +0x20 | 4 | The order records (below) |

The manager also lists them by team: `0x08B3DFCC` (11 pointers, the player's team) and `0x08B3DFF8` (11, the
rival).

### A player (0x98 bytes)

| Offset | Size | Meaning |
|---|---|---|
| +0x00 | 16 | Name in ASCII (Europe), e.g. `Mark Evans` |
| +0x68 | 4 | His **match record** (0x6C bytes) |
| +0x6C | 2 × 2 | FP and TP at kick-off |
| +0x74 | 7 × 1 | The stats this match uses: kick, body, control, guard, speed, stamina, guts |
| +0x7B | 7 × 1 | The same seven, their own (before gear and effects) |
| +0x84 | 4 | His **position record** |
| +0x88 | 4 | His **order record** |

### Match record (0x6C bytes)

| Offset | Size | Meaning |
|---|---|---|
| +0x34 | 2 | **FP now** (goes down in duels and runs: 78 → 68 after a duel) |
| +0x36 | 2 | **TP now** (goes down when he uses a technique: Mark Evans 94 → 57 after his keeper techniques, Jude Sharp 78 → 4) |
| +0x56 | 1 | **Team**: 0 the player's, 1 the rival |
| +0x57 | 1 | **Formation place**, 1-11; **1 is the keeper** (Mark Evans, Darren LaChance, Hurley Kane in the 4v4) |

### Position record (0x20 bytes)

| Offset | Size | Meaning |
|---|---|---|
| +0x00 | 4 | x, 20.12 fixed point (world units) |
| +0x04 | 4 | z (along the pitch), 20.12 |
| +0x0C | 4 | A countdown that runs while he moves |
| +0x10 | 4 | A state (3 before kick-off) |

The 11v11 pitch spans about x 100-520, z 45-720 (the player's keeper at z 719 in the first half, the rival's at
z 48); the 4v4 pitch about x 125-400, z 25-375. Kick-off spot: (307, 384) in 11v11.

### Order record (0x90 bytes)

As on IE2: +0x00 and +0x04 the place he runs to (20.12), +0x1C the state of his order (low byte below; the high half
counts down during some), +0x20 its countdown, +0x88 a counter that grows while he keeps the ball.

Codes seen in 420 s of open play, compared with the way each player really moved:

| Code | What the player does |
|---|---|
| `0x0B` | runs to the order's place: by far the most frequent (2030 samples, direction right at 0.95) |
| `0x02`, `0x0E`, `0x2F` | runs to the order's place |
| `0x2D` | stands at the order's place |
| `0x18`, `0x19`, `0x1A` | has the ball |
| `0x10`, `0x11`, `0x33` | other moves: left alone |
| `0x2B` | set piece: the place is not one |

### Ball (`0x08B442E0`, 203 loads)

| Offset | Size | Meaning |
|---|---|---|
| +0x00, +0x04, +0x08 | 4 each | x, z, height (20.12) |
| +0x0C–0x14 | 12 | The last place |
| +0x20, +0x24 | 4 each | Another place (equal to the ball's once it stopped at a keeper; not measured further) |
| +0x48 | 4 | **The holder's id** (signed), -1 when nobody holds it. Written by `ina_main3ogre+0x10E7B8` (taken) and `+0x10D3AC` (let go) |
| +0x4C | 4 | Who kicked or touched it last, while nobody holds it (-1 while someone does) |

The ball is not moved during the cut-ins of a technique, a duel's menu or the keeper's menu (it stays where the
action started): the statistics count only open play.

### Clock, score, scenes

| Where | What |
|---|---|
| `0x08B40AE8`, `0x08B40AE9` | Live score (ours, theirs), as before (`ie3_save.h`) |
| `0x08B40A60` | The match clock: play frames, 30 for one second of the scoreboard's (6 pictures: 3:33, 4:37, 6:19, 7:43, 9:05, 4:18). It runs in open play and during cut-ins |
| `0x08B40A68` | The length of the four halves with their stoppage time, four u32 in the same frames |
| `0x08B40AE0` | Where the match is: 0 before the first half, 1 in it, 2 after it, then 3 to 5, 6 to 8 and 9 to 11 for the next three; 12 and 13 the shoot-out. |
| `0x08B3D9B2` | Flags of this match: 2 a second half, 4 and 8 an extra time in two halves, 0x10 a shoot-out, 0x4000 four a side |
| `0x08B3D9B4`, `0x08B3D9CC` | The length of a half in seconds (1800; 900 in a match of four), the line that says how to win |
| match +0x1A8, +0x1A9 | The restart waited for: 1 kick-off, 2 and 3 free kicks, 4 penalty, 5 throw-in, 6 goal kick, 7 corner, 8 a shoot-out, 0 in play; the team that takes it (**not** the half) |
| match +0x329, +0x32A, +0x32E | A foul to give: who made it, on whom (-1 none), 2 or 3 another restart (3 the penalty) |
| `0x08B3D9B0` | u16 of the match's setup: 1 while the second half plays as a scene of its own, after a story scene at half-time (Unicorn, step 71200); 0 in the first half, after the match and in The Empire's. The clock starts at 0 in each half |
| `0x08B3D6E4`, `0x08B3D730` | The names of the two teams, ours first (16 bytes, the game's letters); +0x20 the team's number in `team.pkb`. A save can say `???` for ours: the scoreboard shows the number's picture |
| `0x08B3D6C4` | Not the clock, as once written here: 13, 20, 41, 46 at 3:33, 4:37, 6:19, 7:43 |
| `0x08B40F66` | Live chapter (as before) |
| `*0x08B1E4D8` | The play scene: +0x2C its main sub-scene, +0x30 the second one. **Open play** is main = `MainPlayAction` (vtable `0x00F3DEF8`) with second = `SubPlayAction11v11` (`0x00F3D9C8`) or `SubPlayActionMini` (`0x00F3F4F0`). A duel's menu (`SubPlayEncount`), the keeper's menu (`SubPlayShootGK`), a technique's cut-in (`MainPlayEvent3D`), a set piece (`MainPlayFormation`) are not open play. A shot from the kick-off spot showed main `0x00F3D6D4` |

## The statistics

`speedrun_game.cpp` reads the map every frame of an 11v11 match (`ie3_match::read_sample`) into the DS engine's
tracker (`frontend/match_stats.h`), with the same resource accounting as on DS:

| Statistic | From |
|---|---|
| Goals | The live score |
| Possession | Frames of open play with a holder, by his team; unknown until first measured, percentages sum to 100 |
| Passes | The ball let go and taken by a teammate |
| Balls won | The ball taken from the other team (a duel won, an interception, a loose ball) |
| Shots | A kicked ball reaching 64 units of the known rival keeper (place 1), a shot scene (main `0x00F3D6D4`, or the keeper's menu `SubPlayShootGK` `0x00F3D24C`: the team of the ball's last touch, +0x4C), or a goal |
| Saves | A shot then held by the keeper |
| Techniques | A player whose TP goes down (same roster actor) |
| TP spent | Sum of observed TP decreases for each actor. Identity uses the player and match-record addresses and the fixed name field, not his formation place, so replacements and TP recovery are excluded. |

A kick's flight ends after 240 frames of open play without a holder: a cut-in or a menu does not count, so a
shot shown in a cut-in and then caught is still a save (on the DS cartridges, where cut-ins are short, it changes
nothing). The 4v4 battles are not tracked (as before: the card and the Match page are for 11v11 matches).

The optional hidden training targets use the same observed goals and TP decreases as the DS games:
score twice, use three techniques, and score a goal within an observed cumulative 40 TP budget.
No data is persisted, no reward is granted; progress begins when the match is observed, so a late join
never credits earlier goals. A rewind, quick-state load or debug memory edit interrupts targets until
the next match. The existing card and pause statistics remain independent of these targets.


Seen in game (selection match, the bot playing ours, English menus): the `[stats]` lines (`NTR_STATS_LOG=120`)
followed the match: the kick-off shot caught by the rival keeper (the ball won 0-1), passes 1-5, balls won 1-3,
the rival's goal counted with its shot (0-1, shots 0-1), techniques 1-2, possession 13 % for the bot's side after
about 20 000 frames. The shot-scene rule (`shot_team`) came after that run: it is covered by `test_speedrun`, not
yet seen in game.

## The match difficulty

`game/match_ai.{h,cpp}`, the design of the DS engine's `match_ai.cpp`. `[game] match_difficulty` = `normal`, `hard`,
`expert` (`NTR_MATCH_DIFFICULTY` for a test), Pause › Game. On each frame of open play, in a match of 11 or of four, on the
game's thread, the place of some orders is written, only for rivals who are not the keeper and only in an ordinary run
(`0x0B`, `0x02`, `0x0E`, `0x2D`, `0x2F`):

| | Hard | Expert |
|---|---|---|
| Rivals sent onto our ball holder | 1 | 2 |
| Our forwards marked, goal-side | 3, at 26 units | 4, at 18 units |
| Rivals sent to a loose ball | 1 | 2 |
| Forwards running into space with their ball | 1 | 2 |
| Stats (+0x74), at least, of their own (+0x7B) | 110 % | 180 % |
| And at least, for their team's mean, of our eleven's own | 90 % | 150 % |
| And at least, their best shot of our keeper's save, their keeper's save of our best shot | no | 130 % |

They run at their own speed; the game's AI keeps its decisions (pass, shot, duel). Nothing is kept from a frame to the
next, and *Normal* writes nothing in the orders. The second line of the stats keeps a small team hard to beat for players of
level 99; the gaps between its players stay. The third (2026-12-26) is for a keeper or a striker far above his team; a shot counts as
0.8 kick + 0.2 guts and a save 0.8 guard + 0.2 body, the weights of IE1 and IE2 (not measured on IE3). What each rival had before
(his gear included) is remembered while the port runs, so a level lowered during a match gives it back. A savestate made
at a higher level and opened in another run: his own stats, found because five of the seven are exactly the level's. One difference with the DS: a rival whose gear already gives more than the
percentage gets nothing on top.

Measured on 2026-12-24, a friendly match of a finished save (our eleven's kick 71, theirs 19), whole matches played by
`tools/ie3_play/match.py`. The rivals' mean kick in play: normal 26 (their gear), hard 64, expert 85.

| Level | Goals for-against | Shots, ours-theirs |
|---|---|---|
| Normal | 3-0, 2-0 | 7-1, 4-3 |
| Hard | 1-1, 2-1 | 3-4, 5-5 |
| Expert | 1-3, 1-3 | 2-5, 1-10 |

Matches of four (2026-12-25): one random battle of Liocott Island from the same savestate, ten times a level, our side
played by `tools/ie3_play/mini.py`'s rules (first goal wins, 0-0 when the time is up).

| Level | Won | Drawn | Lost | Duels a match |
|---|---|---|---|---|
| Normal | 10 | 0 | 0 | 0 |
| Hard | 7 | 2 | 1 | 3.4 |
| Expert | 4 | 3 | 3 | 4.6 |

The field is read in the game, `0x08B44340` + 0xDC: its left, top, right and bottom, 20.12 (64, 25, 448, 375 in a battle).

### Legend, a trial

`match_difficulty = "legend"` in the settings file, or `NTR_MATCH_DIFFICULTY=legend`. Not in the menu, off by default.
`game/match_legend.{h,cpp}`, from the DS engine's `match_brain.cpp`: Expert's stats and duels, and the runs of the whole
team worked out again at each frame. Nothing is kept from a frame to the next.

- Ours have the ball: two onto the holder where they will meet him (three when they are two goals behind, or one in the second half), one on
  the way of the shot near the goal, the others in front of those he may pass to, the most dangerous first.
- Nobody has it: up to three run to where a moving ball can be caught.
- They have it: four or five get free within a pass of the holder, one to three stay behind (one in a match of four).

With `NTR_MATCH_HOLDER=1` only (it is no better, below), the rival who dribbles (order codes `0x18`, `0x19`) is asked at each frame what to do (`match_legend::decide`), done with the
game's own functions (`match_duel::holder`):

- He shoots when he is in range, has the angle, and the game's power formula gives him a chance: 12 %, or 60 % of the best
  of his team. Less is enough when they are behind late in the match, more is asked when they lead. The chance was right
  for the shots it was compared with (1.00: nearly all goals; 0.30: goals and saves).
- He passes when a team mate would do much more with the ball and nobody of ours reaches its way in time. When one of
  ours near him would likely win the duel, any better place is enough. A strong dribbler goes through, a weak one passes.
- Else, with such a man near, he runs to where he gains ground and meets nobody; with nobody near, the game's run goes on.

Left to the game: the keeper, a move the story imposes, and what it decides itself before a frame of ours. Not ported from the
DS games: the price of TP over the match and the habits of the player.

| Function | Arguments |
|---|---|
| SetAction, `0x00DFF0F8` | match, player, action (`0x1A` a pass, `0x1B` a shot, `0x18` a dribble), -1, run target or 0, kick target or 0, 0. Targets: two 20.12 |
| Shot target, `0x00D7AADC` | match, player, flags (`0x200`: no roll of his wish to shoot; 2: from anywhere), out. 0: no angle, too far |
| Shot range, `0x00E0072C` | match, player: 20.12, from the goal line; 120 for a player of the game. A shot from further, or without the angle, never met the keeper in a duel: he just picked the ball up |
| Pause after a pass, `0x00D77868` | match, frames |
| The AI with the ball, by place | module offsets `28d0c8`, `292314`, `292740`, `294570`, `294a88`, `2978c0`, `29b454` |

`NTR_MATCH_LOG=1` writes its passes and shots. Without `NTR_MATCH_HOLDER=1` the game's AI has the ball, as on *Expert*.

Measured on 2026-12-31: four story matches of 11 (chapters 8 to 11), four starts each, played by `tools/ie3_play/match.py`,
which never scored in them. Those of chapters 8 and 9 stop in the first half, at both levels.

| 16 matches a level | Expert | Legend |
|---|---|---|
| Goals of the rivals | 79 | 96 |
| Their shots | 150 | 149 |
| Their passes | 351 | 413 |

A match against a match, +1.1 goal, with a standard error of 0.4. It says the level is harder for a weak side. It does not
say how it is for a person: nobody has played it by hand.

Measured on 2027-01-01, the match of chapter 11 against the Demons, four starts a line, goals and passes of the rivals. « Even »:
our eleven played by the game's AI (bit 0x40 of the player's +0x8E, set in open play only), their stats raised to
85 at least, about the rivals' at these levels.

| | Against the bot | Even |
|---|---|---|
| Expert | 26 goals, 140 passes | 19, 112 |
| Legend | 23, 160 | 20, 96 |
| Legend, he passes as soon as a place is better | 22, 281 | 12, 326 |
| Legend, he passes when it gains much (the code kept) | | 15, 169 |
| Legend, he only chooses his shots | | 19, 124 |

Passes cost time, and a rival of these levels goes through most duels: the game's AI, which runs straight on, scores as much or more.

Trial accessibility option (`NTR_TRIALS=1`, default off) **Distinct match markers** applies
to the existing button-play indicators, even when the native HUD is off. A white chevron
marks the controlled player and a hollow diamond marks the already-computed pass target.
Each shape fits inside the actual rendered bottom screen or is omitted if it cannot fit.
No new player read, target calculation, commands or game rule are introduced.
The player with the ball gets no marker of ours: the game already draws its yellow arrow over him.

## The match shown by the port

`[video] interface = native` (Pause › Display › « Game interface » › New; `NTR_INTERFACE` wins). `game/match_view.{h,cpp}` reads the match once a frame, on the game's thread; `frontend/match_hud.{h,cpp}`
draws it over the field at the window's resolution; every colour and size is `kStyle` of `frontend/look.h`, the one file of the look (`kTheme` there is that of the pages). While it is on, the
field has the window alone in a match (a second window keeps the top screen). `NTR_MATCH_LOG=1` writes each choice.

The commands come from the game's own functions (Team Ogre Attacks!, Europe), so what a mod changes is shown as it is:

| Function | Arguments | Gives |
|---|---|---|
| `0x00DB2C40` | match, player, face, side, high, `u32 out[8]` | The commands in the order of the game's buttons, 0 for none |
| `0x00DB1BAC` | match, player, rival, command, face, side, byte match+0x2D4+team, `u32 *why`, long shot | Can it be taken; else why: 4 not enough TP, 5 a dribble or a tackle technique against a keeper in his box, 8 partners missing |
| `0x00DD9738` | technique record, player | Its cost in TP |
| `0x00DDF9F0` | `0x08B3D6C0`, player, command | How far the technique has evolved |
| `0x00DEF040` | `0x08B3D6C0`, player, slot of the technique (0-5), `u16 out[2]`, 1: on the pitch only | Finds the partners of a technique (their ids at +0x4E): the film's script asks for them through `0x00C7BDDC`, by the technique, so a film with partners stays black when its player has not learnt it |

`face`: 0 a duel, 1 a shot, 2 a shot on its way; `side`: 0 with the ball, 1 without; `high`: 1 for a duel in the air. Plain
commands: 1-3 Feint, Charge, Dodge; 10-12 Tackle, Sliding Tackle, Block; 20-23 Shoot, Chip Shot, Volley, Header; 30, 31
Catch, Punch. The technique table is `*(0x08B3D6C0 + 0x7D4)`, 36 bytes a record, as in `command.dat`.
The native choice shows the technique capability letter from byte 0x13 of the offered command only: B (bits 2 or 4), C (bit 8), L (bit 1, T in the French HUD). This is separate from growth, cost and the game's refusal; it gives no new permission or command.

The match is `*0x08B1E0C0`. A signed byte says which record is in use:

| Choice | Index | Table | Record |
|---|---|---|---|
| Duel | +0x19E | +0x200, 24 bytes | +4..+6 the ids of the ball's side, +7..+9 the other's, +0x12 bit 3 clear: in the air, +0x13 and +0x14 the two « Form » totals. The two face to face: `0x08B21204` (ball), `0x08B21208` |
| Shot | +0x19F | +0x1FC, 24 bytes | +0x0C who shoots, +0x0D the keeper, +0x0F bit 5: a long shot, +0x15 and +0x16 their totals |
| Shot on its way | +0x1A3 | +0x204, 48 bytes | +0x20 who chooses, +0x24 who shot, +0x28 the keeper |

The game waits for the player at these states and steps of the main scene (+0x0C, +0x0D; its touch handler, `0x00D3BE68`):
duel 11, 12; shot 13, 33 and 23, 73; shot on its way 19, 59. A command is taken with the game's own handler of its button,
`0x00D2FE28` (duel), `0x00D2DA34` (shot): (scene, 0x2D + place in the list). That of a shot on its way (`0x00D32EB0`) is the
end of another function, which the recompiled code has no entry for: there the button itself is pressed, its touch area
0x2D + place in the list, 0x03 to let the shot go, 0x2C for the next player who could act (`button_play::read_areas`).

A shot stops at a player on its way (`0x00D70AC4`, at the kick) when he is near its line, has the TP and a technique whose
`command.dat` byte 0x13 has 2 or 4 (he blocks a rival's shot) or 8 (he sends a team-mate's on).

The portraits are the game's own pictures, head and shirt (`game/portrait.h`), one made a frame at most, let go after the match.

The game's own frames under ours are left out (`game/match_hide.{h,cpp}`), only while ours are drawn. The band of the
score is a DS sprite (a 256 x 32 plate, two crests of 40 x 40 200 apart). The buttons of a choice, their plates and their text
are « windows »: pictures of the main program that `ina_main3ogre` (`+0x171570`) asks for one by one, through a pointer, with
`0x0016B864` (`*0x2B23B0`, screen, table, number); those of the field's screen are left out from the moment the choice is
ours until the game leaves it. The letters of a substitution are on layers of their own, drawn by `0x00164604`
(object, screen, layer): the field's are left out during a placement, a time-out and a substitution. A window's own picture
(the portraits of a challenge) comes right after it, from `0x001A1624`, and goes with it.

### Placement, time-out, substitution, figures

`Match::stage` says which screen of the main scene is shown:

| Screen | Class, state | What is read |
|---|---|---|
| Placement | `0x00F3F250`; `0x0E` free, `0x0C` waits for a touch | The touch areas: 0x01 kick off, 0x02 menu |
| Rival's substitution | the same class, 8 and 9; waits for a touch once +0x34 is down to 0 | The rivals' places (match record +0x57) against those before it: who went out, who came in |
| Time-out | `0x00F3EAE0`, state 7 | As the placement |
| Match of four: who comes | the placement's class, 7 | +0x40 how many, +0x50 their ids (a player's +0x4E); the order, and « new face », by the game's own windows: portraits 0x25 on, new 0x31 on |
| Shoot-out | `0x00F3CA20`, with a second scene `0x00F3C89C` | Of the second scene: +0x10 and +0x14 the goals, +0x18 the round, +0x1C ours and +0x21 theirs, five bytes each: 1 scored, 2 missed. Past the fifth round the five move on: they are the last ones |
| Figures at half-time and at the end | `0x00F4066C`, up to state 8, waits in 6 | The table below |

| Figures | Address |
|---|---|
| A team's, 16 bytes each | `0x08B3D6C4`: +0 frames with the ball, +4 and +6 its techniques, +0x0B its shots |
| Goals, 32 records of 16 bytes a team | match +0x1C4: +0 frame of the half (30 a second), +4 the scorer, +8 1, 4, 7 or 10 for a goal of half 1 to 4 |
| First and last goal of a team | match +0x1C8 + 4 x team, +0x1D8 + 4 x team (-1 none) |
| Which screen it is | match +0x19C: 8 half-time, 9 a draw after two halves, 10 between the two of the extra time, 11 a draw after it, 12 the end. The byte `0x08B40AE0` already says the next half while the page closes |

The buttons drawn by the port lie where the game has its own, so a click stays the game's. A substitution whose players
are not known (a match resumed there) keeps the game's screen, and so does a placement or a time-out with a button that is
not one of those above (a match of four adds 0x03, run away). The hand, T and TS (0x0E to 0x10) are sprites and stay the game's. The figures have two more
areas, 0x11 and 0x12, the lists of goals.

In a shoot-out only the kicks are ours, on the left: the game asks for the corner (0x23 to 0x25) on the field. 0x26 and 0x27
there are one button, technique or plain shot; the game also leaves them at a penalty, dead and not drawn (+5 of the window
is 0). While a kicker walks to the ball a run must not be asked of him: a penalty then waits for ever.

## The rivals' commands

`game/match_duel.{h,cpp}`, on *Hard* and *Expert*, as the DS engine's `match_ai_hooks.cpp`. In the game a rival takes a
technique on a roll, else one of the two plain commands at even odds, though one is 15 or 20 points stronger. The
routines which choose (module offsets): `28ab8c` duel, `287e70` shot, `282e10` keeper. They are called with a direct
`bl`, which can't be hooked, so the command is replaced in the table while the game waits for the player's.

| What | Where |
|---|---|
| The commands taken, ours then the rival's | `0x08B211F6`, two u16 |
| When the rival's is chosen and not read yet | main scene state, step (+0x0C, +0x0D): duel 11, 12; shot 13, 33 (23, 73 in the same code, not seen in game) |
| Duel in progress | match +0x19E (index), +0x200 (records of 24 bytes: +0 and +2 the commands played, +4 with the ball, +7 without, +0x12 flags) |
| Shot in progress | match +0x19F (index), +0x1FC (24 bytes: +8 and +0x0A the commands played, +0x0C shooter, +0x0D keeper) |
| Command table | `*(0x08B3D6C0 + 0x7D4)`, 36 bytes: +0 kind (5 to 8 a technique), +1 foul %, +4 TP, +6 power, +0x12 ball not held |
| Formulas | `*(0x08B3D6C0 + 0x7E0)`, 32 bytes: +4 the part the roll adds, in % |
| A command the story imposes | order +0x32; match +0x380 + team for a shot: left alone |
| Plain commands / techniques / TP cost / power | `0x00DB2C40` / `0x00D78158` / `0x00DD9738` / `0x00D7CF14` |

The command which wins most often is taken, against the two plain commands and the strongest technique of the
opponent (never the one the player is choosing). A technique has to be worth its TP. The state of the random numbers
(`0x08B21F88`) is put back after the questions. Three skills roll dice of their own in the power formula (bits 0x4000,
0x10000, 0x20000 of the player's +0x90): they are left out while it is asked.

Seen in two matches against Australia (*Expert*), with `NTR_MATCH_LOG=1`: duel 345 -> 1, then 1 in the duel's record;
shot 20 -> 249; keeper 433 -> 30 against our 21, then 21 and 30 in the shot's record. `NTR_MATCH_DUELS=0` keeps the
game's choice, to compare.

### The goal's film

A goal's word comes over a 3D scene (`0x00F3E58C`); `0x08B48922` (i16) is how far its light is from its own, -256 all black. The one
who scored is the last goal of the other team than match +0x1A9, once its record has the time shown. A shoot-out plays the same
film with no record of a goal: the band then says « Penalties » and the match's score, and names nobody.

After it, and some words of the scorer, the field asks for one of two buttons (`MainPlayAction`, state 0x3D): 0x1A watches the film
again, 0x1B goes on.

### The victory page

After a match won the main scene is `0x00F3F838`; +0x0C is its page: +0x0C the state (5 and 7: closing), +0x0D the step (0
counting, 1 waits, 2 says a technique learned, 3 done). Its second scene is `0x00F3F568`; +0x3C is what the match gives:

| Offset | What |
|---|---|
| +0x24, +0x2C, +0x30 | Experience, bonus for fair play, both together |
| +0x34, +0x38 | Motivation and friendship points |
| +0x3C, +0x3E | u16: how many are filled; then three u16, the items (0 none) |
| +0x44 | How many members; from +0x48, 0x30 bytes each: +0 id (a player's +0x4E), +4 experience before, +8 the techniques learned (u32), +0x18 how many |

A level is one more than the thresholds reached, out of 98 u32: `*(0x08B3D6C0 + 0x7F0)` + 0x188 x way, where way is the player's
+0x4C (0, 0x38 and more: way 1); the way named by the byte +0x87E of the rules is at +0x4EC of them instead. The game's roster keeps the experience of before until the page closes. The game waits for A
three times, on its page as on ours. A match of four that is lost has no page: the field comes back (`0x00F3E4F0`) and a dialogue says the points lost.

The words at the end of a match of four are sprite 1 of the field's screen, a 320 x 32 picture.

## The marks on the pitch

`[video] ground_marks` (off, shown with `NTR_TRIALS=1`): a technique of fire, of ice, or a strong shot leaves burnt grass,
ice or torn turf where the ball is, and a trail behind the shot. Flames and frost last three seconds, the trace thirty, in
the match's time. The rules are the DS engine's (`game/ground_marks.h`); the match is only read, never written.

| Where | What |
|---|---|
| `0x08B2D3FC` | The film the event scripts play, by its number: 100xxx and 104xxx a shot, 101xxx a dribble, 102xxx a block, 103xxx a save, 12xxxx a goal; 0 none |
| `0x08B1E3E4`, +4 | What the small screen's left and top show of the pitch, whole numbers, in its pixels (the ball's unit) |
| `*(0x08B3D6C0 + 0x7D4)` | The techniques, 36 bytes each (`command.dat`): +6 the power, +0x1C the film, +0x20 the film of the one on a ball already shot |

Drawing (`video/pitch_marks.h`) goes through the game's own path, so both renderers show it:

- **Small screen**: the pitch is the first pieces drawn with the flat projection of 256 x 192, all with one model matrix. The
  marks are painted when that matrix changes, before the players. They are placed by the pitch itself, because the view read
  on the game's side can be a frame ahead of the picture.
- **Large screen, in the film**: the ground is at the height 0, y up. The first flat shadow (a model scaled the same on x and
  z, no depth written) says where the technique happens, and the marks are painted right before it, with the depth test. The
  stadium itself can be moved from one film to another (`Fireball Head`), so it says nothing.

## Still to find

- The other decisions (pass, shot), the half-time side change in the map (the keepers are read live, so the statistics follow it).
- *Bomb Blast* / *Lightning Bolt* (`inazuma3` tree) and the Japanese cartridges: not measured.

## The stadium

`logic/fieldinf.dat` holds the 148 stadiums: rows of `0x180` bytes from offset `0x480`, with the pitch's name (7
letters, `mf15g01`), the name of its stage at `+0x10` and the stadium's name at `+0x90` (Shift-JIS). During a match
(scene `0x08B1E465` = 2) the row played in is at `0x08B44340`. Changing that row of the file through a local mod opens
any stadium in the first 4v4: this is how the pitches of `daylight::pitch_of` were looked at.
