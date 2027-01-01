// Soft shadows where surfaces come close to each other ([video] lighting = soft, a trial, off at the start;
// docs/IE3-SOFT-SHADOWS.md): less light gets under an arm, between a ball and the shirt behind it, at the foot of a wall.
// With lighting = full, the sun too: what faces it is warm, what turns away from it is in the shade, the ground stays.
//
// As the DS engine's scene_light.h: found from the depth of the picture. Each point seen is put back in its place before
// the camera, and looks for what rises around it. They darken the solid parts of the 3D, once all of them are drawn and
// before anything seen through (the game's own round shadows, flames) or the people of the towns, who are flat pictures.
#pragma once

#include <atomic>
#include <cstdint>

namespace pica::soft_shadows {

extern std::atomic<bool> on;    // soft or full
extern std::atomic<bool> sunny; // full

// Lengths in the units of the game's models: a player is some 14 high.
constexpr float kReach = 3.0f;         // how far a surface takes light from another one
constexpr float kDark = 1.15f;         // how much
constexpr float kNothingBeyond = 260;  // from the viewer: the depth is coarse there, and it is the sky
constexpr int kTaps = 14;
constexpr float kRound = 0.35f;        // in the matches' scenes, how far the sun goes over from one face of a body to the next

// The sun over a picture: the way to it in the camera's directions (right, up, back), and how much of it there is.
struct Sun {
    float x = 0, y = 0, z = 0, much = 0;
};
// Low on the left, in front of what faces the viewer (the DS engine's, sky.h): in the world.
constexpr float kSunWay[3] = {-.72f, .30f, .62f};
// Before the solid draws of a picture, from who knows the place. Forgotten at its end.
void shine(bool large, const Sun &sun);

// From a pixel and its depth to the place before the camera: distance w, then x = (px * ax + cx) * w, y = (py * ay + cy) * w.
struct View {
    float ax = 0, cx = 0, ay = 0, cy = 0;
    float a = 0, b = 0; // the distance: a / (depth + b), or (depth + b) * a with a W-buffer
    bool w_buffer = false;
    Sun sun; // here x and y change places: the screens are on their side
    float distance(float depth) const { return w_buffer ? (depth + b) * a : a / (depth + b); }
};

// At the start of each draw: true once a picture, when the solid parts of its 3D are all drawn.
// `has_depth`: this draw has the picture and its depth at hand.
bool due(bool has_depth);
void frame_done(bool large);

// `left`, `half_w`: where the clip space's -1 and 0 fall among the pixels' columns (`top`, `half_h`: the rows; a negative
// half: the other way up); `zoom`: what the renderer enlarges the picture by. False: no camera that can be read.
bool view_of(float left, float half_w, float top, float half_h, float zoom, View &out);

// With the processor: the target of a software draw. `lanes(work)` calls work(lane, lanes) on each thread.
struct Target {
    uint8_t *color;
    const uint8_t *depth;
    uint32_t width, height, color_format, depth_format;
    int scale;
};
using Lanes = void (*)(void (*work)(int lane, int lanes));
void darken(const Target &target, const View &view, Lanes lanes);

} // namespace pica::soft_shadows
