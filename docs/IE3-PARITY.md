# IE3 pause menu parity with the DS games (IE1, IE2)

The owner's rule: « IE3 se fait comme IE1 et IE2 ». The pause menu, the settings and the port's
features are the same as in the DS engine, at the same place and in the same style; a difference
is a defect, unless the 3DS makes it meaningless. This page compares the two menus page by page.

Sources compared (2026-12-21, Display and the yellow frame again on 2026-12-23):

- DS engine: `runtime/ui/ui.cpp` (pages), `runtime/src/host.cpp` (shortcuts, notices, title),
  `runtime/src/config.cpp` (defaults), `runtime/ui/lang/*.tsv` (texts);
- IE3: `runtime/src/frontend/pause_menu.cpp`, `settings.cpp`, `ie_config.cpp`, `sdl.cpp`,
  `runtime/src/frontend/ui/ui_lang_*.h`.

Status: **same** (nothing to do), **fixed** (fixed in this pass), **left** (a gap still open),
**3DS** (does not apply to IE3, with the reason), **IE3 only** (IE3 has more than the DS menu).

The six languages follow `docs/glossaire-i18n.md` (the project's validated glossary, checked by
`tools/tests/test_i18n_glossary.py`). Where the DS catalogue departs from it (see the last
section), IE3 keeps the glossary's word: the DS side is the one to fix.

## Left column and frame

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Title « Pause », then the game | title · place (Discord place) | title only | fixed | « Team Ogre Attacks! · Écran titre »: the place in the menu's language, from the same source as Discord (`pause_menu::set_place`) |
| Resume, GAME / SETTINGS groups | yes | yes | same | |
| GAME pages | Quick saves, Match (after a match), Speedrun (timer on) | same | same | Achievements come last, under EXTRAS |
| SETTINGS pages | Display, Sound, Controls, General, Mods | same order | same | |
| Restart, Quit, their questions | yes | yes | same | same texts |
| Rail (narrow window: icons only) | yes | yes | same | |
| Page title, subtitle, « Restore this page » | yes | yes | same | same subtitles (« The 3DS buttons… » for Controls) |
| Yellow frame around the focused item | only after an arrow, Tab or a gamepad; the mouse takes it away | same | fixed | opening the menu with a key shows none (`frontend/nav_ring.h`) |
| Footer keys, « Saved automatically » | yes | yes | same | |
| Footer « Could not write the settings file » | yes | yes | fixed | `Settings::save()` records a failed write (`write_failed`); the footer says it in red |
| Online menu (players, friends, chat) | IE1 only | none | 3DS | multiplayer is IE1 first (owner, 2026-12-11) |

## Display

Since 2026-12-24 a choice of three or more is a list that opens, in both engines, and the interface choice
left the menu. Since 2026-12-25 nothing else is left out to make the page shorter (owner): what most players never need is
under Advanced.

Since 2026-12-23 the page has the DS page's three parts, in its order and with its words (DS branch
`night-display`): the picture, the screens, then what most players never need.

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| **PICTURE** 3D resolution | Auto, DS original, 512 × 384… up to ×8 | Auto, Original 3DS, 800 × 480… up to ×8 | same | same help and same largest size |
| 3D drawn by (processor / graphics card) | yes | none | 3DS | IE3's 3D is drawn by the graphics card; Renderer is the only choice |
| Edge smoothing | Off, SMAA, Strong (graphics card) | Off, SMAA | 3DS | `post_aa = smaa`; an older `fxaa` becomes `smaa` |
| Texture smoothing | yes, off at first | yes, off at first | same | off keeps the characters of the towns sharp; on is the 3DS's own look |
| Screen filter, HD textures | under Advanced | under Advanced | same | |
| Pictures per second (Original, Smooth, Unlimited, 30 at most) | yes | yes | same | was « 3D at 60 fps » and « Frame rate »; still kept in `interpolate_3d` and `fps_cap` |
| Game font | Original, Modern | Original; Original, sharp (default); Modern | 3DS | `ds`, `game_hd`, `sharp`: the 3DS's letters have clean outlines of their own, the DS's do not |
| Camera zoom | 60–100 %, 100 by default | same | fixed | IE3 started at 90: an older file's 90 becomes 100 once (`zoom_starts_at`), another value stays; see below |
| HUD size | none | removed | fixed | see below |
| Upscaling (FSR 1) | removed | removed | fixed | the key leaves an older file at its first save |
| Live preview of the picture | yes | yes | fixed | the frame the menu opened on, drawn again as photo mode does (`video/gx_capture.h`, `frontend/display_preview.h`); same keys and texts (a match is flat on the 3DS: the page says to open it in a town). Seen in the game on Linux (Vulkan and software renderers); not yet on Windows. No « too much for your PC » remark: the time to replay a frame is not the game's |
| **SCREENS** Display mode, Widescreen, Second window, Screen layout, Window size, Pixel-perfect | yes | yes | same | the second window has the top screen on IE3, the bottom one on DS (the one the main window leaves); layout only with Widescreen off; Window size and Pixel-perfect only where they act |
| Small screen: place, size, side | removed | removed | fixed | the mouse does it: right button held to move, wheel for the size, double right click to put it back; kept in `pip_spot`, `pip_x`, `pip_y`, `pip_size`. The yellow sentence stays right under Widescreen |
| Small screen on / off | none | removed from the menu | fixed | `pip = false` is still read (the launcher has the switch); « Restore this page » shows the small screen again |
| Small screen out of the way: up during a dialogue, the field's menu, a match's commands; 4:3 menus beside it | yes (2026-12-23) | yes | fixed | `SmallScreenLift`, `raised_pip`, `beside_pip` (`screen_layout.h`); what is open is read in the game's memory (`button_play::reading`). IE3 hides an empty small screen at once, the DS fades it |
| Match display and pages drawn by the port | off, code kept (`NTR_INTERFACE`) | off, code kept (`NTR_INTERFACE=native`) | same | the console's own screens are the only interface offered; see `IE3-MATCH.md` |
| **ADVANCED** VSync, Renderer | yes | yes | same | no Direct3D 12 on IE3 yet |
| 3D test | yes | none | 3DS | compares the DS's two ways of drawing the 3D |
| Performance benchmark | removed from the menu | last row of ADVANCED | IE3 only | the « benchmarker » achievement asks for it; Auto makes it useless otherwise |
| Phone layout, touch controls | Android | none | 3DS | no IE3 Android build yet |

**HUD size did nothing** (checked in the game, 2026-12-23, at 60, 100 and 120 %). It came with the
engine for another game, whose 2D panels sit on the edges of a top screen in 3D. IE3 has no such panel:
the top screen of a town has the bag, the bubbles and the dialogue box, which stay as they are; a match is a flat picture on the bottom
screen. A town, a dialogue and a match look the same at the three sizes. The option is gone and
the size stays 100 %; an older `hud_size` is ignored, then leaves the file.

**Camera zoom works in the towns only, with Widescreen on**: the 3D is drawn smaller about the middle of
the screen, so more of the town shows. The field of a match is flat: nothing changes there. Its limit: the
marks the game places over the 3D (speech bubbles) stay where they were, so they leave the character's
head, more so near the edges. The DS engine changes the game's own
camera instead (its `GRAPHICS.md`).

## Sound

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Volume, Mute, Mute in the background | yes | yes | same | volume 35 by default |
| Sound smoothing (Off (DS), Linear, Cubic) | yes | no | 3DS | the 3DS DSP chooses its own interpolation per voice; the DS option emulates the DS mixer's lack of it |
| Native sound (test), Music reverb | yes | no | 3DS | they belong to the DS sound engine being rewritten |
| Mono audio, Audio buffering | no | removed from the menu | fixed | same menu in the three games (2026-12-25); `[audio] mono` and `latency` of the file still work |

## Controls

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| DEVICE: Button icons, Device to set up, Keys by their place | yes | yes | same | |
| Console diagram and buttons | DS BUTTONS | 3DS BUTTONS | same | 3DS buttons (ZL, ZR, Circle Pad) |
| TOUCH SCREEN: stylus cursor, speed, acceleration, Touch, Tap, notes | yes | yes | same | |
| The player's keys and buttons in the dialogues, tutorials and menus instead of the stylus | yes | no | fixed | same look and words; [`CONTROL-WORDS.md`](CONTROL-WORDS.md) says what stays |
| Playing the matches with the buttons (player run, pass, shot, duels, techniques, help strip) | yes | yes | same | « Play with the buttons » (`[game] button_play`) turns it off; [`BUTTON-PLAY.md`](BUTTON-PLAY.md) lists what still needs the stylus |
| Shortcuts | SHORTCUTS, QUICK SAVES, SCREEN AND PICTURES | same | same | three groups instead of one long list (2026-12-24) |
| « Report a problem » (F8) | yes | no | fixed | `[dump]` lines in the session log (frame, place, loaded modules, guest threads) and a screenshot, as the DS's `debug_dump` |
| Shortcut help lines | only fast-forward, Auto-A, rewind, quick save / load, pause, report | also menu, fullscreen, screenshot, swap | fixed | the four extra lines removed |
| ONLINE shortcuts | IE1 online | none | 3DS | multiplayer is IE1 first |
| Default keys and buttons | Esc, Tab, F2, F, F3, R, F5, F9, F6, F7, F12, F11, P, F4, F8; R2 fast-forward, L2 rewind, sticks Touch / Tap | same | same | F10 and G do nothing while photo mode and replays are off |
| ZL / ZR on the triggers | none | none (keys 1 and 3 only) | fixed | IE3 never reads ZL / ZR: they come from `ir:rst` (Circle Pad Pro, New 3DS), which the game does not open (its `code.bin` names only `hid:USER` and `hid:SPVR`); the triggers are rewind and fast-forward only |

## General

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| PORT FEATURES: fast-forward speed, rewind, rewind length | ×4, on, 30 s | same | same | |
| Language (menu) | 6 languages, own names, then the community ones | same | same | |
| Language help | « the game's own text stays in the cartridge's language » | same sentence | fixed | wrong on IE3, where the game's language is chosen: « The game's own text follows Game language » |
| Community languages of the menu (Brazilian Portuguese, Polish) and their credits | yes (2026-12-22) | same | fixed | from the same files, the DS engine's `runtime/ui/lang/*.tsv`: `tools/ui_lang_community.py` makes the headers (run it again when a translator updates a file); what only IE3 says is not in those files and shows in English |
| Game language | none (DS cartridges have one language) | « Console language », EN FR DE IT ES | fixed | renamed « Game language », languages by name in the Language row's order, help with the Auto rule (owner, 2026-12-21) |
| Achievement notifications | yes | yes | same | |
| Text speed (As in the game, Fast, Instant) | yes | no | fixed | same key `[game] text_speed` |
| Discord | always on, no option | same | same | |
| ACCESSIBILITY: colour filter (protanopia, deuteranopia, tritanopia), strength 25–100 % | yes (2026-12-22) | yes | fixed | same daltonization (Fidaner shift on the Machado 2009 matrices, `frontend/accessibility.h`), on the finished screens: a shader pass on the GPU renderer (`video/post/shaders/a11y_color.frag`), the CPU on the software renderer's frames when the window has no shader passes (OpenGL, Direct3D 11); checked in game against the CPU maths (at most 1 level apart, both paths) |
| ACCESSIBILITY: menu size 75–200 %, high contrast | yes | yes | fixed | same rules: below 100 % the frame shrinks, above it fills the window (side menu as icons when it no longer fits); the notices follow; plain black frame, brighter text, thicker outline |
| ACCESSIBILITY: reduce flashes | yes | yes | fixed | a rise of the mean brightness of more than 0.06 per frame is held to 0.06 per new frame of the screen; GPU: `a11y_luma.frag` keeps the state in a 1×1 target (no read-back); checked on the opening: largest rise per frame 0.212 → 0.064 |
| ACCESSIBILITY: press instead of hold | yes | yes | fixed | fast-forward and Auto-A keys and buttons switch on a press |

## The launcher's Settings

One page for the three games (`src/pages/settings/Display.tsx`, `Advanced.tsx`), read on 2026-12-23. *Advanced* there
is about the launcher (make the game again, logs, diagnostic mode, warning for another version's save) and is the same
for every game. The picture options most players never need are in *Display*, folded under « More picture settings ».
To follow the new Display page, in the launcher: FXAA, FSR 1, Soft and Sharp go (a file that still has them loads), the
fold takes the name *Advanced* and holds VSync, Frame rate and Renderer, and for IE3 the small screen's switch and side go.

## Mods, quick saves, achievements

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Mods page | list of mods with options | same | fixed | the DS `settings.json` and `[mod_settings]`; a choice picks the mod's `options/<option>/<choice>/` files (`docs/MODS.md`), applied at the next start (the page says so) |
| Music mods (`music/<track>.wav`) | yes | yes | same | IE3's streams are the DS games' SAD files: a mod's WAV is encoded to a SAD the game plays itself (`docs/MODS.md`, Music) |
| Game data tools (`ie1_data.py`, `ie2_data.py`: players, techniques, teams to JSON and back as a mod) | yes | yes | fixed | `tools/ie3_data.py` (2026-12-22): players with FP, TP, stats and techniques (hidden `unitstat.dat` decoded), techniques, teams; checked in game (`docs/IE3-DATA.md`); names the game shows as pictures redrawn by `tools/ie3_images.py` (`docs/IE3-IMAGES.md`, checked in game). Not yet: items, shops, matches, formations' points, text |
| Seeded randomizer | yes | yes | fixed | `ie3_data.py randomize --seed N`: techniques of the same kind, elements, stats, powers; checked in game |
| Quick saves: 6 slots, Save / Load / Erase, questions, notes | yes | yes | same | |
| Achievements page | yes | yes | same | |

## Photo mode and goal replay (DS: 2026-12-22, `docs/features/PHOTO-REPLAY.md` of the DS engine)

**Off since 2026-12-24 in the three games** (owner): no page, no shortcut, no notice, no input log. The code stays;
`NTR_PHOTO_REPLAY=1` switches it on for tests. What follows describes it when on.

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Pause › Photo page (« Photo & replays »): open photo mode, photo size, the replay's entry and settings | yes | yes | fixed | same place (GAME, after Quick saves), same texts in the 6 languages; `[photo]` keys as on DS (`size`, `replay_offer`, `replay_seconds`, `replay_speed`) |
| Shortcuts `photo_mode` (F10) and `goal_replay` (G), rebindable in Controls | yes | yes | fixed | |
| Photo mode: frozen picture, our overlays hidden, panel (look, touch screen, size), PNG in the screenshots folder | yes | yes | fixed | `<stem>-photo-<date>-<time>.png`; looks with the DS's maths (`frontend/photo_look.h`) |
| Photo size ×1–×4 | 3D drawn again at ×N (up to ×16) | the frame drawn again at ×N | fixed | the 3DS renderer goes up to ×4 (1600 × 960): ×N of the Display page's resolution, at most that. The frame's GPU work, kept when photo mode opens, is played again at that size (below) |
| Photo mode: free camera (turn, pan, move, tilt, zoom; mouse, keys, gamepad), « 2D elements drawn in 3D » | yes | yes | fixed | same CAMERA section, keys and texts. Where the picture is 3D: the towns and the technique films. The field of a match, the duels and the dialogues are flat pictures on the 3DS: there the panel keeps the look alone |
| Photo mode and replay with a gamepad alone | the sliders need the mouse; the replay's texts name the keyboard | D-pad: settings of the panel; texts with the gamepad's buttons | IE3 only | to bring back to the DS engine. Same buttons as on the DS: south save / pause, east back, north reset, west panel |
| Goal replay: offer after a goal (5 s, G), menu entry, 6 / 10 / 15 s before, 100 / 50 / 25 %, Space pause, Up / Down speed, Esc / B back, the match then goes on as it was | yes | yes | fixed | goal = the live score `0x08B40AE8` / `0x08B40AE9` adding up to one more in the Play scene (11v11 matches, and the 4v4 battles that count their goals there); replays are silent on IE3 (a state comes back every 4 frames) |

How IE3 does it (`frontend/goal_replay.{h,cpp}`, `savestate.cpp`, `sdl.cpp`):

- Each rewind state is tagged with the **game frame** it was taken at (the window's count of the
  game's frames, without replayed ones; a rewind step puts the count back to the state's tag), and
  the input of each game frame is logged (two minutes).
- A replay (`savestate::replay_request_begin`, at the game's safe point) copies the rewind memory's
  newest state and walks the backward deltas down to the first state at or after the start, keeping
  each step's delta forward (changed pages are XOR runs, the same both ways; pages that appear keep
  their bytes). The rewind memory itself is not touched. The state now is kept whole, then the first
  copy is loaded. Each time the replay reaches the next kept state's frame (every 4 frames), that state
  is loaded: on the real clock a replay can drift (threads, DSP), but at most for 4 frames. At the
  end the state from before is loaded back. Rewind captures pause meanwhile.
- Slow motion: the kernel's clock at 1/2 or 1/4 of real time (`kernel::set_slow`).

The free camera and the larger photo (`video/gx_capture.{h,cpp}`, `video/photo_camera.h`):

- Photo mode keeps the GPU work of the next frame: the GPU's registers, each command, and the memory pages the game
  changed before it (`Tape`). Then the game stops, and `Scene` plays that frame again as often as asked, at any 3D
  resolution, with either renderer. The game's memory and GPU registers are put back when photo mode closes.
- A town's vertex programs keep the projection in the float uniforms c86 to c89, after the view. For a draw in
  perspective (last row 0, 0, -1, 0) the projection becomes P x T, T being the camera's move around the point at the
  middle of the screen (its depth is measured on the frame as the game drew it). Flat draws are hidden or left alone.
- What the game did not draw (behind the camera, past the edge of the map) is not there: the picture shows black.

## Speedrun timer and match statistics (DS: 2026-12-22, `docs/features/SPEEDRUN-STATS.md` of the DS engine)

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Misc › SPEEDRUN: « Speedrun timer » (off), « Timer corner », the note on L + R + Select and assisted runs | yes | yes | fixed | same place (after « Match statistics »), same texts in the 6 languages (English says « quick saves », the glossary's word); Solo only (IE3 has no online play yet) |
| Misc › « Match statistics » (on) | yes | yes | fixed | |
| `[ui]` keys `speedrun_timer`, `speedrun_corner`, `match_stats` | yes | yes | fixed | same keys and defaults |
| The timer in a corner: in-game time, last split and its delta, LiveSplit colours, ASSISTED / STOPPED | yes | yes | fixed | the DS drawing (`pause_menu.cpp`, `draw_speedrun_overlay`); checked in game (capture) |
| In-game time | DS frames (59.8261/s) | 3DS frames (59.831/s) | fixed | from the game's own clock (kernel ticks, 4 481 136 a frame); the pause menu stops it; a goal replay's time and a clock jump (a state loaded with its clock) are not counted |
| Start: leaving the title screen, L + R + Select held one second, « New run » | yes | yes | fixed | IE3: Continue while a run goes (after a lost story match, the game goes back to the title screen) goes on with the run; a new game (chapter ≤ 1, prologue steps) always starts a new one |
| Splits: story match won (11v11), new chapter, the end | yes | yes | fixed | the live score when the Play scene of an 11v11 match ends (4v4 battles are not milestones); the live chapter (`0x08B40F66`) instead of the save's; the credits (Endroll scene) or a chapter past 10. Keys as on DS (`win:<rival in ASCII>`, `chapter:N`, `end`) |
| Assisted: rewind, fast forward, quick-save loads, memory pokes | yes (`NTR_POKE`) | yes | fixed | pokes: the control folder's new `poke <addr> <byte>`; writes from outside the process (`ie3lib.write_u32`) are not seen |
| Splits file `speedrun/<stem>.json` and LiveSplit `.lss`, `NTR_SPEEDRUN_FILE` | yes | yes | fixed | same format (`timing` says 3DS frames, the `.lss` platform Nintendo 3DS) |
| Pause › Speedrun page (time, attempts, New run, splits with deltas, what assisted the run, rules, file) | yes | yes | fixed | |
| Pause › Match page and the card after the final whistle (12 s) | yes | yes | fixed | 11v11 matches only (the 4v4 battles keep their score elsewhere) |
| Statistics: goals | yes | yes | fixed | the live score |
| Statistics: possession, shots, saves, passes, balls won, techniques | yes (French IE2) | yes | fixed | read every frame of an 11v11 match from IE3's match memory (`docs/IE3-MATCH.md`, `frontend/ie3_match_memory.h`): the ball's holder (ball +0x48), the players' teams, places, keepers (formation place 1) and TP; shots also from the game's shot scenes |
| Match difficulty (General › « Match difficulty »: Normal, Hard, Expert; `[game] match_difficulty`, DS `match_ai.cpp`) | yes (French IE2) | yes | fixed | same place, texts and levels; the rivals' orders, stats and commands in duels, shots and saves (`docs/IE3-MATCH.md`) |

Checked in game (Team Ogre Attacks!, English and French menu, 2026-12-22): the run starts when Continue
leaves the title screen, the timer shows in the top-left corner, fast forward and a `poke` of the live chapter
mark the run assisted, the chapter split comes with its time, the Speedrun page and the splits file follow. Not
yet seen in game: a split on an 11v11 match won and the card (the logic is in `test_speedrun`).

## Notices and window

| Item | DS | IE3 | Status |
|---|---|---|---|
| Slow PC: question to lower the 3D, then a notice | yes | yes | same |
| Achievement toast (switch in General) | yes | yes | same |
| Screenshot / slot / erase / rewind messages | yes | yes | same |
| « Paused » title and « Press … to resume » | yes | yes | same |
| FPS in the window title, [<< rewinding], [>> fast forward], [A turbo] | yes | yes | same |
| Window icon from the cartridge | yes | yes | same |
| The story's dialogue box drawn by the port (name, face, text, answers), dark theme | yes | yes | fixed: `docs/DIALOGUE-BOX.md` |
| The port's own pages for the players, the items, the equipment, the techniques, the formation, the save, the shops, the two indexes, the blog, the records, the help, the shirts, the tournament, the training spots and the field's menu: the choice « New » of Display › « Game interface » (`[video] interface`) | yes | yes | fixed: `docs/NATIVE-PAGES.md` |
| The game's own settings in the pause menu, Sound and Controls pages (« Paramètres » of the field's menu opens it with the new screens on) | yes | yes | fixed: `docs/NATIVE-PAGES.md` |

## Count

- Gaps found on the IE3 side: 48 (45 fixed, 3 left; the data tools and the randomizer, then the four
  accessibility settings, then photo mode and goal replays, then the speedrun timer and the match
  statistics, added on 2026-12-22; the free camera and the match difficulty on 2026-12-23).
- Left: no Direct3D 12 choice, the redrawn 2D, the community languages.
- Not applicable to the 3DS: sound smoothing, Android touch controls and phone layout, online
  shortcuts and menu (IE1 multiplayer).

## DS side: departures from the glossary

Fixed in the DS engine on its branch `ds-glossary` (2026-12-21): « tu » everywhere in French,
« Quick save » (and its glossary words) instead of « Savestate » in the six languages, the Italian
and Japanese glossary words, and the owner's reference text for the small screen. The DS
catalogue now takes IE3's wording for the texts both engines share, and its test
`tools/tests/test_ui_glossary.py` checks the glossary's words.
