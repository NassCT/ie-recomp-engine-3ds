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

- `video/shader.cpp`: the vertex program, thirty-two vertices at a time (`run_shader_block`). When they do not all take the same branch it says so; `shade_all` (`pica.cpp`) then tries them four by four, and `run_shader` does the last ones one by one. The worker threads only take a share of draws of 4096 vertices or more: waking them costs more than a smaller draw.
- `video/raster.cpp`: each row of a triangle is drawn by spans of 32 pixels at most (`shade_span`): weights and depth, depth test, attributes, textures, lighting, combiner, fog, then the target. Each step runs over the whole span before the next. With a stencil test, hidden pixels are dropped before the textures too, when the test and the depth test change nothing where they fail (`early_stencil`). A triangle whose corners share a color has it worked out once (`flat_color`).
- `video/simd4.h`: the four floats or sixteen bytes at a time those use: SSE2, NEON on arm64 (phones, Macs), or plain loops elsewhere. `test_simd4` compares them operation by operation. No fused multiply-add and no approximate reciprocal, so the result is the same bits on every machine.
- `shade_pixel` is the plain version, one pixel after the other. Only the tests draw with it (`set_reference_raster`).

`test_pica_perf_equiv` compares the two on 3600 random draws, 600 of them clear as a fade at rest (formats, blends, combiners, depth, stencil, fog, lighting, textures) and the vertex program on 2000 random programs; `test_pica_perf_equiv_plain` does it again without SSE2.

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

## Numbers (2027-01-01)

IE3 keeps a fade over each screen when nothing fades: a 16x16 picture stretched over all of it, with an alpha of 0. Every pixel went through the texture and the combiner for the alpha test to throw it away: half the pixels of a match, a third of a town's. `draws_nothing` leaves such a triangle out (one color, alpha 0, times the texture, an alpha test that stops 0).

The triangles also take less to set up: no attributes worked out nor zeros written for those turned away (`project`, then `carry`), and one list for all the draws waiting instead of one each. It is the many small ones of the rounder models that gain.

Whole recordings (24 commands, 12 for the duel), ×1, one thread, best of 21, alternating; the bytes are the same on 25 recordings, at ×1, at ×2 wide and smoothed, with the rounder models, and at ×3 with four threads:

| Recording | Before | After | With the rounder models |
|---|---|---|---|
| Match, on the pitch | 10.4 ms | 7.3 ms | 11.1 → 7.9 ms |
| Match, close view | 22.9 ms | 18.9 ms | 64.9 → 53.9 ms |
| Match, duel | 28.6 ms | 24.7 ms | 88.6 → 82.4 ms |
| Town | 16.8 ms | 14.2 ms | 31.1 → 28.8 ms |

The whole game, a match played by the bot from the same savestate, three runs of 40 s each, with its window: 30.3 ms of processor for a picture of the game before, 27.2 after (the fade only).

IE GO lights its players for every dot: a quarter of the drawing of a match. `fragment_lighting_span` works it out four dots at a time (`simd4.h`), same bytes (`test_pica_perf_equiv`, and 3654 pictures of a match). Match and technique, as above, both eyes: 48.7 ms of processor for a picture before, 43.7 after; the lighting goes from 24 % of the work to 6 %.

Every call through a pointer asks whether the port answers for the game (`kernel::add_call_hook`). The list has grown with the port's own pages, and was read from one end to the other for one call in several; it is now a table. IE3's final match, replayed, fixed clock, two cores: 26.5 → 16.1 ms and 33.6 → 23.0 ms of processor for a picture, same 3304 pictures. The fixed clock makes the game call much more while it waits: in real time the list was about 5 % of the work.

## The whole game, for the phones (2027-01-01)

Measured with the real clock (`YW2_FIXED_CLOCK` hides the first point: with it each turn of a loop costs time), drawn by the processor at x1, in an offscreen window, four cores.

- **The wait for the screen.** Once a picture, IE3 reads a counter until the screen's interrupt has changed it: a core busy for the rest of the picture. `game/screen_wait.cpp` finds that function by its code and tells the kernel, which sleeps in the loop (`kernel::expect_idle_loop`) with the same threads allowed to run. `YW2_BUSY_WAIT=1` turns again, to compare. With the fixed clock nothing changes.
- **The vertex programs.** The game goes round the same few programs, and each change was decoded again: eight are kept (`prepare_shader`). Same bytes on 25 recordings, two ways each.

| Processor time, all threads but the window's | Turning | Sleeping, programs kept |
|---|---|---|
| Title | 51.5 % of a core | 27 % |
| Town | 73.5 % | 48 % |
| Menu over the town | 80 % | 64 % |
| The game's main thread in a match, 40 s | 20.2 s | 11.4 s |

A picture of a match costs 24 to 28 ms of processor with the window's (34 before), over several threads: with the fixed clock and nothing to wait for, a match ran at 65 to 68 pictures a second, 15 ms each, already before this. Paused, the game takes 0.1 % of a core.

**Same rhythm.** Turning against sleeping, in real time: start and opening video; a match played by the bot; the same special move played 24 times from a savestate, at normal speed and ×3. Alone, beside eight busy programs, held to 60 to 90 % of a core; a simulated screen of 30, 120 and 144 pictures a second, and no vertical sync. The console's screen came 59.8 times a second each time, the game's pictures as often and as late both ways within the difference of two runs, and the sound had no more gaps (at most one of 3 ms, turning). Held to 70 % of a core, a special move falls to under 10 pictures a second both ways: drawing by the processor is what costs there.

**Memory.** The rewind compared each state with the one before as a single block, and the sounds being played, which change size, shifted it: 1.3 MB kept for each state where 0.01 to 0.3 is enough. Each part is now compared with itself (`parts_delta`). It was also on with the setting off, until the pause menu was opened. In MB:

| | Before | After |
|---|---|---|
| Town, one minute | 571 | 413 |
| Town, rewind off | 547 | 155 |
| Whole match | 734 | 668 |

What is left in a match is its 256 MB of memory pages. Phones under 2.5 and 3.5 GB keep at most 128 and 192 MB, about what a match's rewind reached before; the system's low memory warning brings it to 32.

No phone was measured.

## One eye instead of two (2026-12-25)

The top screen of the console has a picture for each eye. The main loop of IE3's main module draws both, always, with the 3D slider at 0 too: in a duel, some 900 draws for the left eye and the same 900 for the right one, which nothing shows. Before each picture the loop asks one of the game's functions whether to leave it out; `game/one_eye.cpp` answers yes for the right eye's. The game's own work on that picture goes too. `YW2_BOTH_EYES=1` draws both again, to compare.

A match played with random buttons from the same savestate, no window, two cores, pictures drawn by the processor at ×1; the time for 20 refreshes of the console's screen, on average:

| Moment | Both eyes | One |
|---|---|---|
| Play on the pitch (136 and 327 samples) | 393 ms | 343 ms |
| Duels and techniques (120 and 70) | 894 ms | 474 ms |

The runs are not the same match, so the shares are rough. In the town and in 13 screens of the menu, drawn by Vulkan, the pictures are the same both ways, but for what moves (the emblem on the ground, the player, an achievement's banner). The recordings of `bench_gx` made before hold both eyes.

IE GO does the same (2027-01-01): its loop goes through the pictures of a frame by number, 2 for the left eye and 3 for the right, and one function starts them all. It now says that there is no picture 3, as it does on a console without one. A match with a technique, no window, fixed clock, two cores, the same 4544 pictures: 40.6 ms of processor for each before, 33.0 after; 27 and 35 pictures a second. Of 18268 screens compared, two differ (one picture, shown twice): 7 dots, by 1 out of 255, the same ones at every run. From the title to the first match the pictures are the same, but some come two refreshes earlier or later.

The shadows drawn before the right eye's picture are skipped with it: left alone, they changed the settings that the bottom screen's commands count on, and it came out black for one picture as a scene opened. That walk again (the scenes before a match, 26668 screens, `YW2_FRAME_HASHES`): every bottom screen is the same as with both pictures; on the top one, one scene differs by 1 out of 255, on 18 dots at most in the 25 screens looked at.

## Automatic resolution without a graphics card

When the processor draws (`api = opengl` or `d3d11`, or no Vulkan), "Auto" starts at ×1, and a picture that takes more than 80 % of 1/30 s counts as too slow, whatever the average over the screen's refreshes says (`AutoResolutionFeeder::judge_pictures`). Before, it started at ×4 and stayed at ×2: town on two cores, in a window, went from 7 to 18 pictures a second.

### Techniques (2027-01-01)

Where the time goes while a technique is shown, in a match played by the bot (×1, no card): the game's own thread does about 40 % of the work, half of it the vertices and the setting up of the triangles; the pixels (a quarter) are already spread over the other threads; the rest is scattered. Thirty-two vertices at a time instead of sixteen: the vertices of six recordings, median of 14 alternating runs, take 8 to 12 % less time (9.95 to 8.80 ms on the heaviest), which is some 3 to 5 % of the drawing. Same bytes on every recording.

A share of a draw goes to the first thread that is free (`pool.h`), not to one chosen beforehand: a thread whose core is taken by another program does not hold the picture. The tower, ×1, four busy programs beside it on four cores, median of three runs each: 131, 137, 145 ms before, 120, 115, 133 after; alone, no clear difference.

Tried and left out, no faster here: sharing the vertices of draws of 256, 512 or 1024 and more between the threads; the vertices put together four semantics at a time; a path of its own for the triangles with nothing to cut; the same values not written again for each block. A vertex program costs about 2 µs a draw before its first vertex (the instructions looked up one by one), and two draws in three have sixteen vertices or fewer: the next thing to gain is there, by following a program once and keeping its path.

## Hitches with a graphics card (2026-12-31)

`YW2_FPS=1` names each list of GPU commands that held the game for more than 8 ms, and what it waited for. In a town and in a match the game's own threads take about a fifth to a half of one core; what stopped it was work done once, in the middle of a picture:

- a pipeline for each new mix of blending, depth and stencil: 32 to 40 ms of the driver each (Mesa's software Vulkan, no cache kept by SDL). `gpu/pipelines_ahead.h` makes the 25 known ones on a thread of their own from the start; a log line "pipeline made now" shows one to add;
- the pictures of a text written again in clean letters: up to 39 ms of the game's thread for one of 512x512 at x4. `picture_labels::write` on the pictures of a town and a match: 93 ms before, 42 ms after. `redraw::enlarge` on 151 textures: 78 ms before, 59 ms after.

From the title to the street before the 11 against 11 match, then a few steps and the menu, three runs of each, one after the other (four cores shared with the software Vulkan):

| | Before | After |
|---|---|---|
| Lists whose commands took more than 33 ms | 8, 9, 9 | 2, 2, 4 |
| The longest | 165, 143, 167 ms | 100, 72, 78 ms |
| Pipelines, in all | 346, 330, 339 ms | 0 ms |
| Textures, in all | 385, 378, 362 ms | 243, 282, 279 ms |

From the title to the pitch of the match against FFI Trials Team B, then 25 s of play, two runs of each:

| | Before | After |
|---|---|---|
| Lists whose commands took more than 33 ms | 9, 9 | 4, 2 |
| The longest | 184, 141 ms | 95, 86 ms |
| Pipelines, in all | 436, 402 ms | 0 ms |
| Textures, in all | 679, 700 ms | 679, 643 ms |

What is left at the top is the reading of the game's font, once for each. No real graphics card was measured.

The Vulkan validation layers (synchronization included) say nothing on the start with six screenshots, a town, a match, and a window resized, hidden and put back: the lost device of 2026-12-26 is still unexplained.

## When the graphics card stops answering (2027-01-01)

After a driver reset every Vulkan call answers `VK_ERROR_DEVICE_LOST`, and no driver gives the card back to the process that lost it. `gpu.cpp` notices it at the first call that fails (`note_failure`); nothing is asked of the card any more, and from the next command list on the game is drawn on the CPU. The window's thread then keeps the game at a safe point, in the one-time resume file (`resume_file.h`), and starts the program again (`start_again_without_loss`, `sdl.cpp`), or lets the launcher do it. The next start goes on from the file. A second loss within ten minutes: that start draws on the CPU (`card_loss.h`).

A picture the game drew once on the card and keeps (never drawn again, never read back) is lost: its place in the game's memory holds what was there before. None was seen in town.

A card can also show nothing without any error. Once a second, until something is seen, the window's thread reads the game's own picture back (`look_for_picture`, `sdl.cpp`; `empty_picture.h`); after twenty looks at a game that draws and stays black, the program starts again the same way, and draws on the CPU as long as the card, its driver, `api` and the engine are the same (`<data>/savestates/card-empty`). The `picture:` lines of the log, 10, 30 and 90 seconds after the start, say whether the game's picture, the window's and, on Windows, what the screen has of it are black.

`tools/ie3_play/card_loss.py` loses the card in the whole game, with `lost_card.c` between SDL and Vulkan. Why the card was lost once on a Windows PC, 7 frames after the start, is not known.
