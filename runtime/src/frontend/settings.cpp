#include "settings.h"

#include "video/daylight.h"
#include "video/weather.h"
#include "frontend.h"
#include "log.h"
#include "platform.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace frontend {

const ControlInfo CONTROLS[CONTROL_COUNT] = {
    {"a", "A", BTN_A},
    {"b", "B", BTN_B},
    {"x", "X", BTN_X},
    {"y", "Y", BTN_Y},
    {"l", "L", BTN_L},
    {"r", "R", BTN_R},
    {"zl", "ZL", BTN_ZL},
    {"zr", "ZR", BTN_ZR},
    {"start", "Start", BTN_START},
    {"select", "Select", BTN_SELECT},
    {"up", "D-Pad Up", BTN_UP},
    {"down", "D-Pad Down", BTN_DOWN},
    {"left", "D-Pad Left", BTN_LEFT},
    {"right", "D-Pad Right", BTN_RIGHT},
    {"circle_up", "Circle Pad Up", 0},
    {"circle_down", "Circle Pad Down", 0},
    {"circle_left", "Circle Pad Left", 0},
    {"circle_right", "Circle Pad Right", 0},
};

const char *const CONTROL_IE_KEYS[CONTROL_COUNT] = {
    "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "START", "SELECT",
    "UP", "DOWN", "LEFT", "RIGHT",
    "CIRCLE_UP", "CIRCLE_DOWN", "CIRCLE_LEFT", "CIRCLE_RIGHT",
};

const char *const SHORTCUT_IE_KEYS[SHORTCUT_COUNT] = {
    "menu", "fullscreen", "screenshot", "swap_screens", "fast_forward", "fast_forward_toggle",
    "rewind", "save_state", "load_state", "state_slot_prev", "state_slot_next", "touch", "touch_tap",
    "turbo", "turbo_toggle", "pause", "debug_dump", "photo_mode", "goal_replay",
};

void Settings::sync_primary_bindings() {
    for (int i = 0; i < CONTROL_COUNT; i++) {
        keys[i] = key_list[i].empty() ? SDL_SCANCODE_UNKNOWN : key_list[i][0];
        pad[i] = pad_list[i].empty() ? PAD_NONE : pad_list[i][0];
    }
}

void Settings::reset_controls() {
    static constexpr int KEYS[CONTROL_COUNT] = {
        SDL_SCANCODE_K,      SDL_SCANCODE_J,         SDL_SCANCODE_I,    SDL_SCANCODE_U,    SDL_SCANCODE_Q,
        SDL_SCANCODE_E,      SDL_SCANCODE_1,         SDL_SCANCODE_3,    SDL_SCANCODE_RETURN,
        SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_UP,     SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
        SDL_SCANCODE_W,      SDL_SCANCODE_S,         SDL_SCANCODE_A,    SDL_SCANCODE_D,
    };
    // by position, Nintendo layout: east is A, south is B; the left stick is always the circle pad;
    // ZL / ZR unbound: the triggers are rewind and fast-forward (ie_config.cpp, kDefaultBindings)
    static constexpr int PAD[CONTROL_COUNT] = {
        SDL_GAMEPAD_BUTTON_EAST,      SDL_GAMEPAD_BUTTON_SOUTH,     SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_WEST,      SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
        PAD_NONE,                     PAD_NONE,                     SDL_GAMEPAD_BUTTON_START,
        SDL_GAMEPAD_BUTTON_BACK,      SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN,
        SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_NONE,
        PAD_NONE,                     PAD_NONE,                     PAD_NONE,
    };
    for (int i = 0; i < CONTROL_COUNT; i++) {
        keys[i] = KEYS[i];
        pad[i] = PAD[i];
        key_list[i].clear();
        if (KEYS[i] != SDL_SCANCODE_UNKNOWN) key_list[i].push_back(KEYS[i]);
        pad_list[i].clear();
        if (PAD[i] != PAD_NONE) pad_list[i].push_back(PAD[i]);
    }
    shortcut_keys[SC_MENU] = {SDL_SCANCODE_ESCAPE};
    shortcut_keys[SC_FULLSCREEN] = {SDL_SCANCODE_F11};
    shortcut_keys[SC_SCREENSHOT] = {SDL_SCANCODE_F12};
    shortcut_keys[SC_SWAP_SCREENS] = {SDL_SCANCODE_F4};
    shortcut_keys[SC_FAST_FORWARD] = {SDL_SCANCODE_TAB};
    shortcut_keys[SC_FAST_FORWARD_TOGGLE] = {SDL_SCANCODE_F2};
    shortcut_keys[SC_REWIND] = {SDL_SCANCODE_R};
    shortcut_keys[SC_SAVE_STATE] = {SDL_SCANCODE_F5};
    shortcut_keys[SC_LOAD_STATE] = {SDL_SCANCODE_F9};
    shortcut_keys[SC_STATE_SLOT_PREV] = {SDL_SCANCODE_F6};
    shortcut_keys[SC_STATE_SLOT_NEXT] = {SDL_SCANCODE_F7};
    shortcut_keys[SC_TOUCH] = {};
    shortcut_keys[SC_TOUCH_TAP] = {};
    shortcut_keys[SC_TURBO] = {SDL_SCANCODE_F};
    shortcut_keys[SC_TURBO_TOGGLE] = {SDL_SCANCODE_F3};
    shortcut_keys[SC_PAUSE] = {SDL_SCANCODE_P};
    shortcut_keys[SC_DEBUG_DUMP] = {SDL_SCANCODE_F8};
    shortcut_keys[SC_PHOTO_MODE] = {SDL_SCANCODE_F10};
    shortcut_keys[SC_GOAL_REPLAY] = {SDL_SCANCODE_G};
    shortcut_pad[SC_MENU] = {SDL_GAMEPAD_BUTTON_GUIDE};
    shortcut_pad[SC_FULLSCREEN] = {};
    shortcut_pad[SC_SCREENSHOT] = {};
    shortcut_pad[SC_SWAP_SCREENS] = {};
    shortcut_pad[SC_FAST_FORWARD] = {PAD_RIGHT_TRIGGER};
    shortcut_pad[SC_FAST_FORWARD_TOGGLE] = {};
    shortcut_pad[SC_REWIND] = {PAD_LEFT_TRIGGER};
    shortcut_pad[SC_SAVE_STATE] = {};
    shortcut_pad[SC_LOAD_STATE] = {};
    shortcut_pad[SC_STATE_SLOT_PREV] = {};
    shortcut_pad[SC_STATE_SLOT_NEXT] = {};
    shortcut_pad[SC_TOUCH] = {SDL_GAMEPAD_BUTTON_LEFT_STICK};
    shortcut_pad[SC_TOUCH_TAP] = {SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    shortcut_pad[SC_TURBO] = {};
    shortcut_pad[SC_TURBO_TOGGLE] = {};
    shortcut_pad[SC_PAUSE] = {};
    shortcut_pad[SC_DEBUG_DUMP] = {};
    shortcut_pad[SC_PHOTO_MODE] = {};
    shortcut_pad[SC_GOAL_REPLAY] = {};
}

bool Settings::follow_pad_letters(bool nintendo) {
    static constexpr int kButtons[4] = {C_A, C_B, C_X, C_Y};
    static constexpr int kPlaces[2][4] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH},
        {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_WEST}};
    if (!pad_by_label) return false;
    for (int i = 0; i < 4; i++) // only from the other gamepad's places: any other choice is the player's
        if (pad_list[kButtons[i]] != std::vector<int>{kPlaces[!nintendo][i]}) return false;
    for (int i = 0; i < 4; i++) pad_list[kButtons[i]] = {kPlaces[nintendo][i]};
    sync_primary_bindings();
    return true;
}

void Settings::reset_ie_controls() {
    IniFile defaults;
    defaults.parse(default_ie3_ini("Inazuma Eleven 3"));
    IeConfigValues v = load_ie_values(defaults, 16.0f / 9.0f, 60.0f);
    keys_by_position = true;
    pad_by_label = true;
    for (int i = 0; i < CONTROL_COUNT; i++) {
        key_list[i].clear();
        for (const std::string &name : v.keyboard[CONTROL_IE_KEYS[i]]) {
            int sc = scancode_from_ie_name(name, true);
            if (sc != SDL_SCANCODE_UNKNOWN) key_list[i].push_back(sc);
        }
        pad_list[i].clear();
        for (const std::string &name : v.gamepad[CONTROL_IE_KEYS[i]]) {
            int code = pad_code_from_ie_name(name);
            if (code != PAD_NONE) pad_list[i].push_back(code);
        }
    }
    for (int i = 0; i < SHORTCUT_COUNT; i++) {
        shortcut_keys[i].clear();
        for (const std::string &name : v.keyboard[SHORTCUT_IE_KEYS[i]]) {
            int sc = scancode_from_ie_name(name, true);
            if (sc != SDL_SCANCODE_UNKNOWN) shortcut_keys[i].push_back(sc);
        }
        shortcut_pad[i].clear();
        for (const std::string &name : v.gamepad[SHORTCUT_IE_KEYS[i]]) {
            int code = pad_code_from_ie_name(name);
            if (code != PAD_NONE) shortcut_pad[i].push_back(code);
        }
    }
    sync_primary_bindings();
}

void Settings::sync_effective_display(float display_aspect, float display_refresh_hz) {
    widescreen_shape = resolve_widescreen_mode(widescreen_mode, display_aspect);
    widescreen_margin = widescreen_margin_for_mode(widescreen_shape, display_aspect);
    widescreen = (widescreen_shape != "off");

    if (vsync_mode == "on") {
        vsync = true;
    } else if (vsync_mode == "off") {
        vsync = false;
    } else {
        vsync = auto_vsync_for_refresh(display_refresh_hz);
    }

    fps_cap = (fps_cap == 30 || fps_cap == 0) ? fps_cap : 60;

    if (second_window) {
        single_screen = false;
        smart_layout = false;
    } else if (layout_in_use() == "single") {
        single_screen = true;
        smart_layout = false;
    } else {
        single_screen = false;
        smart_layout = false;
    }

    if (filter_mode == "nearest") filter = FILTER_NEAREST;
    else if (filter_mode == "linear") filter = FILTER_SMOOTH;
    else if (filter_mode == "lcd") filter = FILTER_LCD;
    else filter = FILTER_SHARP;

    gpu_renderer = video_api != "opengl" && video_api != "d3d11" && !processor_3d;

    language = ie_language_to_ctr(game_language, ui_language);
}

std::string key_name(int scancode) {
    if (scancode == SDL_SCANCODE_UNKNOWN) return "-";
    const char *n = SDL_GetScancodeName(SDL_Scancode(scancode));
    return n && *n ? n : "?";
}

std::string key_display_name(int scancode) {
    if (scancode == SDL_SCANCODE_UNKNOWN) return "-";
    SDL_Keycode kc = SDL_GetKeyFromScancode(SDL_Scancode(scancode), SDL_KMOD_NONE, false);
    if (kc != SDLK_UNKNOWN) {
        const char *kn = SDL_GetKeyName(kc);
        if (kn && *kn) return kn;
    }
    return key_name(scancode);
}

std::string scancode_to_ie_name(int scancode) {
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_SCANCODE_COUNT) return "";
    const char *n = SDL_GetScancodeName(SDL_Scancode(scancode));
    return n ? n : "";
}

int scancode_from_ie_name(const std::string &name, bool by_position) {
    std::string trimmed = trim_ascii(name);
    if (trimmed.empty()) return SDL_SCANCODE_UNKNOWN;
    if (by_position) {
        SDL_Scancode sc = SDL_GetScancodeFromName(trimmed.c_str());
        if (sc != SDL_SCANCODE_UNKNOWN) return int(sc);
    }
    SDL_Keycode kc = SDL_GetKeyFromName(trimmed.c_str());
    if (kc != SDLK_UNKNOWN) {
        SDL_Scancode sc = SDL_GetScancodeFromKey(kc, nullptr);
        if (sc != SDL_SCANCODE_UNKNOWN) return int(sc);
    }
    SDL_Scancode sc = SDL_GetScancodeFromName(trimmed.c_str());
    return int(sc);
}

std::string pad_name(int code) {
    if (code == PAD_NONE) return "-";
    if (code == PAD_LEFT_TRIGGER) return "Left Trigger";
    if (code == PAD_RIGHT_TRIGGER) return "Right Trigger";
    if (code == PAD_LEFTX_NEG) return "Left Stick Left";
    if (code == PAD_LEFTX_POS) return "Left Stick Right";
    if (code == PAD_LEFTY_NEG) return "Left Stick Up";
    if (code == PAD_LEFTY_POS) return "Left Stick Down";
    if (code == PAD_RIGHTX_NEG) return "Right Stick Left";
    if (code == PAD_RIGHTX_POS) return "Right Stick Right";
    if (code == PAD_RIGHTY_NEG) return "Right Stick Up";
    if (code == PAD_RIGHTY_POS) return "Right Stick Down";
    static const std::map<int, const char *> names = {
        {SDL_GAMEPAD_BUTTON_SOUTH, "South (B/Cross)"}, {SDL_GAMEPAD_BUTTON_EAST, "East (A/Circle)"},
        {SDL_GAMEPAD_BUTTON_WEST, "West (Y/Square)"},  {SDL_GAMEPAD_BUTTON_NORTH, "North (X/Triangle)"},
        {SDL_GAMEPAD_BUTTON_BACK, "Back/Select"},      {SDL_GAMEPAD_BUTTON_START, "Start"},
        {SDL_GAMEPAD_BUTTON_GUIDE, "Guide/Home"},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, "Left Stick"}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, "Right Stick"},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "Left Bumper"}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "Right Bumper"},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, "D-Pad Up"},      {SDL_GAMEPAD_BUTTON_DPAD_DOWN, "D-Pad Down"},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, "D-Pad Left"},  {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "D-Pad Right"},
    };
    auto it = names.find(code);
    if (it != names.end()) return it->second;
    const char *n = SDL_GetGamepadStringForButton(SDL_GamepadButton(code));
    return n ? n : "?";
}

std::string pad_code_to_ie_name(int code) {
    if (code == PAD_NONE) return "";
    if (code == PAD_LEFT_TRIGGER) return "lefttrigger";
    if (code == PAD_RIGHT_TRIGGER) return "righttrigger";
    if (code == PAD_LEFTX_NEG) return "leftx-";
    if (code == PAD_LEFTX_POS) return "leftx+";
    if (code == PAD_LEFTY_NEG) return "lefty-";
    if (code == PAD_LEFTY_POS) return "lefty+";
    if (code == PAD_RIGHTX_NEG) return "rightx-";
    if (code == PAD_RIGHTX_POS) return "rightx+";
    if (code == PAD_RIGHTY_NEG) return "righty-";
    if (code == PAD_RIGHTY_POS) return "righty+";
    switch (code) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return "south";
    case SDL_GAMEPAD_BUTTON_EAST: return "east";
    case SDL_GAMEPAD_BUTTON_WEST: return "west";
    case SDL_GAMEPAD_BUTTON_NORTH: return "north";
    case SDL_GAMEPAD_BUTTON_BACK: return "back";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "guide";
    case SDL_GAMEPAD_BUTTON_START: return "start";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "leftstick";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "rightstick";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "leftshoulder";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "rightshoulder";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "dpup";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "dpdown";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "dpleft";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "dpright";
    default: {
        const char *n = SDL_GetGamepadStringForButton(SDL_GamepadButton(code));
        return n ? n : "";
    }
    }
}

int pad_code_from_ie_name(const std::string &name) {
    std::string s = to_lower_ascii(trim_ascii(name));
    if (s.empty()) return PAD_NONE;
    if (s == "lefttrigger" || s == "lefttrigger+") return PAD_LEFT_TRIGGER;
    if (s == "righttrigger" || s == "righttrigger+") return PAD_RIGHT_TRIGGER;
    if (s == "leftx-") return PAD_LEFTX_NEG;
    if (s == "leftx+") return PAD_LEFTX_POS;
    if (s == "lefty-") return PAD_LEFTY_NEG;
    if (s == "lefty+") return PAD_LEFTY_POS;
    if (s == "rightx-") return PAD_RIGHTX_NEG;
    if (s == "rightx+") return PAD_RIGHTX_POS;
    if (s == "righty-") return PAD_RIGHTY_NEG;
    if (s == "righty+") return PAD_RIGHTY_POS;
    if (s == "south" || s == "a") return SDL_GAMEPAD_BUTTON_SOUTH;
    if (s == "east" || s == "b") return SDL_GAMEPAD_BUTTON_EAST;
    if (s == "west" || s == "x") return SDL_GAMEPAD_BUTTON_WEST;
    if (s == "north" || s == "y") return SDL_GAMEPAD_BUTTON_NORTH;
    if (s == "back") return SDL_GAMEPAD_BUTTON_BACK;
    if (s == "guide") return SDL_GAMEPAD_BUTTON_GUIDE;
    if (s == "start") return SDL_GAMEPAD_BUTTON_START;
    if (s == "leftstick") return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    if (s == "rightstick") return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    if (s == "leftshoulder") return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    if (s == "rightshoulder") return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    if (s == "dpup") return SDL_GAMEPAD_BUTTON_DPAD_UP;
    if (s == "dpdown") return SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    if (s == "dpleft") return SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    if (s == "dpright") return SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(s.c_str());
    return b == SDL_GAMEPAD_BUTTON_INVALID ? PAD_NONE : int(b);
}

namespace {

std::filesystem::path file() { return platform::data_dir() / "settings.ini"; }

std::string pad_id(int code) { return pad_code_to_ie_name(code); }

int pad_from_id(const std::string &s) { return pad_code_from_ie_name(s); }

void append_unique(std::vector<int> &dst, int val) {
    if (std::find(dst.begin(), dst.end(), val) == dst.end()) dst.push_back(val);
}

} // namespace

void Settings::load() {
    std::ifstream f(file());
    if (!f) { // the very first start
        ui_language = first_language;
        language = ie_language_to_ctr(game_language, ui_language);
    }
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        bool b = v == "1";
        if (k == "game_path") game_path = v;
        else if (k == "dump_folder") dump_folder = v;
        else if (k.rfind("dump.", 0) == 0) dumps[std::strtoull(k.c_str() + 5, nullptr, 16)] = v;
        else if (k.rfind("update.", 0) == 0) updates[std::strtoull(k.c_str() + 7, nullptr, 16)] = v;
        else if (k.rfind("layout.", 0) == 0) layouts[k.substr(7)] = v;
        else if (k == "show_launcher") show_launcher = b;
        else if (k == "launcher_fullscreen") launcher_fullscreen = b;
        else if (k == "menu_music") menu_music = b;
        else if (k == "single_screen") single_screen = b;
        else if (k == "second_window") second_window = b;
        else if (k == "screen_layout") {
            if (v == "hybrid" || v == "stacked" || v == "side-by-side" || v == "single") screen_layout = v;
            else if (v == "second_window" || v == "second-window" || v == "separate") {
                second_window = true;
                screen_layout = "hybrid";
            }
        }
        else if (k == "phone_screens") phone_screens = v == "stacked" || v == "side-by-side" ? v : "auto";
        else if (k == "touch_controls") touch_controls = v == "on" || v == "off" ? v : "auto";
        else if (k == "touch_opacity") touch_opacity = std::clamp(std::atoi(v.c_str()), 10, 100);
        else if (k == "touch_size") touch_size = std::clamp(std::atoi(v.c_str()), 50, 200);
        else if (k == "touch_haptic") touch_haptic = b;
        else if (k == "touch_left_handed") touch_left_handed = b;
        else if (k == "touch_autohide") touch_autohide = std::clamp(std::atoi(v.c_str()), 0, 60);
        else if (k == "swap_screens") swap_screens = b;
        else if (k == "picture_in_picture") picture_in_picture = b;
        else if (k == "smart_layout") smart_layout = b;
        else if (k == "widescreen") {
            widescreen = b;
            widescreen_margin = b ? 54 : 0;
        }
        else if (k == "fullscreen") fullscreen = b;
        else if (k == "vsync") vsync = b;
        else if (k == "show_fps") show_fps = b;
        else if (k == "filter") filter = std::atoi(v.c_str());
        else if (k == "smooth_textures") smooth_textures = b;
        else if (k == "interface") screens = v == "native" || v == "new" ? "native" : "original";
        else if (k == "theme") theme = normalize_theme(v);
        else if (k == "game_menus") modern_menus = v == "modern";
        else if (k == "text_font") text_font = v == "ds" || v == "sharp" ? v : "game_hd";
        else if (k == "hd_textures") hd_textures = b;
        else if (k == "resolution_auto") resolution_auto = b;
        else if (k == "resolution") resolution = std::clamp(std::atoi(v.c_str()), 1, 8);
        else if (k == "hud_size") hud_size = std::atoi(v.c_str());
        else if (k == "camera_zoom") camera_zoom = std::clamp(std::atoi(v.c_str()), 60, 120);
        else if (k == "sky_time") sky_time = pica::daylight::name(pica::daylight::mode_from_name(v));
        else if (k == "sky_weather") sky_weather = pica::weather::name(pica::weather::mode_from_name(v));
        else if (k == "sky_seasons") sky_seasons = b;
        else if (k == "gpu_renderer") gpu_renderer = b;
        else if (k == "frame_interpolation") frame_interpolation = b;
        else if (k == "ai_upscale") ai_upscale = b;
        else if (k == "ai_upscale_factor") ai_upscale_factor = std::atoi(v.c_str()) >= 4 ? 4 : 2;
        else if (k == "prefer_integrated_gpu") prefer_integrated_gpu = b;
        else if (k == "volume") volume = std::atoi(v.c_str());
        else if (k == "audio_device") audio_device = v;
        else if (k == "music_volume") music_volume = std::clamp(std::atoi(v.c_str()), 0, 100);
        else if (k == "effects_volume") effects_volume = std::clamp(std::atoi(v.c_str()), 0, 100);
        else if (k == "game_levels_read") game_levels_read = b;
        else if (k == "mute_in_background") mute_in_background = b;
        else if (k == "mono") mono = b;
        else if (k == "player_name") player_name = v;
        else if (k == "language") language = std::clamp(std::atoi(v.c_str()), 1, 5);
        else if (k == "ui_language") ui_language = v; // one the menu lacks shows English
        else if (k == "button_play") button_play = b;
        else if (k == "button_style") button_style = v == "second" ? "second" : "first";
        else if (k == "text_speed") text_speed = normalize_text_speed(v);
        else if (k == "ground_marks") ground_marks = b;
        else if (k == "lighting") soft_shadows = v == "soft" || v == "full", sunlight = v == "full";
        else if (k == "match_difficulty") match_difficulty = normalize_match_difficulty(v);
        else if (k == "fast_forward_speed") fast_forward_speed = clamp_fast_forward_speed(std::atoi(v.c_str()));
        else if (k == "rewind") rewind = b;
        else if (k == "rewind_seconds")
            rewind_seconds = std::clamp(std::atoi(v.c_str()), kRewindSecondsMin, kRewindSecondsMax);
        else if (k == "color_filter") color_filter = normalize_color_filter(v);
        else if (k == "color_strength") color_strength = std::clamp(std::atoi(v.c_str()), 0, 100);
        else if (k == "ui_scale") ui_scale = std::clamp(std::atoi(v.c_str()), 75, 200);
        else if (k == "high_contrast") high_contrast = b;
        else if (k == "match_markers") match_markers = b;
        else if (k == "reduce_flashes") reduce_flashes = b;
        else if (k == "hold_toggles") hold_toggles = b;
        else if (k == "match_stats") match_stats = b;
        else if (k == "speedrun_timer") speedrun_timer = b;
        else if (k == "speedrun_corner") speedrun_corner = normalize_speedrun_corner(v);
        else if (k == "photo_size") photo_size = std::clamp(std::atoi(v.c_str()), 1, 4);
        else if (k == "replay_offer") replay_offer = b;
        else if (k == "replay_seconds") replay_seconds = normalize_replay_seconds(std::atoi(v.c_str()));
        else if (k == "replay_speed") replay_speed = normalize_replay_speed(std::atoi(v.c_str()));
        else if (k == "audio_latency") audio_latency = std::clamp(std::atoi(v.c_str()), 0, 2);
        else
            for (int i = 0; i < CONTROL_COUNT; i++) {
                if (k == std::string("key_") + CONTROLS[i].id) {
                    key_list[i].clear();
                    for (const std::string &item : parse_binding_list(v)) {
                        int sc = int(SDL_GetScancodeFromName(item.c_str()));
                        if (sc != SDL_SCANCODE_UNKNOWN) append_unique(key_list[i], sc);
                    }
                    keys[i] = key_list[i].empty() ? SDL_SCANCODE_UNKNOWN : key_list[i][0];
                }
                if (k == std::string("pad_") + CONTROLS[i].id) {
                    pad_list[i].clear();
                    for (const std::string &item : parse_binding_list(v)) {
                        int code = pad_from_id(item);
                        if (code != PAD_NONE) append_unique(pad_list[i], code);
                    }
                    pad[i] = pad_list[i].empty() ? PAD_NONE : pad_list[i][0];
                }
            }
    }
    if (!trials_shown()) {
        button_play = ground_marks = soft_shadows = sunlight = match_stats = speedrun_timer = touch_haptic = touch_left_handed = false;
        rumble = "off";
    }
}

void Settings::load_ie_config(const std::filesystem::path &path, const std::string &game_title,
                              float display_aspect, float display_refresh_hz) {
    ie_ini_path = path;
    ie_ini_active = true;
    using safe_file::State;
    ie_ini_state = ie_ini.load_kept(path);
    bool loaded = ie_ini_state != State::Missing;
    std::error_code ec;
    ie_ini_unread = !loaded && (std::filesystem::exists(path, ec) || ec);
    for (int n = 0; ie_ini_unread && n < 10; n++) { // held for an instant by another program (an antivirus)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        ie_ini_state = ie_ini.load_kept(path);
        loaded = ie_ini_state != State::Missing;
        ie_ini_unread = !loaded;
    }
    if (ie_ini_unread) {
        ie_ini.parse(default_ie3_ini(game_title, first_language));
        LOG("config: can't read %s: default settings this time, the file stays as it is", path.string().c_str());
    } else if (!loaded || ie_ini_state == State::Lost) {
        if (loaded) LOG("config: %s is damaged and has no good copy; kept beside it as .damaged", path.string().c_str());
        ie_ini.parse(default_ie3_ini(game_title, first_language));
        ie_ini.save(path);
        LOG("config: wrote default settings to %s", path.string().c_str());
    } else {
        LOG("config: loaded settings from %s%s", path.string().c_str(),
            ie_ini_state == State::Repaired ? ".bak: the file was damaged" : "");
    }

    IeConfigValues v = load_ie_values(ie_ini, display_aspect, display_refresh_hz);
    fullscreen = v.fullscreen;
    vsync_mode = v.vsync_mode;
    vsync = v.effective_vsync;
    fps_cap = v.fps_cap;
    show_fps = v.show_fps;
    widescreen_mode = v.widescreen_mode;
    widescreen_shape = v.effective_widescreen_shape;
    widescreen_margin = v.effective_widescreen_margin;
    widescreen = v.effective_widescreen;
    phone_screens = v.phone_screens;
    touch_controls = v.touch_controls;
    touch_opacity = v.touch_opacity;
    touch_size = v.touch_size;
    touch_autohide = v.touch_autohide;
    touch_haptic = v.touch_haptic;
    touch_left_handed = v.touch_left_handed;
    screen_layout = v.layout;
    second_window = v.second_window;
    swap_screens = v.swap_screens;
    picture_in_picture = v.pip;
    wide_side = v.wide_side;
    pip_spot = v.pip_spot;
    pip_x = v.pip_x;
    pip_y = v.pip_y;
    pip_size = v.pip_size;
    smart_layout = v.smart_layout;
    resolution_auto = v.resolution_3d_auto;
    resolution = v.resolution_3d;
    filter_mode = v.filter;
    smooth_textures = v.smooth_textures;
    screens = v.screens;
    text_font = v.text_font;
    const char *const asked = std::getenv("NTR_THEME"); // tests: in place of the file's, then the menu changes it as usual
    const bool original = asked && to_lower_ascii(asked) == "original";
    theme = asked && *asked && !original ? normalize_theme(asked) : v.theme;
    modern_menus = asked && *asked ? !original : v.modern_menus;
    use_themed_menus(modern_menus);
    hd_textures = v.hd_textures;
    frame_interpolation = v.interpolate_3d;
    video_api = v.api;
    processor_3d = v.processor_3d;
    gpu_renderer = v.gpu_renderer;
    hud_size = 100;
    camera_zoom = v.camera_zoom;
    sky_time = v.sky_time;
    sky_weather = v.sky_weather;
    sky_seasons = v.sky_seasons;
    post_aa = v.post_aa;
    integer_scale = v.integer_scale;
    window_scale = v.window_scale;
    cursor_stick = v.cursor_stick;
    cursor_speed = v.cursor_speed;
    cursor_acceleration = v.cursor_acceleration;
    rumble = v.rumble;

    volume = v.volume;
    music_volume = v.music_volume;
    effects_volume = v.effects_volume;
    game_levels_read = v.game_levels_read;
    mute = v.mute;
    mute_in_background = v.mute_unfocused;
    mono = v.mono;
    audio_latency = v.audio_latency;

    ui_language = v.ui_language;
    game_language = v.game_language;
    language = v.ctr_language;
    text_speed = v.text_speed;
    button_play = v.button_play;
    button_style = v.button_style;
    match_difficulty = v.match_difficulty;
    ground_marks = v.ground_marks;
    soft_shadows = v.soft_shadows, sunlight = v.sunlight;
    fast_forward_speed = v.fast_forward_speed;
    rewind = v.rewind;
    rewind_seconds = v.rewind_seconds;
    button_icons = v.button_icons;
    achievement_popups = v.achievement_popups;
    match_stats = v.match_stats;
    speedrun_timer = v.speedrun_timer;
    speedrun_corner = v.speedrun_corner;
    keys_by_position = v.keys_by_position;
    pad_by_label = v.pad_by_label;
    color_filter = v.color_filter;
    color_strength = v.color_strength;
    ui_scale = v.ui_scale;
    high_contrast = v.high_contrast;
    match_markers = v.match_markers;
    reduce_flashes = v.reduce_flashes;
    hold_toggles = v.hold_toggles;
    photo_size = v.photo_size;
    replay_offer = v.replay_offer;
    replay_seconds = v.replay_seconds;
    replay_speed = v.replay_speed;

    sync_effective_display(display_aspect, display_refresh_hz);

    for (int i = 0; i < CONTROL_COUNT; i++) {
        key_list[i].clear();
        for (const std::string &name : v.keyboard[CONTROL_IE_KEYS[i]]) {
            int sc = scancode_from_ie_name(name, keys_by_position);
            if (sc != SDL_SCANCODE_UNKNOWN) append_unique(key_list[i], sc);
        }
        pad_list[i].clear();
        for (const std::string &name : v.gamepad[CONTROL_IE_KEYS[i]]) {
            int code = pad_code_from_ie_name(name);
            if (code != PAD_NONE) append_unique(pad_list[i], code);
        }
    }
    for (int i = 0; i < SHORTCUT_COUNT; i++) {
        shortcut_keys[i].clear();
        for (const std::string &name : v.keyboard[SHORTCUT_IE_KEYS[i]]) {
            int sc = scancode_from_ie_name(name, keys_by_position);
            if (sc != SDL_SCANCODE_UNKNOWN) append_unique(shortcut_keys[i], sc);
        }
        shortcut_pad[i].clear();
        for (const std::string &name : v.gamepad[SHORTCUT_IE_KEYS[i]]) {
            int code = pad_code_from_ie_name(name);
            if (code != PAD_NONE) append_unique(shortcut_pad[i], code);
        }
    }
    sync_primary_bindings();
}

void Settings::save() const {
    if (ie_ini_active && !ie_ini_path.empty()) {
        IeConfigValues v;
        v.fullscreen = fullscreen;
        v.vsync_mode = vsync_mode;
        v.effective_vsync = vsync;
        v.fps_cap = (fps_cap == 30 || fps_cap == 0) ? fps_cap : 60;
        v.show_fps = show_fps;
        v.widescreen_mode = widescreen_mode;
        v.effective_widescreen_shape = widescreen_shape;
        v.effective_widescreen = widescreen;
        v.effective_widescreen_margin = widescreen_margin;
        v.phone_screens = phone_screens;
        v.touch_controls = touch_controls;
        v.touch_opacity = touch_opacity;
        v.touch_size = touch_size;
        v.touch_autohide = touch_autohide;
        v.touch_haptic = touch_haptic;
        v.touch_left_handed = touch_left_handed;
        v.layout = screen_layout;
        v.second_window = second_window;
        v.swap_screens = swap_screens;
        v.pip = picture_in_picture;
        v.wide_side = wide_side;
        v.pip_spot = pip_spot;
        v.pip_x = pip_x;
        v.pip_y = pip_y;
        v.pip_size = pip_size;
        v.smart_layout = smart_layout;
        v.resolution_3d_auto = resolution_auto;
        v.resolution_3d = resolution;
        v.filter = filter_mode;
        v.smooth_textures = smooth_textures;
        v.screens = screens;
        v.text_font = text_font;
        v.theme = theme;
        v.modern_menus = modern_menus;
        v.hd_textures = hd_textures;
        v.interpolate_3d = frame_interpolation;
        v.api = video_api;
        v.processor_3d = processor_3d;
        v.gpu_renderer = gpu_renderer;
        v.camera_zoom = camera_zoom;
        v.sky_time = sky_time;
        v.sky_weather = sky_weather;
        v.sky_seasons = sky_seasons;
        v.post_aa = post_aa;
        v.integer_scale = integer_scale;
        v.window_scale = window_scale;
        v.cursor_stick = cursor_stick;
        v.cursor_speed = cursor_speed;
        v.cursor_acceleration = cursor_acceleration;
        v.rumble = rumble;

        v.volume = volume;
        v.music_volume = music_volume;
        v.effects_volume = effects_volume;
        v.game_levels_read = game_levels_read;
        v.mute = mute;
        v.mute_unfocused = mute_in_background;
        v.mono = mono;
        v.audio_latency = audio_latency;

        v.game_language = game_language;
        v.ctr_language = language;
        v.text_speed = normalize_text_speed(text_speed);
        v.button_play = button_play;
        v.button_style = button_style;
        v.match_difficulty = normalize_match_difficulty(match_difficulty);
        v.ground_marks = ground_marks;
        v.soft_shadows = soft_shadows, v.sunlight = sunlight;
        v.fast_forward_speed = clamp_fast_forward_speed(fast_forward_speed);
        v.rewind = rewind;
        v.rewind_seconds = rewind_seconds;
        v.ui_language = ui_language;
        v.button_icons = button_icons;
        v.achievement_popups = achievement_popups;
        v.match_stats = match_stats;
        v.speedrun_timer = speedrun_timer;
        v.speedrun_corner = normalize_speedrun_corner(speedrun_corner);
        v.keys_by_position = keys_by_position;
        v.pad_by_label = pad_by_label;
        v.color_filter = color_filter;
        v.color_strength = color_strength;
        v.ui_scale = ui_scale;
        v.high_contrast = high_contrast;
        v.match_markers = match_markers;
        v.reduce_flashes = reduce_flashes;
        v.hold_toggles = hold_toggles;
        v.photo_size = std::clamp(photo_size, 1, 4);
        v.replay_offer = replay_offer;
        v.replay_seconds = normalize_replay_seconds(replay_seconds);
        v.replay_speed = normalize_replay_speed(replay_speed);

        for (int i = 0; i < CONTROL_COUNT; i++) {
            std::vector<std::string> kb;
            for (int sc : key_list[i]) {
                std::string n = scancode_to_ie_name(sc);
                if (!n.empty()) kb.push_back(std::move(n));
            }
            v.keyboard[CONTROL_IE_KEYS[i]] = std::move(kb);

            std::vector<std::string> gp;
            for (int code : pad_list[i]) {
                std::string n = pad_code_to_ie_name(code);
                if (!n.empty()) gp.push_back(std::move(n));
            }
            v.gamepad[CONTROL_IE_KEYS[i]] = std::move(gp);
        }
        for (int i = 0; i < SHORTCUT_COUNT; i++) {
            std::vector<std::string> kb;
            for (int sc : shortcut_keys[i]) {
                std::string n = scancode_to_ie_name(sc);
                if (!n.empty()) kb.push_back(std::move(n));
            }
            v.keyboard[SHORTCUT_IE_KEYS[i]] = std::move(kb);

            std::vector<std::string> gp;
            for (int code : shortcut_pad[i]) {
                std::string n = pad_code_to_ie_name(code);
                if (!n.empty()) gp.push_back(std::move(n));
            }
            v.gamepad[SHORTCUT_IE_KEYS[i]] = std::move(gp);
        }

        if (ie_ini_unread) {
            write_failed = true;
            return;
        }
        store_ie_values(ie_ini, v);
        write_failed = !ie_ini.save(ie_ini_path);
        propagate_ie3_controls(ie_ini_path, v);
        return;
    }

    const std::filesystem::path target = file();
    std::error_code ec;
    if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path(), ec);
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) {
            write_failed = true;
            return;
        }
        f << "game_path=" << game_path << "\n"
          << "dump_folder=" << dump_folder << "\n";
        for (auto &[id, path] : dumps) {
            char key[32];
            std::snprintf(key, sizeof key, "dump.%016llx=", (unsigned long long)id);
            f << key << path << "\n";
        }
        for (auto &[id, path] : updates) {
            char key[32];
            std::snprintf(key, sizeof key, "update.%016llx=", (unsigned long long)id);
            f << key << path << "\n";
        }
        f << "show_launcher=" << show_launcher << "\n"
          << "launcher_fullscreen=" << launcher_fullscreen << "\n"
          << "menu_music=" << menu_music << "\n"
          << "single_screen=" << single_screen << "\n"
          << "second_window=" << second_window << "\n"
          << "phone_screens=" << phone_screens << "\n"
          << "touch_controls=" << touch_controls << "\n"
          << "touch_opacity=" << touch_opacity << "\n"
          << "touch_size=" << touch_size << "\n"
          << "touch_autohide=" << touch_autohide << "\n"
          << "touch_haptic=" << touch_haptic << "\n"
          << "touch_left_handed=" << touch_left_handed << "\n"
          << "screen_layout=" << screen_layout << "\n"
          << "swap_screens=" << swap_screens << "\n"
          << "picture_in_picture=" << picture_in_picture << "\n"
          << "smart_layout=" << smart_layout << "\n"
          << "widescreen=" << widescreen << "\n"
          << "fullscreen=" << fullscreen << "\n"
          << "vsync=" << vsync << "\n"
          << "show_fps=" << show_fps << "\n"
          << "filter=" << filter << "\n"
          << "smooth_textures=" << smooth_textures << "\n"
          << "interface=" << screens << "\n"
          << "text_font=" << text_font << "\n"
          << "theme=" << theme << "\n"
          << "game_menus=" << (modern_menus ? "modern" : "original") << "\n"
          << "hd_textures=" << hd_textures << "\n"
          << "resolution_auto=" << resolution_auto << "\n"
          << "resolution=" << resolution << "\n"
          << "hud_size=" << hud_size << "\n"
          << "camera_zoom=" << std::clamp(camera_zoom, 60, 120) << "\n"
          << "sky_time=" << pica::daylight::name(pica::daylight::mode_from_name(sky_time)) << "\n"
          << "sky_weather=" << pica::weather::name(pica::weather::mode_from_name(sky_weather)) << "\n"
          << "sky_seasons=" << sky_seasons << "\n"
          << "gpu_renderer=" << gpu_renderer << "\n"
          << "frame_interpolation=" << frame_interpolation << "\n"
          << "ai_upscale=" << ai_upscale << "\n"
          << "ai_upscale_factor=" << ai_upscale_factor << "\n"
          << "prefer_integrated_gpu=" << prefer_integrated_gpu << "\n"
          << "volume=" << volume << "\n"
          << "audio_device=" << audio_device << "\n"
          << "music_volume=" << music_volume << "\n"
          << "effects_volume=" << effects_volume << "\n"
          << "game_levels_read=" << game_levels_read << "\n"
          << "mute_in_background=" << mute_in_background << "\n"
          << "mono=" << mono << "\n"
          << "audio_latency=" << audio_latency << "\n"
          << "language=" << language << "\n"
          << "ui_language=" << ui_language << "\n"
          << "button_play=" << button_play << "\n"
          << "button_style=" << button_style << "\n"
          << "text_speed=" << normalize_text_speed(text_speed) << "\n"
          << "match_difficulty=" << normalize_match_difficulty(match_difficulty) << "\n"
          << "ground_marks=" << ground_marks << "\n"
          << "lighting=" << (sunlight ? "full" : soft_shadows ? "soft" : "game") << "\n"
          << "fast_forward_speed=" << clamp_fast_forward_speed(fast_forward_speed) << "\n"
          << "rewind=" << rewind << "\n"
          << "rewind_seconds=" << rewind_seconds << "\n"
          << "color_filter=" << normalize_color_filter(color_filter) << "\n"
          << "color_strength=" << std::clamp(color_strength, 0, 100) << "\n"
          << "ui_scale=" << std::clamp(ui_scale, 75, 200) << "\n"
          << "high_contrast=" << high_contrast << "\n"
          << "match_markers=" << match_markers << "\n"
          << "reduce_flashes=" << reduce_flashes << "\n"
          << "hold_toggles=" << hold_toggles << "\n"
          << "match_stats=" << match_stats << "\n"
          << "speedrun_timer=" << speedrun_timer << "\n"
          << "speedrun_corner=" << normalize_speedrun_corner(speedrun_corner) << "\n"
          << "photo_size=" << std::clamp(photo_size, 1, 4) << "\n"
          << "replay_offer=" << replay_offer << "\n"
          << "replay_seconds=" << normalize_replay_seconds(replay_seconds) << "\n"
          << "replay_speed=" << normalize_replay_speed(replay_speed) << "\n"
          << "player_name=" << player_name << "\n";
        for (auto &[key, layout] : layouts) f << "layout." << key << "=" << layout << "\n";
        for (int i = 0; i < CONTROL_COUNT; i++) {
            std::vector<std::string> kb;
            for (int sc : key_list[i]) {
                std::string n = scancode_to_ie_name(sc);
                if (!n.empty()) kb.push_back(std::move(n));
            }
            std::vector<std::string> gp;
            for (int code : pad_list[i]) {
                std::string n = pad_id(code);
                if (!n.empty()) gp.push_back(std::move(n));
            }
            f << "key_" << CONTROLS[i].id << "=" << join_binding_list(kb) << "\n";
            f << "pad_" << CONTROLS[i].id << "=" << join_binding_list(gp) << "\n";
        }
        f.flush();
        if (!f.good()) {
            f.close();
            std::filesystem::remove(tmp, ec);
            write_failed = true;
            return;
        }
    }
#ifdef _WIN32
    write_failed = !MoveFileExW(tmp.wstring().c_str(), target.wstring().c_str(), MOVEFILE_REPLACE_EXISTING);
    if (write_failed) std::filesystem::remove(tmp, ec);
#else
    std::filesystem::rename(tmp, target, ec);
    write_failed = bool(ec);
    if (ec) std::filesystem::remove(tmp, ec);
#endif
}

Settings &settings() {
    static Settings s;
    return s;
}

} // namespace frontend
