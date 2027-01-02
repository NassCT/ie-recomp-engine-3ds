# IE3 pause menu parity with the DS games (IE1, IE2)

The owner's rule: « IE3 se fait comme IE1 et IE2 ». The pause menu, the settings and the port's
features are the same as in the DS engine, at the same place and in the same style; a difference
is a defect, unless the 3DS makes it meaningless. This page compares the two menus page by page.

Sources checked (refreshed 2026-12-28 against `ie3-parity` at `c9de7ce`):

- DS engine: `runtime/ui/ui.cpp` (pages), `runtime/src/host.cpp` (shortcuts, notices, title),
  `runtime/src/config.cpp` (defaults), `runtime/ui/lang/*.tsv` (texts);
- IE3: `runtime/src/frontend/pause_menu.cpp`, `settings.{h,cpp}`, `ie_config.{h,cpp}`, `sdl.cpp`,
  `launcher.cpp`, `runtime/src/frontend/ui/ui_lang_*.h`, `runtime/src/frontend/ui/ui_languages.h`,
  `runtime/src/video/gx_capture.cpp`, `runtime/src/hle/cfg.cpp`, `CMakeLists.txt`.

Status: **same** (nothing to do), **fixed** (fixed in IE3), **left** (a gap still open),
**hidden** (code kept, off by default behind an env flag), **3DS** (does not apply to IE3, with the
reason), **IE3 only** (IE3 has more than the DS menu).

The six languages follow `docs/glossaire-i18n.md` (the project's validated glossary, checked by
`tools/tests/test_i18n_glossary.py`). Where the DS catalogue departs from it (see the last
section), IE3 keeps the glossary's word: the DS side is the one to fix.

## Left column and frame

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Title « Pause », then the game | title · place (Discord place) | title · place | fixed | « Team Ogre Attacks! · Écran titre »: the place in the menu's language, from the same source as Discord (`pause_menu::set_place`) |
| Resume, GAME / SETTINGS / EXTRAS groups | yes | yes | same | |
| GAME pages | Quick saves | Quick saves | same | `kPageStates` |
| SETTINGS pages | Game, Display, Sound, Controls, Accessibility | same order | same | no `General` or `Misc` page |
| EXTRAS pages | Achievements, Mods, Match (when enabled and after a match), Speedrun (when enabled) | Achievements, Mods, Match, Speedrun, Photo | same | `Match` requires `match_stats` and a match view; `Speedrun` requires `speedrun_timer`; `Photo` requires `NTR_PHOTO_REPLAY=1` |
| Language selector in page header | top right | top right | fixed | globe icon inside the list box; `Game:` selector also shown next to it when header width allows |
| Restart, Quit, their questions | yes | yes | same | same texts |
| Rail (narrow window: icons only) | yes | yes | same | |
| Page title, subtitle, « Restore this page » | yes | yes | same | same subtitles (« The 3DS buttons… » for Controls) |
| Yellow frame around the focused item | only after an arrow, Tab or a gamepad; the mouse takes it away | same | fixed | opening the menu with a key shows none (`frontend/nav_ring.h`) |
| Footer keys, « Saved automatically » | yes | yes | same | |
| Footer « Could not write the settings file » | yes | yes | fixed | `Settings::save()` records a failed write (`write_failed`); the footer says it in red |
| Online menu (players, friends, chat) | IE1 only | none | 3DS | multiplayer is IE1 first (owner, 2026-12-11) |
| macOS Retina scaling | — | full size | fixed | `render_ui()` applies `DisplayFramebufferScale` via `SDL_SetRenderScale` before drawing ImGui and resets to `1, 1` (`f5dbf99`, merged in `ae7b632`) |
| Windows console window | — | hidden | fixed | `WIN32_EXECUTABLE TRUE` on game targets and `clockwork`, with `/ENTRY:mainCRTStartup` (MSVC) and `-Wl,-e,mainCRTStartup` (MinGW) (`0f06240`, `f34c3c5`) |

## Display

Since 2026-12-24 a choice of three or more is a list that opens, in both engines, and the interface
choice left the menu. Since 2026-12-25 settings remain on the page, organized into sections with
secondary items folded under `ADVANCED`. On 2026-12-26 the shared defaults were updated
(`defaults_from = 2` in `ie_config.cpp` migrates older files once): 3D ×2, FPS shown, fast-forward ×3,
texture smoothing and HD textures off. `Settings` defaults in `settings.h` match `IeConfigValues`
(`c9de7ce`).

Actual sections in `draw_display_page()`: `WINDOW`, `QUALITY`, `PICTURE`, `SMOOTHNESS`,
`APPEARANCE`, `ADVANCED` (folded unless `NTR_UI_ADVANCED` is set).

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| **WINDOW** Fullscreen, Widescreen, Second window, Screen layout, Swap the screens, Window size, Pixel-perfect scaling | yes | yes | same | second window holds the top screen on IE3; Screen layout only when Second window and Widescreen are off; Window size only for stacked/side-by-side; Pixel-perfect only when scaled or in Second window |
| Small screen: place, size, side | removed | removed | fixed | mouse controls it (right button held to move, wheel to resize, double right click to reset); kept in `pip_spot`, `pip_x`, `pip_y`, `pip_size`. Yellow hint box stays under Widescreen when wide and single-window |
| Small screen on / off | none | removed from menu | fixed | `pip = false` is still read from INI; « Restore this page » restores `pip = true` |
| Small screen out of the way | yes | yes | fixed | `SmallScreenLift`, `raised_pip`, `beside_pip` (`screen_layout.h`); IE3 hides an empty small screen at once |
| **QUALITY** 3D resolution | Auto, DS original, 512 × 384… up to ×8 | Auto, Original 3DS (400 × 240), ×2 (800 × 480)… up to ×8 | same | default is **×2** (`defaults_from = 2` migrates older `auto` to `2` once) |
| Edge smoothing | Off, SMAA | Off, SMAA (GPU renderer only) | same | `post_aa = off` by default; older `fxaa` becomes `smaa` |
| Texture smoothing | yes, off by default | yes, off by default | same | off keeps town characters sharp; on enables 3DS bilinear filtering |
| HD textures | yes, off by default | yes, off by default (GPU renderer only) | same | redraws 2D pictures larger with smooth outlines |
| **PICTURE** Camera zoom | 60–120 %, 100 by default | 60–120 %, 100 by default | fixed | older `90` without `zoom_starts_at` migrates to `100` once; clamped to `60..120` in `ie_config.cpp` and `settings.cpp` (both load and save); see below |
| Game font | Original, Modern | Original (`ds`), Original, sharp (`game_hd`, default), Barlow (`sharp`) | 3DS | 3DS letters have clean outlines of their own |
| Screen filter | Pixels, grid | Pixels (`nearest`, default), 3DS grid (`lcd`) | same | |
| **SMOOTHNESS** Frame rate limit | Original, 60 FPS, Unlimited | Original 3DS (30 FPS) [default], 60 FPS, Unlimited | same | `Smooth` option removed; `fps_cap` stores `60` (default), `30`, or `0` (`unlimited`); `interpolate_3d` defaults to `false`; 60 FPS and Unlimited require `gpu_renderer` |
| VSync | Auto, On, Off | Auto, On, Off | same | |
| Show the FPS | on by default | on by default | fixed | `show_fps = true` in both `IeConfigValues` and `Settings`; `defaults_from = 2` turns it on once for older files |
| **APPEARANCE** Theme, Game menus | Inazuma / Original | same (off at the start) | same since 2027-01-02 | `[video] theme` (`inazuma`, `arcade`, `victory_dark`, `victory_light`, the launcher's names) dresses the whole pause menu as on DS (`frontend/pause_look.h`). High contrast and the phone mode keep the menu's own look. `Game menus` is `[video] game_menus` (`original` at the start, `modern`: what `NTR_THEME=<name>` starts with, `NTR_THEME=original` starting with the console's), changed at any time, a dialogue or a menu open included. In `modern`, the dialogues, Players, Items, Save, Equipment, Techniques, Formation, the shops, the blog, the records, the help, the shirts, the two indexes, the relations, the capsule machines, the transfers and the line-ups (`Composition`), friendly matches, the entry of a name and the map wear the theme (NATIVE-PAGES.md) |
| **ADVANCED** Renderer | Auto, APIs | Auto, Direct3D 11 (Windows), Metal (macOS), Vulkan, OpenGL | left | no Direct3D 12 choice on IE3 yet |
| 3D drawn by | Processor [default] / Graphics card | Processor / Graphics card [default] | same | `[video] renderer = software` or `gpu`, used when the game starts; greyed with OpenGL or Direct3D 11, where the processor draws |
| Performance benchmark | ADVANCED, back since 2027-01-01 | last row of ADVANCED | same | the « benchmarker » achievement is IE3's |
| HUD size | none | removed | fixed | erased from older INI files on save (`ie_config.cpp`); see below |
| Upscaling (FSR 1) | removed | removed | fixed | `upscaler` erased from older INI files on save |
| Game interface choice (`[video] interface`) | off, code kept (`NTR_INTERFACE`) | off, code kept (`NTR_INTERFACE=native`) | same | erased from older INI files on save; console's own screens are the only interface offered |
| Live preview of the picture | yes | yes | fixed | replays the captured frame (`video/gx_capture.cpp`, `frontend/display_preview.h`). Since `0f06240` / `f34c3c5`: skips full VRAM readback for photo/preview captures (kept for file captures on `kind == 1`), refreshes `Pages::learn()` in place after commands including `kind == 1` (skipping `kind == 5`), uses 1 MiB slabs and single-resize copies, tightens linear-heap checks, and stops early when one screen repeats 3 times. Seen in game on Linux; not yet verified on Windows |
| Phone layout, touch controls | Android | none | 3DS | no IE3 Android build yet |
| Words on the touch controls (trial, `NTR_TRIALS=1`) | Android | none | same | `phone_words.h`: town, menu, dialogue, match; on a PC, `NTR_PHONE_CONTROLS=1` and `NTR_PHONE_SIZE=430x930` |

**HUD size did nothing** (checked in game, 2026-12-23, at 60, 100 and 120 %). IE3 has no 2D edge
panels matching the other game it came from. The option is gone from the pause menu and `hud_size`
is erased on save in `ie_config.cpp`.

**Around a 4:3 page, with Widescreen on** (`frontend/page_surround.h`, `draw_page_surround` in `sdl.cpp`): the first and
last columns of the page's background (`PageColumns`, `video/page_columns.h`) go on up to the edges of the window, a
quarter darker at the far end, as on IE1 and IE2. In a match wider than the pitch, the pitch's own last columns do
(`SceneColumns`). Only the window draws it: the game's picture is unchanged. Movies (`movie_pictures`, counted by the
Y2R) keep their black bands.
Beside a **map to travel by** (`frontend/map_sides.h`, `MapBeside` in `sdl.cpp`), streaks would show: it is the map's own edge
out of focus, from the cartridge's picture (`map_page::own`), which starts over the last 15 columns so that no line shows. The
window reads those columns of the screen back, once a picture and on a map only: how lit the map is in a fade, and where a name
or a button is, which stays clear. Islands and Japan carry their sea on, the other maps are seen back from their edge.

**Camera zoom works in the towns only, with Widescreen on**: range is **60–120 %** (default `100`).
Below `100` shows more of the place; above `100` moves closer. The field of a match is flat, so
nothing changes there. Speech bubbles stay where the game placed them.

## Sound

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Main volume, Mute, Mute in the background | yes | yes | same | volume `35` by default; mute button sits next to the volume slider |
| Music volume, Sound effects | yes | yes | same | `[audio] music_volume`, `effects_volume`, 0 to 100, one setting for the three games; IE3 passes them to the game's own two levels (`game/game_settings.cpp`). The game plays its recorded voices at the music's level; the port puts them with the effects, as on DS |
| Audio output | yes | yes | same | the game's own setting, in its save: shown once a save is loaded |
| Sound quality / smoothing | Off (DS), Linear, Cubic | Original 3DS (greyed out) | 3DS | shown as `missing_row`; the 3DS DSP chooses interpolation per voice |
| Native sound (test), Music reverb | yes | no | 3DS | belong to the DS sound engine |
| Mono audio, Audio buffering | no | hidden | fixed | `[audio] mono` has no row (INI key still works); `Audio buffering` (`[audio] latency`) is only shown when `NTR_TRIALS=1` |

## Controls

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| MOVEMENT: Hold B to (Run / Walk) | — | shown when save settings are known (`hold_b_row()`) | IE3 | reads/updates the game's own setting unless a goal replay is active |
| KEYS: Device to set up, Keys by their place | yes | yes | same | |
| Playing the matches with the buttons (`[game] button_play`, `button_style`) | hidden unless `NTR_TRIALS=1` | hidden unless `NTR_TRIALS=1` | hidden | **default `false`**; forced off in `ie_config.cpp` and `settings.cpp` when `NTR_TRIALS != 1` |
| Console diagram and buttons | DS BUTTONS | 3DS BUTTONS | same | 3DS buttons (ZL, ZR, Circle Pad) |
| TOUCH SCREEN: stylus cursor, speed, acceleration, Touch, Tap, notes | yes | yes | same | |
| Player's keys and buttons in dialogues, tutorials and menus | yes | yes | fixed | [`CONTROL-WORDS.md`](CONTROL-WORDS.md) says what stays |
| Shortcuts | SHORTCUTS, QUICK SAVES, SCREEN AND PICTURES | same | same | `PHOTO MODE` group only appears when `NTR_PHOTO_REPLAY=1` |
| « Report a problem » (F8) | yes | yes | fixed | `[dump]` lines in the session log and a screenshot |
| Shortcut help lines | only fast-forward, Auto-A, rewind, quick save / load, pause, report | same | fixed | extra lines removed |
| ONLINE shortcuts | IE1 online | none | 3DS | multiplayer is IE1 first |
| Default keys and buttons | Esc, Tab, F2, F, F3, R, F5, F9, F6, F7, F12, F11, P, F4, F8; R2 fast-forward, L2 rewind, sticks Touch / Tap | same | same | F10 and G do nothing while photo mode and replays are off; with `NTR_TRIALS=1`, F10 then shows the console's picture and back |
| ZL / ZR on the triggers | none | none (keys 1 and 3 only) | fixed | IE3 never reads ZL / ZR (`ir:rst` is unused; `code.bin` opens only `hid:USER` and `hid:SPVR`) |

## Game

Formerly listed as *General*; renamed to **Game** and ordered right under `SETTINGS` before
`Display`, `Sound`, `Controls`, and `Accessibility`.

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| **MATCH** Match difficulty (`Normal`, `Hard`, `Expert`) | yes | yes | fixed | `[game] match_difficulty` (`docs/IE3-MATCH.md`) |
| Match statistics (`[ui] match_stats`) | hidden unless `NTR_TRIALS=1` | hidden unless `NTR_TRIALS=1` | hidden | **default `false`**; forced off in `ie_config.cpp` and `settings.cpp` when `NTR_TRIALS != 1` |
| **COMFORT** Text speed (`As in the game`, `Fast`, `Instant`) | yes | yes | fixed | `[game] text_speed` |
| Fast-forward speed (`×2, ×3, ×4, ×6, ×8, ×10`) | ×3 default | ×3 default | fixed | `kFastForwardDefault = 3`; `defaults_from = 2` migrates older `4` to `3` once |
| Rewind (`Off, 10 s, 30 s, 60 s, 120 s`) | on, 30 s | on, 30 s | same | combined list over `[game] rewind` and `rewind_seconds` |
| **ATMOSPHERE** Time of day | Default, Dynamic, Dawn, Sunset, Night, Your PC's clock | same, in the outdoor places the engine knows | same | `[video] sky_time`, `game` at the start; see below |
| Weather | Default, Dynamic, Cherry blossom, Autumn leaves, Passing clouds, Snow, Blizzard, Rain, Storm, Fog | same | same | `[video] sky_weather`, `game` at the start; the game's own mist and falling snow kept; see below |
| Follow the season | off | off | same | `[video] sky_seasons`; only with the dynamic weather |
| Marks on the pitch (`[video] ground_marks`) | hidden unless `NTR_TRIALS=1` | hidden unless `NTR_TRIALS=1` | hidden | **default `false`**; `docs/IE3-MATCH.md`, "The marks on the pitch" |
| Soft shadows and sun (`[video] lighting = soft`, `full`) | hidden unless `NTR_TRIALS=1` | hidden unless `NTR_TRIALS=1` | hidden | **default `game`**; `docs/IE3-SOFT-SHADOWS.md`; the sun is that of IE1/IE2, in the places of the time of day |
| **SPEEDRUN** Speedrun timer (`[ui] speedrun_timer`), Timer corner | hidden unless `NTR_TRIALS=1` | hidden unless `NTR_TRIALS=1` | hidden | **default `false`**; forced off when `NTR_TRIALS != 1`; Solo only |
| **LANGUAGE** Language (menu) | 6 languages + community | 6 languages + `pl`, `pt-BR` | fixed | `runtime/src/frontend/ui/ui_languages.h` (generated by `tools/ui_lang_community.py`, credits `KeRio435` and `Alonsojrr14`; IE3-only strings fall back to English) |
| Game language (`Auto`, EN, FR, IT, ES, DE) | none (DS cartridges have one language) | yes | fixed | Auto follows the menu language when the cartridge has it, else English |
| Discord Rich Presence | always on, no option | same | same | |

### Outdoor light and weather (IE3)

In Pause › Game since 2027-01-02, off at the start. `[video] sky_time` = `game`, `cycle`, `dawn`, `evening`, `night`, `clock`;
`[video] sky_weather` = `game`, `changing`, `petals`, `leaves`, `clouds`, `snow`, `blizzard`, `rain`, `storm`, `fog`;
`[video] sky_seasons` = `true` or `false`. The same words as in IE1/IE2; the first ones of IE3 (`default`, `dynamic`,
`sunset`) are still read.
The code is `runtime/src/video/daylight.h` (places, hours), `weather.h` (what is in the air) and `pica.cpp`
(when it is drawn). Both renderers draw the same thing.

**What the game already has** (seen in the running Ogre cartridge):

- Falling snow at the Alpine school (`mr10b01`) and the Northern Ridge (`mr10b05`), only in the closing scenes
  (events 32111000, 32111100, 32111200). The same places have still air when walked through.
- Drifting mist on the path to the Sea Turtle's stadium (`mr33b11` to `mr33b20`).
- Places painted at another hour: evening (`mr02b91`, `mr14b01`, `mr28b01`...) and night (`mr10b03`, `mr16b01` to
  `mr16b03`, `mr20b02`...).

**Where something is added.** The scene must be the field (`0x08B1E465` = 3) and the map in memory (`0x08B38008`)
must be the one the minimap names (`0x08B37EC8`). The closing scenes never name theirs, so they stay whole, native snow
included. Then the map must be in the table of `daylight::place_of`: every one of them was opened and looked at.
The six open stadiums are in it too, for the story scenes before and after a match (`daylight::stadium`, maps `mr..i..`),
and their stands and benches (`mr88i04` to `06`), which the minimap never names: no snow lies there, as in the match. Interiors, caves, towers, the Sea Turtle's path
and stadium, Mount Magnitude and the maps not seen are left out, and an unknown map stays as it is. A place painted in the evening or at night keeps its hour, and the added weather takes its light.
Story scenes with dialogue, the bag and the menus are drawn over the weather, never under it.

**In the matches** the scene is 2, and the record of the stadium played in (`0x08B44340`) starts with the name of its
pitch. `daylight::pitch_of` lists 78 pitches in the open, each played in and its scenes looked at. Stadiums with a
roof, warehouses, caves, trainings and the last fields of fire and ice stay as they are. A match has two views:

- **The pitch from above** (lower screen) is flat, with one depth: what falls goes over it all, through a camera that
  leans over the pitch and follows its scroll. The mist is an even veil. The panels are drawn after.
- **The scenes** of the duels, shots and techniques (upper screen) have a perspective. Their depths are the distance
  itself (`DEPTHMAP_ENABLE` = 0), and their camera may lean to a side: it is known by where its eye stands. The mist
  takes the clouds with it, so that rain or snow does not fall from a blue sky.

The films stay as they are.

**How it is drawn.**

- Mist: the console's own fog stage, with a table made from the real distance to the camera. A draw with its own fog
  keeps it. A draw that adds light fades to black instead of turning to mist.
- Light of the hour and gloom of the clouds: one multiplied rectangle between the world and the first flat draw.
- Rain, snow, leaves and banks of mist: small triangles placed in the world, not on the screen, tested against the
  world's depth. A particle keeps its number from one frame to the next, so the in-between pictures of
  `interpolate_3d` move each of them on its own.
- The registers are those the world was drawn with, put back afterwards.

**Changes.** Going from one weather or hour to another takes 10 s. A new map starts with its weather already there.
A rising wind bends the way of what falls without moving it elsewhere: the distance travelled is summed over time.
Dynamic changes the hour over 24 min of play, and the weather every 10 min, drawn as in IE1/IE2 from the date and the time
played (`weather_of`): each round has every weather once, or with "Follow the season" only what the month has (snow in
winter, cherry blossom in spring, leaves in autumn). In the snow country it snows instead of raining, with neither petals nor
leaves; in Okinawa and Liocott it rains instead of snowing. What is chosen by hand comes everywhere.

**The PC's clock**: the evening comes from 17:30 to 18:30, the night from 19:00 to 20:00, the dawn from 6:00 to 8:00. A place
the game painted in the evening or at night keeps its hour. `NTR_SKY_AT=<seconds since 1970>` gives another date, for tests.

**Cherry blossom**: petals in the air, and some lying by drifts on the flat ground of the towns (not on a pitch).
**Passing clouds** (`cloud_shadows.h`): shadows that go over the ground with the wind, by day only, and a little less light.
On a scene of a match the players stand in front of them; seen from above they pass over everybody. Neither has a sound.

All of this moves with the game's own time: a pause holds it.

**The weather that knows the scenery** (`NTR_WEATHER_VOLUME=0` leaves it out; in every place outdoors
that `daylight.h` knows, not in matches; `relief.h`, `lamps.h`, `puddles.h`, `weather_volume.h`). The triangles of the world are taken back from the picture to the world, and
give for each half unit around the camera the highest thing there and whether something stands on the ground.

- The rain stops at the first roof under it, and splashes on whatever is highest: ground, roof, wall top.
- The mist is a fluid seen from above (128 x 128 cells, 30 steps a second): the wind pushes it, it goes around walls,
  hedges and people, and who walks through leaves a gap. It is drawn as 7 sheets one above the other, lit from one
  side, so roofs and wall tops come out of it.
- The street lamps come on as the light goes: a little at sunset, half in a storm by day, all of it at night. They bring
  the ground around them back out of the night, and light the mist, the drops and a ball of wet air. Their places are
  written down by hand, read on the scenery's shapes, in ten maps: `mr02b02`, `mr02b07`, `mr02b08`, `mr20b01`, `mr20b04`,
  `mr20b05`, `mr21b02`, `mr24b01`, `mr25b02`, `mr27b01`. Elsewhere no lamp comes on; `mr21b05` has some, to be written.
  The eight nearest are lit at once.
- Puddles fill in about a minute of rain, in the hollows of the flat ground, and dry in two minutes and a half after it;
  arriving in the rain finds them full. Their edge is sharp, in a wet margin that dries outwards. The look bounces off the water and is followed over the heights: the grey clouds, or the dark
  of a wall, a car or a person, and the lamps as a streak. The drops shake it and draw wider rings there.
- People, walls, cars and posts near a lamp are drawn again over themselves in its light, with their own texture for the
  holes to stay holes: a wall only on the side that faces the lamp, a person from any side.
- Lawns are told by the colour of the ground's texture, and stay without water. So does the snow country.
- Snow lies (`snow_cover.h`): whatever faces up is drawn again in white through the holes of its own texture, by patches
  that join in a minute and a half; it goes in two and a half, in forty seconds in the rain. Ground, roofs, cars, half of
  it on leaves; none on walls, on people or under a roof. People's shadows are drawn again over it. Not in the snow
  country, white already. Places painted in the evening give it little of their orange, or it would look like sand.
- Cost on the test machine, at night in the rain: about 5 ms of processor for a picture (12 before the heights were taken
  every fourth picture and the sums made plainer), and the drawing of the pixels, which the graphics card does where
  there is one. No shader. The PICA's fog stage and two blends of the processor renderer went to four pixels at a time,
  checked to give the same bytes on 8 million runs of pixels.
  Snow that lies: 22 ms of processor for a step of the game against 19 without, at the Liocott hospital, everything included.
- Without a graphics card, at x1 (where the 3D starts then), on two cores, in the town of the last chapter (`mr23b01`, the
  heaviest of the sixteen tried), processor time for a step of the game, everything included: 11 ms in clear weather or at
  night, 16 in the mist, 17 in the rain, in a storm and in the snow (23 before the pieces of it out of the picture were
  left out; with a card they are kept, which pairs them from one picture to the next). The game keeps its 30 pictures a
  second in all of them; at x2 it does not, even in clear weather (21).
- When the processor draws and does not keep up (`sky_effort.h`), the weather is made lighter by itself, in two seconds:
  two drops, flakes and splashes of five are left out, the mist has fewer sheets, thicker, and what a puddle shows is
  looked for at one point of four. 14 % less work in the mist, 8 % in the rain, almost nothing in the snow. It comes back
  whole after ten seconds with time to spare. Seen on one core, where the rain takes it and the game still misses
  pictures; the two looks side by side are hard to tell apart. Never with a graphics card.
- Some techniques leave the stadium for a place of their own: the hour stays there, nothing falls, no mist. The game keeps
  sending the stadium then, 2000 units higher (`Stadium` in `weather.h`). A quick save loaded from there starts outside of it.
- Footprints (`footprints.h`): whoever walks leaves them in the snow that lies, one foot after the other, the followers
  and the people of the place too. They are found by the shadow the game draws under them, on flat ground only. New snow
  fills them in fifty seconds at its hardest; once it has stopped they stay until the snow is gone, the last 480 of them.
  They are not in the quick saves: after one is loaded, those made before stay until they are filled.
- Not there yet: the snow on the pitch of a match; the scenery outside the picture is unknown; no puddle on slopes and stairs; the water does not show the
  colours of the scenery, only its shape; a lamp's light goes through walls; nothing measured on a phone.

**The sound.** Rain, storm, snow, blizzard and leaves are heard (`runtime/src/audio/weather_sound.h`): made sample by
sample from noise and sines, no recording, and nothing in the cartridge to take them from. It is the DS engine's own
file, so both games sound alike. After each picture of the lower screen, `pica.cpp` says what is in the air
(`weather_heard.h`); the thread that mixes the sound adds it to what the player hears, never to the mix the game gets
back. Where nothing is drawn (interiors, films, closing scenes, menus without the world) nothing is heard, after a
fade of 0.6 s (half a second later when the lower screen gets no picture at all). The storm draws no lightning here, so its thunder stays far: a roll every 10 to 26 s.

**Checked on 2026-12-31**, by looking at captures of the real game:

| What | Processor renderer | Graphics card renderer (llvmpipe, a software one) |
|---|---|---|
| Rain, storm, snow, blizzard, mist, leaves, hours | 9 places | Mark's Street: rain, storm, snow, blizzard, mist, night |
| Interiors, closing scenes, Sea Turtle's path with blizzard asked | nothing added | not tried |
| Story scene with dialogue, bag and menu | yes | not tried |
| A match of 11 (pitch and scenes): rain, storm, snow, blizzard, mist, leaves, hours | yes | night with snow |
| Photo mode: a town with the camera turned, the scenes of a match | rain, blizzard | not tried |
| The weather that knows the scenery | Mark's street: mist, rain; station and Federation: mist, rain, storm, night, sunset, drying; about 90 maps opened in the rain at night, 19 walked in, 4 of them in the mist too | Mark's street: mist, storm; station: rain and storm at night, with in-between pictures |
| 16:9 and in-between pictures | does not apply | yes, both |

**Not done or not tried:** a real graphics card, Windows, Android, matches in 16:9 or 21:9, every place
of the table with every weather, the sound on a phone or by ear against every music.

Seen on the way: in photo mode, turning the camera in a scene of a match puts large brown shapes around the players
(their outlines). Mended on the branch of the marks and shadows (c6cccbf), to come with its merge.

To try it in a running game with a control folder (`YW2_CONTROL`): `sky night snow`. `drawlog name` writes the draws of
one frame. With the GPU trace on, each frame with something added logs `added sky: light ... triangles`.
`tools/ie3_play/atmosphere_check.py` compares a street and the inside of a house with and without an effect, on the
same quick state. `test_daylight` and `test_weather` cover the places, the hours, the cycles, the 10 s changes, the mist
table and the particles; `test_weather_sound` the sounds.

## Accessibility

Its own top-level page under `SETTINGS` (after `Controls`).

| Option | DS | IE3 | Status | Note |
|---|---|---|---|---|
| **MENUS** Menu size (`75–200 %`), High contrast | yes | yes | fixed | plain black frame, brighter text, thicker outline |
| **COLOURS AND FLASHES** Colour filter (`Off`, `Protanopia`, `Deuteranopia`, `Tritanopia`), Filter strength (`25–100 %`) | yes | yes | fixed | Fidaner shift on Machado 2009 matrices; GPU shader `a11y_color.frag` and CPU path for non-GPU renderers |
| Reduce flashes | yes | yes | fixed | limits full-screen luminance rise per frame (`a11y_luma.frag`) |
| **KEYS** Press instead of hold | yes | yes | fixed | fast-forward and Auto-A switch on press |

## Standalone launcher (`runtime/src/frontend/launcher.cpp`)

The built-in ImGui launcher is separate from the external Tauri launcher. Its `Camera zoom` slider
matches `60–120 %` (`c9de7ce`, helper text updated for both below and above 100 %), and it still
shows a legacy `HUD size` slider that does not affect IE3.

## Mods, quick saves, achievements

| Item | DS | IE3 | Status | Note |
|---|---|---|---|---|
| Mods page | list of mods with options | same | fixed | lists every mod in use (with or without options); `[mod_settings]` applied at next start (`docs/MODS.md`) |
| Music mods (`music/<track>.wav`) | yes | yes | same | encoded to SAD for IE3 |
| Game data tools | `ie1_data.py`, `ie2_data.py` | `tools/ie3_data.py`, `tools/ie3_images.py` | fixed | players, techniques, teams (`docs/IE3-DATA.md`, `docs/IE3-IMAGES.md`) |
| Seeded randomizer | yes | yes | fixed | `ie3_data.py randomize --seed N` |
| Quick saves: 6 slots | yes | yes | same | Save / Load / Erase |
| Achievements page & popups | yes | yes | same | `achievement_popups` defaults to `true` |

## Photo mode and goal replay (DS: 2026-12-22)

**Off since 2026-12-24 in the three games**: no page, no shortcut group, no notice, no input log.
The code stays; `NTR_PHOTO_REPLAY=1` switches it on for tests.

- Rewind states are tagged with the game frame; `savestate::replay_request_begin` walks backward
  deltas without modifying the live rewind buffer, loading states every 4 frames with
  `kernel::set_slow` for 1/2 or 1/4 speed (silent during slow motion).
- `video/gx_capture.{h,cpp}` records a frame's GPU state, commands, and modified pages (`Tape`),
  and `Scene` replays it at up to ×4 for photo mode and Display live preview. Since `0f06240` /
  `f34c3c5`, photo/preview captures skip the per-command full VRAM readback and update
  `Pages::learn()` in place (including after `kind == 1`), stopping early if one screen repeats
  three times.
- The free camera turns around a depth measured once, when the photo opens, at 25 points of the picture
  (`photo::Depths`): what is in the middle, or the front of the picture when the middle is empty or more than
  1.5 times as far. In
  a match the middle is often a building behind the players, and turning around it threw them out of the picture.

## Speedrun timer and match statistics (DS: 2026-12-22)

Both features live on **Game** (no `Misc` page exists) and are **hidden and forced off** unless
`NTR_TRIALS=1`:

- `[ui] match_stats` defaults to `false` (`ie_config.h`, `settings.h`).
- `[ui] speedrun_timer` defaults to `false` (`ie_config.h`, `settings.h`).
- When `NTR_TRIALS=1`, `Match statistics` appears under `Game › MATCH` and the `SPEEDRUN` section
  appears under `Game`; the `Match` and `Speedrun` pages appear under `EXTRAS` when enabled.
- Mechanics match the DS engine: 3DS frame timing (59.831/s from kernel ticks), L + R + Select
  reset, splits in `speedrun/<stem>.json` and LiveSplit `.lss`, assisted run tracking (rewind,
  fast-forward, quick-save loads, `poke` commands), and 11v11 match memory tracking
  (`docs/IE3-MATCH.md`).

## Platform and HLE notes

- **CFG block `0x00130000`** (retail debug mode): defined in `runtime/src/hle/cfg.cpp` as
  `{0, 0, 0, 0}` (`0f06240`), verified by `runtime/tests/test_wave4_hle.cpp`.
- **Windows console**: hidden via `WIN32_EXECUTABLE TRUE` with `mainCRTStartup` entry point for
  both MSVC and MinGW (`0f06240`, `f34c3c5`).
- **macOS Apple silicon**: universal kit, 16 KiB guest page test (`test_host_pages_16k`), Metal
  shader checks, and Retina pause menu scaling fix (`f5dbf99`, merged in `ae7b632`).

## Notices and window

| Item | DS | IE3 | Status |
|---|---|---|---|
| Slow PC: question to lower the 3D, then a notice | yes | yes | same |
| Achievement toast | yes | yes | same |
| Screenshot / slot / erase / rewind messages | yes | yes | same |
| « Paused » title and « Press … to resume » | yes | yes | same |
| FPS in the window title, [<< rewinding], [>> fast forward], [A turbo] | yes | yes | same |
| Window icon from the cartridge | yes | yes | same |
| Story dialogue box drawn by the port | yes | off, code kept (`NTR_INTERFACE=native`) | fixed: `docs/DIALOGUE-BOX.md` |
| Port's own pages (players, items, equipment, techniques, formation, save, shops, indexes, blog, records, help, shirts, tournament, training spots, field menu) | yes | off, code kept (`NTR_INTERFACE=native`) | fixed: `docs/NATIVE-PAGES.md` |

## Remaining gaps

- **Left**: Direct3D 12 choice in Renderer; redrawn 2D; themes of `Game menus` (twenty-three pages wear them);
  still the console's in the themes: everything of the multiplayer and of the matches;
  a try of Time of day and Weather on a real graphics card.
- **Hidden behind env flags**: `Play with the buttons`, `Match statistics`, `Speedrun timer`,
  `Audio buffering` (`NTR_TRIALS=1`); Photo mode & goal replay (`NTR_PHOTO_REPLAY=1`); native
  pages/dialogue box (`NTR_INTERFACE=native`).
- **Not applicable to 3DS**: sound smoothing (`Sound quality`
  greyed out), Android touch controls and phone layout, online shortcuts and menu (IE1 first).

## DS side: departures from the glossary

Fixed in the DS engine on its branch `ds-glossary` (2026-12-21): « tu » everywhere in French,
« Quick save » (and its glossary words) instead of « Savestate » in the six languages, the Italian
and Japanese glossary words, and the owner's reference text for the small screen. The DS
catalogue takes IE3's wording for the texts both engines share, and its test
`tools/tests/test_ui_glossary.py` checks the glossary's words.
