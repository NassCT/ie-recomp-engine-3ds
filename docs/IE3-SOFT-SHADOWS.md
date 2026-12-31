# The soft shadows

`[video] lighting = soft` (off, shown with `NTR_TRIALS=1`): less light gets where two surfaces are close, under an arm, behind
the ball, at the foot of a wall. The idea and the constants are the DS engine's (`scene_light.h`). The sun of the DS engine is
not there: the light of IE3 follows the time of day.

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

## The camera

Read from the vertex shader's constants 86 to 89 (`photo_camera.h`). Clip x comes from y and clip y from x, the screens being on
their side; w is -z.

| Scene | Projection | Depth |
|---|---|---|
| Films of the techniques, large screen | `0 2.90306 0 0`, `-1.74201 0 0 0`, `0 0 1.0001 0.100107`, `0 0 -1 0` | times w (`DEPTHMAP_ENABLE` 0) |
| Towns and stadium, small screen | `0 7.116 0 0`, `-5.337 0 0 0`, `0 0 1.00195 1.00195`, `0 0 -1 0` | z / w |

Any other shape is no camera, and nothing is darkened: the pitch of a match is drawn flat, and has none.

## On the graphics card

A depth texture is made readable only when the setting is on. The passes take their place among the draws of the batch, and are
done again on the in-between pictures. A card that cannot read a depth texture goes without them, and the log says so.

`test_soft_shadows` checks the processor's version; `bench_gx --shadows 1` times it.
