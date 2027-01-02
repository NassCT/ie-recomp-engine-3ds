#pragma once
// IE Recomp INI configuration (ie3ogre.ini, ie3ogre-esit.ini, ie3bomb.ini, ie3bomb-esit.ini,
// ie3spark.ini, ie3spark-esit.ini): comment- and unknown-key-preserving INI parser/writer plus
// pure setting mapping helpers.
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "safe_file.h"

namespace frontend {

struct IniFile {
    struct Line {
        enum Kind { Raw, Section, Entry } kind = Raw;
        std::string raw;     // original line (Raw / Section)
        std::string section; // lowercase section name (Section / Entry)
        std::string key;     // original-case key name (Entry)
        std::string key_lc;  // lowercase key name (Entry)
        std::string value;   // trimmed value (Entry)
    };

    std::vector<Line> lines;
    std::map<std::string, size_t> index; // "section.key" (lowercase) -> index into lines

    void parse(const std::string &text);
    bool load(const std::filesystem::path &path);
    // The same for a file the program writes: a good copy is kept beside it. Damaged, with no good copy: no line at all.
    safe_file::State load_kept(const std::filesystem::path &path, bool keep = true); // keep: a good one is copied
    std::string serialize() const;
    bool save(const std::filesystem::path &path) const;

    bool has(const std::string &section, const std::string &key) const;
    std::string get(const std::string &section, const std::string &key, const std::string &fallback = "") const;
    bool get_bool(const std::string &section, const std::string &key, bool fallback) const;
    int get_int(const std::string &section, const std::string &key, int min_v, int max_v, int fallback) const;
    void set(const std::string &section, const std::string &key, const std::string &value);
    void erase(const std::string &section, const std::string &key); // the key's line; the rest stays
};

// Pure helpers (also exercised by standalone unit tests).
std::string to_lower_ascii(std::string s);
std::string trim_ascii(const std::string &s);
std::vector<std::string> parse_binding_list(const std::string &value);
std::string join_binding_list(const std::vector<std::string> &items);

// Display auto-detection rules matching the DS engine.
std::string auto_widescreen_for_aspect(float aspect_ratio);
std::string resolve_widescreen_mode(const std::string &mode, float aspect_ratio);
int widescreen_margin_for_mode(const std::string &mode, float aspect_ratio);
bool auto_vsync_for_refresh(float refresh_hz);

inline constexpr int kFastForwardMin = 2;
inline constexpr int kFastForwardMax = 10;
inline constexpr int kFastForwardDefault = 3;
int clamp_fast_forward_speed(int speed);

// Rewind length in seconds (the DS engine's: 10, 30, 60 or 120; 5 to 120 read from the file)
inline constexpr int kRewindSecondsMin = 5;
inline constexpr int kRewindSecondsMax = 120;
inline constexpr int kRewindSecondsDefault = 30;

// Maps [game] language ("auto", "en", "fr", "de", "it", "es") + [ui] language to 3DS CFG language
// code (1=English, 2=French, 3=German, 4=Italian, 5=Spanish).
// "protanopia", "deuteranopia", "tritanopia" (any case), else "off"
std::string normalize_color_filter(const std::string &value);
// the goal replay's settings, to the values the Photo page offers (6, 10, 15 s; 100, 50, 25 %)
int normalize_replay_seconds(int seconds);
// [game] text_speed: "fast" or "instant" (any case), else "game"
// NTR_TRIALS=1: what is hidden for now (the buttons in the matches, the statistics, the timer) is shown and follows the file.
bool trials_shown();
// The looks of [video] theme other than Inazuma: offered since 2027-01-02, as in the DS games' engine and the launcher.
bool themes_offered();
// The game's own menus and dialogues in the theme too, or the console's (at the start): [video] game_menus. NTR_THEME=<name>
// starts with them, for a test.
bool themed_menus();
void use_themed_menus(bool on);
// [video] theme, the same names as in the launcher and the DS games: "arcade", "victory_dark", "victory_light" (any case, and
// their older names), else "inazuma"
std::string normalize_theme(const std::string &value);
std::string normalize_text_speed(const std::string &value);
// [game] match_difficulty: "hard", "expert" or "legend" (a trial, not in the menu), any case, else "normal"
std::string normalize_match_difficulty(const std::string &value);
// [ui] speedrun_corner: "top_right", "bottom_left", "bottom_right" (any case), else "top_left"
std::string normalize_speedrun_corner(const std::string &value);
int normalize_replay_speed(int percent);

int ie_language_to_ctr(const std::string &game_lang, const std::string &ui_lang);
// The menu's language at the very first start, from the PC's ("fr", "pt_BR"): one of the project's six, else English.
std::string ie_first_language(const std::string &pc_language);
// Tells ie_language_to_ctr which languages the running cartridge holds.
void ie_set_cartridge(uint64_t program_id);

// Resolves which IE Recomp INI file to use for a program ID; empty path if Clockwork's own
// settings.ini should be used instead.
std::filesystem::path resolve_ie3_config_path(uint64_t program_id, const std::filesystem::path &explicit_config,
                                              const std::filesystem::path &data_dir, bool ie_recomp_mode);

// Default IE Recomp INI text for an IE3 edition (defaults match the launcher & DS engine).
std::string default_ie3_ini(const std::string &game_title, const std::string &language = "en");

// Pure representation of IE Recomp settings mapped to/from an IniFile.
struct IeConfigValues {
    // [video]
    bool fullscreen = true;
    std::string vsync_mode = "auto";           // auto, on, off
    bool effective_vsync = true;
    int fps_cap = 60;                          // 60 (default), 30 or 0 ("unlimited")
    bool show_fps = true;                      // the pictures per second in the top left corner
    std::string widescreen_mode = "auto";      // auto, 16:10, 16:9, 21:9, off
    std::string effective_widescreen_shape = "16:9"; // off, 16:10, 16:9, 21:9
    bool effective_widescreen = true;
    int effective_widescreen_margin = 54;      // 0 = off, 32 = 16:10, 54 = 16:9, 120 = 21:9 (bottom 320x240)
    std::string layout = "hybrid";             // hybrid, stacked, side-by-side, single
    std::string phone_screens = "auto";
    std::string touch_controls = "auto";
    int touch_opacity = 60, touch_size = 100, touch_autohide = 5;
    bool touch_haptic = false, touch_left_handed = false;
    bool second_window = false;
    bool swap_screens = false;
    std::string wide_side = "left";            // hybrid: the small screen's side of the window (left, right)
    bool pip = true;
    std::string pip_spot = "bottom-right";     // 8 snap spots or "custom"
    float pip_x = 70.0f;                       // percent (0..100) when pip_spot == "custom"
    float pip_y = 65.0f;                       // percent (0..100) when pip_spot == "custom"
    int pip_size = 30;                         // percent of canvas height (10..60)
    bool smart_layout = true;
    bool resolution_3d_auto = false;
    int resolution_3d = 2;                     // 1..8
    std::string filter = "nearest";            // nearest, linear, sharp, lcd
    bool smooth_textures = false;              // bilinear texture filtering (false = crisp pixel textures)
    bool interpolate_3d = false;
    std::string screens = "original"; // [video] interface: original (the game's screens) or native (ours)
    std::string text_font = "game_hd"; // the game's letters: ds (the console's pixels), game_hd (the same, clean outlines), sharp (the menus')
    bool modern_menus = false; // [video] game_menus = modern
    std::string theme = "inazuma";    // the look of the pause menu: inazuma, arcade, victory_dark, victory_light (themes_offered)
    bool hd_textures = false;          // the 2D pictures drawn again larger, with smooth outlines
    std::string api = "auto";                  // auto, vulkan, metal, d3d12, d3d11, opengl
    bool processor_3d = false; // [video] renderer = software: the processor draws the 3D, whatever the api
    bool gpu_renderer = true;
    int camera_zoom = 100;                     // 60..120
    std::string sky_time = "game";              // IE3: a name of pica::daylight::kModes
    std::string sky_weather = "game";           // IE3: a name of pica::weather::kModes
    bool sky_seasons = false;                  // IE3: the changing weather has only what the month has
    std::string post_aa = "off";               // off, smaa (GPU renderer)
    bool integer_scale = false;                // whole multiples only (stacked, side-by-side, second window)
    int window_scale = 2;                      // 1..4: window size in stacked and side-by-side

    // [audio]
    int volume = 35;                      // 0..100
    bool mute = false;
    int music_volume = 100, effects_volume = 100;
    bool game_levels_read = false;
    bool mute_unfocused = false;
    bool mono = false;
    int audio_latency = 1;                // 0..2

    // [game]
    std::string game_language = "auto";        // auto, en, fr, de, it, es
    int ctr_language = 1;                      // 1..5
    std::string text_speed = "game"; // game, fast, instant (game/text_speed.h)
    bool button_play = false;        // the matches with the buttons (game/button_play.h); hidden for now
    std::string button_style = "first"; // first, or second (on trial)
    std::string match_difficulty = "normal"; // normal, hard, expert (game/match_ai.h)
    bool soft_shadows = false;            // lighting = soft or full; trial: less light where surfaces are close (video/soft_shadows.h)
    bool sunlight = false;                // full: and the sun on the walls, outdoors and in the matches of IE3
    bool ground_marks = false;            // trial: what the techniques leave on the pitch (game/ground_marks.h)
    int fast_forward_speed = kFastForwardDefault; // 2..10
    bool rewind = true;
    int rewind_seconds = kRewindSecondsDefault; // 5..120

    // [ui]
    std::string ui_language = "en";       // en, fr, it, ja, es, de, or a community language's (pl, pt-BR)
    std::string button_icons = "auto";    // auto, xbox, playstation, nintendo, keyboard
    bool achievement_popups = true;
    bool match_stats = false;          // the statistics card after a match (as on the DS games)
    bool speedrun_timer = false;       // the speedrun timer, Solo only (as on the DS games)
    std::string speedrun_corner = "top_left"; // top_left, top_right, bottom_left, bottom_right

    // [accessibility] (as on the DS games)
    std::string color_filter = "off";     // off, protanopia, deuteranopia, tritanopia
    int color_strength = 100;             // 0..100
    int ui_scale = 100;                   // 75..200
    bool high_contrast = false;
    bool match_markers = false;           // trial: distinct visual button-play markers
    bool reduce_flashes = false;
    bool hold_toggles = false;

    // [photo] (as on the DS games)
    int photo_size = 4;     // 1..4
    bool replay_offer = true;
    int replay_seconds = 10; // 6, 10 or 15
    int replay_speed = 50;   // 100, 50 or 25

    // [keyboard] & [gamepad] (raw name lists, e.g. "W, Up" or "east")
    bool keys_by_position = true;
    // [gamepad] stylus cursor: the stick that moves it over the touch screen, its speed, its acceleration
    bool pad_by_label = true;             // A, B, X, Y follow the letters of the gamepad plugged in, until moved by hand
    std::string cursor_stick = "right";   // right, left, off
    int cursor_speed = 4;                 // 1..10
    bool cursor_acceleration = true;
    std::string rumble = "off";           // off, light, medium, strong: vibrations in the matches (a trial)
    std::map<std::string, std::vector<std::string>> keyboard;
    std::map<std::string, std::vector<std::string>> gamepad;
};

IeConfigValues load_ie_values(const IniFile &ini, float display_aspect, float display_refresh_hz);
void store_ie_values(IniFile &ini, const IeConfigValues &v);
// Copies [keyboard], [gamepad] and [accessibility] (preferences shared by every game) into existing
// sibling IE3 INI files in the same folder.
void propagate_ie3_controls(const std::filesystem::path &saved_path, const IeConfigValues &v);

} // namespace frontend
