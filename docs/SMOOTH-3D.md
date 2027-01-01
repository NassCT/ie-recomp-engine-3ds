# Rounder models, cleaner textures

Two experiments, **off, and in no menu**, the same as on the DS engine (its `docs/graphics/SMOOTH-3D.md`). They are set by the environment; only `1` turns them on:

| Variable | What it does | Code |
|---|---|---|
| `NTR_SMOOTH_MODELS=1` | the models follow a curved surface: heads, balls and arms are round | `video/round_models.h`, `rounding` in `video/pica.cpp` |
| `NTR_CLEAN_TEXTURES=1` | the textures of the models and of the scenery are drawn again 4 times larger, without staircases or speckles | `video/clean_texture.h`, `video/clean_pictures.cpp` |

Both work with the graphics card's renderer and with the processor's. Nothing of the game is changed or stored: all is made while playing, from what the game sends to its GPU. The picture the game itself could read back in memory has them too when the processor draws at the size of the 3DS; whether it ever reads it is not checked.

## Rounder models

Each triangle is cut into 16 whose new corners lie on a curved PN triangle (Vlachos et al. 2001). The game sends no normals, so they are found again: the corners go back in space through the inverse of the projection (constants 86 to 89 of the vertex programs, as for the photo mode), those at the same place are joined, and each gets the mean of the triangles around it.

- The game sends a model in hundreds of strips of a few triangles, and the shape of one depends on its neighbours. So a command list is read twice: once to know where its triangles are, with nothing drawn and everything it changed put back, then to draw it. The vertices are worked out once for both.
- Two triangles that turn by more than 50° keep a sharp side between them (`kCrease`). A side that would bend by less than half a pixel stays straight (`kSeen`). A side is curved once for all the triangles that have it, so no gap opens.
- A new corner moves over the picture, but keeps the depth the flat model has there, in this triangle or the one across the side. So a crest laid on a shirt stays before it, and the ground of a crater before the pitch below. The game measures depth by `w` (the depth map register), so `w` is set too, not only `z / w`. Past the edge of the flat model there is no such depth: the corner has its own, or a little past a side that is no outline, the farther of the two.
- The game joins its strips by triangles that have a point twice. They are nothing, and stay nothing: cut, they painted some pixels of a see-through trail twice. On a side shared with a triangle that is not cut, the new corners go to its ends, or holes a pixel wide would show.
- The black outline is a second, larger model that the game draws inside out: it is rounded in the same way, and still follows the first one.
- All the triangles of a draw are cut, or none, and a draw that was cut goes on being cut for 600 lists: the 60 pictures a second of the GPU renderer match a draw to the same one of the picture before by its number of triangles.
- Only what has a perspective and a depth test.

## Cleaner textures

How a texture is cleaned is written in the DS engine's document; the file is the same. A glow or a smoke, that fades by degrees, is only enlarged. Here:

- Two threads make the pictures. A texture is the game's until its clean one is ready. They are kept by content, up to 96 MB. A texture whose content changed in the last 16 command lists waits.
- The game's models are drawn without looking at the transparency of their textures, and their empty pixels have a color: the lines between the fingers. The picture made for such a draw has all its pixels full, unless its combiner makes a color of the transparency (`ignores_alpha`).
- Left as they are: menus and other flat drawings, letters, the characters of the towns (their pixels are the game's look), textures over 256 x 256, pictures of an HD pack and those that show our keys.

## Seeing it

```
NTR_SMOOTH_MODELS=1 NTR_CLEAN_TEXTURES=1 clockwork --play <dump>
bench_gx <recording>.gxcap --scale 4 --round-models --clean-textures --photo 0,0,0,0,0,0,1,0 <picture>
```

## Cost

Processor renderer, ×1, four shared cores, best of 30, whole recordings of 24 commands (120 for the town). The ratios are worth more than the milliseconds:

| Recording | As it is | Rounder models |
|---|---|---|
| Technique « Tornade noire » | 19 ms | 54 ms |
| Technique « Passage en force » | 23 ms | 73 ms |
| Town | 50 ms | 85 ms |

At ×4 « Tornade noire » goes from 157 to 210 ms, and to 243 ms with cleaner textures too. It is not measured on a player's PC, nor on a real graphics card.

At ×2, 24 commands, best of 15, both on and the clean textures already made: a technique 86 to 160 ms, the 3D film of a duel 63 to 107 ms, a town street 53 to 57 ms. The first time a scene is seen, its textures are made apart, by two threads.

## The console's picture and back, while playing

With `NTR_TRIALS=1`, F10 shows the game as on the console, and F10 again as in the settings (`pica::set_console_look`, `PictureFade` in `sdl.cpp`). The 3D goes to the console's size, with the console's letters, and without rounder models, cleaner textures, added atmosphere, marks, soft shadows, filter or anti-aliasing. The widescreen stays, so that the two pictures have the same things at the same place: the one before fades over the new one. No setting changes and the game does not stop. Opening the pause menu goes back to the settings' picture. Meanwhile the automatic 3D resolution and the slowdown notice learn nothing. F10 stays the photo mode's key where the goal replays are on. The control word `console` does the same, for tests.
