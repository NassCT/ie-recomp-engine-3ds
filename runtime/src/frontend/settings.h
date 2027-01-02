#pragma once
// User settings (settings.ini in the user data folder, or IE Recomp's <stem>.ini when launched
// through the IE Recomp launcher / --config / NTR_CONFIG).
#include "ie_config.h"
#include "screen_layout.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace frontend {

// what can be bound: the 3DS buttons and the four circle-pad directions
enum Control : int {
    C_A, C_B, C_X, C_Y, C_L, C_R, C_ZL, C_ZR, C_START, C_SELECT, C_UP, C_DOWN, C_LEFT, C_RIGHT,
    C_CIRCLE_UP, C_CIRCLE_DOWN, C_CIRCLE_LEFT, C_CIRCLE_RIGHT, CONTROL_COUNT
};
struct ControlInfo {
    const char *id, *label;
    uint32_t button; // HID bit; 0 for circle-pad directions
};
extern const ControlInfo CONTROLS[CONTROL_COUNT];

// IE Recomp INI key names matching Control indices ("A", "B", ..., "CIRCLE_RIGHT")
extern const char *const CONTROL_IE_KEYS[CONTROL_COUNT];

enum Shortcut : int {
    SC_MENU = 0,
    SC_FULLSCREEN,
    SC_SCREENSHOT,
    SC_SWAP_SCREENS,
    SC_FAST_FORWARD,
    SC_FAST_FORWARD_TOGGLE,
    SC_REWIND,          // hold: back in time
    SC_SAVE_STATE,      // quick save in the chosen slot
    SC_LOAD_STATE,      // quick load from it
    SC_STATE_SLOT_PREV, // pick the slot (1 to 6)
    SC_STATE_SLOT_NEXT,
    SC_TOUCH,           // hold: the stylus down at the controller's cursor
    SC_TOUCH_TAP,       // a short touch at the cursor
    SC_TURBO,           // hold: A pressed over and over (Auto-A, as on DS)
    SC_TURBO_TOGGLE,    // Auto-A on or off
    SC_PAUSE,           // the game stops without the menu (as on DS)
    SC_DEBUG_DUMP,      // a report of the game's state in the session log, with a screenshot (as on DS)
    SC_PHOTO_MODE,      // photo mode: the frame on screen, frozen, with looks, saved as a PNG (as on DS)
    SC_GOAL_REPLAY,     // the last goal of the match again, in slow motion (as on DS)
    SHORTCUT_COUNT
};
extern const char *const SHORTCUT_IE_KEYS[SHORTCUT_COUNT];

// controller binding codes: SDL_GamepadButton values, or these
constexpr int PAD_NONE = -1;
constexpr int PAD_LEFT_TRIGGER = 100;
constexpr int PAD_RIGHT_TRIGGER = 101;
constexpr int PAD_LEFTX_NEG = 102;
constexpr int PAD_LEFTX_POS = 103;
constexpr int PAD_LEFTY_NEG = 104;
constexpr int PAD_LEFTY_POS = 105;
constexpr int PAD_RIGHTX_NEG = 106;
constexpr int PAD_RIGHTX_POS = 107;
constexpr int PAD_RIGHTY_NEG = 108;
constexpr int PAD_RIGHTY_POS = 109;

enum Filter : int { FILTER_SHARP = 0, FILTER_SMOOTH = 1, FILTER_NEAREST = 2, FILTER_LCD = 3 };

struct Settings {
    std::string game_path; // the dump played last (or next)
    std::string dump_folder; // where the player's dumps are; the launcher looks there for more
    std::map<uint64_t, std::string> dumps; // the dumps found, by program id
    std::map<uint64_t, std::string> updates; // their updates found (decrypted .cia/.cxi), by the game's program id
    bool show_launcher = true;
    bool launcher_fullscreen = true; // the launcher fills the screen (F11 toggles); the game has its own
    bool menu_music = true;          // the built-in launcher plays menu-music.wav if present (menu_music.h)

    // display
    bool single_screen = false, second_window = false, swap_screens = false, picture_in_picture = true;
    bool smart_layout = true; // one screen: arrange by what the game shows (menus, map, battles)
    bool widescreen = false, fullscreen = false, vsync = true;
    bool show_fps = true; // the pictures per second in the top left corner
    int fps_cap = 60; // 60 (default), 30 or 0 (no limit: as many in-between frames as the PC draws)
    int widescreen_margin = 0; // 0 = off, 32 = 16:10, 54 = 16:9, 120 = 21:9 (bottom 320x240)
    std::string widescreen_shape = "16:9"; // resolved shape: off, 16:10, 16:9, 21:9
    std::string wide_side = "left";        // hybrid: the small screen's side of the window (left, right)
    std::string pip_spot = "bottom-right"; // 8 snap spots or "custom"
    float pip_x = 70.0f, pip_y = 65.0f;    // percent (0..100) when pip_spot == "custom"
    int pip_size = 30;                     // percent of canvas height (10..60)
    int filter = FILTER_SHARP;
    bool smooth_textures = false;          // bilinear texture filtering (false = crisp pixel textures)
    std::string screens = "original"; // [video] interface: original (the game's screens) or native (ours)
    bool modern_menus = false; // the game's own menus and dialogues in that look too; false: the console's (themed_menus)
    std::string theme = "inazuma"; // the pause menu's look: inazuma, arcade, victory_dark, victory_light (themes_offered)
    std::string text_font = "game_hd"; // the game's letters: ds (the console's pixels), game_hd (the same, clean outlines), sharp (the menus')
    bool hd_textures = false;          // the 2D pictures drawn again larger, with smooth outlines
    bool resolution_auto = false;
    int resolution = 2; // internal resolution of the 3D render targets, times native (1-8)
    int hud_size = 80;  // percent: 2D HUD scaling (not for IE3, whose screens it does not change: always 100)
    int camera_zoom = 100; // percent, in widescreen: the 3D scene's size (less shows more of it)
    std::string sky_time = "game"; // IE3: a name of pica::daylight::kModes
    std::string sky_weather = "game"; // IE3: a name of pica::weather::kModes
    bool sky_seasons = false; // the changing weather: only what the month has
    bool processor_3d = false; // the player has the processor draw the 3D ([video] renderer = software)
    bool gpu_renderer = true; // draw on the GPU (SDL_GPU); off: the software renderer
    bool frame_interpolation = false; // GPU renderer: 30 fps games shown at 60 (in-between frames)
    bool ai_upscale = false;          // GPU renderer: textures upscaled by Real-ESRGAN (video/upscale.h)
    int ai_upscale_factor = 2;        // 2 or 4
    bool prefer_integrated_gpu = false; // on laptops with two GPUs: the power-saving one
    // one-screen layouts chosen with F5: "<game>.<kind of scene>" -> layout (see sdl.cpp)
    std::map<std::string, std::string> layouts;

    // IE Recomp display / UI / language mode choices
    std::string widescreen_mode = "auto"; // auto, 16:10, 16:9, 21:9, off
    std::string vsync_mode = "auto";      // auto, on, off
    std::string screen_layout = "hybrid"; // hybrid, stacked, side-by-side, single
    std::string phone_screens = "auto";
    std::string touch_controls = "auto";
    int touch_opacity = 60, touch_size = 100, touch_autohide = 5;
    bool touch_haptic = false, touch_left_handed = false;
    std::string filter_mode = "nearest";  // nearest, linear, sharp, lcd
    std::string video_api = "auto";       // auto, vulkan, metal, d3d12, d3d11, opengl
    std::string post_aa = "off";          // off, smaa (GPU renderer)
    bool integer_scale = false;           // whole multiples only (stacked, side-by-side, second window)
    int window_scale = 2;                 // 1..4: the window's size in stacked and side-by-side
    std::string cursor_stick = "right";   // the stick moving the stylus cursor: right, left, off
    int cursor_speed = 4;                 // 1..10
    bool cursor_acceleration = true;
    std::string rumble = "off";           // [gamepad] vibrations in the matches: off, light, medium, strong (a trial)
    bool mute = false;
    std::string first_language = "en";    // ui_language when there is no settings file yet (the PC's; not saved)
    std::string ui_language = "en";       // en, fr, it, ja, es, de, or a community language's (pl, pt-BR)
    std::string game_language = "auto";   // auto, en, fr, de, it, es
    std::string text_speed = "game"; // [game] how fast a dialogue is written: game, fast, instant
    bool button_play = false;        // [game] the matches with the buttons; false: with the stylus, as on the console
    std::string button_style = "first"; // [game] the way they are played: first, or second (on trial) (game/button_play.h)
    std::string match_difficulty = "normal"; // [game] the rival teams: normal, hard, expert
    bool soft_shadows = false;            // [video] lighting = soft or full; trial: less light where surfaces are close (video/soft_shadows.h)
    bool sunlight = false;                // full: and the sun on the walls, outdoors and in the matches of IE3
    bool ground_marks = false;            // [video] trial: what the techniques leave on the pitch
    int fast_forward_speed = kFastForwardDefault; // 2..10
    bool rewind = true;                   // holding the rewind shortcut goes back in time
    int rewind_seconds = kRewindSecondsDefault; // how far: 10, 30, 60 or 120 s
    std::string button_icons = "auto";    // auto, xbox, playstation, nintendo, keyboard
    bool achievement_popups = true;
    bool match_stats = false;             // [ui] the statistics card after a match (as on DS)
    bool speedrun_timer = false;          // [ui] the speedrun timer, Solo only (as on DS)
    std::string speedrun_corner = "top_left"; // [ui] where it sits: top_left, top_right, bottom_left, bottom_right
    bool keys_by_position = true;
    bool pad_by_label = true;             // [gamepad] A, B, X, Y follow the letters of the gamepad, until moved by hand

    // [accessibility] (the DS games' section, same keys, all off by default)
    std::string color_filter = "off";     // off, protanopia, deuteranopia, tritanopia
    int color_strength = 100;             // percent, 0..100 (the menu offers 25, 50, 75, 100)
    int ui_scale = 100;                   // percent, 75..200: the pause menu and the notices
    bool high_contrast = false;           // the pause menu on a plain black frame
    bool match_markers = false;           // trial: distinct visual button-play markers
    bool reduce_flashes = false;          // full-screen white flashes rise a little at a time
    bool hold_toggles = false;            // fast-forward and Auto-A switch on a press

    // [photo] (the DS games' section, same keys): photo mode and goal replays
    int photo_size = 4;                   // a photo at 1..4 times the 3D resolution
    bool replay_offer = true;             // a notice after each goal offers its replay
    int replay_seconds = 10;              // the replay starts 6, 10 or 15 s before the goal
    int replay_speed = 50;                // 100, 50 or 25 %

    // audio
    int volume = 35;             // percent
    int music_volume = 100, effects_volume = 100; // percent, under it: the game's own levels (game/game_settings.h)
    bool game_levels_read = false; // what the save had was taken, once; these two rule since
    std::string audio_device;    // a playback device by name; empty: the system's default
    bool mute_in_background = false; // silent while the window isn't focused
    bool mono = false;           // left and right mixed together
    int audio_latency = 1;       // buffering: 0 low, 1 normal, 2 high (fewer crackles on a busy PC)

    // local console profile name reported to frd:u
    std::string player_name;

    // European releases: the language the console is set to (3DS codes: 1 English, 2 French,
    // 3 German, 4 Italian, 5 Spanish), which the game is shown in
    int language = 1;

    int keys[CONTROL_COUNT]; // primary SDL_Scancode (kept synced with key_list[i])
    int pad[CONTROL_COUNT];  // primary controller binding code (kept synced with pad_list[i])
    std::vector<int> key_list[CONTROL_COUNT];
    std::vector<int> pad_list[CONTROL_COUNT];
    std::vector<int> shortcut_keys[SHORTCUT_COUNT];
    std::vector<int> shortcut_pad[SHORTCUT_COUNT];

    // IE Recomp INI file state (active when launched with --config / NTR_CONFIG or in IE Recomp mode)
    bool ie_ini_active = false;
    std::filesystem::path ie_ini_path;
    mutable IniFile ie_ini;
    safe_file::State ie_ini_state = safe_file::State::Missing; // as it was found at the start
    bool ie_ini_unread = false; // it exists but could not be read: never written over with the defaults

    Settings() { reset_controls(); }
    void reset_controls();
    void reset_ie_controls();
    void sync_primary_bindings();
    // A gamepad is plugged in, whose A is on the right (Nintendo) or not: true when A, B, X and Y were moved to its letters
    bool follow_pad_letters(bool nintendo);
    void sync_effective_display(float display_aspect, float display_refresh_hz);
    // Inazuma Eleven GO, set by the frontend and not saved: its action goes from one screen to the other, so both are
    // whole and keep their places, as on the console (stacked, or side by side if the player wants).
    bool both_screens = false;
    // the layout in use: Single screen with its small screen while Widescreen is on (as on DS)
    std::string layout_in_use() const {
        if (both_screens) return screen_layout == "side-by-side" ? "side-by-side" : "stacked";
        return effective_screen_layout(screen_layout, widescreen_shape, second_window);
    }
    // GO asks much more of the PC than IE3: twice as fast, no more, or its main thread starves
    int fast_forward_in_use() const { return both_screens ? 2 : clamp_fast_forward_speed(fast_forward_speed); }
    void load();
    void load_ie_config(const std::filesystem::path &path, const std::string &game_title,
                        float display_aspect, float display_refresh_hz);
    void save() const;
    // the last save() could not write its file (read-only folder, full disk): the pause menu's
    // footer says so in red instead of "Saved automatically", as on the DS games
    mutable bool write_failed = false;
};
Settings &settings();

// display names and INI encoding helpers for bindings
std::string key_name(int scancode);
std::string key_display_name(int scancode);
std::string pad_name(int code);
std::string pad_code_to_ie_name(int code);
int pad_code_from_ie_name(const std::string &name);
int scancode_from_ie_name(const std::string &name, bool by_position);
std::string scancode_to_ie_name(int scancode);

} // namespace frontend
