#pragma once
// Host side: the SDL3 window showing both screens, and keyboard/controller/mouse input.
#include <atomic>
#include <cstdint>
#include <string>

struct SDL_GPUTexture;

namespace frontend {

constexpr int TOP_WIDTH = 400, BOTTOM_WIDTH = 320, SCREEN_HEIGHT = 240;

// 3DS button bits as HID reports them
enum Button : uint32_t {
    BTN_A = 1u << 0, BTN_B = 1u << 1, BTN_SELECT = 1u << 2, BTN_START = 1u << 3,
    BTN_RIGHT = 1u << 4, BTN_LEFT = 1u << 5, BTN_UP = 1u << 6, BTN_DOWN = 1u << 7,
    BTN_R = 1u << 8, BTN_L = 1u << 9, BTN_X = 1u << 10, BTN_Y = 1u << 11,
    BTN_ZL = 1u << 14, BTN_ZR = 1u << 15,
};

struct Input {
    uint32_t buttons = 0;
    int16_t circle_x = 0, circle_y = 0; // about +-156 at full tilt
    bool touching = false;
    uint16_t touch_x = 0, touch_y = 0; // bottom-screen pixels
    int16_t touch_beside = 0; // widescreen: how far beside them, below 0 on the left (touch_x is then on that edge)
    uint8_t command = 0; // the mouse is down on a command of our display of a match: its line, from 1 (match_hud.h)
};

// latest input; callable from any thread
Input input();
// Input::touch_beside of the touch the game reads last (its module HID); 0 without one
inline std::atomic<int> game_touch_beside{0};
// true when running headless (--headless, YW2_HEADLESS, or no display available)
bool is_headless();
void set_headless(bool on);
// true when --benchmark was passed on the command line
bool is_benchmark_cli();
void set_benchmark_cli(bool on);
// true when scripted/automated input (YW2_CONTROL, YW2_PRESS, YW2_CAPTURE_TITLE) is active
bool is_scripted_input();

// counts a top-screen frame the game finished (a buffer swap), and reads the count; any thread
void game_frame();
int game_frame_count();

// hands a finished frame of one screen (0 top, 1 bottom) to the window: RGBA bytes, row-major,
// `width` x `height` (larger than 400x240 / 320x240 when enhanced). Any thread.
void present(int screen, const uint8_t *rgba, int width, int height);

// the same, for a frame the GPU renderer produced (upright RGBA8 texture on the shared device)
void present_gpu(int screen, SDL_GPUTexture *texture, int width, int height, bool solid_black = false);

// writes the screen the game plays on, as shown now, to a PNG (a quick save's picture): from the
// game thread at once, or by the window at its next frame when the GPU drew it; any thread
void save_screen_picture(const std::string &path);
// the rewind shortcut is held (keyboard, controller, or a YW2_CONTROL "rewind")
bool rewind_held();
// where the player is ("Chapter 2 · Football Federation Lobby"), in the interface's language; "" when unknown
std::string current_place();

// queues `frames` stereo s16 samples at the DSP rate (32728 Hz) for playback; any thread
void play_audio(const int16_t *samples, int frames);
// fades out queued audio smoothly (e.g. DSP sleep/shutdown) without locking pause state; any thread
void audio_fade_out();
// marks an intentional audio gap (e.g. DSP init/wakeup) so playback resumes with a fade-in; any thread
void audio_restart();
// updates header and flushes any active WAV dump file (call before std::_Exit); any thread
void flush_audio();
// ends the session (session.h): the audio summary and the [session] end line, once; reason as on the
// DS ("closed the window", "quit from the menu", "the game ended", "terminated by signal"...)
void end_session(const char *reason);

// Shows the launcher (unless turned off, or `play` is set), then runs `start(dump path)` on its own
// thread while this (main) thread runs the window; never returns. `cli_dump` (may be null)
// overrides the saved dump path. A dump whose game is another executable is handed to it (see
// handoff.h). With YW2_HEADLESS set there is no window and `start` runs here.
[[noreturn]] void run(void (*start)(const char *dump), const char *cli_dump, bool force_launcher, bool play);

} // namespace frontend
