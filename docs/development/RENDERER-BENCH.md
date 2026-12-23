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

- `video/shader.cpp`: the vertex program, four vertices at a time (`run_shader4`). When the four do not take the same branch it says so and `run_shader` does them one by one.
- `video/raster.cpp`: each row of a triangle is drawn by spans of 32 pixels at most (`shade_span`): weights and depth, depth test, attributes, textures, lighting, combiner, fog, then the target. Each step runs over the whole span before the next.
- `video/simd4.h`: the four floats or sixteen bytes at a time those use: SSE2, or plain loops elsewhere (macOS on ARM). No fused multiply-add and no approximate reciprocal, so the result is the same bits on every machine.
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
