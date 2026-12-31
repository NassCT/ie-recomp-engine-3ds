# What Nintendo Network and « Link + » gave to IE3

Title screen, Multiplayer, « Nintendo Network Connection », « Update? ». The service closed in April 2024: the game searched,
then said that the download had failed. The port answers in its place (`runtime/src/game/closed_services.h`), on the player's
Yes only, and nothing goes out on the network. The game's own screens do the rest: « Data updated », then « Save and quit? ».

## What it gives

The service sent no content, only what to open: 206 bytes. All of it is on the cartridge.

| Bytes | |
|---|---|
| 0 | how many of the 60 players may be recruited |
| 2 to 7 | three u16, a bit for each thing (1 to 48) |
| 8 to 205 | six bytes for each of 33 things; their use is not known, they stay 0 |

- **32 things**, all sold by one shop, line 3 of `logic/shop.dat` (« Étoffe des héros - Inazuma » in French): 22 techniques, 4
  tickets for friendly matches, 2 keys, 4 shirts. Byte 37 of an item in `logic/item.dat` is its number here, 0 for the others. No
  item has a number above 32, so the third u16 stays 0.
- **60 players** more in the search for players (`usearch.dat`, byte 0x2B, bit 4). The save's seed gives their order.

## In the game (addresses + module 0x00C6B000)

| Address | |
|---|---|
| `0x08B415F8` | the gifts in the save (offset 0xBB0), 212 bytes: three u16, +6 the count of players, +8 the seed of their order |
| `0xF3D860` | the class of the screen; `0xA5B14` its function of each frame, `0x151180` puts it in a state |
| `0x9AEC` | gives what was sent, and writes a line in the news for each new thing |
| `0x7060` | puts back the copy kept by the download when the player will not save |
| `0x27F570`, `0x18C9D4` | what the shop and the search for players ask |

The module is the same in the six cartridges (`EDITIONS-IE3.md`).

## Seen in the game

Team Ogre, French, Linux, 2026-12-26, saves of the end of chapter 10:

- Yes, with a button or with the stylus (the mouse): « Données mises à jour », saved; after a restart the gifts are there and the game goes on. The save differs only in the
  gifts, the news, its counter and its sums.
- Asked again: « Aucune nouvelle donnée ».
- No at « Sauvegarder et quitter ? »: the gifts are taken back. No again, then Yes, saves without them: that is how the game's
  own screens go (a real download went the same way); asking once more gives them. Its lines in the news stay.
- The shop, opened from the menu with its number put in memory: 34 lines, the 32 things and its 2 usual ones.

Not seen: one of the 60 players recruited, a thing bought, the other cartridges and languages, Windows.

# « Link + (Ogres) »

Title screen, Multiplayer. With a second console running Lightning Bolt or Bomber, it gave players (« Transfer + ») or items (« Items + »).
Both lists are on the cartridge; the other console only sent its team, which had to hold given players and techniques. The port
(`runtime/src/game/link_plus.h`) opens the game's own lists without it, with nothing asked. The game refuses, gives, marks what
was taken and saves as it always did.

- `logic/premium_item_hurri.dat`: 32 lots, records of 36 bytes: item, count, then 4 (player, level) and 4 (technique, level) asked for.
- `logic/premiumcondition_hurri.dat`, one per language: 76 players at level 5, records of 64 bytes: player, level, text, the same asks
  at +28, and at +60 a mark on 3 of them, which the game shows only when `0x08B41A60` + 131 is set (left as it is).

| Address (+ module where under 0x400000) | |
|---|---|
| `0x08B40A60` + 26, 27, 119, 120, 121 | wireless, StreetPass, Link + for players, for items, the Ogres' tables |
| `0x8BD4C`, `0x6D450` | the frame of the title's mode (scene 33: wait for the other console) and of the matches' (scene 50 first; 77 players, 80 items) |
| `0x175FC8`, `0x1690E0` | asks for a scene, for a mode |
| `0x1FEFDC`, `0x1FC2F8` | fill the two lists; `0x08B1FAE0` points to the other team, without which they stay empty |
| `0x08B41A8C` | the items already taken, a bit each |

Seen in the game (Team Ogre, French, Linux, 2026-12-26, a save of chapter 11): the 10 pages of players, two of them recruited, saved; the
game restarted; the 4 pages of items, one taken, saved; « Continue » goes on; what was taken stays grey; leaving without taking
leaves the save as it was. Not seen: a full team, the 3 marked players, the other cartridges and languages, Windows.

**StreetPass Challenge** plays the team received from another console. The passing itself is not done. Where the save keeps the received teams is known,
and a team put there by `tools/ie3_friends.py` can be played (IE3-SAVE.md, « Extra block »). A team carries two item ids; winning against it gave neither, so what they are for is not known. A hint of
the game says that it also passes on favourite tournaments.

What each entry does without a second console (Team Ogre, English, Linux, 2026-12-31, a save of chapter 5):

| Entry | Today |
|---|---|
| Set Your Connect Team | opens; one of the three Connect teams (11 players needed) or a received team, with or without a tournament. The end of the choice was not seen, and nothing is sent |
| Organise Your Teams | opens on the three Connect teams |
| Edit Your StreetPass Profile | opens: description, team name and emblem, strip |
| StreetPass Connection | the question, then « Failed to activate »: no `cecd` service |
| Received Connect Teams | works with added teams: the card, the players and formation, the records, a match, START to keep a received team or delete a favourite |

A team can come with a **tournament** (card `+0x95` bit 1, tournament in the received list). It works without a console: a team
put among the received ones with an invented tournament shows the clip, START asks « Save tournament? » then which of the four
places, and the save holds it among the player's own. The story plays them with the « Tournament Match Mode Maid » of the FF Stadium
Hall (map `mr20i03`, at (-10.2, 1.8); met with a save of chapter 2, step 22000): « New Tournament » draws one, « Current Tournaments »
lists the player's four. A friend's one was played there to its end. Only Team Ogre Attacks! has tournaments: Bomb Blast and
Lightning Bolt take the team and never speak of its tournament (IE3-SAVE.md).

`ie3_friends.py` and the launcher send the friend's first tournament with the team (IE3-SAVE.md, « Extra block »). Missing: they
always share Connect team 1 (or the story's), not the one chosen; the sending itself (`cecd`), which only the second console needs.
