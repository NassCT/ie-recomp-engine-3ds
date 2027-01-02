#pragma once
// PICA200, the 3DS GPU: command lists, vertex processing and a software rasterizer that draws
// straight into guest VRAM/FCRAM, so render targets, textures and display transfers all see
// the same memory the game does.
#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace state {
class Io;
}

namespace pica {

// GPU physical address -> guest virtual address (VRAM, FCRAM linear heap); 0 if not visible
uint32_t to_virtual(uint32_t paddr);
// host pointer for `size` bytes at a GPU physical address, or nullptr if any of it is unmapped
uint8_t *phys(uint32_t paddr, uint32_t size);

extern std::atomic<int64_t> time_commands, time_raster, time_transfer, time_setup, time_vertices, vertex_count;

// What the game is drawing, per frame, so the window can arrange the screens to suit:
// the top screen's draws (and how many are 3D) and the textures the bottom screen uses
struct SceneInfo {
    int top_draws = 0, top_3d_draws = 0, bottom_draws = 0, bottom_3d_draws = 0;
    std::vector<uint64_t> bottom_textures; // signatures
    uint64_t serial = 0;
    uint64_t top_serial = 0, bottom_serial = 0;
    float bottom_left = 0, bottom_right = 320; // the columns a 2D page or a match's pitch draws on, in widescreen (page_columns.h)
    bool bottom_pitch = false; // they are a pitch's
    bool bottom_card = false;  // the touch screen shows a card of help over the town (page_columns.h)
};
SceneInfo scene_info();
// How many pictures of a movie the game has had converted (hle/y2r.cpp).
inline std::atomic<uint32_t> movie_pictures{0};
// Enables/disables per-draw bottom-screen texture signature hashing used only by standalone smart layout.
void set_smart_layout_active(bool on);
bool smart_layout_active();
// Tests that play with no window: false, and the game's pictures are no longer drawn (they keep the last one).
void set_draws(bool on);
// records every draw of the next top-screen frame into a text file (F12 captures)
void request_draw_log(const std::string &path);
// the same for the next `frames` top frames in a row: <dir>/000_draws.txt, 001_draws.txt, ...
void request_draw_burst(const std::string &dir, int frames);
// true while a frame draw log is actively being recorded (allows callers to skip formatting when off)
bool draw_log_active();
// adds a line to the draw log being recorded (the renderer's own decisions)
void draw_log_note(const char *line);
// a screen's frame is finished (its display transfer): `height` 400 top, 320 bottom
void scene_frame_done(uint32_t height);
// Registers GSP LCD framebuffer left/right addresses so stereoscopic right-eye transfers are
// excluded from frame timing, FPS counters, and 60 FPS top-screen interpolation.
void register_lcd_buffers(uint32_t screen, uint32_t left_addr, uint32_t right_addr);
bool is_right_eye_lcd(uint32_t addr);

// GX commands from gsp::Gpu (addresses are guest virtual)
void run_command_list(uint32_t addr, uint32_t size);
void display_transfer(uint32_t in, uint32_t out, uint32_t in_dims, uint32_t out_dims, uint32_t flags);
void texture_copy(uint32_t in, uint32_t out, uint32_t size, uint32_t in_line, uint32_t out_line, uint32_t flags);

// Per-top-screen-frame render timings for automatic 3D resolution scaling.
struct FrameTiming {
    uint64_t serial = 0;
    uint64_t work_ns = 0;
    uint64_t scaled_ns = 0;
    uint64_t cmd_ns = 0;
    int scale = 1;
    bool drew_3d = false;
};
// Returns accumulated render timing since the last call and resets the nanosecond accumulators.
FrameTiming take_frame_timing();
// Every picture since the start, and the work of them all: nothing is reset.
std::pair<uint64_t, uint64_t> drawn_so_far();

// Enhanced screen rendering (see widescreen.cpp): 16:10 / 16:9 / 21:9 on the bottom gameplay
// screen (from 320x240) and internal resolution of 1-4x on both screens
void set_widescreen(bool on);
void set_widescreen_margin(int margin);
void set_resolution_scale(int scale);
inline constexpr int kMaxResolutionScale = 8; // as on the DS games
int resolution_scale();
// The picture of the console, whatever is set here: size 1, its letters and its filtering, nothing of ours on the scenes
// (weather, redrawn or cleaned pictures, rounder models). The settings stay, and are back when it is off. The widescreen too.
void set_console_look(bool on);
bool console_look();
// Bilinear texture filtering (false forces crisp nearest sampling on non-HD guest textures).
void set_smooth_textures(bool on);
bool smooth_textures();
// Rounder 3D models (round_models.h; experiment, off: NTR_SMOOTH_MODELS=1). Not while a list is drawn.
void set_round_models(bool on);
// The game's own pictures drawn again, up to four times larger (video/redraw.h; GPU renderer): the "Original HD" interface.
// Can change at any time. NTR_REDRAWN=1 or 0 wins.
enum class TextLook { Console, Game, Sharp }; // [video] text_font: ds, game_hd, sharp
void set_text_look(TextLook look);
TextLook text_look();
void set_redrawn_textures(bool on);
bool redrawn_textures();
// the size of the 2D HUD (dialogue boxes etc.), 0.4-1.2 (GPU renderer)
void set_hud_scale(float scale);
// widescreen: the 3D camera's zoom, 0.6-1.2 (1: the game's own; less pulls back to show more of the
// scene around the middle as well as at the sides, >1 zooms in)
void set_camera_zoom(float zoom);
// Hidden IE3 trial: light the actual outdoor world, before the screen UI.
void set_daylight_supported(bool supported);
// Whether a match's pitch is flat, as in Inazuma Eleven 3 (FlatWorld in pica.cpp). Inazuma Eleven GO's is real 3D, and its
// pages have pieces past the edges that were taken for one.
void set_flat_pitch_supported(bool supported);
bool flat_pitch_supported();
bool daylight_supported();
void set_daylight_mode(const std::string &name);
void set_weather_mode(const std::string &name);
void set_sky_seasons(bool on); // the changing weather: only what the month has
bool sky_shown(); // the last picture had some of it
void set_sky_ease(float ease); // how much lighter the weather is made, 0 to 1 (sky_effort.h)
// GPU renderer: draws an in-between frame for games running at 30 fps, so they're shown at 60
void set_frame_interpolation(bool on);
// how many pictures a second it then makes, on a screen faster than 60 Hz: one for each refresh (below
// 70, one in-between frame as at 60 Hz). picture_rate: what it makes at the moment, 0 for the latter
void set_picture_rate(double rate);
double picture_rate();
bool pictures_move(); // there are in-between pictures now: else the window has nothing new past 60 a second
// F10: saving each new texture the game uses, for HD texture packs (see gpu.cpp); returns whether on
bool toggle_texture_dump();
// after a GX MemoryFill of [start, end): clears the matching widescreen shadow too
void wide_memory_filled(uint32_t start, uint32_t end);
// the enhanced version of the frame in an LCD framebuffer, if it came from a shadow target:
// `columns` screen columns of `column_height` pixels
const uint8_t *wide_lcd(uint32_t addr, uint32_t *columns, uint32_t *column_height, uint32_t *stride,
                        uint32_t *format);
// converts LCD framebuffer memory at a host pointer (`height` pixels per column), as read_lcd
void read_lcd_host(const uint8_t *fb, uint32_t stride, uint32_t format, int width, int height, uint8_t *out);

// Reads an LCD framebuffer (column-major, as the screens scan out) into `out` as RGBA bytes,
// row-major `width` x 240. `addr` may be virtual or physical.
void read_lcd(uint32_t addr, uint32_t stride, uint32_t format, int width, uint8_t *out);

// Invalidates decoded software textures overlapping [addr, addr + size) (virtual or physical).
void invalidate_texture_cache(uint32_t addr, uint32_t size);
// Clears the software texture decode cache (mainly for deterministic unit testing).
void clear_texture_cache();

// Savestates: the GPU's registers, shader and tables. before_save writes the images drawn on the
// host (GPU renderer, enhanced targets) back to guest memory; after_load drops every host copy of
// guest memory, so it is read again.
void before_save();
void state(state::Io &io);
// `drop_host_images`: false for a rewind step, which keeps them (the game draws over them)
void after_load(bool drop_host_images = true);

// Configures the software rasterizer worker thread count (0 = auto / YW2_3D_THREADS, 1..8 = fixed).
void set_raster_threads(int threads);
int raster_threads();

} // namespace pica
