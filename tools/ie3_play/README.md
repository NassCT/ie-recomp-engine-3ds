# IE3 play tools

Small scripts that play Inazuma Eleven 3 headless to test the port through the story. They drive a running
`ie3_eur` through its control folder and read the game state from its memory. They hold no game data:
each player uses their own cartridge, and saves stay out of the repository.

## Start a session

```sh
export IE3_PLAY_SESSION=$PWD/ie3-session        # any folder outside the repository
mkdir -p $IE3_PLAY_SESSION/ctl $IE3_PLAY_SESSION/data
YW2_HEADLESS=1 YW2_FIXED_CLOCK=1 YW2_CONTROL=$IE3_PLAY_SESSION/ctl SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy \
  build/ie3_eur --play <your cartridge> --data-dir $IE3_PLAY_SESSION/data &
echo $! > $IE3_PLAY_SESSION/pid
python3 tools/ie3_play/boot.py          # title screen -> continue -> field
```

A game started on a control folder whose `ctl/cmd` already has lines replays all of them: start every new
process on a fresh `ctl/` folder. A quick save stores its paths relative to the data folder, so loading
another session's quick save keeps writing in-game saves into the current session's `data/` (quick saves made
before this fix still point at the folder of the session that made them).

Commands go to `ctl/cmd` (`hold a 3g`, `hold up+left 20g`, `tap x y 4g`, `wait 30g`, `shot name`, `state save 2`,
`state load 2`, `rewind 30g`, `ff 600 4`: fast forward ×4 for 600 VBlanks, `poke 8B40AE8 2`: a byte of the game's memory, `wshot name`: the window with our overlays, `photo name`: a photo of the photo mode, with `NTR_PHOTO_REPLAY=1` and a window, `menu speedrun name`: a pause menu page during play, both with a window only, `sky night snow`: the hour and weather of the hidden trial (`NTR_TRIALS=1`), `console`: the console's picture and back, as F10 (`NTR_TRIALS=1`), `drawlog name`: the draws of one frame, written in `ctl/<name>_draws.txt`, `draw 0` / `draw 1`: stop and resume drawing the game's pictures, several times faster without a graphics card; wait a few `g` after `draw 1` before a shot; a text or a picture the game prepared while drawing was off stays blank until its screen is opened again); screenshots land in `ctl/<name>.png`. Quick saves go to `data/savestates/`.

Without a local build of the runtime: take the Linux kit of the branch's Build run (`gh run download`), link the
objects of an earlier local build of the game (`build/CMakeFiles/ie3_eur_code.dir`, unchanged as long as the
recompiler is) with the kit's `sdk/module.c` and `sdk/arm_ops.c` into `ie3_eur.so` (`cc -shared`, only
`clockwork_module` exported), and put it next to the kit's `clockwork`.

## Scripts

| Script | What it does |
|---|---|
| `ie3lib.py` | Shared helpers: `send()`, `get_state()` (chapter, story step, map, task, match score), `log_state()`, `set_score()`, `force_home_plus1()`, `formation_swap()`, `read_u32()`/`write_u32()`, `set_friendship()` |
| `state.py` | Prints the live state (manager, chapter, step, map, task, score) |
| `boot.py` | From the logo to the field |
| `nav.py cmd… shot` | Sends a few commands, then a screenshot |
| `walk.py dir:frames… shot` | Walks in 20-frame steps and flees random battles |
| `goto.py [rgb\|abs:x,y] [steps] ["dx,dy;…"]` | Walks toward a minimap marker (purple exit arrow by default) or a fixed minimap point, through waypoints |
| `adv.py` | Presses A through dialogue until the story step changes; stops on a 4v4 battle (leave it to `match.py`) |
| `match.py [seconds] [--swap X,Y:MOVES] [--game2]` | Plays any match with the bot until it is over (back on the field, or on the title screen after a lost story match). `--swap`: the swap to make on the half-time formation screen when the game asks for given players. `--game2`: the second game of a story match (match rule below) |
| `swap.py X,Y:MOVES` | Swaps two players on the formation screen shown now, then B (Finish) |
| `flee.py` | Runs away from a random battle |
| `save_now.py [copy]` | Saves from the field and copies the save file; tries the menu sequence up to 3 times, with longer waits, until the file's save counter goes up (the pause menu opens late right after a scene) |
| `talk_all.py [max]` | Walks to each person shown on the minimap (small blue dots) and talks to them, until the task text or the story step changes: for steps where the walkthrough does not say who moves the story on |
| `atmosphere_check.py --help` | Recreates the two actual Mark’s Street/House project test quick-states on one trial build, then captures default/sunset/fog from the same camera. Uses private output only (see `docs/IE3-PARITY.md`); GPU results require an active GPU renderer. |
| `state_check.py [slot] [frames]` | Quick save, play on, quick load: checks the game goes on exactly as before (same picture, same state), then holds rewind |
| `card_loss.py <ie3_eur> <game.3ds>` | The graphics card stops answering (`lost_card.c`, between SDL and Vulkan): the game must go on from the same moment, with the card, then without it. Its own games, Linux, any Vulkan driver |
| `faults.py <ie3_eur> <game.3ds> ...` | What can go wrong around the game: gamepad, display, sleep, settings, full or read-only disk, card lost while saving, sound (`faults.c`). Linux |
| `doors.py` | Lists the exits and building doors of the loaded map: destination map id (e.g. `mr02i05` = Rai Rai Noodles, a door of the Shopping Arcade `mr02b09`) and world point of the door |
| `maze.py <cartridge> X Z [seconds]` or `maze.py <cartridge> <map id>` | Walks to a world point, or to the door of that map, through a maze (Condor tower): plans the way on the minimap picture of the player's cartridge, whole even where the game shows it in the dark. With `-` for the cartridge, Mark learns the walls by being stopped: short ways outdoors, not the long loops of a forest |
| `mini.py STRIKER [seconds]` | Plays a match of four with one striker (e.g. `Axel`): the others pass to him, he runs up and shoots. For "first goal wins": `match.py` shoots from too far there. Heal the team first (the blue light of a map): FP and TP spent in a match stay spent, even after a defeat. With `IE3_PLAY_STRIKER=Axel`, the walking tools play the random battles this way instead of fleeing |
| `find_score.py [--watch]` | Lists the heap bytes that count up from 0 during a battle, the last to change first (where a score is kept); with `--watch`, beside `match.py` |
| `watch_score.py [seconds]` | Prints each change of the live score pair and of the match scene, read every 3 ms, beside `match.py` (only reads) |
| `match_state.py [seconds] [interval]` | Prints the match being played from its memory: the ball, its holder, every player's team, formation place, FP, TP and position (`docs/IE3-MATCH.md`; only reads) |
| `xref.py <lo> [<hi>] [--gen <dir>]` | Lists the code of `ina_main3ogre` that uses a global: the literal-pool words pointing into the range and the instructions that load them, from the recompiled C (`build/generated-ie3_eur`) |
| `story.py <cartridge> <chapter> [from step]` | The way through the story, read from the player's own cartridge: step, map, who to talk to and where (world X, Z), the event and its first words. Start here when a step does not say what to do. Needs no running game |
| `visit.py X Z [seconds]` | Walks to a person at a world point (from `story.py`), going round what is in the way, talks and pages through the scene until the step or the map changes. `visit.py - - 60`: only pages |
| `tour.py <cartridge> [--to STEP]` | Plays the story on alone from the session's place, step after step: puts Mark next to each person (an exit written in the map's list), talks, pages, plays the matches with `match.py --game2 --stylus`. Step 51200 (shop, west bridge, fountain) is to be finished by hand when it stops there: walk across the bridge to x -21, then round the person who stands before the fountain, from its left. The future street of the Ogres (step 10040) is to be walked: put there by the robot, the game stopped on a null pointer (`tour.py` does not know this: do not start it there). Stops where the game wants given players on the formation or team screen. The walks between two places are not made |
| `training.py [seconds]` | Plays a course of a training centre: opens the chest or plays the match of each room, then takes the next door. With `IE3_PLAY_STRIKER`, its small matches go to `mini.py` |
| `walkxy.py [X Z [tol]]` | Walks Mark to a world point of the map, fleeing random battles; with no point, prints Mark's position. Known points (Rai Rai Noodles door, Raimon gate exits) are in its docstring |

## A gamepad without a gamepad: `virtual_pad.c`

SDL's virtual joystick, plugged into the running game from outside: a script plays through the same code as a player's
pad (events, bindings, icons). Linux, with the shared SDL3.

```sh
cc -shared -fPIC -O1 tools/ie3_play/virtual_pad.c -o virtual_pad.so -lSDL3 -lpthread
VPAD=pad.txt VPAD_TYPE=xbox LD_PRELOAD=./virtual_pad.so build/ie3_eur --play dump/ie3.3ds
echo "press a 100" >> pad.txt       # also: axis leftx 1 800, wait 500, unplug, plug
```

`VPAD_TYPE` is `xbox`, `ps5` or `switch`; `pad.txt.done` holds the number of lines done.

## Who reads or writes a global: `NTR_WATCH`

Start the game with `NTR_WATCH=08B44328:w` (`<hex address>[+<hex size>][:r|:w|:rw]`, comma-separated, at most 8) and
`NTR_WATCH_LOG=<file>`: each access of the guest code to the range is logged with the recompiled function that made
it (`ina_main3ogre+0x10e7b8 (guest 00d797b8, +0x4cc)`) and, for a write, the word before and after. Host copies
(a quick save loaded) show as `host 0x…`. Linux x86-64 only; rewind's write tracking is off meanwhile, and a watched
page that the game uses a lot slows it down. `NTR_WATCH_MAX` caps the lines (200 000).

## Formation screen

The buttons tell its mode. Choose mode (A Choose, Y Commands, B Finish): a touch puts the cursor on a player, A picks
him up. Carry mode (A Confirm, Y dimmed, B Back): the d-pad carries him, A swaps him with the player under the cursor.
The screen opens with Y dimmed, where A gives the Choose mode and B would leave the screen. `X,Y:MOVES` names a swap:
the field player at touch X,Y, then the d-pad moves (`right,right` from the top right forward reaches the first bench
player). `ie3lib.formation_swap()` reads the mode from a screenshot first.

## Score

The live score of an 11v11 match is at `0x08B40AE8` (Raimon) and `0x08B40AE9` (opponent). The pair at
`0x08B3D6DD`/`0x08B3D6DE` (`lt` in the logs) belongs to the match's logic object and lags: it misses goals.
`ie3lib.set_score()` writes the real one (for tests of the port: a quick defeat, for example). A 4v4 battle uses the same live
pair: in a random battle (chapter 3, Raimon Gate) Raimon's goal made it 1-0 there (2026-12-20), but two other random
battles won by the bot ("Score the first goal!") left it at 0-0. On 2026-12-20 the same first-goal battle (chapter 3,
Raimon Gate, The Onion Bags, played from one quick save) was won three times; the pair stayed 0-0 each time, read every
3 ms from kick-off to the results screen in one of them (`watch_score.py`), at each scene change and on the results
screen in the other two. Between kick-off and the results
screen, no byte of `ina_main3ogre`'s data counts the goal except `0x08B3D6DF` (0 to 1: the result, it seems) and the
battle records at `0x08B40ADD`, `0x08B40AED` (0 to 1) and `0x08B40AE0` (+1): a first-goal battle ends on the goal
without counting it, so 0-0 is what it shows until it ends. Which battles write the pair (the Tough Tacklers one did)
is not known yet. `find_score.py --watch`, started beside
`match.py`, lists the bytes of the heap that count up during a battle, to look for such counters. On the 4v4 screen before kick-off, `match.py` touches Start: in the middle for a random battle (Run away, Start,
Menu), at 90,220 for a story battle (Start and Menu only), found from a screenshot (`ie3lib.mini_start_touch()`).

## Friendship Points

Prestige and Friendship Points are u32 at `0x08B40F30` and `0x08B40F34` (save file: `0x4E8`, `0x4EC`), the values the
pause menu shows. Friendship Points pay for recruits on the Connection Map (Direm costs 65), and running away from a
random battle loses some. `ie3lib.set_friendship()` sets them when the bot cannot earn a cost the story needs (owner
decision, like a score correction): set exactly the cost, and write it down in the project log.

## Match rule

At most 2 games per story match. Game 1: the bot plays honestly. Game 2, only if needed: the bot plays again, and
if it is still level or behind in the second half, `ie3lib.force_home_plus1()` puts Raimon one goal ahead. Write it
down in the project log.

## Story route notes

The full route, step by step, is in the project repository (`docs/ie3-histoire.md`). Chapter 5 notes below.

- Chapter 5 (Liocott): random 4v4 battles are very frequent on the island maps; `match.py` wins most of them ("Score the first goal", "Gain possession"), and they do not move the story on.
- Chapter 5, 51200 "Head for the clothes shop in the English camp!": the shop is **G-Mart** (orange icon, Empty Plot, north of Fountain Street, door at world x 4.7, z -4.1), not Kool Kit. Talk to the red-haired clerk at the counter (up the left side); the scene is long (`adv.py` may need more than 15 minutes). Then walk back to Fountain Street: the fountain scene gives 51500.
- Chapter 5, 51500 "Go back to camp and practise until the party!": not solved yet. Tried: the pitch flag and training spot, everyone on the dorm map and in the dorm ground floor (`talk_all.py`), the dining room, and several random battles won. The upper floor of the dorm could not be reached. A walkthrough says "talk to Paolo in the Japanese area": try the Shopping Area (`mr22b01`) next.

- Chapter 2, kick-off against Australia: before the match, `swap.py 120,58:right,right` (Hobbes to the bench, Froste
  on); at half-time the game may ask for Hobbes back: `match.py --swap 120,58:right,right`. A lost story match sends
  the game back to its title screen (it restarts itself; the engine does it in place).
- Chapter 2, "Search for Travis's records in the FF building": on the city map pick the Japan icon (right, then
  down), then Southern Tokyo, then Football Federation Building. In the lobby the archive door is only visible after
  turning the camera (L/R).
