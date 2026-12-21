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
| GAME pages | Savestates, Achievements | Quick saves, Achievements | same | glossary name « Quick save » (FR « Sauvegardes rapides » in both) |
| SETTINGS pages | Display, Sound, Controls, General, Mods | same order | same | |
| Restart, Quit, their questions | yes | yes | same | same texts |
| Rail (narrow window: icons only) | yes | yes | same | |
| Page title, subtitle, « Restore this page » | yes | yes | same | same subtitles (« The 3DS buttons… » for Controls) |
| Footer keys, « Saved automatically » | yes | yes | same | |
| Footer « Could not write the settings file » | yes | no | left | IE3's `Settings::save()` does not report a failed write to the menu |
| Online menu (players, friends, chat) | IE1 only | none | 3DS | multiplayer is IE1 first (owner, 2026-12-11) |

## Display

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Display mode | Window / Full screen, F11 | same | same | |
| VSync | Auto / On / Off, same help | same | same | |
| Widescreen | Auto, 16:10, 16:9, 21:9, Off; « In use » | same choices, « In use » | same | help differs on purpose: on the DS it puts one screen small over the other; on IE3 it widens the 3D and the Hybrid / Single canvas |
| Second window | yes | yes | same | « secondary screen » instead of « bottom screen » (IE3 can show either) |
| Screen layout: choices and order | Stacked (DS), Side by side, Single screen, Hybrid | Hybrid, Stacked, Side by side, Single screen | fixed | now Stacked (3DS), Side by side, Single screen, Hybrid |
| Screen layout: help | « …Stacked as on the DS, Hybrid… » | own text | fixed | same sentence for the 3DS, 6 languages |
| Screen layout: when shown | only with Widescreen off | always (but second window) | left | IE3's layouts and widescreen combine (Hybrid is drawn on the widescreen canvas): hiding it would remove choices |
| Side of the small screen(s) | Hybrid only | Hybrid only | same | one small screen on IE3 (singular) |
| Swap screens (F4) | yes | yes | same | |
| Window size, Pixel-perfect scaling | stacked / side by side, second window | same | same | |
| Small screen spot, size | 8 arrows, 10–60 % | same | same | IE3 also has a « Small screen » switch: its small screen exists only in Single screen |
| Small screen yellow hint | DS mouse text (« vous » in FR) | DS text | fixed | the owner's reference text, 6 languages: « En mode écran large, maintiens le clic droit… » |
| 3D resolution | Auto, DS original, 512 × 384…; help | Auto, Original 3DS, 800 × 480…; own help | fixed | DS help adapted: 400 × 240 on the top screen, up to ×4 |
| Performance benchmark | yes | yes | same | same texts and buttons |
| Screen filter | Pixels, Soft, Sharp, LCD | Pixel, Smooth, Sharp, LCD | fixed | « Soft » (FR « Doux ») and the DS help, « 3DS screen's grid »; « Pixel » kept (glossary) |
| Frame rate 60 / 30 | yes | yes | same | |
| 3D at 60 fps | help: needs a 3D resolution above DS original | help: GPU renderer | left | IE3's in-between frames are made on the GPU renderer, at any resolution; the DS sentence would be wrong |
| Texture smoothing | help: blends the 3D's pictures | help: 3D only, 2D stays crisp | left | the 3DS filters textures itself; IE3's text says what its switch does |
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
| SHORTCUTS order | menu, fast-forward ×2, Auto-A ×2, rewind, quick save / load, slots, screenshot, fullscreen, pause, swap, report | same without report | fixed | |
| « Report a problem » (F8) | yes | no | fixed | `[dump]` lines in the session log (frame, place, loaded modules, guest threads) and a screenshot, as the DS's `debug_dump` |
| Shortcut help lines | only fast-forward, Auto-A, rewind, quick save / load, pause, report | also menu, fullscreen, screenshot, swap | fixed | the four extra lines removed |
| ONLINE shortcuts | IE1 online | none | 3DS | multiplayer is IE1 first |
| Default keys and buttons | Esc, Tab, F2, F, F3, R, F5, F9, F6, F7, F12, F11, P, F4, F8; R2 fast-forward, L2 rewind, sticks Touch / Tap | same | same | |
| ZL / ZR on the triggers | none | on L2 / R2, with rewind / fast-forward | left | R2 also presses ZR; harmless if IE3 never reads ZL / ZR (no Circle Pad Pro), to be checked |

## General

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| PORT FEATURES: fast-forward speed, rewind, rewind length | ×4, on, 30 s | same | same | |
| Language (menu) | 6 languages, own names | same | same | |
| Language help | « the game's own text stays in the cartridge's language » | same sentence | fixed | wrong on IE3, where the game's language is chosen: « The game's own text follows Game language » |
| Game language | none (DS cartridges have one language) | « Console language », EN FR DE IT ES | fixed | renamed « Game language », languages by name in the Language row's order, help with the Auto rule (owner, 2026-12-21) |
| Achievement notifications | yes | yes | same | |
| Discord | always on, no option | same | same | |

## Mods, quick saves, achievements

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Mods page | list of mods with options | message only | left | IE3 mods have no options file yet (`docs/MODS.md`); the page says so in the DS words |
| Quick saves: 6 slots, Save / Load / Erase, questions, notes | yes | yes | same | |
| Achievements page | yes | yes | same | |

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

- Gaps found on the IE3 side: 21 (13 fixed in this pass, 8 left).
- Left: the footer's write error, layout shown with widescreen on, the « 3D at 60 fps » and
  « Texture smoothing » help texts, no Direct3D 12 choice, Mods page without options, ZL / ZR on
  the triggers, and the small screen in Single screen only (the reference text speaks of
  widescreen mode; on IE3 the small screen is the Single screen layout's).
- Not applicable to the 3DS: sound smoothing, Android touch controls and phone layout, online
  shortcuts and menu (IE1 multiplayer).

## DS side: departures from the glossary

The DS catalogue (`runtime/ui/lang/*.tsv` of the DS engine) still has words the glossary replaced;
IE3 already uses the glossary's. To fix in the DS engine, not here:

- FR « vous » in several lines (the glossary: « tu » in the pause menu): « Placez le jeu… »,
  « Appuyez sur une touche », the mouse text of the small screen, the quick save questions;
- « Savestate » instead of « Sauvegarde rapide » (FR « Savestates », IT, JA « セーブステート »);
- IT « avanti veloce » (glossary « avanzamento rapido »), « menu di pausa », « il mod »,
  « Sincronia verticale », « Attivato / Disattivato »;
- FR « Accélérer (maintenir) » (glossary « Accélération »), « anticrénelage » (« anti-crénelage »);
- the small screen's mouse text is not yet the owner's reference text.
