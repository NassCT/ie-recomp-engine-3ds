#pragma once
// The GPU renderer: PICA200 rasterization and per-pixel work on the host GPU through SDL_GPU.
// Command lists, vertex shading and primitive assembly stay on the CPU (pica.cpp); triangles,
// clears and display transfers come here when the GPU renderer is active.
#include "video/internal.h"

#include <cstdint>
#include <vector>

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace pica::gpu {

// starts the GPU renderer on `device`; false if it can't (the software renderer is used)
bool init(SDL_GPUDevice *device);
// releases all persistent GPU buffers, staging textures, cached pipelines/textures/surfaces
void shutdown();
bool active();
// The graphics card stopped answering (a driver reset: VK_ERROR_DEVICE_LOST). Nothing is asked of it any more; the
// command lists that follow are drawn on the CPU, so the game reaches a safe point, and the window's thread starts the
// program again (frontend/sdl.cpp): no driver gives the card back to a process that lost it.
bool lost();
// An SDL call of this thread just failed: was it that? Then lost() is true from now on.
bool note_failure();
int take_readback_count(int64_t *ns = nullptr); // readbacks since the last call (and the time they took)
void take_pass_counts(int *passes, int *flushes); // render passes and batches since the last call

// the draw pipeline, mirroring the software rasterizer's entry points
void begin_list(); // a command list starts: textures may have changed since the last one
void begin_draw();
void triangle(const Vertex &v0, const Vertex &v1, const Vertex &v2);
// The draw under way is many small things on their own (what falls from the sky): the next triangle is number `id`, the
// same thing at every frame, and each is followed alone from one frame to the next. Called last with their number in all.
void drifting(uint32_t id);
void end_draw();
void flush();

// GX operations: true when the GPU handled them (the target lives on the GPU)
bool memory_fill(uint32_t start, uint32_t end, uint32_t value, uint32_t control);
bool display_transfer(uint32_t in, uint32_t out, uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h,
                      uint32_t flags);
// the CPU is about to read [addr, addr + size): GPU-drawn images there are copied back first
void before_cpu_read(uint32_t addr, uint32_t size);
// the CPU wrote to [addr, addr + size): GPU copies of that memory must be reloaded
void invalidate(uint32_t addr, uint32_t size);

// a VBlank: the screens' next frames while interpolating (see "frame interpolation" in gpu.cpp)
void vblank(uint64_t idle_ns); // the time the game spent waiting (kernel::idle_ns)
// a screen's frame for this VBlank while interpolating (whichever LCD framebuffer the game shows);
// null otherwise. 0: the top screen, 1: the bottom one
SDL_GPUTexture *screen_frame(int screen, int *width, int *height, bool *solid_black = nullptr);
// forgets the pictures of a screen that wait for their moment: screen_frame gives the ones drawn from now on
void drop_waiting_pictures(int screen);
// its picture for the refresh being drawn, on a screen faster than 60 Hz (set_picture_rate), while the
// game shows its 3D; null otherwise. Asked for once for each picture of the window
SDL_GPUTexture *screen_frame_now(int screen, int *width, int *height, bool *solid_black);

// the latest GPU-rendered image in an LCD framebuffer (upright, screen orientation), if any
SDL_GPUTexture *lcd_frame(uint32_t addr, int *width, int *height, bool *solid_black = nullptr);

// Drains LCD/top-queue GPU textures retired by the GPU thread once no blit is in flight.
// The main SDL render thread destroys any wrapping SDL_Texture first, then calls release_lcd_texture().
void take_retired_lcd_textures(std::vector<SDL_GPUTexture *> &out);
void release_lcd_texture(SDL_GPUTexture *texture);

// Reads a screen's pictures (0: the top one, and only while it shows no 3D) at `width` x `height` places and hands them over (RGBA, on the game's thread), a
// few frames after they were drawn and never waiting for the graphics card. Asked for before the game starts.
using ScreenPlaces = void (*)(const uint8_t *rgba);
void watch_screen(int screen, int width, int height, ScreenPlaces seen);

// where a command list's time went, for YW2_FPS's slow-list report (counts and nanoseconds)
struct Costs {
    int pipelines = 0, textures = 0, downloads = 0;
    int64_t pipeline_ns = 0, texture_ns = 0, download_ns = 0;
};
extern Costs costs;

} // namespace pica::gpu
