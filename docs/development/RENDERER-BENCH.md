# Measuring the software renderer

The software renderer draws what the game's GPU would have drawn, on the processor. It is the renderer of a PC without a usable graphics card, of the tests and of the replays, so its speed counts, and a change of it must not move a single byte.

## Recording and drawing again

1. Start the game with `YW2_GX_CAPTURE=<folder>` (and the software renderer).
2. At the moment to record, write a file `<folder>/go` holding `<name> <commands>`, for example `match 160`. The next 160 GPU commands go to `<folder>/<name>.gxcap`: the GPU's state, then each command with the memory pages the game changed before it.
3. `cmake --build build --target bench_gx`, then:

```
bench_gx match.gxcap [--scale N] [--margin N] [--smooth 0|1] [--threads N] [--repeat N] [--sums out.txt]
```

It prints the time of each run (vertices, commands, raster, transfers). `--sums` writes a sum of all the GPU's memory after every command, and of the enlarged picture when there is one: two versions of the renderer draw the same thing when their files are the same. One thread by default, for steadier numbers.

`bench_gx <recording> --photo yaw,pitch,roll,right,up,forward,zoom,hide <picture>` draws it through photo mode's free camera and writes each screen as a PPM file.

A recording holds pictures and models of the game: keep it out of the repository.

## How it draws

- `video/shader.cpp`: the vertex program, sixteen vertices at a time (`run_shader_block`). When they do not all take the same branch it says so; `shade_all` (`pica.cpp`) then tries them four by four, and `run_shader` does the last ones one by one. The worker threads only take a share of draws of 4096 vertices or more: waking them costs more than a smaller draw.
- `video/raster.cpp`: each row of a triangle is drawn by spans of 32 pixels at most (`shade_span`): weights and depth, depth test, attributes, textures, lighting, combiner, fog, then the target. Each step runs over the whole span before the next. With a stencil test, hidden pixels are dropped before the textures too, when the test and the depth test change nothing where they fail (`early_stencil`). A triangle whose corners share a color has it worked out once (`flat_color`).
- `video/simd4.h`: the four floats or sixteen bytes at a time those use: SSE2, NEON on arm64 (phones, Macs), or plain loops elsewhere. `test_simd4` compares them operation by operation. No fused multiply-add and no approximate reciprocal, so the result is the same bits on every machine.
- `shade_pixel` is the plain version, one pixel after the other. Only the tests draw with it (`set_reference_raster`).

`test_pica_perf_equiv` compares the two on 3000 random draws (formats, blends, combiners, depth, stencil, fog, lighting, textures) and the vertex program on 2000 random programs; `test_pica_perf_equiv_plain` does it again without SSE2.

## Numbers (2026-12-23)

Four cores shared with other work, one thread, 3DS resolution, best of 4 runs, old and new one after the other. The machine is noisy: the ratio is worth more than the milliseconds, and it moves by a good tenth from one try to the next.

| Recording (GPU commands) | Before | After |
|---|---|---|
| Town (200) | 320 ms | 125 ms |
| Dialogue (160) | 137 ms | 52 ms |
| Match in play (160) | 197 ms | 108 ms |
| Technique animation (160) | 405 ms | 222 ms |

The bytes are the same on nine recordings, at ×1, at ×2 with the wide picture, and with smooth textures.

## Numbers (2026-12-25)

Same conditions; before is the version of 2026-12-24, and the milliseconds are for the whole recording. The bytes are the same on eleven recordings, at ×1 and at ×2 with the wide picture and smooth textures.

| Recording (GPU commands) | Vertices | Whole recording |
|---|---|---|
| Match, technique (40) | 31.6 → 24.0 ms | 92 → 75 ms |
| Match, duel (60) | 13.6 → 10.2 ms | 66 → 55 ms |
| Town | 7.4 → 6.2 ms | 47 → 40 ms |

A match played by the bot, no window, two cores, pictures drawn by the processor at ×1, six runs of 75 s each: 21.9 pictures a second on average before (18.5 to 24.3), 24.2 after (20.8 to 26.6). The runs are not the same match. A million indices took 445 ms of vertices before and 232 ms after. The longest techniques still go down to 10 pictures a second: they fill the screen many times over with see-through layers.

With smooth textures (`--smooth 1`), mixing the four texels with vectors (`mix_four`) takes another 8 to 13 % off the pixels: town 39.1 → 34.1 ms, a long technique 176 → 163 ms. What is left is spread over the whole span loop, no line above 7 %.

## One eye instead of two (2026-12-25)

The top screen of the console has a picture for each eye. The main loop of IE3's main module draws both, always, with the 3D slider at 0 too: in a duel, some 900 draws for the left eye and the same 900 for the right one, which nothing shows. Before each picture the loop asks one of the game's functions whether to leave it out; `game/one_eye.cpp` answers yes for the right eye's. The game's own work on that picture goes too. `YW2_BOTH_EYES=1` draws both again, to compare.

A match played with random buttons from the same savestate, no window, two cores, pictures drawn by the processor at ×1; the time for 20 refreshes of the console's screen, on average:

| Moment | Both eyes | One |
|---|---|---|
| Play on the pitch (136 and 327 samples) | 393 ms | 343 ms |
| Duels and techniques (120 and 70) | 894 ms | 474 ms |

The runs are not the same match, so the shares are rough. In the town and in 13 screens of the menu, drawn by Vulkan, the pictures are the same both ways, but for what moves (the emblem on the ground, the player, an achievement's banner). The recordings of `bench_gx` made before hold both eyes.

## Automatic resolution without a graphics card

When the processor draws (`api = opengl` or `d3d11`, or no Vulkan), "Auto" starts at ×1, and a picture that takes more than 80 % of 1/30 s counts as too slow, whatever the average over the screen's refreshes says (`AutoResolutionFeeder::judge_pictures`). Before, it started at ×4 and stayed at ×2: town on two cores, in a window, went from 7 to 18 pictures a second.
