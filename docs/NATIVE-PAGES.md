# The port's own pages

A screen of the game drawn as **one page of the window**, at its real resolution, instead of two enlarged pictures of the
console. The same pages as in the DS games' engine (IE1, IE2), with the same rules and the same look. Done here: **Players**
(the game's "Friends" screen), **Items**, **Equipment**, **Formation**, **Techniques**, **Save**, the **shops**, the **techniques index**, the **players index**, the **blog**, the **records**, the **help**, the **shirts**, the **tournament**, the **training spots** and the **field's menu** that opens them.

They are **off since 2026-12-24** (owner: the console's own screens are the only interface offered) and the code is kept:
`NTR_INTERFACE=native` in the environment shows them, with the matches (IE3-MATCH.md) and the dialogue box. The key
`[video] interface` of an older file no longer counts and leaves it at its first save. The letters have their own setting
(REDRAWN-PICTURES.md).

## In the menu themes

Pause › Display › Game menus › Modern (`[video] game_menus`, off at the start; `NTR_THEME=<name>` starts with them, for a test) shows these pages, in the looks of the
pause menu: **Players**, **Items**, **Save**, **Equipment**, **Techniques**, **Formation**, the **shops**, the **blog**, the **records**, the **help**, the **shirts**, the **techniques index**, the
**players index**, the **relations**, the **tournament**, the **training spots**, the **capsule machines**, the **transfers**, the **line-ups**, the **friendly matches**, the **entry of a name**, the **map**, the **new member** (`.themed` of `Screen::Where`) and the **field's menu** that opens them. The relations, the capsule machines, the transfers, the line-ups, the friendly matches, the entry of a name, the map and the new member have a page with a theme only.
The other screens stay the console's, and all of them with the second window. They follow the layout of the DS games' engine.

| File (`runtime/src/frontend`) | What |
|---|---|
| `themes.h` | the sheet of 1280 x 720 a page is laid out on, its colours, letters, lines, keys, menus and questions |
| `themed_parts.h` | the team on a line, the top of a player's card, the words on what is chosen, tabs, the search |
| `themed_dialogue.h` | the story's dialogue box (`DIALOGUE-BOX.md`) |
| `themed_cup.h`, `themed_join.h`, `themed_map.h`, `themed_name.h`, `themed_friendly.h`, `themed_lineup.h`, `themed_transfer.h`, `themed_capsule.h`, `themed_tournament.h`, `themed_train.h`, `themed_equipment.h`, `themed_techniques.h`, `themed_formation.h`, `themed_shop.h`, `themed_items.h`, `themed_team.h`, `themed_save.h`, `themed_blog.h`, `themed_records.h`, `themed_help.h`, `themed_shirts.h`, `themed_binder.h`, `themed_index.h`, `themed_relations.h`, `themed_menu.h` | the pages, over the same views and click areas as the older ones |

The themed Players page has the team in a list with the reserve beside it, not the pitch: `kTeamGrids` (`game/team_view.h`) says how
each look lays them out, and the arrows (`team::beside`) follow it. A question opens where a second click on an answer does nothing.

The field's menu covers the game's picture: its lists, the chosen line, if it opens no list, on a large card which opens it when clicked, and a small
note, with no frame, of the four who walk with the hero (their uids: `kMatch + 0x4CC`, two bytes each; on large cards until 2027-01-01,
players took them for buttons); the
bag that opens it stays the game's. Under a themed page the small screen keeps its place (`covered_until`, `sdl.cpp`). Seen on 2026-12-31: the four looks, its lists by
button and mouse, the third one with the story's bits put in memory, the openings and closings frame by frame, German in 4:3 and 21:9.

A page closed stays black for three frames (`Screen::leave`), or the frame of the game's small screen would flash before the
next one. High contrast gives the dark cards on black. A window that is not 16:9 keeps the sheet whole, the ground goes on around it.

Seen in *The Ogre Attacks!*, Linux, processor renderer, French, 2026-12-31: the four looks; buttons and mouse, a player dragged, something put on, taught, given, thrown away and
sold for real, a real save; the openings and closings frame by frame; 4:3, 21:9; the second window. Not seen: a real gamepad or touch screen, Windows, the other editions.

**The capsule machines** are the first page where the game's screen keeps its buttons and stylus methods:
they also move it from a state to the next (`+0x1F6`: 2 choose, 4 coin in, 5 and 6 turning, 7 fallen, 9 "call them?", 10 "give up?", 11 an item), and the stylus one drives the coin.
`Where::live` says so: the hook of the buttons puts there the one button the page asks for (`gives`), the arrows then A for a click. The draw, the coins spent, the player who joins
stay the game's. Seen on 2026-12-31: the four looks by buttons, Inazuma by mouse alone, a player who joined the team, one refused, German in 4:3 and 21:9; the item and the empty
machine were put in memory. After "Yes" with a full club, the page of the new member comes.

**The transfers** (the left terminal of the dormitory) are two such screens. The teams: `+0xFD8` its state (4 a menu opens, 5 it waits, 6 it leaves), `+0xFD9` 0 the list or 3 the question,
`+8` the page of six and `+0xFA4` the line in it, 60 bytes a team from `+0x6C` (name, number at 52, open at 58). The players: `+0x14` its state (6, 7, 8 the same team again, 10 it leaves),
`+0x15` 0 the list, 1 "invite them?", 2 another search, 3 the price; `+0xAC` how many, `+0xB4` 8 bytes each (uid, price line). What they say is the text of the game's box (`0x08B317C8`).
A page of the game's list is a column of ours. After its last words the screen leaves on a press the game's box takes: `View::talks` gives it the click.

**The new member** (class `0xF3FFE4`) comes when somebody joins: from a capsule machine with a full club, the transfers, the story. `+0x10` its state (5 it puts up a list or a question, 6 it waits, 7 and 8 it leaves),
`+0x14` what it does (0 the list, 1 "replace?", 2 "refuse?", 5 its first words). `+0x84` the members, 56 bytes each (level `+0x20`, uid `+0x24`, flags `+0x30`: one of `0x14A0` cannot leave; `+0x35` is in the team), `+0x2E04` how many,
`+0x2E08` the uid of the one who comes, `+0x2E3C` their level, `+0x2E10` cannot be refused, `+0x2E74` and `+0x2F48` the page of eight and the line. They are not in the roster yet: their sheet is reckoned from `unitstat.dat` and
`status_up.dat` (`unit_at_level`, `game/units.h`), checked on the members of a club who were never trained, at levels 10, 50 and 99. The same screen serves the exchanges with another console (`0x08B40A60` + 116, 118, 119): it stays the game's there.
Seen on 2027-01-01 with a full club, from a capsule machine: the four looks by buttons; by mouse in German and in 4:3, one replaced (the sheet is the one they then have in the club), one refused. Not seen: a club with room, the story and the transfers.

**The line-ups** (Infos, `Composition`): one screen for Solo, one for the three Multi (which one: `0x08B41AE2`, 0 to 2). Both keep the 16 of the team and 104 lines of players, 88 bytes a line in Solo
and 80 in Multi, and the cursor as a list, a line of 8, a scroll and a page (`Fields` in `lineup_page.cpp`). `+0x70` their state (5 a menu opens, 6 it waits), `+0x71` 0 choose, 1 one is held, 2 the swap shows,
3 (Multi, by Y) "keep the Solo team?", which copies it. Solo exchanges two of the team, or one of them with one from outside; Multi the second alone. A column of the page is two pages of the game's list:
to go anywhere in a button or two, the page writes the list's page, or its line, one short of the target and gives R or an arrow. Seen on 2026-12-31: the four looks, a swap in Solo and in Multi, the copy,
by buttons and by mouse, German in 4:3 and 21:9, the openings and closings frame by frame. Not seen: the times the story asks for a player there, an empty place of the team.

**The friendly matches** are two screens on one page: the board, then who plays. The ten boards are `logic/PracticeGameN<language>.dat`, 94 bytes a square: its kind (start, match, chest, played in town), the half of
the board and its place there, the team or the prize, four links, the condition (a line of `ClearCondition.dat`). `friendly::place` makes one board of the two halves, its columns at even steps. The titles are `logic/BattleRouteTitle<language>.dat`, 64 bytes a line: the board's number, then the words.
The save keeps 88 bytes a board from `0x08B41718`: a word a square (wins from bit 5, best rank in bits 2 to 4; for a chest, taken in bits 11 and 12, to take from bit 13), then the squares known (`+0x48`) and open (`+0x50`).
A chest reached is not one to open: only its word says so. Board: state `+0x2A` (5 ready, 4 between two questions: `Where::passing` keeps the page lit), `+0x2B` 0 choose, 1 leave?, 2 play?, 3 a prize; square `+0x3D3`.
Who plays: state `+0x0C`, `+0x0D` 0 choose, 1 start?, 2 refused (`+0x248` why), 3 "it will save", 4 which team for two consoles (`+0x23C`), 5 the words on the link, answered by the page; `+0x234` who (0 ours, 1 to 3 Multi, 4 two consoles).
The page answers "leave?", "play?" and "start?" itself. Seen on 2026-12-31: board 0 by buttons and mouse up to the kick-off, with our team and with a Multi one, then a match played to its end by the test bot (one goal put in memory) and counted on the board; two consoles up to the save page; a savestate taken on each screen;
the four looks, German in 4:3 and 21:9, the openings and closings frame by frame. The nine other boards, the two prizes and the condition refused with the board's number or its squares put in memory, the three other
refusals with their number put there. Not seen: a match asked for in town, two consoles linked.

**The entry of a name** (class `0xF3EF44`) serves the player, a new team, the search of a player and the passwords: `0x08B41D18` says which (+4), the length
in bytes (+8) and the letters (+12). Its three keyboards (small, capitals, accents) are squares of two bytes, 24 across and 6 down, a letter of
one byte written twice; `0xA082` to `0xA882` are the keys that write nothing. The page puts them on five lines, in the French order in French (`name::keys`), and gives each letter to the game's own
function for a key (`+0x1A2EEC`), which counts, erases, plays the sounds and refuses. The player's keyboard writes in it at once: Enter confirms, Esc leaves, Backspace erases, F1 to F24 keep their shortcuts (`page_event`, `sdl.cpp`); a letter the
game does not have loses its accent, or is refused. The cursor shows for a gamepad only. Its two refusals and the word after a right password are said over the page.
Seen on 2026-12-31: a new game's name by keyboard, buttons and mouse, leaving and confirming, a wrong password, a savestate, the openings and closings frame by frame, the four looks,
German in 4:3 and 21:9; the team's name, the refused name and the right password with a byte put in memory.

**The map** (class `0xF3F0C4`, at a town's edge or from the caravan) is a screen whose buttons and stylus methods are kept too. `+0x0C` its state (0 to 7 it loads, 8 it waits, 9 and 10 it leaves), `+0x1C` the places, 36 bytes each
from place 1 (left, top, width, height on 256 x 192, then the eight neighbours by the arrows), `+0x102` the map, `+0x104` the place chosen, `+0x105` where the team is (19: elsewhere, 20: the caravan), `+0x10C` a bit a place open.
0x08B37AC0 keeps the map to open, x 21 + the place; 0x08B2E068 the map the team is on: the game shows it on Japan even from Liocott, the page does not.
Maps: 0 Japan, 1 and 9 Tokyo's north and south, 2 to 8 seven towns this game never opens, 10 Liocott, 11 to 17 its districts, 18 to 22 its five islands, 23 its centre, 24 Mount Fuji. Place 19 is the larger map, 20 the caravan.
The pictures are `a_field/gmap_b_NN.arc`, the largest texture of each (Japan in ETC1A4). The names are drawn in them, in the cartridge's three languages: ours are the same in English, French and German, our own in Italian, Spanish and Japanese.
The names on the page move apart when they touch. The game's picture is on the other screen there, so the page's light is the small screen's. Between two maps it stays lit. A click puts the place in the screen, then presses A.
Seen on 2027-01-01: every map that opens, its places opened in memory, by buttons, Inazuma in French; the four looks; by mouse, German and Japanese, from 480 x 800 to 1280 x 720; going for real to the caravan, out of it, then to a place by a click. Not seen: a real gamepad or touch screen.

**On a phone** a lying one shows these pages, an upright one the game's two screens (`page_fits`). `PageFinger` (`phone_controls.h`) makes a
tap a click when it is lifted, and one that moves a player dragged or a list that goes with it; Android's Back is B over a page and the pause
menu on the field. The sheet keeps to what the notch leaves, its keys become buttons. `NTR_PHONE_CUT=left,top,right,bottom` makes a notch and
`NTR_PHONE_SCALE` a display's scale, for a test. Seen on 2027-01-01 on a PC at 900 x 405 (most pages, the four looks for the menu), a finger
simulated. Not seen: a shop, a real phone, a tablet.

A formation chosen for a battle of four on its page was seen on the pitch at the kick-off, and the battle played to its end.

A sheet shrinks as a whole: under 1280 x 720, its small letters do too (`g_small_text`), or a name would need more room than its card has.

## How it works

Unlike on DS, **the game's screen still runs** and the page stands in front of it. `game/native_page.cpp` hooks five
of its methods (opening, frame, closing, buttons, stylus): the screen gets neither the buttons nor the stylus, and the
page calls the game's own functions or writes what the screen keeps in memory. To leave, it writes the next screen and the
closing state, and the game closes its screen itself.

**Players** writes the places into the list of the game's screen. When it closes, the game itself puts that list back in the
team: the walkers and the spots of the formation; a spot left free on the pitch gets the first of the bench there. So
nothing is written in the roster but the number of the shirts (a player who comes in gets one that nobody wears) and the
player excluded, both by the game's own functions. The closing puts back only as many lines as the team had when the screen
opened, and nobody on the bench without a spot: the page raises that count (`kTeamLines`) and gives the spot when a free
place is filled.

The page steps aside while the game's screen is in one of its own menus (sub-state not 0): the setting was turned on
there, or a savestate was taken there. A sort of the game's screen is undone first, or the closing would bring the list of before back.

| File | What |
|---|---|
| `game/team_rules.h`, `team_pitch.h`, `formations.h` | the rules, with no memory of the game: `test_team_rules` |
| `game/native_page.cpp`, `pages.cpp` | what every page needs: the hooks, the buttons, the fades, savestates; the open page, for the window |
| `game/team_page.cpp` | Players: the list read and written, the view for the window |
| `game/items_page.cpp`, `items_rules.h` | Items: the bag, giving, throwing away; its rules: `test_items_rules` |
| `game/equipment_page.cpp`, `equipment_rules.h` | Equipment: what is worn, what the bag has; its rules: `test_equipment_rules` |
| `game/formation_page.cpp`, `formation_rules.h` | Formation: the places, the formations, the special tactics; its rules: `test_formation_rules` |
| `game/techniques_page.cpp`, `techniques_rules.h` | Special Moves: what a player knows, the manuals, the partners; its rules: `test_techniques_rules` |
| `game/save_page.cpp`, `save_rules.h` | Save: this game, the last save, writing it; its rules: `test_save_rules` |
| `game/shop_page.cpp`, `shop_rules.h`, `worn.h` | the shops: what is sold, buying, selling, putting on; its rules: `test_shop_rules` |
| `game/binder_page.cpp`, `binder_rules.h`, `list_rules.h` | the techniques index; its rules: `test_binder_rules` |
| `game/index_page.cpp`, `index_rules.h` | the players index; its rules: `test_index_rules` |
| `game/blog_page.cpp`, `blog_rules.h` | the blog; its rules: `test_blog_rules` |
| `game/records_page.cpp` | the records |
| `game/shirts_page.cpp` | the shirts |
| `game/relations_page.cpp`, `relations_rules.h` | the relations' map (a terminal of the dormitory): who can join, what it costs, the chests; its rules: `test_relations_rules` |
| `game/tournament_page.cpp`, `tournament_rules.h` | the tournament's table; who won what in each |
| `game/train_page.cpp`, `train_rules.h` | a training spot: who trains, then what it gave |
| `game/capsule_page.cpp`, `capsule_view.h` | a capsule machine: the coin, the handle, the player or the item won |
| `game/join_page.cpp`, `join_view.h` | the new member: where they go, or who leaves when the club is full |
| `game/transfer_page.cpp`, `transfer_view.h` | the transfers: the teams, then the players of one of them |
| `game/lineup_page.cpp`, `lineup_view.h` | the line-ups, Solo and Multi 1 to 3 |
| `game/name_page.cpp`, `name_view.h`, `name_rules.h` | the entry of a name or a password |
| `game/friendly_page.cpp`, `friendly_view.h`, `friendly_rules.h` | the boards of friendly matches, then who plays |
| `game/map_page.cpp`, `map_view.h` | the map of a town, of Japan or of Liocott: where to go |
| `game/emblem.h`, `cartridge_texture.h` | the teams' emblems, a texture of the cartridge |
| `game/game_settings.cpp` | the game's own settings, shown by the pause menu |
| `game/help_page.cpp`, `help_rules.h` | the help; its rules: `test_help_rules` |
| `game/units.cpp` | who the cartridge knows: the players, the people of the story, and their faces |
| `game/field_menu.cpp`, `field_menu_view.h` | the field's menu: the game's lists, what is left out of its picture, a click: `test_field_menu` |
| `game/roster.cpp` | the players, techniques, items and teams, read in the game's memory and the cartridge |
| `game/portrait.cpp`, `outlines.cpp` | the face and shirt of a player, from the cartridge's pictures, drawn larger with smooth edges |
| `game/cartridge_files.cpp`, `packed_files.cpp` | the files of the game's archive |
| `frontend/team_page.h`, `items_page.h`, `equipment_page.h`, `formation_page.h`, `techniques_page.h`, `save_page.h`, `shop_page.h`, `binder_page.h`, `index_page.h`, `blog_page.h`, `records_page.h`, `help_page.h`, `shirts_page.h`, `tournament_page.h`, `train_page.h`, `field_menu.h`, `page_parts.h`, `page_kit.h` | the pages, drawn with Dear ImGui |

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

## Items

The bag on the left, in the order of the game's own list; the team on the right with its FP and TP, those the item helps
first, and what it would give them. Two tabs: what is used up (drinks, food, meals) and what is kept (maps, tickets, keys).

| To | Mouse and keyboard | Buttons |
|---|---|---|
| choose an item | click, wheel | the arrows; left and right by eight |
| give it | click a player | A, the arrows, A |
| use a map, a ticket or a notebook | "Use" | A |
| throw one away, or go to Equipment, Techniques, Formation | right click | Y |
| heal the whole team | its button | X |
| the other tab | click | L, R |

"Heal the whole team" is our own, as in IE1 and IE2: one thing after the other to whoever is the most tired then, until every
gauge is nine tenths full or nothing is left for it. The drinks and the food go before the meals, the smallest that is enough,
and what gives "all" only when nothing smaller can do (`heal_plan`). The page shows what it takes and what each player gets, and
asks first.

What the game's code says (addresses in `game/items_page.cpp`, `game/roster.cpp`): how many of each item, a byte each, at
`0x08B40B10 + id` (those worn included); the records of `logic/item.dat` are hidden in memory as in the file. Giving is
the game's `0xCEE4` (+ module), throwing away its `0x16C804`; whether an item was taken is read in its count. A map or a
ticket starts the event 35500000 + its number: it says what it opens and takes it from the bag. The page stays behind the
port's dialogue box meanwhile, and gives way to the game's screen when nothing is said for a second and a half. In a match
the items are still the game's.

## Equipment

The team on a line, what the chosen player wears with their stats, and what the bag has for the chosen place, each thing
with what it would change.

| To | Mouse and keyboard | Buttons |
|---|---|---|
| choose a player | click a face | L, R, left, right |
| choose a place: boots, two accessories, the team's gloves | click | up, down |
| see what a thing changes | the mouse over it | A, then the arrows |
| put it on | click | A |
| put on the best of the bag | its button | X |
| take it off, or go to Items, Techniques, Formation | the menu | Y |

Opened from Players for one of the reserve, it shows that player alone, as the game does.

"Best equipment" is our own, as in IE1 and IE2: for the player's position, by the same reckoning as the best team; the page
names the things, shows what they change and asks first. Nothing is taken from another player; a goalkeeper's gloves are the
team's (`offer`).

What the game's code says: a player's record has the boots at +0x10 and the accessories at +0x12 and +0x14; the gloves are
the team's (+74 of its record), as are the boots (+48) and gloves (+52) worn with nothing else. The two accessories are
never of the same kind. What an item adds is 16 bytes of a table (`*(0x08B3D6C0 + 2012)`), by the number under its points
in `item.dat`: FP, TP, kick, body, guard, control, speed, guts, stamina. The bag counts what is worn too: the page shows
what is left. Changing is the game's `0x158478` (+ module), the gloves its `0x15B00C`.

## Formation

The menu's Formation > Story. The team in its real places on the pitch, the bench, and the club's formations, each with
its own small pitch.

| To | Mouse and keyboard | Buttons |
|---|---|---|
| swap two players | drag one onto the other, or click both | A, the arrows, A |
| see a formation on the pitch, with the way each player would go | the mouse over it | X, then the arrows |
| take it | click | A |
| the special tactics (read only: they are used in a match), the key player, Equipment, Techniques, Items | the menu, or a right click | Y |

The gains and the strength of each line are the port's own reckoning, that of the Players page. The rest is the game's.

What the game's code says: this screen keeps its state in bytes (+34, 6 when ready; +35 what is open on it), not where the
others have theirs. The places are the team's list (`0x08B3D6C0 + 0x40C`), swapped by `0x13591C` (+ module). The formations
are the items of kind 14 (the screen's list, +1652), taken by `0x135608`; the special tactics those of kind 18 (+4064), a
record of 20 bytes each (`*(0x08B3D6C0 + 2060)`: kind, cost at +4, name and words in `logic/tacticscmd.STR` at +12 and +14).
The key player is a flag of the player's record (+0x5A, 0x2000). Who may go where is in the same flags: 0x20 not in the
eleven, 0x100 not on the bench, 0x200 nowhere else, 1 not in goal. The game checks the team before it closes (`0x1A8690`):
the page asks it and says so when it refuses. A place left free is filled on the pitch only, which is what that check asks.

The battles' team (four a side) is the same class with the flag `kAsked + 286`, and our page only in a theme: without one it
stays the game's screen. Its formation is at the team's +0x24, its four and their places at `kMatch + 0x4CC + 16 * side` (four
uids, then a byte each at +10), its formations the items of kind 17, ids 101 to 114 (records 50 to 63 of `fmt.pkb`, drawn by
`fmtsm.dat`), its key player the flag 0x4000. It has no bench and no special tactics. Seen in *Team Ogre Attacks!* (Linux) in
the four themes, with the buttons, a simulated gamepad and the mouse, at 16:9 and 4:3: a swap, a formation, the key player, a trip to Equipment.

Still the game's own screen: the teams kept for Battle and Connect, and during a match.

## Techniques

The game's Special Moves. The team on a line, the six techniques of the chosen player (kind, element, TP, how far it has
grown, the partners' faces), and the manuals of the bag, greyed with the reason when this player cannot learn one.

| To | Mouse and keyboard | Buttons |
|---|---|---|
| choose a player | click | L and R |
| learn a technique | click a manual | Learn in the menu, or A on a free place |
| choose who does it with them | click the technique, then a player | A |
| go to Items, Equipment, Formation | the menu | Y |

A manual is used up. Its technique takes the fifth place, then the sixth, then the place of one of the two, never one of the
player's own four; the page always asks, and "No" is ready when a technique would be lost. "Random" leaves a partner to the
game, as on its own screen. Opened from Players for one of the reserve, the page shows that player alone; the game would show
the first of the team.

What the game's code says: this screen keeps its state in bytes (+16, 5 when ready; +17 what it does then, 1 for the six).
A technique is 36 bytes of a table (`*(0x08B3D6C0 + 2004)`): partners at +10, what is asked of each at +11 and +15, the letter at
+19 (1 L, 2 or 4 B, 8 C), how it grows at +20 (1 to 3 "L2", 101 to 103 "+1", 201 to 203 "V2"), its words at +26. A manual is an item
of kind 15, whose points are the technique. Who can learn it is the game's `0x1839EC` (+ module), learning its `0x16C74C`; the
partners are read by `0x184040`, kept by `0x1051C` in the player's record (+0x1C, two for each place), and `0x2311C0` says who
can be one: a player of the eleven.

## Save

This game on the left, what is in the save on the right with the time played since, and one button. A saves, B leaves. A
second question comes only when the save is further than this game or another player's, and a double click does not answer it.
A save under way cannot be left.

What the game's code says: this screen keeps its state in bytes (+12, 4 when ready; +13 what it does then, 1 for its card). It
stays there for as long as the page is open: the page calls the two routines of the screen itself, `0x2EA4C` (+ module) to put the save
together and start writing it, `0x15F13C` until it answers 0. The game writes from a thread of its own, and is not told when
the file of the computer could not be written; the page asks `save_on_disk()` (`game/save_store.h`; not with
`NTR_SAVE_FORMAT=console`) and says so. What the game knows of its save is in its memory, so a savestate brings back that of
its time: the page puts there the one of the disk whenever it opens, a state is loaded or a save ends. It is at `0x08B41C74`, as in the file from 0x40 ([`IE3-SAVE.md`](IE3-SAVE.md)), all
zeros when there is none.

`0x08B41D18` + 276 says what the screen is for: 0 the field's menu, 1 the story, which offers to save (`0x307E` 1 of its scripts), others
the title and the exchanges, where it stays the game's own. For the story the game opens it on its question (+13 is 12, and "No" is
chosen) in place of its card; the page is the same and, leaving it with or without saving, the story goes on. It answers after half a second only, or a button that hurried the words would save. In the themes only.

## Shops

What is sold on the left with its price and how many are in the bag; on the right the team with what the chosen thing would
do for each: what they would get back, what it would change against what they wear, or who can learn from the manual. Up and
down choose, left and right the quantity (L and R by ten), A buys or sells after a question, Y puts a thing of the bag on a
player without leaving the shop. The price of the whole is on the line, what will be left under it. A click on the chosen
line asks too; for a moment after a deal a second click does nothing.

What the game's code says (addresses + module): the screen `0xF3D08C` keeps its state at +20 (4 ready, 5 leaving) and what
it does then at +21 (1 the list). It is opened with one number: the low byte is the line of `logic/ShopName.dat`, bit 31
to sell. What a shop has is not that number but the byte `0x08B41C70`, a line of `logic/shop.dat` (35 items, some shown only once
a mark of the story is set). `0x7EC8C` makes the list of the screen (+1268, 12 bytes a line: item, its text, how many in the bag,
price; how many at +1272), in the order of `logic/itemsortlist.dat`: the page reads it, and has it made again after each deal.
Buying is `0x2807EC`, selling `0x27FCDC`: 0 when done, at most 99 of a thing with those that are worn, 999 999 points, half
the price back. Putting on is what this screen does itself, `0x105D4` then `0x16CB9C`, or `0x15B00C` for the team's gloves; the page
gives an accessory the place of the one of the same kind, or a free one. "Never had" is the club's list of the techniques it has seen
(`0x08B41A92`, a bit each).

## Techniques index

"Infos", "Index tech." of the menu: the techniques of a kind on the left with their TP, how many of the club know them and
how many manuals are in the bag; on the right what the game says of the chosen one and who knows it. L and R turn to another kind,
Y sorts (TP, name, element), A shows the next players, B leaves.

What the game's code says (addresses + module): the screen `0xF3F7C0` keeps its state at +208 (10 the choice of a kind, 11
its list, 12 who knows a technique, 13 leaving). As it opens it takes note of what the club's players and the manuals in the bag teach, then
makes the whole table at +3276, 18 bytes a technique (how many at +242), from `logic/sp_binder.dat`: the page only reads it.
The players are at +246, by uid. While the screen is in one of its own lists (a savestate taken there with the pages off), it
stays the game's: `Screen::Where::others`.

## Players index

"Infos", "Index" of the menu: the players of the club by letter, the teams played against, the places where players are found. L and R
turn to another of the three; the column on the left goes to a letter, a team or a place. X (or Ctrl F) searches a name, Y
shows only those marked new, B leaves. The sheet below says who the chosen one is and, as the game's own, how they join
the club: by the story, a capsule machine and its coin, a transfer, the place where they are met.

What the game's code says (addresses + module): the screen `0xF3DD0C` keeps its state at +0x1C88 (5: ready) and the list it shows
at +0x1C54, the first of all being at +0x1568 of the screen itself; bit 2 at +0xB4 of that list leaves, after a fade of both
screens (`0x18BE34`). The page stands only in front of the first list: in another one (a savestate taken there with the pages off) the
screen stays the game's until B leads back to it.

- **Who is listed**: `logic/usearch.dat`, 44 bytes a player: uid at +0x24, way to join +0x26, place +0x28, team +0x2A (1: the club),
  bit 2 of +0x2B: listed. The places are `logic/BinderData_AREA.dat`, the teams `logic/BinderData_O.dat`; the players of a team are
  the first 32 of its roster in `team.pkb` (the four after them are not of the team), so that some are in several teams.
- **What is known of them**: in the save (`0x08B40A60`), a bit for each line of `unitbase.dat`: met in a match against their
  team +0x624, joined +0x76C, new +0x8B4, met by the club +0xA46; the teams played against at +0x4F8. The text of a player is
  told once they have joined, or once their team was played against. `0xAF7BC` takes "new" away, when the cursor comes on them.
- **The way to join**: `0xA89F4`, numbers of the game's texts.

## Blog

The posts the story has given on the left, the one under the cursor on the right with its comment. It opens on the first post
not read, else on the latest.

| To | Mouse and keyboard | Buttons |
|---|---|---|
| read a post | click, the wheel | up, down; left, right, L, R seven at a time |
| go to the next one not read | its button | A, Y |
| leave | its button | B |

What the game's code says: the screen keeps its state at +0x34 (8 the list, 9 a post, 10 leaving) and the page of its list, four posts,
at +0x3C. The posts are 188 entries of 4 bytes at `0x08B380A8`: a number (0: none), what is known (bit 0 not read, bit 1 the comment
is shown), whom it is about. The number is a line of `script/blogpost.dat` (590 bytes: who writes, the shirt, the expression, the title at
+8, the text at +0x4A, the comment at +0x24C, a line of `script/blogres.dat`, 266 bytes, its text at +8). In a text the first `%s` is the full
name, the second the nickname; the posts 8 and 10 speak of an item (its byte +0x25). The three managers are not players: they are in
`logic/unitbase_npc.dat` (80 bytes a line: the name at +0x10, the uid at +0x40, the head at +0x42).

## Records

The two screens of the game on one page: the totals, the ten best scorers and the ten most used. B or its button leaves.

What the game's code says: the state is at +0x10 (5 ready, 6 leaving), the screen shown at +0x14. It counts everything when it opens: the
scorers at +0x424 and the most used at +0x474, ten times 8 bytes (uid, rank, how many), the totals at +0x4C8 (hours, minutes, the first of
each ranking, challenges, friendly matches, players recruited, then a byte each: players in the club, battles won, players met, shirts, the
last three in hundredths). From the title's menus they are those of a save (the scene
manager's request at +8, its number at +8: 0x1B or 0x1D, seen as the screen opens): there the screen stays the game's.

## Help

The subjects of a tab on the left, the one under the cursor at once on the right.

| To | Mouse and keyboard | Buttons |
|---|---|---|
| choose a subject | click | up, down |
| turn its pages | click the page, the wheel | A, right, left |
| change tab | click | L, R |
| leave | its button | B |

A page that speaks of the stylus is our card with the player's own controls (`CONTROL-WORDS.md`), unless the stylus or the mouse was used last;
what each element beats is drawn by the page; the others are the cartridge's pictures. The names of the subjects are ours, translated:
the cartridge has them in pictures only. "?" is a subject the story has not explained.

What the game's code says: the state is at +0x34 (4 ready, 5 leaving; the word at `0x08B5DF24` makes the other screen go too). The subjects come from
`logic/SystemMenuOrder.dat`, read into +0x364 (how many at +0x360), 16 bytes each: given or not, the names of its pictures, its button
(from 1, from 0x10 in the second tab), how many pictures. A picture is `a_data_replace/help_b/data/ie03o_<name>.arc` of the language: a
512 x 256 texture, the 320 x 240 shown at its top left.

## Shirts

"Infos", "Maillot": the shirts of the friendly matches on the left, the player who tries them on in the middle, in 3D.

| To | Mouse and keyboard | Buttons |
|---|---|---|
| choose a shirt | click, the wheel | up, down |
| change who tries it on | click an arrow | left, right |
| a player or the goalkeeper | click | X |
| wear it and leave | its button | A |
| leave without a change | its button | B |

The player is the game's own drawing: the page shows the left of the small screen (`scene` of `render_page`), where the game's words and buttons
are left out (`hidden_sprites.h`) and the picture behind the player is kept.

What the game's code says: the state is a byte at +0x10 (5 ready, 6 leaving), what it does at +0x11 (1 the list, 2 and 3 its questions). The list is
at +0x8C (the line, how many), the shirts at the pointer at +0x148, four bytes each, the item first; its look is at +0x26 of the item's line.
Who tries it on is at +0x144, as a goalkeeper at +0x15D. Trying one on writes the team's +0x28; the one chosen is the team's +0x40, and leaving
without a choice puts +0x28 and +0x2C back from +0x15A and +0x15C. Before some matches with another console (0x0F and 0x1E of the scene manager's
request) the same screen has questions of its own: there it stays the game's.

## Tournament

"Infos", the last line: a bracket for Asia and for the last four, the two groups between them. The game shows a finished
picture for each day, `demobg/data/ie03o_tnNN.arc`, and has none of its figures: `tournament_rules.h` has the matches as
read on the sixteen pictures, and counts the points from them. A mod that draws other pictures is not seen here.

Its screen (class 0x00F3F748) has the number of the table at +0x1C, taken from the story's variable 0x17 (the word at
0x08B2E060), and its state at +0x24, a byte: 4 while it waits. A, B and the mouse call its own keys function, which leaves.
The names are those of `logic/team.pkb`, in the game's language, and the emblems those of `emblem_l`. The four teams Japan never
meets have neither: their names are ours, their emblems cut out of the first picture.

## Knock-out tournament

`game/cup_page.cpp` reads the game's screen, `frontend/themed_cup.h` draws it. In the themes only. The page writes nothing of the
tournament: it moves the game's own lines and answers, and the game draws the teams, counts, gives the prizes and saves.

The screen's class is `0xF41188` (opened at module +0x252D3C, each picture +0x25338C, closed +0x253680, buttons +0x252C84, pen +0x253B20).

| At | What |
|---|---|
| +0x160 | 5 waits for the player, 4 puts up what comes next, 6 and 7 leave |
| +0x161 | 0 menu, 1 draws a new one, 2 opens the saved ones, 3 reads the names, 4 the table, 5 and 7 a win drawn, 6 and 8 before match 2 and the final, 10 to 12 won then the prizes, 13 the saved ones, 14 stored, 15 a question, 16 to 19 StreetPass |
| +0x2F4 | the question: 1, 3, 5 before a match; 2, 4 match over; 6 lost; 7 give up; 8 save; 9 leave unsaved; 10 overwrite; 11, 12 send. Its text is 773 + n |
| +0x2D0, +0x2E0 | the menu's line, the saved one's line |
| +0x2D4, 2D8, 2DC, 2E4, 2F0 | the answer to 7, 8, 9, 10, 12: 1 is yes |
| +0x30C, 31C, 33C | the eight teams: number (ours: its emblem), level, name of 32 bytes |
| +0x43C, 45C, 4D0 | winners of the first round and of the semi-finals, the round |
| +0x494 | the cup's name, 25 bytes |
| +0x4EC, 510 | prizes of 12 bytes (number, icon, amount, kind: item, experience, motivation, friendship), and which were given |
| +0x534 | the saved ones, 396 bytes each, the name at +0x170; as stored, 28 bytes each at the pointer +0x10 |

The result of a match comes back by `0x08B1E066` (1 won), with the round at `0x08B1E06D` and the winners' bits at `06B` and `06C`. The page is not
put up for the StreetPass uses (+0x08, byte 8 is 27 or 29). "Play" answers the game's "Match n°1!" by itself. On the prizes the game takes A only after a new tournament (`0x08B1E06A`) or with experience won
(+0x52C), and B only when neither: the page sends the one that works.

## Extras of the title screen

`game/bonus_page.cpp` reads three of the game's screens, `frontend/themed_bonus.h` draws them: the menu, the videos, the collection with its
soundtrack. In the themes only. The videos themselves, the illustrations and "Surprise" (a scene, the prologue of the next game) stay the game's. The page moves the
game's own lines; the chosen video or song, in an order of its own, it writes in the game's memory, then gives A or B. The videos' pictures behind are not redrawn then: a
theme taken off there makes the game load them again (state 12). Its offsets, in a screen:

| Screen | At | What |
|---|---|---|
| menu, class `0xF3E628` | +0x60 | 5 waits, 6 and 7 leave |
| | +0x64 | the line, which is the screen it opens: 2 videos, 7 collection, 8 surprise (*Ogre* alone) |
| | +0x6A, 6B | 0: the collection, the surprise does not open |
| videos, `0xF3F13C` | +0x0C | 9 waits, 10 starts one, 11 and 12 the video, 13 and 14 leave, below 9 it loads |
| | +0x44, 48 | how many there are, then the same made even |
| | +0xBC, CC | -> 116 bytes each (picture's number, file at +2, label at +12, title at +27); -> a byte each, 1 once seen |
| | +0xC0, C4, C8 | the place in its 4 x 2, the first column, the video: place + 2 x column |
| | +0xD0, D4 | the picture's number and "changed", for the other screen |
| collection, `0xF403BC` | +0x78 | 18 its menu, 20 the illustrations' menu, 21 an illustration, 22 the soundtrack, 23 while it plays, 9 to 17 on the way, 27 to 30 fades around 21, 31 and 32 leave |
| | +0x7C, 84 | the menu's line from 3, the illustrations' from 8 |
| | +0x88, 8C, 84, 90 | the song: column and row in 5 x 4, 20 + its place, which of the three lists |
| | +0xD8, DC | -> 144 bytes a song (title at +16); how many |
| | +0xE0, E4 | what plays (100 x list + place, or -1); not 0: B does not stop it yet |

The pictures are `menu_movview_cg_t/data/ie03o_mvup_eNN.arc`, cut to what is not empty. The collection of *Bomb* and *Lightning* has other lines and stays the game's.

## Training spots

Two screens of the story, one page here: who trains the spot's stat, with its price and how far each can still go, then what
the training gave, with all the player's stats. The spot is the scenes' argument (`0x08B3D684`), 1 to 9: the seven stats in the sheet's order, then FP
and TP. Spots 1 to 9 all cost the same: `logic/TokkunData.dat`, its first line, by how many times the player has trained (+0x5D of
what the save keeps of them, 19 at most); the lines after it are the gains, three for each spot, the second drawn 20 times in a
hundred and the third 10.

The game asks its question after the choice; the page says before it who is at their best, who is too dear, and, for a player whose points are all given, the
stat that goes down in exchange (the game's own functions are asked, for one point: `0x14CBEC` how far, `0x14C8E8` whether it takes, `0x280318`
what the other loses, `0x14CB48` which one).

Who trains (class 0x00F4140C): the state is at +0x10 (6 ready, 7 leaving), what it does at +0x14 (0 the list, 1 the question, 2 a message),
the players at +0x90, 44 bytes each, their number at +0x24 of it. To pay, the page puts the screen on the last frame of a "yes"
and lets its own function take the points, tell the story who was chosen and leave.

What it gave (class 0x00F3DE08): the game trains the player as this screen opens, so the page only reads it: who at +0x5C, the
spot at +0x60, before and after at +0x68 and +0x6C, the same of the stat that went down at +0x70 and +0x74 and its spot at +0x78,
+0x7C as far as they go. Its state is at +0x10, 5 ready, 6 leaving.

## The game's settings

"System", "Paramètres" opens no page: the pause menu has them, on its Sound and Controls pages, from the start of a game on (not over the game's own
screen, nor in a goal watched again). What holding B does, what the
sound is set for, and the game's own levels of the music and the effects. With the game's own screens, the game's screen opens as before and the
same pages have them too.

They are in the save data, so a save of the game keeps them: `0x08B415EE` (1: headphones), `0x08B415EF` (1: B walks), then two words, the
music and the effects: 0, 0x1F, 0x3F, 0x5F or 0x7F. `game/game_settings.cpp` writes the first two while the pause menu stops the game, and on the next frame calls what its screen calls:
`0x00152408` for the stereo (2 speakers, 7 headphones), 0x17F464 and 0x177EDC of the module for the levels.

The two levels are the port's setting, in percent and the same for every save and the three games (`[audio] music_volume`, `effects_volume`): the game's sound
player gets the exact value, its save the nearest of its five steps. The game calls the two routines in four places only (read in the code): its title, at their most; a save
loaded; its screen of the settings, while it is open and as it closes. So each frame outside that screen they are put back to ours, and what it wrote
as it closed becomes ours. The first save ever loaded gives its own levels, if the player never chose ours (`game_levels_read`).
While the game's screen is open, the two rows of the pause menu are greyed: it holds a copy, and would write it over ours.
The game's sound player has one stream, for the tracks, the jingles, the videos' sound and the recorded voices (`V0501a01.SAD`), and plays it at the music's
level. The two DS games' voices are with the effects, so `game_settings.cpp` changes that level alone, while the stream's name (+0x108 of the player) is a voice's,
in the two calls where the module tells it: as the stream starts (`0x0014E624`, from 0x23128 and 0x23184 of the module) and when a level changes (`0x001532F8`, from 0x17F474). Those two addresses are the English, French and German cartridges'; the module's own table
(+0xF7C, +0x1A34) gives them in the others, which were not tried. Checked in chapter 5 of *Team Ogre Attacks!* with a tone in place of each voice.
Its screen only knows its five steps, and shows an empty gauge for any other value: as it opens (0x1E46B8 of the module) the player is given the nearest step,
and leaving with B gives our exact value back.

## The field's menu

The menu of the X button on one page, and a "Menu" button in place of the bag, on the top right corner of the touch
screen's picture. The same as the DS games' (`FIELD-MENU.md` there).

Here nothing takes the place of the game's screen: **the game runs its own menu**, with its lists, its cursor, its sounds, what the
story has not given yet, the screen a line opens and the list it comes back to. Only the drawing changes.

- **Left out of the picture**: the bag, the windows and the box of points, sprites of the game's list (`game/hidden_sprites.cpp`).
- **Read**, as the game draws its sprites: the lists open and the line chosen in each. The words come from the game's own
  function, in its language; what each line opens and the bit of progress that gives it are in its code, and in the
  tables of `field_menu.cpp`. A line not given yet is grey and named "????", as in the game. Infos has six lines instead of eight where `0x182C18` (+ module)
  says the cartridge is not *Team Ogre Attacks!*: seen with that answer changed, not on the two others. A list that is not in the tables leaves
  the menu to the game (its first page of a player, 2 and 3).
- **A click** on a line, even of a list that is not open, is played on the game's menu: the lists on the way are opened or
  closed, the line is chosen, then A is pressed. A click beside the lines is B. The stylus is not given to the game meanwhile: its own lines are elsewhere.
- **Buttons**: the game's, and two more: Right opens the list of the chosen line, Left leaves it.

What the game's code says: the menu is at `0x08B5C42C` (how many lists are open, their kinds from +4, the veil's sprite at
+0x24, lists to close at +0x128 and how many at +0x129, a list to open at +0x12A), its windows' pointers at `0x08B5C40C` (class `0xF41908`:
sprites from +0xC, lines at +0xB0, the chosen one at +0xB8). `0x40680` (+ module) runs it, called straight by the field, so the
hook is on the field's own method for the buttons (`0xF7F00`). `0x173220` opens a list, `0x27C2BC` chooses a line. The bits of
progress are at `0x08B380A4`, the bag at +0x1AA of the field (`0x08B1E4CC`), the points at `0x08B40F30`, the screen's fade at `0x08B48920`.

The line of the results against friends opens nothing here: the menu shows them itself, in the place of the objective and the points, as in the DS
games' engine. The team's emblem is the byte at +0x2D of its record; the level is that of the first line-up of the wireless
games, 1 while it is empty; the record is three words from 0x08B40F3C: matches played, won, all together, from which
`logic/teamtitle.dat` gives the title.

## Seen in the game

English and French Team Ogre Attacks!, a chapter 5 save, 2026-12-24: the names, stats, FP and TP, techniques, faces and
the formation beside those of the game's own screens; a swap on the pitch, one with the reserve, the best team and a
line-up of our own, each still there in the game's Formation screen or when the page is opened again; the walkers; two
numbers swapped; Equipment, Techniques and Items opened from the page and back; drag, search and filters with the mouse; savestates taken on
the page and on the field; the pause menu over it; Japanese, high contrast, 4:3 and wide windows; a player excluded, then one of the reserve put in the
free place, still there with a number of their own when the page is opened again; savestates taken in the game's own menu
and in its sort, page off, loaded with it on. Not seen: a reserve of more than one row, a gamepad, Windows.

Items, same save with a bag filled in memory, 2026-12-24: a drink and a meal given, one thrown away, three maps used (the
first one of a session too), both tabs, Equipment opened from it, Items opened from Players and back, the menu and
the message with the mouse. Not seen: every ticket, a gamepad, Windows.

Formation, same save: a formation looked at then taken, two players swapped with the buttons and with the mouse, the key player named, the two tactics,
a team without a goalkeeper refused, Equipment and back on the same player. Not seen: a gamepad, Windows, more than one row of formations.

Equipment, same save: boots, a bracelet, a pendant and the gloves put on, the stats after them the ones announced, the
announced ones those of the game's own words; boots taken off; one of the reserve from Players; Techniques opened on the
same player. Not seen: a gamepad, Windows.

"Heal the whole team" and "Best equipment", same save, 2026-12-24, French, on the keyboard: four tired players healed and the
things taken from the bag, as the page had said; Mark's two accessories and gloves put on, his stats those that were shown.

Techniques, same save with manuals put in memory, 2026-12-24: techniques learnt in the fifth place, the sixth, then instead of one;
one partner chosen, then one of two, still there when the page is opened again; one of the reserve from Players; Equipment
from it and back; the mouse for all of it; the techniques, their letters, their growth, the manuals and the free partner beside
those of the game's own screen. English and French. Not seen: a gamepad, Windows.

Save, same save, 2026-12-24: saved with the buttons and with the mouse, the file written each time and the game started again from it;
left without saving; a save further than the game, another player's and none, put in memory; a write that fails, then the same one that works; a
savestate loaded on the page. French. Not seen: a gamepad, Windows, a new game with no save yet.

The field's menu, same save: every list, a screen opened from each of the first four and back on the same line, a line not given
yet refused, Left and Right, the button, a click on a line of a list open and of one that is not, a click beside. Not seen: a
gamepad, Windows, the "Organise Team" list, which this save does not have yet.

Shops, same save, the shop of the Football Frontier stadium opened from the game's menu with its number put in memory, 2026-12-24, French: its
list beside the one of the game's screen; bought one, three and ninety-nine of a thing, and refused with 0 points and at 99; boots, the team's gloves and a bracelet
bought then put on, seen in Equipment; sold with the buttons and with the mouse, up to the last one; a savestate taken on the question and
loaded. Not seen: a shop opened by its keeper, a gamepad, Windows.

Techniques index, same save, 2026-12-24, French: the five kinds, the first dribbles beside those of the game's own list, the sort by
name, left and opened again, buttons and mouse. Not seen: a technique known by more than ten players, a gamepad, Windows.

Players index, same save: the 27 players known out of 1615 and the four teams of the game's own lists, in the same order; the sheets of a
player met, of one from a capsule machine and of one of another team beside the game's; the new marks, "new only", the search
typed, both ways to leave a filter, a savestate taken on the page and one taken in the game's own list. Not seen: a gamepad, Windows, every way to join.

Blog, same save, 2026-12-24, French: its fifteen posts in the order of the game's own list, the first ones with the same faces, texts and
comments; the marks "new" going away, the next one not read, buttons and mouse, left and opened again, a savestate taken on
the page; posts put in memory for a player, for one named twice and for an item. Not seen: a gamepad, Windows.

Records, same save: every figure and both rankings beside those of the game's two screens. Help, same save: both tabs, subjects with one page and with
several, one not explained, our cards, what each element beats, buttons and mouse, a savestate loaded on the page; both left and
opened again. French. Not seen: a gamepad, Windows, the last subjects of the second tab, which this save does not have yet,
the records opened from the title's menus (read in the code only).

Shirts, same save: six shirts, five players and the goalkeeper, buttons and mouse, one worn then found again, one left without a change,
a savestate loaded on the page. French. Not seen: a list longer than the page, the screen before a match with another console.

The game's settings, same save: the line by button and by mouse, the four changed in the pause menu, then read in the game's memory and in its
sound player. Not seen: the walk itself, the levels by ear, a match.

Tournament, same save: the table of the day beside the game's, then eleven others by their number put in memory; buttons, mouse, a savestate loaded on the
page. The results against friends: the game's four figures, then a record put in memory for another title. French. Not
seen: a gamepad, Windows, the three editions, a table given by the story.

Knock-out tournament, a save of chapter 2 beside its assistant, *Ogre*: the menu, a new one, match 1 started from the page, a win and a defeat, the prizes,
giving up, saved in an empty place, opened again, overwritten, a savestate loaded on the page; the four themes, buttons and mouse, French and German. The
results were put in memory: no match was played to its end. Not seen: a prize other than an item, a gamepad, Windows, *Bomb* and *Lightning*.

The title's extras, *Ogre*: the four themes, buttons and mouse, a video played and back to it, songs played, changed and stopped, illustrations, savestates loaded
on the videos and the soundtrack; French, German, Japanese. The game's own screens without a theme. Not seen: the credits from the list, *Bomb* and *Lightning*, a gamepad, a finger.

All the pages in a row, in German and Japanese, at 1280x720, 960x720 and 640x480: words cut, and one step back to the menu. Each page of the
field's menu was also opened, left and asked again 4, 12, 22 and 32 pictures after the button, during its fades: it always came back to the menu.
The speedrun timer is small at the top of a page, beside the pictures per second. Training was seen to its end at a real spot
(Mark's room, step 21600). Opened by a changed program in place of the FFI table, the game stops after the "yes" (`guest 00dd5518`), themed menus
off too: the scene manager (`*0x08B48980`) keeps a pile for each screen, +0x0C the top one's height, +0x10 the bottom one's. A spot opens 0x6C above and
0x5D below, (1, 1), and the "yes" takes one off both; the table is above alone, (1, 0), so the bottom one goes below zero. No
button leads there: the game's scripts always open the two. A whole training was played with a simulated gamepad, back to the
field and the story, and every page of the field's menu opened, used and left with it. Not seen: the capsule machines and
the names in Japanese, a real gamepad, Windows.

Items, the shops, Techniques, Formation, Save and the field's menu were put beside IE1's and IE2's in the four themes, at 1280 x 720: same sizes,
margins, words, colours and sounds. What stays different has a reason: the game's own letters in Arcade, the team's TP and the special tactics, which
only IE3 has.
