// Soft shadows where surfaces come close to each other ([video] lighting = soft, a trial, off at the start;
// docs/IE3-SOFT-SHADOWS.md): less light gets under an arm, between a ball and the shirt behind it, at the foot of a wall.
//
// As the DS engine's scene_light.h: found from the depth of the picture. Each point seen is put back in its place before
// the camera, and looks for what rises around it. They darken the solid parts of the 3D, once all of them are drawn and
// before anything seen through (the game's own round shadows, flames) or the people of the towns, who are flat pictures.
#pragma once

#include <atomic>
#include <cstdint>

namespace pica::soft_shadows {

extern std::atomic<bool> on;

// Lengths in the units of the game's models: a player is some 14 high.
constexpr float kReach = 3.0f;         // how far a surface takes light from another one
constexpr float kDark = 1.15f;         // how much
constexpr float kNothingBeyond = 260;  // from the viewer: the depth is coarse there, and it is the sky
constexpr int kTaps = 14;

// From a pixel and its depth to the place before the camera: distance w, then x = (px * ax + cx) * w, y = (py * ay + cy) * w.
struct View {
    float ax = 0, cx = 0, ay = 0, cy = 0;
    float a = 0, b = 0; // the distance: a / (depth + b), or (depth + b) * a with a W-buffer
    bool w_buffer = false;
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
