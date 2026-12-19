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

Commands go to `ctl/cmd` (`hold a 3g`, `hold up+left 20g`, `tap x y 4g`, `wait 30g`, `shot name`, `state save 2`,
`state load 2`, `rewind 30g`); screenshots land in `ctl/<name>.png`. Quick saves go to `data/savestates/`.

## Scripts

| Script | What it does |
|---|---|
| `ie3lib.py` | Shared helpers: `send()`, `get_state()` (chapter, story step, map, task, match score), `log_state()` |
| `state.py` | Prints the live state (manager, chapter, step, map, task, score) |
| `boot.py` | From the logo to the field |
| `nav.py cmd… shot` | Sends a few commands, then a screenshot |
| `walk.py dir:frames… shot` | Walks in 20-frame steps and flees random battles |
| `goto.py [rgb\|abs:x,y] [steps] ["dx,dy;…"]` | Walks toward a minimap marker (purple exit arrow by default) or a fixed minimap point, through waypoints |
| `adv.py` | Presses A through dialogue until the story step changes |
| `match.py [seconds]` | Plays any match with the bot, without touching the score |
| `flee.py` | Runs away from a random battle |
| `save_now.py [copy]` | Saves from the field and copies the save file |
| `state_check.py [slot] [frames]` | Quick save, play on, quick load: checks the game goes on exactly as before (same picture, same state), then holds rewind |

## Match rule

At most 2 games per story match. Game 1: the bot plays honestly. Game 2, only if needed: the bot plays again, and
if it is still level or behind in the second half, `ie3lib.force_home_plus1()` puts Raimon one goal ahead. Write it
down in the project log.

## Story route notes

- Chapter 2, "Search for Travis's records in the FF building": on the city map pick the Japan icon (right, then
  down), then Southern Tokyo, then Football Federation Building. In the lobby the archive door is only visible after
  turning the camera (L/R).
