# What Nintendo Network gave to IE3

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

« Link + » of the same menu is another thing (what an owner of another version received) and is not done.
