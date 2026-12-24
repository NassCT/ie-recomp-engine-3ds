# The port's own pages

A screen of the game drawn as **one page of the window**, at its real resolution, instead of two enlarged pictures of the
console. The same pages as in the DS games' engine (IE1, IE2), with the same rules and the same look. Done here: **Players**
(the game's "Friends" screen). To do: Items, Equipment, Formation.

Off by default: Pause › Display › Advanced › "New screens (test)", at once and without a restart (`native_screens` under
`[video]`, the DS games' key). `NTR_NATIVE_SCREENS=0` in the environment keeps the game's screens, to compare. Once
finished it will be on for everyone, without a setting.

## How it works

Unlike on DS, **the game's screen still runs** and the page stands in front of it. `game/team_page.cpp` hooks five of its
methods (opening, frame, closing, buttons, stylus): the screen gets neither the buttons nor the stylus, and the page
writes the places into the list the screen keeps in memory. When it closes, the game itself puts that list back in the
team: the walkers, the spots of the formation, a free number for who comes in. So nothing is written in the roster but the
number of the shirt and the player excluded, both by the game's own functions.

| File | What |
|---|---|
| `game/team_rules.h`, `team_pitch.h`, `formations.h` | the rules, with no memory of the game: `test_team_rules` |
| `game/team_page.cpp` | the hooks, the list read and written, the view for the window |
| `game/roster.cpp` | the players, techniques, items and teams, read in the game's memory and the cartridge |
| `game/portrait.cpp`, `outlines.cpp` | the face and shirt of a player, from the cartridge's pictures, drawn larger with smooth edges |
| `game/cartridge_files.cpp`, `packed_files.cpp` | the files of the game's archive |
| `frontend/team_page.h`, `page_kit.h` | the page, drawn with Dear ImGui |

The page is shown again after a savestate or a rewind: its state is made anew from the game's list whenever that list is
not the one it left. The pause menu, the captures (`shot`) and the pause show the page.

## Players

| To | Mouse and keyboard | Buttons |
|---|---|---|
| choose a player | click | the arrows; L and R go through the reserve by three rows |
| swap two players | drag one onto the other | A, the arrows, A |
| the player's menu (equipment, techniques, items, walk with you, number, exclude) | right click | Y |
| sort and filter the reserve | the line above it, or its panel | X |
| line-ups: the best team, and three of your own | the button under the title | Select |
| search a name | the box above, or Ctrl F | |

What IE3 adds to the DS page: the **number** of the shirt, 1 to 20; a number someone has is swapped. The game turns
Select into Start before its screens see it, so Start opens the line-ups too. A team that has no name yet ("???") shows
only its formation. Your line-ups are in `ie3-lineups.txt` in the data folder.

**The figures on the plates are a reckoning of our own** (`team::fitness`), as on DS: the game has none.

## Seen in the game

English and French Team Ogre Attacks!, a chapter 5 save, 2026-12-24: the names, stats, FP and TP, techniques, faces and
the formation beside those of the game's own screens; a swap on the pitch, one with the reserve, the best team and a
line-up of our own, each still there in the game's Formation screen or when the page is opened again; the walkers; two
numbers swapped; Equipment, Techniques and Items opened from the page and back; drag, search and filters with the mouse; savestates taken on
the page and on the field; the pause menu over it; Japanese, high contrast, 4:3 and wide windows. Not seen: excluding a player (this
save has nobody who may be), a reserve of more than one row, a gamepad, Windows.
