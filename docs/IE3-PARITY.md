# IE3 pause menu parity with the DS games (IE1, IE2)

The owner's rule: « IE3 se fait comme IE1 et IE2 ». The pause menu, the settings and the port's
features are the same as in the DS engine, at the same place and in the same style; a difference
is a defect, unless the 3DS makes it meaningless. This page compares the two menus page by page.

Sources compared (2026-12-21):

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
| GAME pages | Savestates, Photo, Achievements, Match (after a match), Speedrun (timer on) | Quick saves, Photo, Achievements, Match (after a match), Speedrun (timer on) | same | glossary name « Quick save » (FR « Sauvegardes rapides » in both); Photo, Match and Speedrun added on 2026-12-22 |
| SETTINGS pages | Display, Sound, Controls, General, Mods | same order | same | |
| Restart, Quit, their questions | yes | yes | same | same texts |
| Rail (narrow window: icons only) | yes | yes | same | |
| Page title, subtitle, « Restore this page » | yes | yes | same | same subtitles (« The 3DS buttons… » for Controls) |
| Footer keys, « Saved automatically » | yes | yes | same | |
| Footer « Could not write the settings file » | yes | yes | fixed | `Settings::save()` records a failed write (`write_failed`); the footer says it in red |
| Online menu (players, friends, chat) | IE1 only | none | 3DS | multiplayer is IE1 first (owner, 2026-12-11) |

## Display

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Display mode | Window / Full screen, F11 | same | same | |
| VSync | Auto / On / Off, same help | same | same | |
| Widescreen | Auto, 16:10, 16:9, 21:9, Off; « In use » | same choices, « In use » | fixed | as on the DS: one screen large (widened) with the other small over it, whatever the layout (`effective_screen_layout`); the DS help without « menus stay 4:3 » |
| Second window | yes | yes | same | « secondary screen » instead of « bottom screen » (IE3 can show either) |
| Screen layout: choices and order | Stacked (DS), Side by side, Single screen, Hybrid | Hybrid, Stacked, Side by side, Single screen | fixed | now Stacked (3DS), Side by side, Single screen, Hybrid |
| Screen layout: help | « …Stacked as on the DS, Hybrid… » | own text | fixed | same sentence for the 3DS, 6 languages |
| Screen layout: when shown | only with Widescreen off | same | fixed | with Widescreen on the layout in use is Single screen and its small screen (`Settings::layout_in_use`); Hybrid, Stacked and Side by side stay with Widescreen off, as on the DS |
| Side of the small screen(s) | Hybrid only | Hybrid only | same | one small screen on IE3 (singular) |
| Swap screens (F4) | yes | yes | same | |
| Window size, Pixel-perfect scaling | stacked / side by side, second window | same | same | |
| Small screen spot, size | 8 arrows, 10–60 % | same | same | shown with Widescreen on, as on the DS (and in Single screen with it off); IE3 also has a « Small screen » switch to hide it; mouse: right-drag, wheel, right double-click (left click too when the small screen is the top one) |
| Small screen yellow hint | DS mouse text (« vous » in FR) | DS text | fixed | the owner's reference text, 6 languages: « En mode écran large, maintiens le clic droit… » |
| 3D resolution | Auto, DS original, 512 × 384…; help | Auto, Original 3DS, 800 × 480…; own help | fixed | DS help adapted: 400 × 240 on the top screen, up to ×4 |
| Performance benchmark | yes | yes | same | same texts and buttons |
| Screen filter | Pixels, Soft, Sharp, LCD | Pixel, Smooth, Sharp, LCD | fixed | « Soft » (FR « Doux ») and the DS help, « 3DS screen's grid »; « Pixel » kept (glossary) |
| Frame rate 60 / 30 | yes | yes | same | |
| 3D at 60 fps | help: needs a 3D resolution above DS original | the DS sentence, ending « Needs the graphics card renderer (Vulkan or Metal) » | fixed | IE3's in-between frames are made by the graphics card renderer at any 3D resolution; the switch is dimmed with the software renderer, as the DS dims it at ×1 |
| Texture smoothing | help: blends the 3D's pictures | the DS sentence: « Blends the pixels of the pictures on the 3D, as the 3DS does », 2D stays crisp | fixed | the 3DS filters the pictures the game asks it to (the DS never does): on, IE3 does as the 3DS; off, they show their pixels |
| HUD size, Camera zoom | no | yes | IE3 only | widescreen tools of the 3DS port |
| Renderer | Auto, D3D11, D3D12, Vulkan, OpenGL | Auto, D3D11, (Metal), Vulkan, OpenGL | left | no Direct3D 12 choice yet on IE3; help now the DS sentence (« Auto picks Vulkan or Metal ») |
| Anti-aliasing, FSR 1 | yes | yes | same | « Needs Vulkan or Metal » instead of Direct3D 12 or Vulkan |
| Phone layout, touch controls | Android | none | 3DS | no IE3 Android build yet |

## Sound

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Volume, Mute, Mute in the background | yes | yes | same | volume 35 by default |
| Sound smoothing (Off (DS), Linear, Cubic) | yes | no | 3DS | the 3DS DSP chooses its own interpolation per voice; the DS option emulates the DS mixer's lack of it |
| Mono audio, Audio buffering | no | yes | IE3 only | |

## Controls

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| DEVICE: Button icons, Device to set up, Keys by their place | yes | yes | same | |
| Console diagram and buttons | DS BUTTONS | 3DS BUTTONS | same | 3DS buttons (ZL, ZR, Circle Pad) |
| TOUCH SCREEN: stylus cursor, speed, acceleration, Touch, Tap, notes | yes | yes | same | |
| Playing the matches with the buttons (player run, pass, shot, duels, techniques, help strip) | yes | no | fixed | same buttons and texts; [`BUTTON-PLAY.md`](BUTTON-PLAY.md) lists what still needs the stylus |
| SHORTCUTS order | menu, fast-forward ×2, Auto-A ×2, rewind, quick save / load, slots, screenshot, fullscreen, pause, photo mode, goal replay, swap, report | same | fixed | photo mode and goal replay added on 2026-12-22 |
| « Report a problem » (F8) | yes | no | fixed | `[dump]` lines in the session log (frame, place, loaded modules, guest threads) and a screenshot, as the DS's `debug_dump` |
| Shortcut help lines | only fast-forward, Auto-A, rewind, quick save / load, pause, report | also menu, fullscreen, screenshot, swap | fixed | the four extra lines removed |
| ONLINE shortcuts | IE1 online | none | 3DS | multiplayer is IE1 first |
| Default keys and buttons | Esc, Tab, F2, F, F3, R, F5, F9, F6, F7, F12, F11, P, F10, G, F4, F8; R2 fast-forward, L2 rewind, sticks Touch / Tap | same | same | F10 photo mode and G goal replay added on 2026-12-22 |
| ZL / ZR on the triggers | none | none (keys 1 and 3 only) | fixed | IE3 never reads ZL / ZR: they come from `ir:rst` (Circle Pad Pro, New 3DS), which the game does not open (its `code.bin` names only `hid:USER` and `hid:SPVR`); the triggers are rewind and fast-forward only |

## General

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| PORT FEATURES: fast-forward speed, rewind, rewind length | ×4, on, 30 s | same | same | |
| Language (menu) | 6 languages, own names | same | same | |
| Language help | « the game's own text stays in the cartridge's language » | same sentence | fixed | wrong on IE3, where the game's language is chosen: « The game's own text follows Game language » |
| Game language | none (DS cartridges have one language) | « Console language », EN FR DE IT ES | fixed | renamed « Game language », languages by name in the Language row's order, help with the Auto rule (owner, 2026-12-21) |
| Achievement notifications | yes | yes | same | |
| Text speed (As in the game, Fast, Instant) | yes | no | fixed | same key `[game] text_speed` |
| Discord | always on, no option | same | same | |
| ACCESSIBILITY: colour filter (protanopia, deuteranopia, tritanopia), strength 25–100 % | yes (2026-12-22) | yes | fixed | same daltonization (Fidaner shift on the Machado 2009 matrices, `frontend/accessibility.h`), on the finished screens: a shader pass on the GPU renderer (`video/post/shaders/a11y_color.frag`), the CPU on the software renderer's frames when the window has no shader passes (OpenGL, Direct3D 11); checked in game against the CPU maths (at most 1 level apart, both paths) |
| ACCESSIBILITY: menu size 75–200 %, high contrast | yes | yes | fixed | same rules: below 100 % the frame shrinks, above it fills the window (side menu as icons when it no longer fits); the notices follow; plain black frame, brighter text, thicker outline |
| ACCESSIBILITY: reduce flashes | yes | yes | fixed | a rise of the mean brightness of more than 0.06 per frame is held to 0.06 per new frame of the screen; GPU: `a11y_luma.frag` keeps the state in a 1×1 target (no read-back); checked on the opening: largest rise per frame 0.212 → 0.064 |
| ACCESSIBILITY: press instead of hold | yes | yes | fixed | fast-forward and Auto-A keys and buttons switch on a press |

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

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Pause › Photo page (« Photo & replays »): open photo mode, photo size, the replay's entry and settings | yes | yes | fixed | same place (GAME, after Quick saves), same texts in the 6 languages; `[photo]` keys as on DS (`size`, `replay_offer`, `replay_seconds`, `replay_speed`) |
| Shortcuts `photo_mode` (F10) and `goal_replay` (G), rebindable in Controls | yes | yes | fixed | |
| Photo mode: frozen picture, our overlays hidden, panel (look, touch screen, size), PNG in the screenshots folder | yes | yes | fixed | `<stem>-photo-<date>-<time>.png`; looks with the DS's maths (`frontend/photo_look.h`) |
| Photo size ×1–×4 | 3D drawn again at ×N (up to ×16) | the frame drawn again at ×N | fixed | the 3DS renderer goes up to ×4 (1600 × 960): ×N of the Display page's resolution, at most that. The frame is drawn again from the kept rewind state just before it, with the input of then (below); without rewind, the photo stays at the resolution on screen |
| Photo mode: free camera | yes | no | left | needs the frame's command lists played again with a moved camera (below) |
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
- The larger photo uses the same path: the replay from the newest state before the frozen frame,
  at the asked 3D resolution, stopped on that frame (`Held`), read back, then the state from before.

Still left — the free camera. The DS engine keeps, while armed, each 3D polygon of the frame before
  culling (clip-space vertices, texture, palette, projection matrix), and draws them again with a moved
  camera (`gpu3d_photo_render`). The DS 3D engine receives the projection matrix as such
  (`gx.proj`), so eye space can be rebuilt from it. On the 3DS the game's own vertex shaders turn the
  model into clip space (PICA200 shader units, run on the CPU in `video/shader.cpp`): `pica::gpu::triangle`
  only sees clip-space vertices, the projection is one of 96 float uniforms the game chooses, and a frame is
  many render passes (shadow maps, off-screen targets, display transfers) whose textures the game may
  rewrite at the next frame. What is needed: (1) the frame drawn again on demand — now possible with the
  replay path above (the kept state before the frame, the input of then); (2) a camera hook in
  `gpu::triangle` for perspective draws (`w` not 1), re-projecting clip space with the focal scales read
  from the vertices themselves, as `widescreen.cpp`'s camera zoom already moves clip space; (3) the
  game's targets left as they were (the state from before is loaded back, as for the larger photo).

## Speedrun timer and match statistics (DS: 2026-12-22, `docs/features/SPEEDRUN-STATS.md` of the DS engine)

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| General › SPEEDRUN: « Speedrun timer » (off), « Timer corner », the note on L + R + Select and assisted runs | yes | yes | fixed | same place (after « Match statistics »), same texts in the 6 languages (English says « quick saves », the glossary's word); Solo only (IE3 has no online play yet) |
| General › « Match statistics » (on) | yes | yes | fixed | |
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
| Match difficulty (`[game] match_difficulty`, DS `match_ai.cpp`) | yes (French IE2) | no | left | the orders of the players are found (0x90 bytes each, as on IE2); which order codes are ordinary runs is not measured yet (`docs/IE3-MATCH.md`) |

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

## Count

- Gaps found on the IE3 side: 44 (41 fixed, 3 left; the data tools and the randomizer, then the four
  accessibility settings, then photo mode and goal replays, then the speedrun timer and the match
  statistics, added on 2026-12-22).
- Left: no Direct3D 12 choice; photo mode's free camera (what it needs: section above); the detailed
  match statistics (the match's memory is not mapped yet: section above).
- Not applicable to the 3DS: sound smoothing, Android touch controls and phone layout, online
  shortcuts and menu (IE1 multiplayer).

## DS side: departures from the glossary

Fixed in the DS engine on its branch `ds-glossary` (2026-12-21): « tu » everywhere in French,
« Quick save » (and its glossary words) instead of « Savestate » in the six languages, the Italian
and Japanese glossary words, and the owner's reference text for the small screen. The DS
catalogue now takes IE3's wording for the texts both engines share, and its test
`tools/tests/test_ui_glossary.py` checks the glossary's words.
