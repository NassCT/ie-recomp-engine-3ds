#include "ie_config.h"

#include "video/daylight.h"
#include "video/weather.h"
#include "games.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace frontend {

namespace {

std::string make_key(const std::string &section, const std::string &key) {
    return to_lower_ascii(section) + "." + to_lower_ascii(key);
}

struct DefaultBinding {
    const char *name;
    const char *keyboard;
    const char *gamepad;
};

// A, B, X, Y, L and R have a second key for the right hand, beside W A S D, as on the DS games.
constexpr DefaultBinding kDefaultBindings[] = {
    {"A", "V, J", "east"},
    {"B", "C, K", "south"},
    {"X", "X, I", "north"},
    {"Y", "Z, U", "west"},
    {"L", "Q, Space", "leftshoulder"},
    {"R", "E, O", "rightshoulder"},
    // ZL and ZR have no controller default: the triggers hold fast-forward (R2) and rewind (L2) as on
    // the DS games, and IE3 never reads ZL / ZR (they come from ir:rst, the Circle Pad Pro and New 3DS
    // service, which the game does not open; an Old 3DS's HID never reports them)
    {"ZL", "1", ""},
    {"ZR", "3", ""},
    {"START", "Return", "start"},
    {"SELECT", "Left Shift, Right Shift, Backspace", "back"},
    {"UP", "Up", "dpup"},
    {"DOWN", "Down", "dpdown"},
    {"LEFT", "Left", "dpleft"},
    {"RIGHT", "Right", "dpright"},
    {"CIRCLE_UP", "W", ""},
    {"CIRCLE_DOWN", "S", ""},
    {"CIRCLE_LEFT", "A", ""},
    {"CIRCLE_RIGHT", "D", ""},
    {"menu", "Escape", "guide"},
    {"fullscreen", "F11", ""},
    {"screenshot", "F12", ""},
    {"swap_screens", "F4", ""},
    {"fast_forward", "Tab", "righttrigger"},
    {"fast_forward_toggle", "F2", ""},
    {"rewind", "R", "lefttrigger"},
    {"save_state", "F5", ""},
    {"load_state", "F9", ""},
    {"state_slot_prev", "F6", ""},
    {"state_slot_next", "F7", ""},
    // the stylus at the controller's cursor: held down, or a short tap (as on the DS games)
    {"touch", "", "leftstick"},
    {"touch_tap", "", "rightstick"},
    // Auto-A (A pressed over and over) held or switched, and the pause without the menu (as on DS)
    {"turbo", "F", ""},
    {"turbo_toggle", "F3", ""},
    {"pause", "P", ""},
    // a report of the game's state for a bug report (as on the DS games)
    {"debug_dump", "F8", ""},
    // photo mode and the last goal's replay (as on the DS games)
    {"photo_mode", "F10", ""},
    {"goal_replay", "G", ""},
};

} // namespace

std::string to_lower_ascii(std::string s) {
    for (char &c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim_ascii(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<std::string> parse_binding_list(const std::string &value) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= value.size()) {
        size_t comma = value.find(',', pos);
        if (comma == std::string::npos) comma = value.size();
        std::string item = trim_ascii(value.substr(pos, comma - pos));
        if (!item.empty()) out.push_back(std::move(item));
        if (comma == value.size()) break;
        pos = comma + 1;
    }
    return out;
}

std::string join_binding_list(const std::vector<std::string> &items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        std::string item = trim_ascii(items[i]);
        if (item.empty()) continue;
        if (!out.empty()) out += ", ";
        out += item;
    }
    return out;
}

void IniFile::parse(const std::string &text) {
    lines.clear();
    index.clear();
    std::istringstream in(text);
    std::string raw;
    std::string current_section;
    int line_no = 0;
    while (std::getline(in, raw)) {
        ++line_no;
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        if (line_no == 1 && raw.rfind("\xEF\xBB\xBF", 0) == 0) raw.erase(0, 3);
        std::string stripped = trim_ascii(raw);
        if (stripped.empty() || stripped[0] == ';' || stripped[0] == '#') {
            lines.push_back({Line::Raw, raw, "", "", "", ""});
            continue;
        }
        if (stripped.front() == '[' && stripped.back() == ']') {
            current_section = to_lower_ascii(trim_ascii(stripped.substr(1, stripped.size() - 2)));
            lines.push_back({Line::Section, raw, current_section, "", "", ""});
            continue;
        }
        size_t eq = raw.find('=');
        if (eq == std::string::npos) {
            lines.push_back({Line::Raw, raw, "", "", "", ""});
            continue;
        }
        std::string key = trim_ascii(raw.substr(0, eq));
        std::string key_lc = to_lower_ascii(key);
        std::string value = trim_ascii(raw.substr(eq + 1));
        size_t idx = lines.size();
        lines.push_back({Line::Entry, raw, current_section, key, key_lc, value});
        index[current_section + "." + key_lc] = idx;
    }
}

bool IniFile::load(const std::filesystem::path &path) {
    std::string text;
    if (!safe_file::read(path, text)) return false;
    parse(text);
    return true;
}

safe_file::State IniFile::load_kept(const std::filesystem::path &path, bool keep) {
    std::string text;
    const safe_file::State state = safe_file::load(path, text, safe_file::whole_ini, keep);
    if (state != safe_file::State::Missing) parse(state == safe_file::State::Lost ? std::string() : text);
    return state;
}

std::string IniFile::serialize() const {
    std::string out;
    for (const Line &l : lines) {
        if (l.kind == Line::Entry) {
            out += l.key;
            out += l.value.empty() ? " =\n" : (" = " + l.value + "\n");
        } else {
            out += l.raw;
            out += '\n';
        }
    }
    return out;
}

bool IniFile::save(const std::filesystem::path &path) const {
    return safe_file::write(path, serialize(), safe_file::Flush::No); // one a step of a slider; there is a good copy
}

bool IniFile::has(const std::string &section, const std::string &key) const {
    return index.find(make_key(section, key)) != index.end();
}

std::string IniFile::get(const std::string &section, const std::string &key, const std::string &fallback) const {
    auto it = index.find(make_key(section, key));
    return it == index.end() ? fallback : lines[it->second].value;
}

bool IniFile::get_bool(const std::string &section, const std::string &key, bool fallback) const {
    auto it = index.find(make_key(section, key));
    if (it == index.end()) return fallback;
    std::string v = to_lower_ascii(lines[it->second].value);
    if (v == "true" || v == "1" || v == "yes" || v == "on" || v == "oui") return true;
    if (v == "false" || v == "0" || v == "no" || v == "off" || v == "non") return false;
    return fallback;
}

int IniFile::get_int(const std::string &section, const std::string &key, int min_v, int max_v, int fallback) const {
    auto it = index.find(make_key(section, key));
    if (it == index.end()) return fallback;
    const std::string &raw = lines[it->second].value;
    if (raw.empty()) return fallback;
    char *end = nullptr;
    errno = 0;
    long long v = std::strtoll(raw.c_str(), &end, 10);
    if (end == raw.c_str() || *end != '\0') return fallback;
    if (errno == ERANGE) return v < 0 ? min_v : max_v;
    if (v < min_v) return min_v;
    if (v > max_v) return max_v;
    return int(v);
}

void IniFile::erase(const std::string &section, const std::string &key) {
    const auto it = index.find(to_lower_ascii(section) + "." + to_lower_ascii(key));
    if (it == index.end()) return;
    const size_t at = it->second;
    lines.erase(lines.begin() + std::ptrdiff_t(at));
    index.erase(it);
    for (auto &entry : index)
        if (entry.second > at) --entry.second;
}

void IniFile::set(const std::string &section, const std::string &key, const std::string &value) {
    std::string sec_lc = to_lower_ascii(section);
    std::string key_lc = to_lower_ascii(key);
    std::string full = sec_lc + "." + key_lc;
    std::string trimmed = trim_ascii(value);
    if (auto it = index.find(full); it != index.end()) {
        lines[it->second].value = trimmed;
        return;
    }

    // Find the end of the target section so we insert right after its last entry (before trailing blank lines).
    size_t insert_at = lines.size();
    bool found_section = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].kind == Line::Section) {
            if (found_section) {
                insert_at = i;
                while (insert_at > 0 && lines[insert_at - 1].kind == Line::Raw &&
                       trim_ascii(lines[insert_at - 1].raw).empty()) {
                    --insert_at;
                }
                break;
            }
            if (lines[i].section == sec_lc) found_section = true;
        }
    }

    if (!found_section) {
        if (!lines.empty() && !(lines.back().kind == Line::Raw && trim_ascii(lines.back().raw).empty())) {
            lines.push_back({Line::Raw, "", "", "", "", ""});
        }
        lines.push_back({Line::Section, "[" + section + "]", sec_lc, "", "", ""});
        insert_at = lines.size();
    }

    lines.insert(lines.begin() + std::ptrdiff_t(insert_at),
                 {Line::Entry, "", sec_lc, key, key_lc, trimmed});
    // Rebuild index offsets after insertion.
    index.clear();
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].kind == Line::Entry) index[lines[i].section + "." + lines[i].key_lc] = i;
    }
}

std::string auto_widescreen_for_aspect(float aspect_ratio) {
    if (aspect_ratio <= 0.0f) return "16:9";
    if (aspect_ratio >= 2.05f) return "21:9";
    if (aspect_ratio >= 1.68f) return "16:9";
    if (aspect_ratio >= 1.50f) return "16:10";
    return "off";
}

std::string resolve_widescreen_mode(const std::string &mode, float aspect_ratio) {
    std::string m = to_lower_ascii(trim_ascii(mode));
    if (m.empty() || m == "auto") return auto_widescreen_for_aspect(aspect_ratio);
    if (m == "21:9") return "21:9";
    if (m == "16:10") return "16:10";
    if (m == "16:9" || m == "on" || m == "true" || m == "1") return "16:9";
    return "off";
}

int widescreen_margin_for_mode(const std::string &mode, float aspect_ratio) {
    std::string m = resolve_widescreen_mode(mode, aspect_ratio);
    if (m == "21:9") return 120; // 560 columns: 21:9 at 240p (from 320x240 bottom screen)
    if (m == "16:9") return 54;  // 428 columns: 16:9 at 240p (from 320x240 bottom screen)
    if (m == "16:10") return 32; // 384 columns: 16:10 at 240p (from 320x240 bottom screen)
    return 0;
}

bool auto_vsync_for_refresh(float refresh_hz) {
    if (refresh_hz <= 0.0f) return true;
    return (refresh_hz >= 55.0f && refresh_hz <= 65.0f) || (refresh_hz >= 115.0f && refresh_hz <= 125.0f);
}

int clamp_fast_forward_speed(int speed) {
    return std::clamp(speed, kFastForwardMin, kFastForwardMax);
}

// European cartridges hold three languages: EN/FR/DE, or EN/ES/IT for the "-esit" editions
// (docs/EDITIONS-IE3.md). Unknown until the game starts: then every language is allowed.
static std::atomic<int> g_cart_langs{0}; // 0 = unknown, 1 = EN/FR/DE, 2 = EN/ES/IT

void ie_set_cartridge(uint64_t program_id) {
    const char *stem = ie_stem(program_id);
    if (!stem || std::string(stem).rfind("iego", 0) == 0) g_cart_langs = 0; // GO holds all five languages
    else g_cart_langs = std::string(stem).find("-esit") != std::string::npos ? 2 : 1;
}

static bool cart_has(int ctr) {
    switch (g_cart_langs.load()) {
    case 1: return ctr == 1 || ctr == 2 || ctr == 3;
    case 2: return ctr == 1 || ctr == 4 || ctr == 5;
    default: return true;
    }
}

// "fr", "pt-br", "zh-hant-tw": any language's code, in lower case. The menu shows English for one it does not have
// (ui/ui_lang.h), and the file keeps it: the launcher may have more languages than this version of the game.
static bool is_language_code(const std::string &code) {
    size_t part = 0; // its first letter
    for (size_t i = 0; i <= code.size(); i++) {
        if (i < code.size() && code[i] != '-') {
            if (!(code[i] >= 'a' && code[i] <= 'z') && !(part > 0 && code[i] >= '0' && code[i] <= '9')) return false;
            continue;
        }
        const size_t length = i - part; // the language, then a script, a country...
        if (length < 2 || length > (part == 0 ? 3u : 8u)) return false;
        part = i + 1;
    }
    return true;
}

// Auto: the launcher's (interface) language when the cartridge has it, else English
// (owner, 2026-12-21). A chosen language the cartridge lacks also falls back to English.
int ie_language_to_ctr(const std::string &game_lang, const std::string &ui_lang) {
    std::string g = to_lower_ascii(trim_ascii(game_lang));
    int want = 1;
    if (g.empty() || g == "auto") {
        std::string u = to_lower_ascii(trim_ascii(ui_lang));
        u = u.substr(0, u.find_first_of("-_")); // "fr-ca" is French, "est" is not Spanish
        if (u == "fr") want = 2;
        else if (u == "de") want = 3;
        else if (u == "it") want = 4;
        else if (u == "es") want = 5;
    } else if (g == "fr" || g == "french") want = 2;
    else if (g == "de" || g == "german") want = 3;
    else if (g == "it" || g == "italian") want = 4;
    else if (g == "es" || g == "spanish") want = 5;
    return cart_has(want) ? want : 1;
}

std::filesystem::path resolve_ie3_config_path(uint64_t program_id, const std::filesystem::path &explicit_config,
                                              const std::filesystem::path &data_dir, bool ie_recomp_mode) {
    if (!explicit_config.empty()) return explicit_config;
    if (!ie_recomp_mode) return {};
    if (const char *stem = ie_stem(program_id)) return data_dir / (std::string(stem) + ".ini");
    return {};
}

std::string ie_first_language(const std::string &pc_language) {
    std::string code = to_lower_ascii(trim_ascii(pc_language));
    code = code.substr(0, code.find_first_of("-_.@"));
    for (const char *known : {"en", "fr", "it", "ja", "es", "de"})
        if (code == known) return code;
    return "en";
}

std::string default_ie3_ini(const std::string &game_title, const std::string &language) {
    std::ostringstream s;
    s << "; Settings of the " << (game_title.empty() ? "Inazuma Eleven 3" : game_title) << " port.\n"
      << "; Created on the first run. Delete this file to go back to the defaults.\n"
      << "\n"
      << "[video]\n"
      << "; Written by the game: which defaults this file was made with. An older file moves to the new ones once.\n"
      << "defaults_from = 2\n"
      << "; Widescreen: auto, 16:10, 16:9, 21:9 or off. auto picks from your display's aspect ratio.\n"
      << "widescreen = auto\n"
      << "; Screen layout: hybrid (large primary screen beside small secondary screen), stacked, side-by-side or single.\n"
      << "layout = hybrid\n"
      << "phone_screens = auto\n"
      << "second_window = false\n"
      << "swap_screens = false\n"
      << "; Hybrid: the side of the window where the small screen goes (left or right).\n"
      << "wide_side = left\n"
      << "pip = true\n"
      << "; Small screen position (8 snap spots or custom) and height percent (10..60).\n"
      << "pip_spot = bottom-right\n"
      << "pip_x = 70\n"
      << "pip_y = 65\n"
      << "pip_size = 30\n"
      << "smart_layout = true\n"
      << "; Internal 3D resolution scale: auto, or 1 (native 3DS) to 8.\n"
      << "resolution_3d = 2\n"
      << "; In-between frames on the GPU renderer: one picture for each refresh of the screen (60, 120, 144 Hz...).\n"
      << "interpolate_3d = false\n"
      << "; What the picture is shown through: nearest (the game's pixels) or lcd (the lines of the 3DS's screen).\n"
      << "filter = nearest\n"
      << "; Bilinear filtering of the 3D's textures (the characters of the towns, which are pictures, and the menus stay crisp).\n"
      << "smooth_textures = false\n"
      << "; The 2D pictures drawn again larger, with smooth outlines.\n"
      << "hd_textures = false\n"
      << "; What the techniques leave on the pitch: burnt grass, ice, torn turf (a trial, NTR_TRIALS=1).\n"
      << "ground_marks = false\n"
      << "; The light of the 3D: game (the game's own), soft (soft shadows where surfaces are close) or full (these, and the sun on\n"
      << "; the walls outdoors and in the matches of IE3). Trials, NTR_TRIALS=1.\n"
      << "lighting = game\n"
      << "fullscreen = true\n"
      << "; The game's letters: ds (the console's pixels), game_hd (the same letters as clean outlines) or sharp (the menus').\n"
      << "text_font = game_hd\n"
      << "; Graphics API: auto, vulkan, metal, d3d12, d3d11 or opengl.\n"
      << "api = auto\n"
      << "; What draws the 3D: gpu (the graphics card, with vulkan or metal) or software (the processor).\n"
      << "renderer = gpu\n"
      << "; VSync: auto, on or off.\n"
      << "vsync = auto\n"
      << "; Pictures a second: 60 (default: the game's own 30, or 60 with interpolate_3d), 30 (for external\n"
      << "; frame generation tools) or unlimited (with interpolate_3d: as many as the PC draws, without VSync).\n"
      << "fps_cap = 60\n"
      << "; The pictures per second, in the top left corner of the game.\n"
      << "show_fps = true\n"
      << "; Camera zoom in the towns, with widescreen: 60 to 120 percent. Less shows more of the place; 100 is the\n"
      << "; game's own view. zoom_starts_at: written by the game (the zoom started at 90 in older files).\n"
      << "camera_zoom = 100\n"
      << "zoom_starts_at = 100\n"
      << "; The hour outdoors in IE3: game, cycle, dawn, evening, night, clock (the PC's).\n"
      << "sky_time = game\n"
      << "; The weather outdoors in IE3: game, changing, petals, leaves, clouds, snow, blizzard, rain, storm, fog.\n"
      << "sky_weather = game\n"
      << "; The changing weather has only what the month has (snow in winter, cherry blossom in spring): true or false.\n"
      << "sky_seasons = false\n"
      << "; Anti-aliasing of the finished picture: off or smaa (GPU renderer only).\n"
      << "post_aa = off\n"
      << "; Scale only by whole multiples, with black bands around (stacked, side-by-side or second window).\n"
      << "integer_scale = false\n"
      << "; Window size in multiples of the 3DS screens (1..4), with layout = stacked or side-by-side.\n"
      << "window_scale = 2\n"
      << "\n"
      << "[touch]\n"
      << "controls = auto\n"
      << "opacity = 60\n"
      << "size = 100\n"
      << "autohide = 5\n"
      << "haptic = false\n"
      << "left_handed = false\n\n"
      << "[audio]\n"
      << "volume = 35\n"
      << "; The music and the sound effects beside each other, from 0 to 100, under the volume above (100: as the game plays them).\n"
      << "music_volume = 100\n"
      << "effects_volume = 100\n"
      << "mute = false\n"
      << "mute_unfocused = false\n"
      << "mono = false\n"
      << "latency = 1\n"
      << "\n"
      << "[game]\n"
      << "; Console language for European releases: auto, en, fr, de, it or es.\n"
      << "language = auto\n"
      << "; Fast-forward speed multiplier (2..10).\n"
      << "fast_forward_speed = 3\n"
      << "; Rewind: holding the \"rewind\" shortcut goes back in time. Keeps up to rewind_seconds seconds\n"
      << "; (5 to 120) in memory; costs a little processor and memory.\n"
      << "rewind = true\n"
      << "rewind_seconds = 30\n"
      << "; The matches with the buttons (move, pass, shoot); false: with the stylus or the mouse, as on the 3DS.\n"
      << "button_play = false\n"
      << "; The way they are played: second (on trial: our player is picked and stops by himself, L stops the match for\n"
      << "; the orders) or first (the one of before).\n"
      << "button_style = first\n"
      << "; How fast the letters of a dialogue appear: game (the original), fast or instant (a page at once).\n"
      << "text_speed = game\n"
      << "; Match difficulty: normal (the original game), hard or expert (the rival team presses, marks, makes\n"
      << "; runs, and its players are stronger).\n"
      << "match_difficulty = normal\n"
      << "\n"
      << "[ui]\n"
      << "; Language of the pause menu: en, fr, it, ja, es, de, or one that players translated (pl, pt-BR).\n"
      << "language = " << language << "\n"
      << "achievement_popups = true\n"
      << "; A card with the match's statistics after the final whistle (goals, possession...); the pause\n"
      << "; menu shows them too during a match.\n"
      << "match_stats = false\n"
      << "; Speedrun timer (Solo only): in-game time in a corner of the screen, splits at each chapter and\n"
      << "; each match won, a personal best in speedrun/<game>.json (and .lss for LiveSplit). Corner:\n"
      << "; top_left, top_right, bottom_left or bottom_right. L + R + Select held for one second starts a\n"
      << "; new run.\n"
      << "speedrun_timer = false\n"
      << "speedrun_corner = top_left\n"
      << "; Button icons: auto, xbox, playstation, nintendo or keyboard.\n"
      << "button_icons = auto\n"
      << "\n"
      << "; Accessibility (the pause menu's page of that name). color_filter: off, protanopia, deuteranopia or\n"
      << "; tritanopia: recolours the finished picture so that the colours that colour vision mixes up\n"
      << "; are easier to tell apart (daltonization; greys, black and white do not change);\n"
      << "; color_strength: how much, 0 to 100 %. ui_scale: size of the pause menu and of the notices,\n"
      << "; 75 to 200 %. high_contrast: pause menu on a plain black frame, brighter text, thicker\n"
      << "; outline; on phones, white touch symbols and stronger outlines. reduce_flashes: softens the sudden white flashes of the whole screen (super\n"
      << "; techniques): the brightness rises a little at a time instead. hold_toggles: the keys held for\n"
      << "; fast forward and auto A switch them on and off with a press instead.\n"
      << "[accessibility]\n"
      << "color_filter = off\n"
      << "color_strength = 100\n"
      << "ui_scale = 100\n"
      << "high_contrast = false\n"
      << "match_markers = false\n"
      << "reduce_flashes = false\n"
      << "hold_toggles = false\n"
      << "\n"
      << "; Photo mode and goal replays: off in this version, these settings do nothing. size: a photo at 1 to 4 times the\n"
      << "; 3D resolution. replay_offer: a notice after each goal of a match offers its replay.\n"
      << "; replay_seconds: the replay starts 6, 10 or 15 seconds before the goal. replay_speed: 100, 50\n"
      << "; or 25 % (slow motion is silent). The replay needs rewind.\n"
      << "[photo]\n"
      << "size = 4\n"
      << "replay_offer = true\n"
      << "replay_seconds = 10\n"
      << "replay_speed = 50\n"
      << "\n"
      << "[keyboard]\n"
      << "by_position = true\n";
    for (const DefaultBinding &b : kDefaultBindings) {
        s << b.name << (b.keyboard[0] ? std::string(" = ") + b.keyboard : " =") << "\n";
    }
    s << "\n; Stylus: cursor_stick (right, left or off) moves a cursor over the touch screen; touch (hold)\n"
      << "; puts the stylus down at the cursor (moving it meanwhile drags), touch_tap taps there.\n"
      << "; cursor_speed: 1 to 10; cursor_acceleration: slower near the middle of the stick, faster when\n"
      << "; it stays pushed all the way.\n"
      << "; by_label: A, B, X and Y take the places of these letters on the gamepad plugged in, until they are moved.\n"
      << "; rumble: off, light, medium or strong: short vibrations in the matches (a trial, NTR_TRIALS=1).\n"
      << "[gamepad]\n";
    for (const DefaultBinding &b : kDefaultBindings) {
        s << b.name << (b.gamepad[0] ? std::string(" = ") + b.gamepad : " =") << "\n";
    }
    s << "by_label = true\n"
      << "cursor_stick = right\n"
      << "cursor_speed = 4\n"
      << "cursor_acceleration = true\n"
      << "rumble = off\n";
    return s.str();
}

// A file from before the second keys: it gets them when its six buttons still have the keys of then, and these are free.
static void add_second_keys(IeConfigValues &v) {
    static constexpr const char *kKeys[][3] = {{"A", "V", "J"}, {"B", "C", "K"}, {"X", "X", "I"},
                                               {"Y", "Z", "U"}, {"L", "Q", "Space"}, {"R", "E", "O"}};
    for (const auto &[button, key, fresh] : kKeys) {
        const std::vector<std::string> &now = v.keyboard[button];
        if (now.size() != 1 || to_lower_ascii(now[0]) != to_lower_ascii(key)) return;
        for (const auto &[action, names] : v.keyboard)
            for (const std::string &name : names)
                if (to_lower_ascii(name) == to_lower_ascii(fresh)) return;
    }
    for (const auto &[button, key, fresh] : kKeys) v.keyboard[button].push_back(fresh);
}

IeConfigValues load_ie_values(const IniFile &ini, float display_aspect, float display_refresh_hz) {
    IeConfigValues v;

    v.fullscreen = ini.get_bool("video", "fullscreen", true);

    std::string vs = to_lower_ascii(ini.get("video", "vsync", "auto"));
    if (vs == "on" || vs == "true" || vs == "1") {
        v.vsync_mode = "on";
        v.effective_vsync = true;
    } else if (vs == "off" || vs == "false" || vs == "0") {
        v.vsync_mode = "off";
        v.effective_vsync = false;
    } else {
        v.vsync_mode = "auto";
        v.effective_vsync = auto_vsync_for_refresh(display_refresh_hz);
    }

    std::string cap = trim_ascii(ini.get("video", "fps_cap", "60"));
    v.fps_cap = cap == "30" ? 30 : cap == "unlimited" ? 0 : 60;
    v.show_fps = ini.get_bool("video", "show_fps", true) || !ini.has("video", "defaults_from"); // off was the default

    std::string ws = to_lower_ascii(ini.get("video", "widescreen", "auto"));
    if (ws == "16:10" || ws == "16:9" || ws == "21:9") {
        v.widescreen_mode = ws;
    } else if (ws == "off" || ws == "false" || ws == "0") {
        v.widescreen_mode = "off";
    } else {
        v.widescreen_mode = "auto";
    }
    v.effective_widescreen_shape = resolve_widescreen_mode(v.widescreen_mode, display_aspect);
    v.effective_widescreen_margin = widescreen_margin_for_mode(v.effective_widescreen_shape, display_aspect);
    v.effective_widescreen = (v.effective_widescreen_shape != "off");

    std::string lay = to_lower_ascii(ini.get("video", "layout", "hybrid"));
    bool layout_requests_second = (lay == "second_window" || lay == "second-window" || lay == "separate");
    if (lay == "stacked" || lay == "side-by-side" || lay == "single" || lay == "hybrid") {
        v.layout = lay;
    } else {
        v.layout = "hybrid";
    }
    v.phone_screens = to_lower_ascii(ini.get("video", "phone_screens", "auto"));
    if (v.phone_screens != "stacked" && v.phone_screens != "side-by-side") v.phone_screens = "auto";
    v.touch_controls = to_lower_ascii(ini.get("touch", "controls", "auto"));
    if (v.touch_controls != "on" && v.touch_controls != "off") v.touch_controls = "auto";
    v.touch_opacity = ini.get_int("touch", "opacity", 10, 100, 60);
    v.touch_size = ini.get_int("touch", "size", 50, 200, 100);
    v.touch_autohide = ini.get_int("touch", "autohide", 0, 60, 5);
    v.touch_haptic = trials_shown() && ini.get_bool("touch", "haptic", false);
    v.touch_left_handed = trials_shown() && ini.get_bool("touch", "left_handed", false);
    v.second_window = ini.get_bool("video", "second_window", layout_requests_second) || layout_requests_second;

    v.swap_screens = ini.get_bool("video", "swap_screens", false);
    v.wide_side = to_lower_ascii(ini.get("video", "wide_side", "left")) == "right" ? "right" : "left";
    v.pip = ini.get_bool("video", "pip", true);
    {
        static constexpr const char *kPipSpots[] = {
            "top-left", "top-center", "top-right", "middle-left", "middle-right",
            "bottom-left", "bottom-center", "bottom-right", "custom",
        };
        std::string spot = to_lower_ascii(ini.get("video", "pip_spot", "bottom-right"));
        bool valid_spot = false;
        for (const char *s : kPipSpots)
            if (spot == s) valid_spot = true;
        v.pip_spot = valid_spot ? spot : "bottom-right";

        auto read_pct = [&](const char *key, float fallback) {
            if (!ini.has("video", key)) return fallback;
            std::string raw = ini.get("video", key);
            char *end = nullptr;
            float parsed = std::strtof(raw.c_str(), &end);
            if (end == raw.c_str() || !std::isfinite(parsed)) return fallback;
            return std::clamp(parsed, 0.0f, 100.0f);
        };
        v.pip_x = read_pct("pip_x", 70.0f);
        v.pip_y = read_pct("pip_y", 65.0f);
        v.pip_size = ini.get_int("video", "pip_size", 10, 60, 30);
    }
    v.smart_layout = ini.get_bool("video", "smart_layout", true);

    // The defaults changed on 2026-12-26 (the owner's choice), and every older file holds the ones before, chosen or not: what is
    // still at an old default follows, once (defaults_from, which store_ie_values writes).
    const bool older = !ini.has("video", "defaults_from");
    std::string res = to_lower_ascii(ini.get("video", "resolution_3d", "2"));
    if (older && res == "auto") res = "2";
    if (res == "auto") {
        v.resolution_3d_auto = true;
        v.resolution_3d = 2;
    } else {
        v.resolution_3d_auto = false;
        v.resolution_3d = ini.get_int("video", "resolution_3d", 1, 8, 2);
    }

    v.interpolate_3d = ini.get_bool("video", "interpolate_3d", false);
    v.filter = to_lower_ascii(ini.get("video", "filter", "nearest")) == "lcd" ? "lcd" : "nearest";
    v.smooth_textures = ini.get_bool("video", "smooth_textures", false);
    v.hd_textures = ini.get_bool("video", "hd_textures", false);
    v.ground_marks = ini.get_bool("video", "ground_marks", false);
    const std::string lighting = trim_ascii(to_lower_ascii(ini.get("video", "lighting", "game")));
    v.sunlight = lighting == "full", v.soft_shadows = v.sunlight || lighting == "soft";
    // An older file may have a choice of screens; ours are off now (NTR_INTERFACE=native shows them).
    const std::string screens = to_lower_ascii(trim_ascii(ini.get("video", "interface", "")));
    // An older file that asks for the console's screens as they are asks for its letters too.
    const std::string letters = to_lower_ascii(trim_ascii(ini.get("video", "text_font", screens == "original" ? "ds" : "game_hd")));
    v.text_font = letters == "ds" || letters == "sharp" ? letters : "game_hd";

    v.theme = normalize_theme(ini.get("video", "theme", "inazuma"));
    v.modern_menus = to_lower_ascii(trim_ascii(ini.get("video", "game_menus", "original"))) == "modern";
    std::string api = to_lower_ascii(ini.get("video", "api", "auto"));
    if (api == "auto" || api == "vulkan" || api == "metal" || api == "d3d12" || api == "d3d11" || api == "opengl") {
        v.api = api;
    } else {
        v.api = "auto";
    }
    v.processor_3d = to_lower_ascii(trim_ascii(ini.get("video", "renderer", "gpu"))) == "software"; // the DS games' words
    v.gpu_renderer = v.api != "opengl" && v.api != "d3d11" && !v.processor_3d;

    v.camera_zoom = ini.get_int("video", "camera_zoom", 60, 120, 100);
    // Every file had 90 before the zoom started at the game's own view (owner, 2026-12-25): that old default goes,
    // another value stays, and so does a 90 chosen since.
    if (v.camera_zoom == 90 && !ini.has("video", "zoom_starts_at")) v.camera_zoom = 100;
    v.sky_time = pica::daylight::name(pica::daylight::mode_from_name(to_lower_ascii(trim_ascii(ini.get("video", "sky_time", "game")))));
    v.sky_weather = pica::weather::name(pica::weather::mode_from_name(to_lower_ascii(trim_ascii(ini.get("video", "sky_weather", "game")))));
    v.sky_seasons = ini.get_bool("video", "sky_seasons", false);
    const std::string aa = to_lower_ascii(trim_ascii(ini.get("video", "post_aa", "off")));
    v.post_aa = (aa == "fxaa" || aa == "smaa") ? "smaa" : "off"; // one kind of smoothing, as on the DS games
    v.integer_scale = ini.get_bool("video", "integer_scale", false);
    v.window_scale = ini.get_int("video", "window_scale", 1, 4, 2);

    v.volume = ini.get_int("audio", "volume", 0, 100, 35);
    v.music_volume = ini.get_int("audio", "music_volume", 0, 100, 100);
    v.effects_volume = ini.get_int("audio", "effects_volume", 0, 100, 100);
    v.game_levels_read = ini.get_bool("audio", "game_levels_read", false);
    v.mute = ini.get_bool("audio", "mute", false);
    v.mute_unfocused = ini.get_bool("audio", "mute_unfocused", false);
    v.mono = ini.get_bool("audio", "mono", false);
    v.audio_latency = ini.get_int("audio", "latency", 0, 2, 1);

    std::string ul = to_lower_ascii(ini.get("ui", "language", "en"));
    std::replace(ul.begin(), ul.end(), '_', '-');
    v.ui_language = is_language_code(ul) ? ul : "en";

    std::string gl = to_lower_ascii(ini.get("game", "language", "auto"));
    if (gl == "auto" || gl == "en" || gl == "fr" || gl == "de" || gl == "it" || gl == "es") v.game_language = gl;
    else v.game_language = "auto";
    v.ctr_language = ie_language_to_ctr(v.game_language, v.ui_language);
    v.button_play = ini.get_bool("game", "button_play", false);
    v.button_style = to_lower_ascii(trim_ascii(ini.get("game", "button_style", "first"))) == "second" ? "second" : "first";
    v.text_speed = normalize_text_speed(ini.get("game", "text_speed", "game"));
    v.match_difficulty = normalize_match_difficulty(ini.get("game", "match_difficulty", "normal"));
    v.fast_forward_speed = ini.get_int("game", "fast_forward_speed", kFastForwardMin, kFastForwardMax, kFastForwardDefault);
    if (older && v.fast_forward_speed == 4) v.fast_forward_speed = kFastForwardDefault;
    v.rewind = ini.get_bool("game", "rewind", true);
    v.rewind_seconds = ini.get_int("game", "rewind_seconds", kRewindSecondsMin, kRewindSecondsMax, kRewindSecondsDefault);

    std::string icons = to_lower_ascii(ini.get("ui", "button_icons", "auto"));
    if (icons == "auto" || icons == "xbox" || icons == "playstation" || icons == "nintendo" || icons == "keyboard")
        v.button_icons = icons;
    else
        v.button_icons = "auto";

    v.achievement_popups = ini.get_bool("ui", "achievement_popups", true);
    v.match_stats = ini.get_bool("ui", "match_stats", false);
    v.speedrun_timer = ini.get_bool("ui", "speedrun_timer", false);
    // Hidden for now, their code kept: a file that has one on must not leave it on, as no menu could turn it off.
    if (!trials_shown()) v.button_play = v.ground_marks = v.soft_shadows = v.sunlight = v.match_stats = v.speedrun_timer = false;
    v.speedrun_corner = normalize_speedrun_corner(ini.get("ui", "speedrun_corner", "top_left"));
    v.color_filter = normalize_color_filter(ini.get("accessibility", "color_filter", "off"));
    v.color_strength = ini.get_int("accessibility", "color_strength", 0, 100, 100);
    v.ui_scale = ini.get_int("accessibility", "ui_scale", 75, 200, 100);
    v.high_contrast = ini.get_bool("accessibility", "high_contrast", false);
    v.match_markers = ini.get_bool("accessibility", "match_markers", false);
    v.reduce_flashes = ini.get_bool("accessibility", "reduce_flashes", false);
    v.hold_toggles = ini.get_bool("accessibility", "hold_toggles", false);
    v.photo_size = ini.get_int("photo", "size", 1, 4, 4);
    v.replay_offer = ini.get_bool("photo", "replay_offer", true);
    v.replay_seconds = normalize_replay_seconds(ini.get_int("photo", "replay_seconds", 1, 60, 10));
    v.replay_speed = normalize_replay_speed(ini.get_int("photo", "replay_speed", 1, 100, 50));
    v.keys_by_position = ini.get_bool("keyboard", "by_position", true);
    const std::string stick = to_lower_ascii(trim_ascii(ini.get("gamepad", "cursor_stick", "right")));
    v.cursor_stick = (stick == "left" || stick == "off") ? stick : "right";
    v.cursor_speed = ini.get_int("gamepad", "cursor_speed", 1, 10, 4);
    v.cursor_acceleration = ini.get_bool("gamepad", "cursor_acceleration", true);
    const std::string rumble = to_lower_ascii(trim_ascii(ini.get("gamepad", "rumble", "off")));
    v.rumble = trials_shown() && (rumble == "light" || rumble == "medium" || rumble == "strong") ? rumble : "off";

    // Files written before the stylus cursor had the right stick's click on swap_screens: it is
    // touch_tap's now (as on the DS games), so that old default goes when touch_tap is not set yet.
    const bool stylus_keys_new = !ini.has("gamepad", "touch_tap");
    for (const DefaultBinding &b : kDefaultBindings) {
        std::string kb = ini.has("keyboard", b.name) ? ini.get("keyboard", b.name) : std::string(b.keyboard);
        std::string gp = ini.has("gamepad", b.name) ? ini.get("gamepad", b.name) : std::string(b.gamepad);
        if (stylus_keys_new && std::string(b.name) == "swap_screens" && to_lower_ascii(trim_ascii(gp)) == "rightstick")
            gp.clear();
        v.keyboard[b.name] = parse_binding_list(kb);
        v.gamepad[b.name] = parse_binding_list(gp);
    }
    v.pad_by_label = ini.get_bool("gamepad", "by_label", true);
    if (!ini.has("gamepad", "by_label")) add_second_keys(v); // once: the setting came with these keys
    return v;
}

bool trials_shown() {
    const char *asked = std::getenv("NTR_TRIALS");
    return asked && *asked == '1';
}

bool themes_offered() { return true; }

static std::atomic<bool> modern_menus{false};

bool themed_menus() { return modern_menus.load(std::memory_order_relaxed); }

void use_themed_menus(bool on) { modern_menus.store(on, std::memory_order_relaxed); }

std::string normalize_theme(const std::string &value) {
    const std::string v = to_lower_ascii(trim_ascii(value));
    if (v == "orange" || v == "flame") return "arcade";
    if (v == "white" || v == "snow") return "victory_light";
    return v == "arcade" || v == "victory_dark" || v == "victory_light" ? v : "inazuma";
}

std::string normalize_text_speed(const std::string &value) {
    const std::string v = to_lower_ascii(trim_ascii(value));
    return (v == "fast" || v == "instant") ? v : "game";
}

std::string normalize_match_difficulty(const std::string &value) {
    const std::string v = to_lower_ascii(trim_ascii(value));
    return (v == "hard" || v == "expert" || v == "legend") ? v : "normal";
}

std::string normalize_speedrun_corner(const std::string &value) {
    const std::string v = to_lower_ascii(trim_ascii(value));
    return (v == "top_right" || v == "bottom_left" || v == "bottom_right") ? v : "top_left";
}

int normalize_replay_seconds(int seconds) { return seconds <= 7 ? 6 : seconds <= 12 ? 10 : 15; }
int normalize_replay_speed(int percent) { return percent >= 75 ? 100 : percent >= 38 ? 50 : 25; }

std::string normalize_color_filter(const std::string &value) {
    const std::string v = to_lower_ascii(trim_ascii(value));
    return (v == "protanopia" || v == "deuteranopia" || v == "tritanopia") ? v : "off";
}

namespace {
void store_accessibility(IniFile &ini, const IeConfigValues &v) {
    ini.set("accessibility", "color_filter", normalize_color_filter(v.color_filter));
    ini.set("accessibility", "color_strength", std::to_string(std::clamp(v.color_strength, 0, 100)));
    ini.set("accessibility", "ui_scale", std::to_string(std::clamp(v.ui_scale, 75, 200)));
    ini.set("accessibility", "high_contrast", v.high_contrast ? "true" : "false");
    ini.set("accessibility", "match_markers", v.match_markers ? "true" : "false");
    ini.set("accessibility", "reduce_flashes", v.reduce_flashes ? "true" : "false");
    ini.set("accessibility", "hold_toggles", v.hold_toggles ? "true" : "false");
    ini.set("photo", "size", std::to_string(std::clamp(v.photo_size, 1, 4)));
    ini.set("photo", "replay_offer", v.replay_offer ? "true" : "false");
    ini.set("photo", "replay_seconds", std::to_string(normalize_replay_seconds(v.replay_seconds)));
    ini.set("photo", "replay_speed", std::to_string(normalize_replay_speed(v.replay_speed)));
}
} // namespace

void store_ie_values(IniFile &ini, const IeConfigValues &v) {
    ini.set("video", "fullscreen", v.fullscreen ? "true" : "false");
    ini.set("video", "vsync", v.vsync_mode);
    ini.set("video", "fps_cap", v.fps_cap == 30 ? "30" : v.fps_cap == 0 ? "unlimited" : "60");
    ini.set("video", "ground_marks", v.ground_marks ? "true" : "false");
    ini.set("video", "lighting", v.sunlight ? "full" : v.soft_shadows ? "soft" : "game");
    ini.set("video", "show_fps", v.show_fps ? "true" : "false");
    ini.set("video", "widescreen", v.widescreen_mode);
    ini.set("video", "layout", v.layout);
    ini.set("video", "phone_screens", v.phone_screens);
    ini.set("touch", "controls", v.touch_controls);
    ini.set("touch", "opacity", std::to_string(std::clamp(v.touch_opacity, 10, 100)));
    ini.set("touch", "size", std::to_string(std::clamp(v.touch_size, 50, 200)));
    ini.set("touch", "autohide", std::to_string(std::clamp(v.touch_autohide, 0, 60)));
    ini.set("touch", "haptic", v.touch_haptic ? "true" : "false");
    ini.set("touch", "left_handed", v.touch_left_handed ? "true" : "false");
    ini.set("video", "second_window", v.second_window ? "true" : "false");
    ini.set("video", "swap_screens", v.swap_screens ? "true" : "false");
    ini.set("video", "wide_side", v.wide_side == "right" ? "right" : "left");
    ini.set("video", "pip", v.pip ? "true" : "false");
    ini.set("video", "pip_spot", v.pip_spot.empty() ? "bottom-right" : v.pip_spot);
    char pip_buf[32];
    std::snprintf(pip_buf, sizeof pip_buf, "%.1f", double(std::clamp(v.pip_x, 0.0f, 100.0f)));
    ini.set("video", "pip_x", pip_buf);
    std::snprintf(pip_buf, sizeof pip_buf, "%.1f", double(std::clamp(v.pip_y, 0.0f, 100.0f)));
    ini.set("video", "pip_y", pip_buf);
    ini.set("video", "pip_size", std::to_string(std::clamp(v.pip_size, 10, 60)));
    ini.set("video", "smart_layout", v.smart_layout ? "true" : "false");
    ini.set("video", "resolution_3d", v.resolution_3d_auto ? "auto" : std::to_string(std::clamp(v.resolution_3d, 1, 8)));
    ini.set("video", "text_font", v.text_font);
    if (v.theme != "inazuma" || ini.has("video", "theme")) ini.set("video", "theme", v.theme);
    if (v.modern_menus || ini.has("video", "game_menus")) ini.set("video", "game_menus", v.modern_menus ? "modern" : "original");
    ini.set("video", "filter", v.filter);
    ini.set("video", "smooth_textures", v.smooth_textures ? "true" : "false");
    ini.set("video", "hd_textures", v.hd_textures ? "true" : "false");
    ini.set("video", "interpolate_3d", v.interpolate_3d ? "true" : "false");
    ini.set("video", "api", v.api);
    ini.set("video", "renderer", v.processor_3d ? "software" : "gpu");
    ini.set("video", "camera_zoom", std::to_string(std::clamp(v.camera_zoom, 60, 120)));
    ini.set("video", "zoom_starts_at", "100");
    ini.set("video", "sky_time", pica::daylight::name(pica::daylight::mode_from_name(v.sky_time)));
    ini.set("video", "sky_weather", pica::weather::name(pica::weather::mode_from_name(v.sky_weather)));
    ini.set("video", "sky_seasons", v.sky_seasons ? "true" : "false");
    ini.set("video", "defaults_from", "2");
    ini.set("video", "post_aa", v.post_aa);
    // choices taken away (docs/IE3-PARITY.md): they leave an older file at its first save
    for (const char *gone : {"hud_size", "interface"}) ini.erase("video", gone);
    ini.erase("video", "upscaler");
    ini.set("video", "integer_scale", v.integer_scale ? "true" : "false");
    ini.set("video", "window_scale", std::to_string(std::clamp(v.window_scale, 1, 4)));

    ini.set("audio", "volume", std::to_string(std::clamp(v.volume, 0, 100)));
    ini.set("audio", "music_volume", std::to_string(std::clamp(v.music_volume, 0, 100)));
    ini.set("audio", "effects_volume", std::to_string(std::clamp(v.effects_volume, 0, 100)));
    if (v.game_levels_read) ini.set("audio", "game_levels_read", "true");
    ini.set("audio", "mute", v.mute ? "true" : "false");
    ini.set("audio", "mute_unfocused", v.mute_unfocused ? "true" : "false");
    ini.set("audio", "mono", v.mono ? "true" : "false");
    ini.set("audio", "latency", std::to_string(std::clamp(v.audio_latency, 0, 2)));

    ini.set("game", "language", v.game_language);
    ini.set("game", "button_play", v.button_play ? "true" : "false");
    ini.set("game", "button_style", v.button_style);
    ini.set("game", "text_speed", normalize_text_speed(v.text_speed));
    ini.set("game", "match_difficulty", normalize_match_difficulty(v.match_difficulty));
    ini.set("game", "fast_forward_speed", std::to_string(clamp_fast_forward_speed(v.fast_forward_speed)));
    ini.set("game", "rewind", v.rewind ? "true" : "false");
    ini.set("game", "rewind_seconds",
            std::to_string(std::clamp(v.rewind_seconds, kRewindSecondsMin, kRewindSecondsMax)));

    ini.set("ui", "language", v.ui_language);
    ini.set("ui", "achievement_popups", v.achievement_popups ? "true" : "false");
    ini.set("ui", "match_stats", v.match_stats ? "true" : "false");
    ini.set("ui", "speedrun_timer", v.speedrun_timer ? "true" : "false");
    ini.set("ui", "speedrun_corner", normalize_speedrun_corner(v.speedrun_corner));
    ini.set("ui", "button_icons", v.button_icons);
    store_accessibility(ini, v);

    ini.set("keyboard", "by_position", v.keys_by_position ? "true" : "false");
    for (const DefaultBinding &b : kDefaultBindings) {
        if (auto it = v.keyboard.find(b.name); it != v.keyboard.end())
            ini.set("keyboard", b.name, join_binding_list(it->second));
        if (auto it = v.gamepad.find(b.name); it != v.gamepad.end())
            ini.set("gamepad", b.name, join_binding_list(it->second));
    }
    ini.set("gamepad", "by_label", v.pad_by_label ? "true" : "false");
    ini.set("gamepad", "cursor_stick", v.cursor_stick);
    ini.set("gamepad", "cursor_speed", std::to_string(std::clamp(v.cursor_speed, 1, 10)));
    ini.set("gamepad", "cursor_acceleration", v.cursor_acceleration ? "true" : "false");
    ini.set("gamepad", "rumble", v.rumble);
}

void propagate_ie3_controls(const std::filesystem::path &saved_path, const IeConfigValues &v) {
    static constexpr const char *kSiblings[] = {
        "ie3ogre.ini", "ie3ogre-esit.ini",
        "ie3bomb.ini", "ie3bomb-esit.ini",
        "ie3spark.ini", "ie3spark-esit.ini",
    };
    std::string saved_name = to_lower_ascii(saved_path.filename().string());
    bool is_ie3 = false;
    for (const char *s : kSiblings)
        if (saved_name == s) is_ie3 = true;
    if (!is_ie3) return;
    const std::filesystem::path dir = saved_path.parent_path();
    std::error_code ec;
    for (const char *name : kSiblings) {
        if (saved_name == name) continue;
        std::filesystem::path sibling = dir / name;
        if (!std::filesystem::is_regular_file(sibling, ec)) continue;
        IniFile other;
        const safe_file::State found = other.load_kept(sibling, false); // a slider's every step comes here
        if (found == safe_file::State::Missing || found == safe_file::State::Lost) continue;
        other.set("ui", "button_icons", v.button_icons);
        store_accessibility(other, v);
        other.set("keyboard", "by_position", v.keys_by_position ? "true" : "false");
        for (const DefaultBinding &b : kDefaultBindings) {
            if (auto it = v.keyboard.find(b.name); it != v.keyboard.end())
                other.set("keyboard", b.name, join_binding_list(it->second));
            if (auto it = v.gamepad.find(b.name); it != v.gamepad.end())
                other.set("gamepad", b.name, join_binding_list(it->second));
        }
        other.set("gamepad", "by_label", v.pad_by_label ? "true" : "false");
        other.set("gamepad", "cursor_stick", v.cursor_stick);
        other.set("gamepad", "cursor_speed", std::to_string(std::clamp(v.cursor_speed, 1, 10)));
        other.set("gamepad", "cursor_acceleration", v.cursor_acceleration ? "true" : "false");
        other.set("gamepad", "rumble", v.rumble);
        other.save(sibling);
    }
}

} // namespace frontend
