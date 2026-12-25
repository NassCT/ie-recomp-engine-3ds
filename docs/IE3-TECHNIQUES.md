# Inazuma Eleven 3: the look of a special technique

`tools/ie3_technique.py` takes the pictures of a technique's film out of the player's own cartridge (flames,
trails, background, the name on screen) and makes a mod from the changed ones. The movements, the camera and the
3D models stay the game's: a red and blue technique becomes a white and black one, a wolf a leopard. For the DS
games, `tools/technique.py` of the DS engine changes the movements too; it does not read IE3.

```sh
python3 tools/ie3_technique.py list   <your dump.3ds>
python3 tools/ie3_technique.py export <your dump.3ds> "The Dawn" dawn/
python3 tools/ie3_technique.py colour dawn/ 02 4E4236 040208       # one picture, from its darkest to its brightest pixel
python3 tools/ie3_technique.py build  <your dump.3ds> dawn/ <data>/mods/yin-yang
```

- `effects/<n>/<picture>.png`: change them in an editor that keeps transparency and save them at the same size.
  The same picture can be in several effects of the film: `colour` with only its name paints all of them, always from the game's
  own picture (`original/`): paint first, retouch by hand after.
- `technique.json`: a new `"name"` changes the tables (`command.STR`), the menu pictures and the film's title, in
  every language of the cartridge.
- `title.png`: the name shown during the film. Left as it is, a new name is written with the letters of the
  game's own titles; drawn by hand, the drawing is used.
- The effects of every technique are in one file: `build` again into the same mod folder to put several techniques
  in one mod. Two mods that each hold effects cannot be used together (the later one wins).
- A mod is read when the game starts. A quick save made without the mod keeps the game's own pictures: start the
  game again and load the in-game save.
- The mod holds data of the cartridge: it is not for sharing. A folder of redrawn pictures is.

## Files

A technique's film has a number: `command.dat` 0x1C (0x20: 74 techniques have a second film, this number + 9, with
the same effects; probably the one used on a ball already shot).

| File | What |
|---|---|
| `script/act.pkb` | the film's script, entry = the number |
| `effect3d/eff.pkb` | its effects, entries number × 100 + n: `LZ10`, then a container (`EFCT`, then `BMD0` the model, `CTB`, and `BCA0`, `BMA0`, `BTA0` its animations). The `BMD0` holds a `CGFX` |
| `model/char/pcm.pkb` | the players' movements, one entry a build |
| `model/pac/bal_pac.pkb`, `model/pac/cmr.pkb` | the ball, the camera |
| `<lang>/…/a_data_replace/3ddemo_technique/data/*_3ddemo_tec_tc<id>.arc` | the title: 256 × 32, RGBA5551 |

The textures of a `CGFX` are `TXOB` blocks after the word `0x20000011`: from the `T`, name at +8 (offset from that
word), height +0x14, width +0x18, format +0x30 (4: RGBA4, 2: RGBA5551), then a block of height, width, size and the
offset of the pixels (from that word), in 8 × 8 Morton tiles. They are small (32 × 32 for most).

## Techniques that change with their level

A technique's stage (`lvup_command.dat`, [`IE3-DATA.md`](IE3-DATA.md)) changes its power and the sign after its
name. Only one script asks for the stage: God Hand's (103000), with the instruction `40e9` (technique 162). At
stage 3 it plays the film 103490 in place of 103000. *Inazuma Eleven 2* does the same, for the same technique only.
