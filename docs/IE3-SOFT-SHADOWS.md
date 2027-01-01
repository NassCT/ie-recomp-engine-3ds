# The soft shadows and the sun

`[video] lighting = soft` (off, shown with `NTR_TRIALS=1`): less light gets where two surfaces are close, under an arm, behind
the ball, at the foot of a wall. The idea and the constants are the DS engine's (`scene_light.h`). `lighting =
full` adds the sun (below).

`video/soft_shadows.h` decides when and reads the camera; the processor's version is in `soft_shadows.cpp`, the graphics
card's in `gpu/shaders/soft_shadows.frag`. Both do the same:

1. for each square of pixels, 3D resolution / 2 on a side: 14 places around it, up to 3 units away (a player is some 14 high),
   take light from it when they rise in front of the surface;
2. each pixel takes the mean of the 4 x 4 squares around it that are at its distance, and its colour is multiplied by it.

## When

Once a picture on each screen, at the first draw that is seen through or leaves no depth, after 20 solid ones or more. The game
draws the solid parts first, so the flames, the round shadows under the players, the people of the towns (flat pictures) and
the texts come after, and are not darkened. A flat picture that comes earlier ends the search: that picture goes without them. So
that the distances are the solid parts', the draw must have their target, viewport and depth scale.

## The processor's version

Lighter than the graphics card's: squares of the whole 3D resolution (a pixel of the console), only every other one worked
out, step 2 done once a square, and a pixel between its square's four corners; its own distance is read only where theirs
differ. Federation square, 3D x 2, 1280 x 720, two cores, processor time of a step of the game: 30 to 37 ms without, 45 ms
with the shadows or the shadows and the sun (105 ms before this). The pictures differ by 0.4 of 255 on average.

## The camera

Read from the vertex shader's constants 86 to 89 (`photo_camera.h`). Clip x comes from y and clip y from x, the screens being on
their side; w is -z.

| Scene | Projection | Depth |
|---|---|---|
| Films of the techniques, large screen | `0 2.90306 0 0`, `-1.74201 0 0 0`, `0 0 1.0001 0.100107`, `0 0 -1 0` | times w (`DEPTHMAP_ENABLE` 0) |
| Towns and stadium, small screen | `0 7.116 0 0`, `-5.337 0 0 0`, `0 0 1.00195 1.00195`, `0 0 -1 0` | z / w |

Any other shape is no camera, and nothing is darkened: the pitch of a match is drawn flat, and has none.

## The sun

`lighting = full`. What faces the sun is warmer, what turns away from it is in a blue shade, the ground keeps its colours. The
way a surface faces is found from the distances around it, as for the shadows. The sun is that of the DS engine, low on the
left (`kSunWay`), turned with the camera of the place and of the photo mode.

- Only where the time of day and the weather are (`daylight::where`): outdoors, in the matches and in the open stadiums. None
  indoors, in the videos, nor when a technique has left the stadium for a place of its own.
- `weather::sunlight` says how much: none at night nor where the game painted the evening into the place, little through rain,
  mist, snow or dark clouds. It comes and goes with them, in ten seconds.
- In the scenes of the matches (a W-buffer), the 16 squares of step 2 stand further apart for the sun on what is near
  (`kRound`): the few faces of a body would show otherwise. The walls of the towns keep their edges.
- The colour can go up as well as down: the graphics card blends with twice the product, the pass gives half of it.

## On the graphics card

A depth texture is made readable only when the setting is on. The passes take their place among the draws of the batch, and are
done again on the in-between pictures. A card that cannot read a depth texture goes without them, and the log says so.

`test_soft_shadows` checks the processor's version; `bench_gx --shadows 1` times it.
