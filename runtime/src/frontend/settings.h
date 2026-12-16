#pragma once
// User settings (settings.ini in the user data folder, or IE Recomp's <stem>.ini when launched
// through the IE Recomp launcher / --config / NTR_CONFIG).
#include "ie_config.h"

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
    bool menu_music = true;          // the launcher plays Blasters' menu theme (menu_music.h)
    bool check_updates = true;       // the launcher looks for a newer build (updater.h)
    std::string update_channel;      // "nightly" or "releases"; empty: the one this build came from

    // display
    bool single_screen = false, swap_screens = false, picture_in_picture = true;
    bool smart_layout = true; // one screen: arrange by what the game shows (menus, map, battles)
    bool widescreen = false, fullscreen = false, vsync = true;
    int fps_cap = 60; // 60 (default) or 30
    int widescreen_margin = 0; // 0 = off or 16:10 (native 5:3), 14 = 16:9, 80 = 21:9
    std::string widescreen_shape = "16:9"; // resolved shape: off, 16:10, 16:9, 21:9
    std::string pip_spot = "bottom-right"; // 8 snap spots or "custom"
    float pip_x = 70.0f, pip_y = 65.0f;    // percent (0..100) when pip_spot == "custom"
    int pip_size = 30;                     // percent of canvas height (10..60)
    int filter = FILTER_SHARP;
    bool resolution_auto = false;
    int resolution = 1; // internal resolution of the top screen's 3D, times native (1-4)
    int hud_size = 80;  // percent: the top screen's dialogue boxes and other 2D HUD
    int camera_zoom = 90; // percent, in widescreen: the 3D scene's size (less shows more of it)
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
    std::string filter_mode = "nearest";  // nearest, linear, sharp, lcd
    std::string video_api = "auto";       // auto, vulkan, d3d12, d3d11, opengl
    bool mute = false;
    std::string ui_language = "en";       // en, fr, it, ja
    std::string game_language = "auto";   // auto, en, fr, de, it, es
    int fast_forward_speed = kFastForwardDefault; // 2..10
    std::string button_icons = "auto";    // auto, xbox, playstation, nintendo, keyboard
    bool achievement_popups = true;
    bool keys_by_position = true;

    // audio
    int volume = 100;            // percent
    std::string audio_device;    // a playback device by name; empty: the system's default
    bool mute_in_background = false; // silent while the window isn't focused
    bool mono = false;           // left and right mixed together
    int audio_latency = 1;       // buffering: 0 low, 1 normal, 2 high (fewer crackles on a busy PC)

    // local wireless over the internet (the Rooms tab; see net/air.h)
    std::string relay;        // "host[:port]" of a relay; empty: this PC only (two windows)
    std::string player_name;  // shown to the others in the room
    std::string room, room_password;

    // online play on Youmakai Network (the Online tab; see net/online.h)
    bool online = false;            // games go online through Youmakai Network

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

    Settings() { reset_controls(); }
    void reset_controls();
    void reset_ie_controls();
    void sync_primary_bindings();
    void sync_effective_display(float display_aspect, float display_refresh_hz);
    void load();
    void load_ie_config(const std::filesystem::path &path, const std::string &game_title,
                        float display_aspect, float display_refresh_hz);
    void save() const;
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
