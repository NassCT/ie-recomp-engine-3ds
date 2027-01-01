// SDL3 frontend: the launcher, then one window with both screens (stacked or one large),
// keyboard, controller and mouse-as-touch input with the user's bindings, and audio output.
//
// Rendering is done by the software PICA200 rasterizer into guest memory; this side only
// uploads the two finished 400x240/320x240 images each frame, so SDL_Renderer on whichever
// backend the platform prefers (Metal, D3D, Vulkan, OpenGL) is all that is needed.
#include "accessibility.h"
#include "match_marker_geometry.h"
#include "achievements.h"
#include "audio/audio_pacer.h"
#include "audio/sound_stretch.h"
#include "audio/audio_telemetry.h"
#include "auto_res_feeder.h"
#include "benchmark.h"
#include "comfort.h"
#include "discord.h"
#include "dump.h"
#include "frontend.h"
#include "game/button_play_hook.h"
#include "game/dialogue_view_hook.h"
#include "game/field_menu.h"
#include "game/game_settings.h"
#include "game/ground_marks_hook.h"
#include "game/match_ai.h"
#include "game/match_hide.h"
#include "game/pages.h"
#include "game/text_speed.h"
#include "game/save_store.h"
#include "go_screens.h"
#include "goal_replay.h"
#include "photo_look.h"
#include "resume_file.h"
#include "on_screen.h"
#include "savestate.h"
#include "games.h"
#include "handoff.h"
#include "hle/cro.h"
#include "hle/fs.h"
#include "ie_config.h"
#include "launcher.h"
#include "control_art.h"
#include "pause_menu.h"
#include "pause_menu_kit.h"
#include "perf_warning.h"
#include "second_window.h"
#include "speedrun_game.h"
#include "ui/ui_lang.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "saves.h"
#include "page_surround.h"
#include "map_sides.h"
#include "game/map_page.h"
#include "picture_fade.h"
#include "screen_layout.h"
#include "phone_controls.h"
#include "phone_words.h"
#include "phone_lifecycle.h"
#include "phone_pad_skin.h"
#include "video/letters.h"
#include "android_haptic.h"
#include "session.h"
#include "settings.h"
#include "pad_holds.h"
#include "rumble.h"
#include "stylus_cursor.h"
#include "video/gpu/card_loss.h"
#include "video/gpu/empty_picture.h"
#include "video/gpu/gpu.h"
#include "video/post/post.h"
#include "video/gx_capture.h"
#include "video/pica.h"
#include "video/sky_effort.h"
#include "video/res_auto.h"
#include "video/soft_shadows.h"
#include "video/target_classify.h"
#include "video/upscale.h"
#include "platform.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace frontend {

// SDL_RenderReadPixels, but not once the graphics card is lost: SDL (3.4.18) then waits for a fence it never got, and crashes
static SDL_Surface *read_window(SDL_Renderer *r, const SDL_Rect *rect) {
    return pica::gpu::lost() ? nullptr : SDL_RenderReadPixels(r, rect);
}
namespace {

// The window's icon is the cartridge's own (its SMDH), like the DS engine does with the cartridge
// banner; without it the system shows a generic program icon. The windows are made before the game
// thread opens the dump, so the icon is read from the dump file itself (load_cartridge_icon) once
// the game is known, and set on the windows then and on any window made later.
std::vector<uint8_t> cartridge_icon_rgba; // 48 x 48 RGBA; empty until load_cartridge_icon

void set_cartridge_icon(SDL_Window *window) {
    if (!window || cartridge_icon_rgba.empty()) return;
    SDL_Surface *icon = SDL_CreateSurfaceFrom(48, 48, SDL_PIXELFORMAT_RGBA32, cartridge_icon_rgba.data(), 48 * 4);
    if (!icon) return;
    const bool set = SDL_SetWindowIcon(window, icon); // SDL copies the pixels
    SDL_DestroySurface(icon);
    LOG("window: cartridge icon %s (48 x 48, window %u)", set ? "set" : "refused by the system",
        unsigned(SDL_GetWindowID(window)));
}

void load_cartridge_icon(const std::string &path) {
    cartridge_icon_rgba = path.empty() ? std::vector<uint8_t>{} : smdh_large_icon_rgba(peek_smdh(path));
    if (cartridge_icon_rgba.empty()) LOG("window: this dump has no cartridge icon; the program icon stays");
}

constexpr int WIDTHS[2] = {TOP_WIDTH, BOTTOM_WIDTH};
constexpr int CIRCLE_MAX = 156;

std::mutex frame_lock;
std::vector<uint8_t> frames[2] = {std::vector<uint8_t>(TOP_WIDTH * SCREEN_HEIGHT * 4),
                                  std::vector<uint8_t>(BOTTOM_WIDTH * SCREEN_HEIGHT * 4)};
int frame_width[2] = {TOP_WIDTH, BOTTOM_WIDTH}, frame_height[2] = {SCREEN_HEIGHT, SCREEN_HEIGHT};
// frames rendered on the GPU: the texture to show instead of `frames`
SDL_GPUTexture *gpu_frame[2] = {nullptr, nullptr};
bool frame_solid_black[2] = {false, false};
// Inazuma Eleven GO: what its bottom screen holds (go_screens.h), read from the pictures only when asked for
std::atomic<bool> go_watched{false};
// 1: nothing to touch, 2: nothing at all, 4: a film's words, 8: no sentence among them, 16: to touch anywhere, 32: the
// two screens are one picture, 64: « Next » to touch
std::atomic<uint8_t> go_bottom{0};
uint8_t go_top[go_screens::kAcross * go_screens::kDown * 4]; // the top screen's places, on the game's thread
void go_top_seen(const uint8_t *places) { std::memcpy(go_top, places, sizeof go_top); }
void go_bottom_seen(const uint8_t *places) {
    const go_screens::Look look = go_screens::look(places);
    const bool was = go_bottom.load(std::memory_order_relaxed) & 32;
    const bool one = !look.behind && (go_screens::one_picture(go_top, places) || (was && go_screens::still_one_picture(places)));
    go_bottom.store(uint8_t(look.behind | (look.empty << 1) | (look.words << 2) | (look.silent << 3) | (look.anywhere << 4) |
                            (one << 5) | (look.next << 6)),
                    std::memory_order_relaxed);
}
bool frame_dirty[2] = {false, false};

std::mutex input_lock;
Input current_input;

// the last place found (current_place), and a savestate picture the window has to take
std::mutex place_lock;
std::string last_place;
std::mutex thumbnail_lock;
std::string pending_thumbnail;
int pending_thumbnail_screen = 0;
std::atomic<int> big_screen{-1}; // the window's large screen (0 top, 1 bottom), -1 with no window

// NTR_MATCH_DIFFICULTY (as on the DS engine) wins over the setting: to compare the levels.
void set_match_difficulty(const std::string &chosen) {
    static const char *const forced = std::getenv("NTR_MATCH_DIFFICULTY");
    const int level = game::match_ai::level_from_text(forced ? forced : chosen);
    if (game::match_ai::level.exchange(level) != level)
        LOG("[match] difficulty %s", level == 3 ? "legend" : level == 2 ? "expert" : level == 1 ? "hard" : "normal");
}

// Whose screens the game shows ([video] interface). NTR_INTERFACE wins, for a script or a comparison: it is not saved.
void set_screens(const std::string &chosen) {
    static const char *const forced = std::getenv("NTR_INTERFACE");
    const std::string shown = forced ? forced : chosen;
    const bool on = shown == "native" || shown == "new";
    if (game::button_play::native_match.exchange(on) != on) LOG("[screens] our own: %s", on ? "on" : "off");
}

// The game's letters: the console's pixels (ds), the same letters as clean outlines (game_hd), or the menus' (sharp).
// NTR_TEXT_FONT wins, as above.
std::string text_font(const Settings &s) {
    static const char *const forced = std::getenv("NTR_TEXT_FONT");
    return forced && *forced ? forced : s.text_font;
}
void set_pictures(const Settings &s) {
    const std::string font = text_font(s);
    pica::set_text_look(font == "game_hd" ? pica::TextLook::Game : font == "sharp" ? pica::TextLook::Sharp : pica::TextLook::Console);
    pica::set_redrawn_textures(s.hd_textures);
}

// Where the automatic 3D resolution starts. The letters and the HD textures are drawn with the 3D: they start at the
// size nearest to a 1080p window's, and a PC that does not keep up goes down from there. Without a graphics card that
// can draw the game, the processor draws it all, the console's letters too: at the console's size first, and more if
// it has the time.
constexpr int kSharpLettersScale = 4;
int auto_start_scale(const Settings &s) {
    if (!pica::gpu::active()) return 1;
    return s.hd_textures || text_font(s) != "ds" ? kSharpLettersScale : pica::AutoResolution::kStartScale;
}

void set_current_place(const std::string &place) {
    {
        std::lock_guard lk(place_lock);
        last_place = place;
    }
    pause_menu::set_place(place);
}

// writes RGBA pixels as a PNG on the side (encoding takes a few milliseconds)
void write_png_async(std::vector<uint8_t> rgba, int w, int h, std::string path) {
    std::thread([rgba = std::move(rgba), w, h, path = std::move(path)]() mutable {
        SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba.data(), w * 4);
        if (!s || !SDL_SavePNG(s, path.c_str())) LOG("state: picture %s not written", path.c_str());
        if (s) SDL_DestroySurface(s);
    }).detach();
}

void (*game_start)(const char *dump);
std::string gpu_description; // the GPU in use, for the log and the launcher
std::string game_path;

// YW2_DUMP_FRAMES=<dir>[:every[:from-to]]: saves screens as PNG (for headless testing); only those frames, if given
struct FrameDump {
    std::string dir;
    int every = 60, from = 0, to = 0x7FFFFFFF;
    int count[2] = {0, 0};

    FrameDump() {
        const char *env = std::getenv("YW2_DUMP_FRAMES");
        if (!env || !*env) return;
        dir = env;
        if (const auto colon = dir.rfind(':'); colon != std::string::npos && colon > 1 && std::sscanf(dir.c_str() + colon + 1, "%d-%d", &from, &to) == 2)
            dir.resize(colon);
        else from = 0, to = 0x7FFFFFFF;
        if (auto colon = dir.rfind(':'); colon != std::string::npos && colon > 1) {
            every = std::max(1, std::atoi(dir.c_str() + colon + 1));
            dir.resize(colon);
        }
    }

    void frame(int screen, const uint8_t *rgba, int width, int height) {
        if (dir.empty()) return;
        int n = count[screen]++;
        if (n % every || n < from || n > to) return;
        SDL_Surface *s = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32,
                                               const_cast<uint8_t *>(rgba), width * 4);
        if (!s) return;
        std::string path = dir + "/" + (screen ? "bottom_" : "top_") + std::to_string(n / every) + ".png";
        if (!SDL_SavePNG(s, path.c_str())) {
            if (log_cfg::diagnostic) LOG("frame dump: %s (%s)", path.c_str(), SDL_GetError());
            else LOG("frame dump: skipped %s", path.c_str());
        }
        SDL_DestroySurface(s);
    }
} frame_dump;

// 64-bit FNV-1a of a screen's RGBA bytes: the frame hashes of checkpoints and of YW2_CONTROL
uint64_t screen_hash(const uint8_t *rgba, size_t size) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < size; i++) h = (h ^ rgba[i]) * 0x100000001b3ull;
    return h;
}

// YW2_FRAME_HASHES=<file>[:every]: writes "<screen> <frame> <hash>" for every `every`th frame of
// each screen (default 300), a 64-bit FNV-1a of its pixels: checkpoints to compare runs against
// after a change (regression checks)
struct FrameHashes {
    std::FILE *out = nullptr;
    int every = 300;
    int count[2] = {0, 0};

    FrameHashes() {
        const char *env = std::getenv("YW2_FRAME_HASHES");
        if (!env || !*env) return;
        std::string path = env;
        if (auto colon = path.rfind(':'); colon != std::string::npos && colon > 1) {
            every = std::max(1, std::atoi(path.c_str() + colon + 1));
            path.resize(colon);
        }
        out = std::fopen(path.c_str(), "w");
        if (!out) LOG("frame hashes: can't write %s", path.c_str());
    }

    void frame(int screen, const uint8_t *rgba, int width, int height) {
        if (!out) return;
        int n = count[screen]++;
        if (n % every) return;
        uint64_t h = screen_hash(rgba, size_t(width) * size_t(height) * 4);
        std::fprintf(out, "%s %d %016llx\n", screen ? "bottom" : "top", n, (unsigned long long)h);
        std::fflush(out);
    }
} frame_hashes;

// YW2_CAPTURE_TITLE=<file.png> (headless): finds the game's title screen and saves it, for the
// launcher's cards. The games open with logos (plain) and then their opening movie (colourful),
// which a press skips to the title screen. So: wait until the screen has been colourful for a
// second, press A once, and save the first colourful frame 6 s later (the title, its logo landed). A game
// that shows its title before any movie opens the title's menu with that press, below the title.
// Exit status 2 if nothing colourful showed up in 90 s
struct TitleCapture {
    static constexpr int EVERY = 30, SETTLE = 360, GIVE_UP = 90 * 60;
    std::string path;
    int colourful_for = 0;  // samples in a row
    int pressed_at = -1;    // the frame A went down
    TitleCapture() {
        if (const char *env = std::getenv("YW2_CAPTURE_TITLE")) path = env;
    }
    bool on() const { return !path.empty(); }

    void press(int frame, Input &in) const {
        if (on() && pressed_at >= 0 && frame < pressed_at + 10) in.buttons |= BTN_A;
    }

    // colourful and not plain: enough saturation and contrast over a sample of pixels
    static bool colourful(const uint8_t *rgba, size_t pixels) {
        double sat = 0, lum = 0, lum2 = 0;
        size_t n = 0;
        for (size_t i = 0; i < pixels; i += 7, n++) {
            const uint8_t *p = rgba + i * 4;
            int hi = std::max({p[0], p[1], p[2]}), lo = std::min({p[0], p[1], p[2]});
            double l = (p[0] * 0.3 + p[1] * 0.59 + p[2] * 0.11) / 255.0;
            sat += hi ? double(hi - lo) / hi : 0, lum += l, lum2 += l * l;
        }
        double mean = lum / double(n), var = lum2 / double(n) - mean * mean;
        return sat / double(n) > 0.25 && var > 0.01;
    }

    void frame(int top_frame, const uint8_t *rgba, int width, int height) {
        if (!on()) return;
        if (top_frame > GIVE_UP) {
            LOG("title capture: no title screen reached");
            hle::fs::flush_all();
            flush_audio();
            std::fflush(nullptr);
            std::_Exit(2);
        }
        if (top_frame % EVERY) return;
        bool bright = colourful(rgba, size_t(width) * height);
        if (pressed_at < 0) { // waiting for the movie
            colourful_for = bright ? colourful_for + 1 : 0;
            if (colourful_for >= 2) pressed_at = top_frame;
            return;
        }
        if (top_frame < pressed_at + SETTLE || !bright) return;
        SDL_Surface *s = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t *>(rgba), width * 4);
        bool saved = s && SDL_SavePNG(s, path.c_str());
        if (s) SDL_DestroySurface(s);
        LOG("title capture: %s at frame %d", saved ? "saved" : "could not save", top_frame);
        hle::fs::flush_all();
        flush_audio();
        std::fflush(nullptr);
        std::_Exit(saved ? 0 : 1);
    }
} title_capture;

// YW2_PRESS=<button>@<frame>[,...]: holds a button for 10 frames at a top-screen frame
// number (buttons: a b x y l r start select up down left right, cup cdown cleft cright for the
// circle pad, or touch:X:Y for a tap on the bottom screen), for unattended testing
struct InputScript {
    struct Press {
        uint32_t button;
        int frame;
        int touch_x = -1, touch_y = -1;
        int16_t cx = 0, cy = 0; // circle pad
    };
    std::vector<Press> presses;

    InputScript() {
        const char *env = std::getenv("YW2_PRESS");
        if (!env) return;
        static const std::pair<const char *, uint32_t> names[] = {
            {"a", BTN_A},       {"b", BTN_B},         {"x", BTN_X},       {"y", BTN_Y},
            {"l", BTN_L},       {"r", BTN_R},         {"start", BTN_START}, {"select", BTN_SELECT},
            {"up", BTN_UP},     {"down", BTN_DOWN},   {"left", BTN_LEFT}, {"right", BTN_RIGHT},
        };
        std::string spec = env;
        size_t pos = 0;
        while (pos < spec.size()) {
            size_t end = spec.find(',', pos);
            if (end == std::string::npos) end = spec.size();
            std::string item = spec.substr(pos, end - pos);
            pos = end + 1;
            size_t at = item.find('@');
            if (at == std::string::npos) continue;
            std::string name = item.substr(0, at);
            int frame = std::atoi(item.c_str() + at + 1);
            if (name.rfind("touch:", 0) == 0) {
                int x = 0, y = 0;
                if (std::sscanf(name.c_str() + 6, "%d:%d", &x, &y) == 2) presses.push_back({0, frame, x, y});
                continue;
            }
            static const std::pair<const char *, std::pair<int, int>> circle[] = {
                {"cup", {0, 1}}, {"cdown", {0, -1}}, {"cleft", {-1, 0}}, {"cright", {1, 0}}};
            for (auto &[n, d] : circle)
                if (name == n) presses.push_back({0, frame, -1, -1, int16_t(d.first * CIRCLE_MAX), int16_t(d.second * CIRCLE_MAX)});
            for (auto &[n, bit] : names)
                if (name == n) presses.push_back({bit, frame});
        }
    }

    void apply(int frame, Input &in) const {
        for (const Press &p : presses) {
            if (frame < p.frame || frame >= p.frame + 10) continue;
            in.buttons |= p.button;
            if (p.cx || p.cy) in.circle_x = p.cx, in.circle_y = p.cy;
            if (p.touch_x >= 0) in.touching = true, in.touch_x = uint16_t(p.touch_x), in.touch_y = uint16_t(p.touch_y);
        }
    }
} input_script;

std::atomic<int> game_frames{0}; // top-screen frames the game drew (buffer swaps)
uint64_t input_samples = 0;       // HID updates read (input_lock)

// SIGINT / SIGTERM: the session ends cleanly ("terminated by signal")
volatile std::sig_atomic_t termination_requested = 0;
void on_termination(int) { termination_requested = 1; }

// the guest threads, as "[dump]" lines (the watchdog's report)
void log_guest_threads() {
    std::FILE *tmp = std::tmpfile();
    if (!tmp) return;
    kernel::dump_threads(tmp);
    std::rewind(tmp);
    char line[512];
    while (std::fgets(line, sizeof line, tmp)) {
        size_t n = std::strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        LOG("[dump] %s", line);
    }
    std::fclose(tmp);
}

// The save the game reads (empty for a new game). GO writes its header at first boot,
// but only a real save creates game.ie4; the two files belong together.
std::filesystem::path game_save_file(uint64_t program_id) {
    std::error_code ec;
    const std::filesystem::path dir = save_folder(program_id);
    if (const KnownDump *d = find_dump(program_id); d && std::strcmp(d->game, "iego") == 0) {
        const auto game = dir / "game.ie4", head = dir / "head.ie4";
        if (std::filesystem::is_regular_file(game, ec) && !ec && std::filesystem::file_size(game, ec) > 0 && !ec &&
            std::filesystem::is_regular_file(head, ec) && !ec && std::filesystem::file_size(head, ec) > 0 && !ec)
            return game;
        return {};
    }
    for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
        const std::string name = e.path().filename().string();
        if (e.is_regular_file(ec) && achievements::is_ie3_save_filename(name)) return e.path();
    }
    return {};
}

// starts the session's log and records (session.h), once the game is about to run here
void start_session(uint64_t program_id, bool is_headless) {
    const char *bench_env = std::getenv("YW2_BENCHMARK");
    const bool scripted = is_scripted_input() || std::getenv("NTR_REPLAY") || is_benchmark_cli() ||
                          (bench_env && *bench_env && std::strcmp(bench_env, "0") != 0);
    const bool player = !is_headless && !scripted;
    const char *record_env = std::getenv("NTR_RECORD");
    session::Options o;
    o.logs = session::logs_dir(platform::data_dir());
    o.tracked = player;
    o.record = player || (record_env && *record_env && std::strcmp(record_env, "0") != 0);
    o.watchdog = true;
    if (is_headless) o.stall_ms = 30000; // a script on a busy machine: only a real stop is worth its lines
    std::filesystem::path exe_dir;
    if (const char *base = SDL_GetBasePath(); base && *base) exe_dir = std::filesystem::path(base);
#ifdef CLOCKWORK_VERSION
    o.version = session::build_version(exe_dir, CLOCKWORK_VERSION);
#else
    o.version = session::build_version(exe_dir);
#endif
    game::install_save_store(o.version);
#ifdef CLOCKWORK_COMMIT
    o.version += " (" CLOCKWORK_COMMIT ")";
#endif
    // these sit on Inazuma Eleven 3's own code addresses: never on another game's
    if (const KnownDump *d = find_dump(program_id); !d || std::strcmp(d->game, "ie3") == 0) {
        game::dialogue_view::install();
        game::pages::install();
        game::button_play::install();
        game::match_hide::install();
    }
    if (o.tracked) {
        const char *stem = ie_stem(program_id);
        session::info("game", stem ? stem : "ie3");
    }
    session::begin(o);
    session::set_dump(log_guest_threads);
    const std::filesystem::path save = game_save_file(program_id);
    if (o.tracked) {
        std::error_code ec;
        std::filesystem::path rel = save.empty() ? save : std::filesystem::relative(save, platform::data_dir(), ec);
        const bool inside = !save.empty() && !ec && !rel.empty() && rel.begin()->string() != "..";
        session::info("save", save.empty() ? std::string("new game")
                                           : (inside ? rel.generic_string() : save.filename().string()));
    }
    session::replay_initial_save(save);
    if (const char *replay = std::getenv("NTR_REPLAY"); replay && *replay) {
        if (session::load_recording(replay)) LOG("[session] replaying %s", replay);
        else LOG("[session] NTR_REPLAY: cannot read %s", replay);
    }
    savestate::set_event_hook([](savestate::Event what, int slot) {
        switch (what) {
        case savestate::Event::Saved: session::savestate(true, slot); break;
        case savestate::Event::Loaded: session::savestate(false, slot); break;
        case savestate::Event::RewindHeld:
            session::event("rewind (the input recording ends here)");
            session::replay_finish("the player rewound");
            break;
        case savestate::Event::RewindReleased: session::event("rewind released"); break;
        }
    });
    if (!std::getenv("YW2_PROFILE")) {
        std::signal(SIGINT, on_termination);
        std::signal(SIGTERM, on_termination);
    }
    LOG("[session] log %s", session::id().c_str());
}

// YW2_CONTROL=<dir>: input driven step by step from outside, for unattended play. Lines appended to
// <dir>/cmd run in order: "hold <buttons> <frames>" (buttons joined by +: a b x y l r start select
// up down left right, cup cdown cleft cright), "tap <x> <y> <frames>" (bottom screen; x beyond 0-319 is beside it, in widescreen), "wait <frames>",
// "shot <name>" (the window, or both screens with no window, as <dir>/<name>.png) and "log <text>"
// (a marker in the log). Frames are VBlanks (60 a second); with a "g" after the number
// ("tap 50 80 3g") they are frames the game drew, which is what its menus count: a slow machine
// draws fewer of them a second. Two more, for scripts that check where the game is (with no
// window, where the screens are exact):
// - "until <top|bottom> <hash> <frames>" waits until that screen's hash (as in YW2_FRAME_HASHES)
//   is the one given, for at most <frames>;
// - "mark <name>" writes "<name> <frame> <top hash> <bottom hash>" to <dir>/marks, as does an
//   "until" that times out ("timeout:<hash> ...");
// - "until?" is the same wait, but a time-out is no failure: the lines that follow and start with
//   "? " run only when the last "until?" timed out (to tap again when a tap came too early).
// "wshot <name>" saves the window as shown, our overlays included.
// "photo <name>" takes a photo of the photo mode (NTR_PHOTO_REPLAY=1, with a window).
// "menu <page> <name>" opens the pause menu on a page (NTR_UI_PAGE's names) and saves the window as <name>.png.
// "poke <hex address> <hex byte>" writes a byte of the game's memory (a speedrun is assisted from then on).
// "draw 0" stops drawing the game's pictures (a script plays several times faster), "draw 1" draws again: wait
// a few game frames before a "shot".
// "console": the picture of the 3DS, or ours again, as F10 does (NTR_TRIALS=1, with a window).
// "ff <frames> [speed]" holds fast forward (speed 2 to 10, 4 by default; with no window only the
// game's clock runs faster) and "rewind <frames>" holds rewind.
// <dir>/status says how many lines are done, the VBlank and the game frame.
std::atomic<bool> console_look_asked{false}; // the console's picture, or the settings' again: for the next picture of the window
std::atomic<bool> headless{false};
struct Control {
    std::filesystem::path dir;
    std::mutex lock;
    Input held;
    bool rewinding = false; // "rewind <frames>": the rewind shortcut held
    std::atomic<int> fast_forward{0}; // "ff <frames> [speed]": the fast-forward shortcut held (its speed, 0: off)
    std::vector<std::string> lines;
    size_t next = 0, read_bytes = 0;
    int until = -1;            // the frame the current hold or wait ends at
    bool until_game = false;   // ... counted in game frames instead of VBlanks
    int until_screen = -1;     // "until": the screen, the hash and the last VBlank to wait for
    uint64_t until_hash = 0;
    bool until_soft = false;   // "until?"
    bool reached = true;       // the last "until?" saw its screen

    // "<n>" or "<n>g" after the first `skip` words of a line: sets the end of a hold or wait
    bool set_until(const std::string &line, int skip, int frame) {
        size_t pos = 0;
        for (int i = 0; i <= skip; i++) {
            pos = line.find_first_not_of(' ', pos);
            if (i < skip) pos = line.find(' ', pos);
            if (pos == std::string::npos) return false;
        }
        char *end = nullptr;
        long n = std::strtol(line.c_str() + pos, &end, 10);
        if (end == line.c_str() + pos) return false;
        until_game = *end == 'g';
        until = int(n) + (until_game ? game_frames.load() : frame);
        return true;
    }
    std::string pending_shot;
    // "menu <page> <name>": the pause menu opened on that page (NTR_UI_PAGE's names), saved as
    // <dir>/<name>.png a few frames later, then closed (screenshots of the menu during play)
    std::string menu_page, menu_name;
    // "photo <name>": a photo of the photo mode, now, with the look and view of NTR_PHOTO_LOOK and NTR_PHOTO_VIEW
    std::string photo_file;
    // "wshot <name>": the window as shown, our overlays included (the speedrun timer, notices)
    std::string window_shot;

    Control() {
        if (const char *env = std::getenv("YW2_CONTROL")) dir = env;
    }
    explicit operator bool() const { return !dir.empty(); }

    static Input parse_buttons(const std::string &spec) {
        static const std::pair<const char *, uint32_t> names[] = {
            {"a", BTN_A},       {"b", BTN_B},         {"x", BTN_X},       {"y", BTN_Y},
            {"l", BTN_L},       {"r", BTN_R},         {"start", BTN_START}, {"select", BTN_SELECT},
            {"up", BTN_UP},     {"down", BTN_DOWN},   {"left", BTN_LEFT}, {"right", BTN_RIGHT},
        };
        Input in;
        size_t pos = 0;
        while (pos <= spec.size()) {
            size_t end = spec.find('+', pos);
            if (end == std::string::npos) end = spec.size();
            std::string n = spec.substr(pos, end - pos);
            pos = end + 1;
            for (auto &[name, bit] : names)
                if (n == name) in.buttons |= bit;
            if (n == "cup") in.circle_y = CIRCLE_MAX;
            if (n == "cdown") in.circle_y = -CIRCLE_MAX;
            if (n == "cleft") in.circle_x = -CIRCLE_MAX;
            if (n == "cright") in.circle_x = CIRCLE_MAX;
        }
        return in;
    }

    void apply(Input &in) {
        std::lock_guard lk(lock);
        in.buttons |= held.buttons;
        if (held.circle_x || held.circle_y) in.circle_x = held.circle_x, in.circle_y = held.circle_y;
        if (held.touching) in.touching = true, in.touch_x = held.touch_x, in.touch_y = held.touch_y, in.touch_beside = held.touch_beside;
    }

    // each window frame (headless: each game frame): reads new commands, advances them, takes a due
    // screenshot with `shoot`
    void mark(const std::string &name, int frame, uint64_t top, uint64_t bottom) {
        if (std::FILE *f = std::fopen((dir / "marks").string().c_str(), "a")) {
            std::fprintf(f, "%s %d %016llx %016llx\n", name.c_str(), frame, (unsigned long long)top,
                         (unsigned long long)bottom);
            std::fclose(f);
        }
    }

    // `hash(screen)`: the hash of what a screen shows now
    template <typename Shoot, typename Hash> void tick(int frame, Shoot &&shoot, Hash &&hash) {
        if (std::ifstream f{dir / "cmd", std::ios::binary}) {
            f.seekg(0, std::ios::end);
            size_t size = size_t(f.tellg());
            if (size > read_bytes) {
                std::string text(size - read_bytes, '\0');
                f.seekg(std::streamoff(read_bytes));
                f.read(text.data(), std::streamsize(text.size()));
                size_t last = text.rfind('\n');
                if (last != std::string::npos) {
                    read_bytes += last + 1;
                    size_t pos = 0;
                    while (pos <= last) {
                        size_t end = text.find('\n', pos);
                        lines.push_back(text.substr(pos, end - pos));
                        pos = end + 1;
                    }
                }
            }
        }
        bool changed = false;
        while (true) {
            if (until_screen >= 0) {
                if (hash(until_screen) == until_hash) {
                    LOG("control: reached %016llx at frame %d", (unsigned long long)until_hash, frame);
                    reached = true;
                } else if (frame < until) {
                    break;
                } else if (until_soft) {
                    reached = false;
                } else {
                    char name[32];
                    std::snprintf(name, sizeof name, "timeout:%016llx", (unsigned long long)until_hash);
                    mark(name, frame, hash(0), hash(1));
                    LOG("control: %s at frame %d", name, frame);
                }
                until_screen = -1, until = -1, changed = true;
            }
            if (until >= 0 && (until_game ? game_frames.load() : frame) < until) break;
            if (until >= 0) {
                std::lock_guard lk(lock);
                held = {}, until = -1, changed = true;
                rewinding = false;
                if (fast_forward.load() && headless.load(std::memory_order_acquire)) kernel::set_speed(1);
                fast_forward = 0;
            }
            if (next >= lines.size()) break;
            std::string line = lines[next++];
            changed = true;
            if (line.rfind("? ", 0) == 0) {
                if (reached) continue;
                line.erase(0, 2);
            }
            char word[16] = {}, arg[64] = {};
            int a = 0, b = 0;
            if (std::sscanf(line.c_str(), "%15s", word) != 1) continue;
            std::string w = word;
            if (w == "hold" && std::sscanf(line.c_str(), "%*s %63s", arg) == 1 && set_until(line, 2, frame)) {
                std::lock_guard lk(lock);
                held = parse_buttons(arg);
            } else if (w == "tap" && std::sscanf(line.c_str(), "%*s %d %d", &a, &b) == 2 && set_until(line, 3, frame)) {
                std::lock_guard lk(lock);
                held = {}, held.touching = true, held.touch_x = uint16_t(std::clamp(a, 0, 319)), held.touch_y = uint16_t(b);
                held.touch_beside = int16_t(std::clamp(a - held.touch_x, -120, 120));
            } else if (w == "finger" && std::getenv("NTR_PHONE_CONTROLS")) {
                // Desktop phone integration tests inject actual SDL finger
                // events, never the game's input structure. x/y are normalized.
                char action[16] = {};
                unsigned long long id = 0;
                float x = 0, y = 0;
                if (std::sscanf(line.c_str(), "%*s %15s %llu %f %f", action, &id, &x, &y) == 4 &&
                    std::isfinite(x) && std::isfinite(y) && x >= 0 && x <= 1 && y >= 0 && y <= 1) {
                    SDL_Event event{};
                    if (std::strcmp(action,"down")==0) event.type=SDL_EVENT_FINGER_DOWN;
                    else if (std::strcmp(action,"move")==0) event.type=SDL_EVENT_FINGER_MOTION;
                    else if (std::strcmp(action,"up")==0) event.type=SDL_EVENT_FINGER_UP;
                    else if (std::strcmp(action,"cancel")==0) event.type=SDL_EVENT_FINGER_CANCELED;
                    if (event.type) {
                        event.tfinger.touchID=SDL_TouchID(1);
                        event.tfinger.fingerID=SDL_FingerID(id);
                        event.tfinger.x=x; event.tfinger.y=y;
                        if (!SDL_PushEvent(&event)) LOG("control: finger event refused (%s)", SDL_GetError());
                    }
                }
            } else if (w == "wait" && set_until(line, 1, frame)) {
            } else if (unsigned long long h; (w == "until" || w == "until?") &&
                                             std::sscanf(line.c_str(), "%*s %63s %llx %d", arg, &h, &a) == 3) {
                until_screen = std::string(arg) == "bottom" ? 1 : 0, until_hash = h, until = frame + a;
                until_soft = w == "until?";
            } else if (w == "mark" && std::sscanf(line.c_str(), "%*s %63s", arg) == 1) {
                mark(arg, frame, hash(0), hash(1));
            } else if (w == "log") {
                LOG("control: %s", line.c_str() + std::min<size_t>(line.size(), 4));
            } else if (w == "shot" && std::sscanf(line.c_str(), "%*s %63s", arg) == 1) {
                shoot((dir / (std::string(arg) + ".png")).string());
            } else if (w == "state" && std::sscanf(line.c_str(), "%*s %63s %d", arg, &a) == 2) {
                // "state save N" / "state load N": a savestate slot, as the shortcuts do
                if (std::string(arg) == "save") savestate::request_save(a);
                else if (std::string(arg) == "load") savestate::request_load(a);
                // "state keep MS": what the phone does when it puts the game away
                else if (std::string(arg) == "keep") std::thread([a] { savestate::resume_keep(a); }).detach();
            } else if (w == "rewind" && set_until(line, 1, frame)) {
                std::lock_guard lk(lock);
                held = {}, rewinding = true;
            } else if (w == "ff" && set_until(line, 1, frame)) {
                // with a window the main loop fast-forwards as the shortcut does (at this speed);
                // with none, only the game's clock runs faster (there are no presents to skip)
                int sp = 0;
                if (std::sscanf(line.c_str(), "%*s %*s %d", &sp) != 1) sp = kFastForwardDefault;
                std::lock_guard lk(lock);
                held = {}, fast_forward.store(clamp_fast_forward_speed(sp));
                if (headless.load(std::memory_order_acquire)) kernel::set_speed(fast_forward.load());
            } else if (w == "photo" && std::sscanf(line.c_str(), "%*s %63s", arg) == 1) {
                photo_file = (dir / (std::string(arg) + ".png")).string();
            } else if (w == "wshot" && std::sscanf(line.c_str(), "%*s %63s", arg) == 1) {
                window_shot = (dir / (std::string(arg) + ".png")).string();
            } else if (char name[64] = {};
                       w == "menu" && std::sscanf(line.c_str(), "%*s %63s %63s", arg, name) == 2) {
                menu_page = arg;
                menu_name = name;
            } else if (unsigned addr = 0, value = 0;
                       w == "poke" && std::sscanf(line.c_str(), "%*s %x %x", &addr, &value) == 2) {
                // "poke <hex address> <hex byte>": a byte of the game's memory written (tests, score
                // corrections); a speedrun is assisted from then on, as NTR_POKE does on DS
                if (mem::is_committed(addr & ~(mem::PAGE - 1))) {
                    *mem::ptr(addr) = uint8_t(value);
                    speedrun::assist("debug");
                    LOG("control: poke %08X = %02X", addr, value & 0xFF);
                }
            } else if (w == "scale" && std::sscanf(line.c_str(), "%*s %d", &a) == 1) {
                pica::set_resolution_scale(a);
            } else if (w == "draw" && std::sscanf(line.c_str(), "%*s %d", &a) == 1) {
                pica::set_draws(a != 0);
            } else if (w == "smooth" && std::sscanf(line.c_str(), "%*s %d", &a) == 1) {
                pica::set_smooth_textures(a != 0);
            } else if (char kind[32] = {}; w == "sky" && std::sscanf(line.c_str(), "%*s %63s %31s", arg, kind) == 2) {
                // "sky <hour> <weather>": the hidden trial's choices during play, as the settings name them
                if (trials_shown()) pica::set_daylight_mode(arg), pica::set_weather_mode(kind);
            } else if (w == "console") {
                console_look_asked.store(true, std::memory_order_relaxed);
            } else if (w == "drawlog" && std::sscanf(line.c_str(), "%*s %63s", arg) == 1) {
                pica::request_draw_log((dir / (std::string(arg) + "_draws.txt")).string());
            }
        }
        static int last_frame = -1000;
        if (changed || frame - last_frame >= 60) {
            last_frame = frame;
            std::ofstream st{dir / "status.tmp"};
            st << "done " << next << " of " << lines.size() << " frame " << frame << " game " << game_frames.load() << "\n";
            st.close();
            std::error_code ec;
            std::filesystem::rename(dir / "status.tmp", dir / "status", ec);
        }
    }
} control;
std::atomic<bool> rewind_key_held{false}; // the rewind shortcut (keyboard or controller)
std::atomic<int> top_frames{0};
std::atomic<bool> benchmark_cli_flag{false};

bool benchmark_requested_from_cli_or_env() {
    return benchmark_cli_flag.load(std::memory_order_acquire) ||
           benchmark_env_truthy(std::getenv("YW2_BENCHMARK")) ||
           benchmark_env_truthy(std::getenv("NTR_BENCHMARK"));
}

void log_benchmark_lines(const std::string &summary) {
    size_t pos = 0;
    while (pos < summary.size()) {
        size_t nl = summary.find('\n', pos);
        if (nl == std::string::npos) nl = summary.size();
        if (nl > pos) {
            const std::string line = summary.substr(pos, nl - pos);
            LOG("%s", line.c_str());
        }
        pos = nl + 1;
    }
}

struct HeadlessBenchmark {
    std::mutex lock;
    BenchmarkRunner runner;
    bool active = false;
    uint64_t last_serial = 0;

    void start_if_requested() {
        if (!benchmark_requested_from_cli_or_env()) return;
        std::lock_guard lk(lock);
        const BenchmarkConfig cfg = BenchmarkConfig::from_env();
        const int orig = std::clamp(pica::resolution_scale(), kBenchmarkMinScale, kBenchmarkMaxScale);
        const int first = runner.start(cfg, orig, false);
        runner.set_metadata("headless", "headless");
        pica::set_resolution_scale(first);
        last_serial = pica::take_frame_timing().serial;
        active = true;
        LOG("[bench] performance benchmark started (%zu scales, %u warmup + %u measured frames per scale)",
            runner.config().scales.size(), runner.config().warmup_frames, runner.config().measure_frames);
    }

    void on_top_frame() {
        if (!active) return;
        std::lock_guard lk(lock);
        if (!active || !runner.running()) return;
        const pica::FrameTiming ft = pica::take_frame_timing();
        const bool has_pica = (ft.serial != last_serial);
        last_serial = ft.serial;
        const double total_ms = has_pica ? (double(ft.work_ns) / 1e6) : 0.0;
        const double scaled_ms = has_pica ? (double(ft.scaled_ns) / 1e6) : 0.0;
        const int active_scale = has_pica ? ft.scale : pica::resolution_scale();
        const BenchmarkStep step = runner.record_frame(total_ms, scaled_ms, has_pica && ft.drew_3d, active_scale);
        if (step.phase_finished && !step.completed) {
            LOG("[bench] phase x%d finished: mean %.2f ms, p95 %.2f ms, within budget %.1f%% -> %s; switching to x%d",
                step.finished_phase.scale, step.finished_phase.mean_ms, step.finished_phase.p95_ms,
                step.finished_phase.within_budget_pct,
                step.finished_phase.sustainable ? "sustainable" : "over budget", step.next_scale);
        }
        if (step.completed) {
            active = false;
            pica::set_resolution_scale(step.next_scale);
            achievements::manager().unlock("benchmarker");
            const BenchmarkReport &report = runner.report();
            log_benchmark_lines(report.format_log_summary());
            const std::string &out_path = runner.config().output_json_path;
            if (!out_path.empty()) {
                if (write_benchmark_report_json(out_path, report)) {
                    LOG("[bench] report written to %s", out_path.c_str());
                } else {
                    LOG("[bench] skipped report output for path '%s'", out_path.c_str());
                }
            }
            end_session("benchmark complete");
            achievements::manager().shutdown();
            hle::fs::flush_all();
            flush_audio();
            std::fflush(nullptr);
            std::_Exit(0);
        } else if (step.scale_changed) {
            pica::set_resolution_scale(step.next_scale);
        }
    }
} headless_bench;

// Non-blocking background PNG writer for F12 screenshots so zlib encoding never stalls gameplay.
class ScreenshotWriter {
public:
    struct Item {
        std::filesystem::path path;
        SDL_Surface *surface = nullptr;
    };
    struct Job {
        std::filesystem::path dir;
        std::string base_name;
        std::vector<Item> items;
    };

    ~ScreenshotWriter() { flush_and_stop(); }

    void enqueue(Job job) {
        if (job.items.empty()) return;
        std::lock_guard lk(lock_);
        if (!started_) {
            started_ = true;
            stopping_ = false;
            worker_ = std::thread([this] { worker_loop(); });
        }
        queue_.push_back(std::move(job));
        cv_.notify_one();
    }

    // Drains any completed toast status for the main loop to display.
    bool take_toast(std::string &out) {
        std::lock_guard lk(toast_lock_);
        if (pending_toast_.empty()) return false;
        out = std::move(pending_toast_);
        pending_toast_.clear();
        return true;
    }

    void flush_and_stop() {
        std::thread to_join;
        {
            std::lock_guard lk(lock_);
            if (!started_) return;
            stopping_ = true;
            cv_.notify_all();
            to_join = std::move(worker_);
            started_ = false;
        }
        if (to_join.joinable()) to_join.join();
    }

private:
    void post_toast(std::string text) {
        std::lock_guard lk(toast_lock_);
        pending_toast_ = std::move(text);
    }

    void worker_loop() {
        for (;;) {
            Job job;
            {
                std::unique_lock lk(lock_);
                cv_.wait(lk, [&] { return stopping_ || !queue_.empty(); });
                if (queue_.empty() && stopping_) break;
                job = std::move(queue_.front());
                queue_.pop_front();
            }
            std::error_code ec;
            std::filesystem::create_directories(job.dir, ec);
            int written = 0;
            std::string first_name;
            for (Item &it : job.items) {
                if (!it.surface) continue;
                const std::string p = it.path.string();
                if (SDL_SavePNG(it.surface, p.c_str())) {
                    LOG("screenshot saved to %s", p.c_str());
                    if (first_name.empty()) first_name = it.path.filename().string();
                    written++;
                } else {
                    if (log_cfg::diagnostic) LOG("screenshot skipped for %s (%s)", p.c_str(), SDL_GetError());
                    else LOG("screenshot skipped for %s", p.c_str());
                }
                SDL_DestroySurface(it.surface);
                it.surface = nullptr;
            }
            if (written > 0) achievements::manager().unlock("photographer");
            if (written == 0) post_toast(ui::L("Could not save the screenshot"));
            else if (written == 1) post_toast(std::string(ui::L("Screenshot: ")) + first_name);
            else post_toast(std::string(ui::L("Screenshots: ")) + job.base_name + " (" + std::to_string(written) + ")");
        }
    }

    std::mutex lock_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::thread worker_;
    bool started_ = false;
    bool stopping_ = false;

    std::mutex toast_lock_;
    std::string pending_toast_;
} screenshot_writer;

// whether frames[screen] holds what the screen shows (frame_lock held)
bool has_pixels(int screen) {
    return !gpu_frame[screen] &&
           second_win::has_frame_pixels(frames[screen].size(), frame_width[screen], frame_height[screen]);
}

// the hash of what a screen shows (frame_lock held); 0 when only the GPU has it
uint64_t frame_hash(int screen) {
    if (!has_pixels(screen)) return 0;
    return screen_hash(frames[screen].data(), size_t(frame_width[screen]) * frame_height[screen] * 4);
}

// both screens as one PNG, the bottom one centred under the top one (frame_lock held)
void save_screens(const std::string &file) {
    int w = std::max(frame_width[0], frame_width[1]), h = frame_height[0] + frame_height[1];
    std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
    for (size_t i = 0; i < size_t(w) * h; i++) rgba[i * 4 + 3] = 255;
    for (int screen = 0; screen < 2; screen++) {
        if (!has_pixels(screen)) continue;
        int x0 = (w - frame_width[screen]) / 2, y0 = screen ? frame_height[0] : 0;
        for (int y = 0; y < frame_height[screen]; y++)
            std::memcpy(&rgba[(size_t(y0 + y) * w + x0) * 4], &frames[screen][size_t(y) * frame_width[screen] * 4],
                        size_t(frame_width[screen]) * 4);
    }
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba.data(), w * 4);
    if (!s || !SDL_SavePNG(s, file.c_str())) {
        if (log_cfg::diagnostic) LOG("control shot %s (%s)", file.c_str(), SDL_GetError());
        else LOG("control shot skipped for %s", file.c_str());
    }
    if (s) SDL_DestroySurface(s);
}

// audio: an SDL stream that resamples the DSP's 32728 Hz output to the device rate, paced by
// AudioPacer with 4-5 ms anti-click fades and a mirrored underrun tail.
// Lock order: audio_lock -> SDL_LockAudioStream(audio_stream). SDL's get callback runs with the
// stream lock held and NEVER acquires audio_lock.
SDL_AudioStream *audio_stream = nullptr;
constexpr int AUDIO_RATE = 32728;
audio::AudioPacer audio_pacer{audio::AudioPacer::target_for_latency(1, AUDIO_RATE), 1.0, AUDIO_RATE};
audio::telemetry::Window audio_diagnostic{AUDIO_RATE}; // protected by audio_lock, opt-in
audio::AudioHistory audio_history; // protected by SDL_LockAudioStream(audio_stream)
sound_stretch::Stretch audio_stretch;  // under the stream's lock
std::atomic<int> audio_underrun_samples{0};
bool audio_tail_played = true;         // protected by SDL_LockAudioStream(audio_stream)
bool audio_silenced = true;            // protected by SDL_LockAudioStream(audio_stream)
bool audio_gap = true;                 // protected by audio_lock
std::atomic<bool> audio_mono{false}; // read by the device's thread too
bool audio_paused = false;             // protected by audio_lock
bool audio_fast_forward = false;       // protected by audio_lock
bool audio_rewinding = false;          // protected by audio_lock: silent while rewind is held (as on DS)
bool audio_device_resumed = false;     // protected by audio_lock
int audio_latency_setting = 1;         // protected by audio_lock
uint32_t audio_device_events = 0;      // the output device changed format (audio_lock)
std::atomic<uint32_t> audio_starves{0}; // times the sound ran out, for the slowdown warning
std::atomic<uint32_t> audio_longer{0};  // times it was made longer not to run out (sound_stretch.h), for the same
int audio_period_min_queued = 1 << 30; // protected by audio_lock
uint64_t audio_last_log_ms = 0;        // protected by audio_lock
std::vector<int16_t> audio_work_buf;   // protected by audio_lock (persistent chunk scratch)
std::mutex audio_lock;

bool audio_diagnostics_enabled() {
    static const bool enabled = audio::telemetry::enabled_flags(std::getenv("NTR_PACING_LOG"), std::getenv("YW2_AUDIO_LOG"));
    return enabled;
}
audio::telemetry::Counters audio_diagnostic_counters() { // audio_lock held
    const auto& s = audio_pacer.stats();
    return {s.underruns, s.silence_samples, s.refills, s.dropped};
}

// YW2_DUMP_AUDIO=<file.wav>: also writes everything played to a WAV file
struct WavDump {
    std::mutex lock;
    std::FILE *f = nullptr;
    uint32_t bytes = 0;

    WavDump() {
        const char *path = std::getenv("YW2_DUMP_AUDIO");
        if (!path || !*path || !(f = std::fopen(path, "wb"))) return;
        header_locked();
        std::fflush(f);
    }
    ~WavDump() {
        std::lock_guard lk(lock);
        if (!f) return;
        header_locked();
        std::fflush(f);
        std::fclose(f);
        f = nullptr;
    }
    void header_locked() {
        auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
        auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
        std::fseek(f, 0, SEEK_SET);
        std::fwrite("RIFF", 1, 4, f), u32(36 + bytes), std::fwrite("WAVEfmt ", 1, 8, f);
        u32(16), u16(1), u16(2), u32(AUDIO_RATE), u32(AUDIO_RATE * 4), u16(4), u16(16);
        std::fwrite("data", 1, 4, f), u32(bytes);
        std::fseek(f, 0, SEEK_END);
    }
    void write(const int16_t *s, int frames) {
        if (!s || frames <= 0) return;
        std::lock_guard lk(lock);
        if (!f) return;
        constexpr uint32_t MAX_WAV_DATA = 0xFFFFFFFFu - 36u;
        uint64_t add64 = uint64_t(frames) * 4ull;
        if (add64 > MAX_WAV_DATA - bytes) return;
        if (std::fwrite(s, 4, size_t(frames), f) != size_t(frames)) return;
        bytes += uint32_t(add64);
        if ((bytes / 4) % (AUDIO_RATE / 2) < uint32_t(frames)) {
            header_locked(); // keep the file valid
            std::fflush(f);
        }
    }
    void flush() {
        std::lock_guard lk(lock);
        if (!f) return;
        header_locked();
        std::fflush(f);
    }
} wav_dump;

// The game's sound is late and the device has nothing left to play: what it played goes on and fades out.
// Called with the stream's lock held, from SDL's get callback.
void play_on(SDL_AudioStream *stream, int count) {
    if (audio_tail_played) return;
    int made = 0;
    const int16_t *more = audio_stretch.conceal(std::min(count, 4096), made);
    if (made <= 0) {
        audio_tail_played = true;
        return;
    }
    audio::for_each_audio_chunk(more, made, audio_mono, false, false, audio_work_buf, [&](const int16_t *chunk, int n) {
        SDL_PutAudioStreamData(stream, chunk, n * 4);
        audio_history.push(chunk, n);
    });
}

// Called with SDL_LockAudioStream held (in play_audio(), on a queue-overflow frame drop): appends a short mirrored fade-to-zero tail so the
// stream never hard-cuts to zero.
void play_audio_tail(SDL_AudioStream *stream) {
    if (audio_tail_played) return;
    audio_tail_played = true;
    const int n = std::min(audio_history.filled(), audio::kTailSamples);
    if (n <= 0) return;
    int16_t last[audio::kTailSamples * 2];
    int16_t tail[audio::kTailSamples * 2];
    audio_history.copy(n, n, last);
    audio::audio_tail(last, n, tail, audio::kTailSamples);
    SDL_PutAudioStreamData(stream, tail, int(sizeof tail));
    audio_history.push(tail, audio::kTailSamples);
}

struct AudioFit { SDL_AudioDeviceID device = 0; int freq = 0, frames = 0; } audio_fit; // audio_lock

void fit_audio_device_locked() {
    if (!audio_stream) return;
    SDL_AudioSpec spec{};
    int frames = 0;
    const SDL_AudioDeviceID dev = SDL_GetAudioStreamDevice(audio_stream);
    if (!dev || !SDL_GetAudioDeviceFormat(dev, &spec, &frames) || spec.freq <= 0) return;
    audio_fit = {dev, spec.freq, frames};
    const double block = double(frames) * double(AUDIO_RATE) / double(spec.freq);
    if (audio_diagnostics_enabled()) audio_diagnostic.break_interval();
    audio_pacer.set_min_target(int(2.0 * block + double(AUDIO_RATE) / 60.0));
    const char *driver = SDL_GetCurrentAudioDriver();
    const char *name = SDL_GetAudioDeviceName(dev);
    LOG("audio: %s, %s, %d Hz, %d ch, blocks of %d samples (%.1f ms), target %.0f ms",
        driver ? driver : "?", name ? name : "?", spec.freq, spec.channels, frames,
        double(frames) * 1e3 / double(spec.freq), double(audio_pacer.target()) * 1e3 / double(AUDIO_RATE));
}

// Another default device of the same format (speakers to headphones) sends no event, whatever its
// block size: looked at about once a second.
void refit_audio_device_locked() {
    static Uint64 next = 0;
    const Uint64 now = SDL_GetTicks();
    if (!audio_stream || now < next) return;
    next = now + 1000;
    SDL_AudioSpec spec{};
    int frames = 0;
    const SDL_AudioDeviceID dev = SDL_GetAudioStreamDevice(audio_stream);
    if (!dev || !SDL_GetAudioDeviceFormat(dev, &spec, &frames) || spec.freq <= 0) return;
    if (dev != audio_fit.device || spec.freq != audio_fit.freq || frames != audio_fit.frames) fit_audio_device_locked();
}

// Replaces any queued audio with a 4-5 ms linear fade-out so pause/menu open and DSP sleep never click.
void fade_out_audio_locked() {
    if (!audio_stream) return;
    SDL_LockAudioStream(audio_stream);
    if (!audio_silenced) {
        const int queued = std::min(SDL_GetAudioStreamQueued(audio_stream) / 4, audio::AudioHistory::kSize);
        SDL_ClearAudioStream(audio_stream);
        int16_t fade[audio::kDefaultFadeSamples * 2];
        const int len = audio::prepare_pause_fade(audio_history, queued, fade, audio::kDefaultFadeSamples);
        if (len > 0) SDL_PutAudioStreamData(audio_stream, fade, len * 4);
        audio_tail_played = true;
        audio_silenced = true;
    }
    SDL_UnlockAudioStream(audio_stream);
}

void restart_audio_locked() {
    if (audio_diagnostics_enabled()) audio_diagnostic.break_interval();
    audio_pacer.restart();
    audio_underrun_samples.store(0, std::memory_order_relaxed);
    audio_gap = true;
}

SDL_AudioDeviceID audio_opened = 0; // what the stream was asked to play on (audio_lock)

// The chosen device, by name, if it's there; else the default one.
SDL_AudioDeviceID audio_output() {
    const std::string &chosen = settings().audio_device;
    SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    if (chosen.empty()) return device;
    int n = 0;
    if (SDL_AudioDeviceID *ids = SDL_GetAudioPlaybackDevices(&n)) {
        for (int i = 0; i < n; i++)
            if (const char *name = SDL_GetAudioDeviceName(ids[i]); name && chosen == name) device = ids[i];
        SDL_free(ids);
    }
    return device;
}

void open_audio_output_locked() {
    audio_opened = audio_output();
    if (audio_opened == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK && !settings().audio_device.empty())
        LOG("audio: %s isn't there; using the default", settings().audio_device.c_str());
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, AUDIO_RATE};
    audio_stream = SDL_OpenAudioDeviceStream(audio_opened, &spec, nullptr, nullptr);
    if (!audio_stream) {
        if (log_cfg::diagnostic) LOG("audio: output unavailable (%s)", SDL_GetError());
        else LOG("audio: output unavailable; continuing silently");
        return;
    }
    SDL_LockAudioStream(audio_stream);
    audio_history.clear();
    audio_tail_played = true;
    audio_silenced = true;
    SDL_UnlockAudioStream(audio_stream);
    SDL_SetAudioStreamGetCallback(
        audio_stream,
        [](void *, SDL_AudioStream *stream, int additional, int) {
            if (additional < 256) return;
            if (audio_underrun_samples.load(std::memory_order_relaxed) < (1 << 28))
                audio_underrun_samples.fetch_add(additional / 4, std::memory_order_relaxed);
            play_on(stream, additional / 4);
        },
        nullptr);
    fit_audio_device_locked();
    restart_audio_locked();
    // Leave the audio device paused until the first play_audio() call pre-fills the stream,
    // avoiding pre-DSP startup underruns while the dump and module are loading.
}

void open_audio() {
    const Settings &s = settings();
    std::lock_guard lk(audio_lock);
    audio_latency_setting = std::clamp(s.audio_latency, 0, 2);
    audio_pacer.reset_target(audio::AudioPacer::target_for_latency(audio_latency_setting, AUDIO_RATE));
    audio_mono = s.mono;
    audio_paused = false;
    audio_fast_forward = false;
    audio_rewinding = false;
    audio_device_resumed = false;
    if (audio_diagnostics_enabled()) audio_diagnostic.begin(SDL_GetTicksNS(), audio_diagnostic_counters());
    audio_period_min_queued = 1 << 30;
    audio_last_log_ms = SDL_GetTicks();
    if (audio_work_buf.size() < size_t(audio::kAudioChunkFrames) * 2)
        audio_work_buf.resize(size_t(audio::kAudioChunkFrames) * 2);
    if (SDL_WasInit(SDL_INIT_AUDIO)) open_audio_output_locked();
}

// Something was plugged in or out. SDL moves the sound to the new default device by itself, except when the game
// plays on a chosen one (or on none: there was no device at the start).
void audio_outputs_changed(float gain) {
    std::lock_guard lk(audio_lock);
    if (audio_stream && audio_output() == audio_opened) return;
    if (audio_stream) SDL_DestroyAudioStream(audio_stream);
    audio_stream = nullptr;
    audio_device_resumed = false;
    open_audio_output_locked();
    if (audio_stream) SDL_SetAudioStreamGain(audio_stream, gain);
}

// Screen layout from the settings: both screens stacked like the console, or one large
// screen with the other as a picture-in-picture.
// What the game is showing, from its draw statistics (see pica::SceneInfo), for the smart
// one-screen layout
enum Context { CTX_OTHER, CTX_FIELD, CTX_SCENE, CTX_MENU, CTX_BATTLE, CTX_DUAL, CTX_COUNT };
const char *const CONTEXT_NAMES[] = {"other", "field", "scene", "menu", "battle", "dual"};
// as the F5 message names them
const char *const CONTEXT_LABELS[] = {"Other screens", "Exploring", "Scenes", "Menus", "Battles",
                                      "Both screens busy"};

Context classify(const pica::SceneInfo &s) {
    // nothing on the bottom screen (item fanfares, movies): no inset covering the top screen
    if (s.bottom_draws <= 1) return CTX_SCENE;
    // 3D on top: exploring (the map below), a cutscene or dialogue (little or nothing below),
    // or a battle (busy controls below).
    if (s.top_3d_draws > 0) {
        if (s.bottom_draws > 14 && s.bottom_textures.size() >= 8) return CTX_BATTLE;
        return s.bottom_draws >= 4 ? CTX_FIELD : CTX_SCENE;
    }
    // a menu: just a backdrop on top, the menu below
    if (s.top_draws <= 3 && s.bottom_draws >= 4) return CTX_MENU;
    // 2D on both: a menu whose top screen shows something too
    if (s.bottom_draws >= 4) return CTX_DUAL;
    return CTX_OTHER;
}

// How one screen is arranged for a kind of scene. DEFAULT is the plain one-screen layout from the
// settings (the other screen in a corner, if picture-in-picture is on).
enum LayoutKind { L_DEFAULT, L_TOP_ONLY, L_MINIMAP, L_CONTROLS, L_CONTROLS_TOP, L_MENU, L_SIDE, LAYOUT_COUNT };
const char *const LAYOUT_IDS[] = {"default", "top", "minimap", "controls", "controls_top", "menu", "side"};
const char *const LAYOUT_LABELS[] = {"Other screen in a corner", "Top screen only", "Bottom screen as a small map",
                                     "Bottom screen large, bottom right", "Bottom screen large, top right",
                                     "Bottom screen over the top", "Side by side"};

// Each game's layouts, by what it shows. Changed with F5 and remembered per game (Settings::layouts).
struct LayoutProfile {
    const char *game; // GameInfo::id
    LayoutKind for_context[CTX_COUNT];
};
// Menus keep the field's layout (the bottom screen small in the corner) instead of zooming in on
// it (L_MENU): switching back and forth as menus open and close was distracting. F5 still picks
// L_MENU for a game's menus.
//                                         other      field       scene        menu    battle      dual
constexpr LayoutProfile DEFAULT_PROFILE = {"ie3", {L_DEFAULT, L_MINIMAP, L_TOP_ONLY, L_MINIMAP, L_CONTROLS, L_DEFAULT}};
constexpr LayoutProfile PROFILES[] = {
    DEFAULT_PROFILE,
};

LayoutKind profile_layout(const std::string &game, Context c) {
    for (const LayoutProfile &p : PROFILES)
        if (game == p.game) return p.for_context[c];
    return DEFAULT_PROFILE.for_context[c];
}

// the layout for a kind of scene in a game: the player's choice (F5), or the game's profile
LayoutKind layout_for(const std::string &game, Context c) {
    const Settings &s = settings();
    if (auto it = s.layouts.find(game + "." + CONTEXT_NAMES[c]); it != s.layouts.end())
        for (int k = 0; k < LAYOUT_COUNT; k++)
            if (it->second == LAYOUT_IDS[k]) return LayoutKind(k);
    return profile_layout(game, c);
}

SDL_FRect to_sdl_rect(const Rect &r) { return {r.x, r.y, r.w, r.h}; }
Rect from_sdl_rect(const SDL_FRect &r) { return {r.x, r.y, r.w, r.h}; }

bool point_in_sdl_rect(const SDL_FRect &r, float x, float y) { return point_in_rect(from_sdl_rect(r), x, y); }

bool pip_has_custom_placement(const Settings &s) {
    return s.pip_spot != "bottom-right" || s.pip_size != 30;
}

SDL_FRect pip_rect_from_settings(const Settings &s, float canvas_w, float canvas_h, float small_w, float small_h) {
    return to_sdl_rect(pip_rect_from_params(s.pip_spot, s.pip_x, s.pip_y, s.pip_size, canvas_w, canvas_h, small_w,
                                            small_h));
}

struct Layout {
    float top_width = TOP_WIDTH;       // the top screen's current width (400 native, wider during Top-3D widescreen)
    float bottom_width = BOTTOM_WIDTH; // the bottom screen's current width (320 native, wider during Bottom-3D widescreen)
    bool top_3d_focus = false;         // dynamic Top promotion during Top-3D Hissatsu / 3D shots / 3D cutscenes
    bool go = false;                   // Inazuma Eleven GO, which uses its two screens its own way
    bool action_first = false;         // ... the screen that has the action goes large (ScreenLayoutInput::action_first)
    bool film_words = false;           // ... one of its films, its words on the bottom screen
    bool one_picture = false;          // ... one of its pages, over the two screens
    bool hide_blank_pip = false;       // auto-hide solid-black secondary PiP in Single layout only
    bool help_card = false;            // the touch screen shows a card of help: the map would hide its words
    float pip_up = 0.0f;               // the small screen raised over what the player reads (SmallScreenLift)
    bool field_alone = false;          // our own display of a match says what the small screen does (match_hud.h)
    Context context = CTX_OTHER;
    std::string game; // GameInfo::id, for its layout profile
    bool phone_enabled = false, phone_visible = true, phone_handle = false;
    float phone_w = 0, phone_h = 0;
    Rect phone_safe{};
    phone::Geometry phone_geometry;

    // logical canvas size and where each screen goes; computed by update()
    float w = 0, h = 0;
    SDL_FRect rect[2]{};
    SDL_FRect src[2]{}; // the part of each screen shown, in native pixels (all of it by default)
    float alpha[2] = {1, 1};
    bool shown[2] = {true, true};
    bool framed = false; // outline the inset
    int first = 0; // drawn first (the large screen in single mode)

    bool has_pip() const { return framed && shown[1 - first]; }
    int pip_screen() const { return 1 - first; }

    ScreenLayoutResult as_result() const {
        ScreenLayoutResult r;
        r.w = w;
        r.h = h;
        for (int i = 0; i < 2; ++i) {
            r.rect[i] = from_sdl_rect(rect[i]);
            r.src[i] = from_sdl_rect(src[i]);
            r.alpha[i] = alpha[i];
            r.shown[i] = shown[i];
        }
        r.framed = framed;
        r.first = first;
        return r;
    }

    void apply_result(const ScreenLayoutResult &r) {
        w = r.w;
        h = r.h;
        for (int i = 0; i < 2; ++i) {
            rect[i] = to_sdl_rect(r.rect[i]);
            src[i] = to_sdl_rect(r.src[i]);
            alpha[i] = r.alpha[i];
            shown[i] = r.shown[i];
        }
        framed = r.framed;
        first = r.first;
    }

    // the screens changed places, by the player's choice or to follow the action (action_first)
    bool swapped() const { return settings().swap_screens != (action_first && top_3d_focus); }

    void update() {
        const Settings &s = settings();
        if (phone_enabled && phone_w > 0 && phone_h > 0) {
            const phone::Arrangement a = s.phone_screens == "stacked" ? phone::Arrangement::Stacked
                                         : s.phone_screens == "side-by-side" ? phone::Arrangement::SideBySide
                                         : phone::Arrangement::Auto;
            phone_geometry = phone::make_layout(phone_w, phone_h, phone_safe, top_width, bottom_width, a, phone_visible, s.swap_screens, s.touch_size / 100.0f, phone_handle, s.rewind,
                                                   s.touch_left_handed && trials_shown());
            apply_result(phone_geometry.screens);
            return;
        }
        const float W[2] = {top_width, bottom_width}, H = float(SCREEN_HEIGHT);
        src[0] = {0, 0, W[0], H}, src[1] = {0, 0, W[1], H};
        alpha[0] = alpha[1] = 1;
        framed = false;
        // Legacy Clockwork scene-adaptive one-screen mode (non-IE Recomp standalone games only).
        const bool use_legacy_smart =
            !s.ie_ini_active && !s.second_window && s.single_screen && s.smart_layout && !s.swap_screens;
        LayoutKind kind = use_legacy_smart ? layout_for(game, context) : L_DEFAULT;
        if (kind != L_DEFAULT) {
            w = W[0], h = H;
            shown[0] = shown[1] = true;
            if (kind == L_SIDE) { // both whole, side by side at the same height, centered
                float gap = 4, k = std::min(1.0f, (w - gap * 3) / (W[0] + W[1]));
                float total = (W[0] + W[1]) * k + gap, x = (w - total) / 2, y = (h - H * k) / 2;
                rect[0] = {x, y, W[0] * k, H * k};
                rect[1] = {x + W[0] * k + gap, y, W[1] * k, H * k};
                first = 0;
                return;
            }
            if (kind == L_MENU) { // the menu fills the height, over the top screen's backdrop
                rect[0] = {0, 0, w, h};
                rect[1] = {(w - W[1]) / 2, 0, W[1], H};
                first = 0;
                return;
            }
            rect[0] = {0, 0, w, h};
            first = 0;
            if (kind == L_TOP_ONLY) { // nothing worth showing below
                shown[1] = false;
                return;
            }
            shown[1] = s.picture_in_picture && !hide_blank_pip;
            if (pip_has_custom_placement(s)) {
                rect[1] = pip_rect_from_settings(s, w, h, W[1], H);
                alpha[1] = (kind == L_MINIMAP) ? 0.9f : 0.92f;
            } else if (kind == L_MINIMAP) { // the map as a minimap in the corner (Main Menu is on X)
                // all of the bottom screen: other screens with 3D on top (e.g. name entry) look
                // the same to classify(), and cropping them hides controls from the touch screen
                float mh = H * 0.3f, mw = mh * W[1] / H;
                rect[1] = {w - mw - 6, 6, mw, mh};
                alpha[1] = 0.9f;
            } else { // L_CONTROLS(_TOP) (battles): the controls large in the corner
                float bh = H * 0.5f, bw = bh * W[1] / H;
                rect[1] = {w - bw - 6, kind == L_CONTROLS_TOP ? 6 : h - bh - 6, bw, bh};
                alpha[1] = 0.92f;
            }
            framed = true;
            return;
        }

        ScreenLayoutInput in;
        if (s.ie_ini_active || platform::ie_recomp_mode()) {
            in.layout = s.layout_in_use();
        } else {
            in.layout = s.single_screen ? "single" : s.layout_in_use();
        }
        in.widescreen_shape = s.widescreen_shape;
        in.top_width = top_width;
        in.bottom_width = bottom_width;
        in.second_window = s.second_window;
        in.swap_screens = s.swap_screens;
        in.top_3d_focus = top_3d_focus;
        in.action_first = action_first;
        in.fixed_places = go && !action_first;
        in.film_words = film_words;
        in.one_picture = one_picture && action_first; // (with fixed places, it is where its two halves are)
        in.pip = s.picture_in_picture;
        in.small_left = s.wide_side != "right";
        in.hide_blank_pip = hide_blank_pip || (help_card && !top_3d_focus && !s.swap_screens);
        in.pip_spot = s.pip_spot;
        in.pip_x = s.pip_x;
        in.pip_y = s.pip_y;
        in.pip_size = s.pip_size;
        in.pip_up = pip_up;
        if (field_alone && !in.second_window) in.layout = "single", in.pip = false, in.swap_screens = false;
        apply_result(compute_screen_layout(in));
    }

    // a logical canvas point to bottom-screen coordinates; false if it isn't on the bottom screen
    bool touch_at(float lx, float ly, float &tx, float &ty) const {
        return map_touch(as_result(), lx, ly, tx, ty);
    }
};

int SDLCALL game_thread(void *) {
    game_start(game_path.c_str());
    return 0;
}

constexpr int TRIGGER_THRESHOLD = 16000;

uint32_t keyboard_buttons(const bool *k, int16_t &cx, int16_t &cy) {
    const Settings &s = settings();
    uint32_t b = 0;
    bool dir[4] = {};
    for (int i = 0; i < CONTROL_COUNT; i++) {
        bool down = false;
        for (int sc : s.key_list[i]) {
            if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT && k[sc]) {
                down = true;
                break;
            }
        }
        if (!down) continue;
        if (CONTROLS[i].button) b |= CONTROLS[i].button;
        else dir[i - C_CIRCLE_UP] = true;
    }
    int x = (dir[3] ? 1 : 0) - (dir[2] ? 1 : 0), y = (dir[0] ? 1 : 0) - (dir[1] ? 1 : 0);
    if (x || y) cx = int16_t(x * CIRCLE_MAX), cy = int16_t(y * CIRCLE_MAX);
    return b;
}

// What the gamepads hold (pad_holds.h), kept from SDL's events as they come in. The press that makes View + Menu becomes
// kMenuTogether, one more button of the pause menu's: the lists of events (the game, the menu, photo mode) all read it.
constexpr Uint8 kMenuTogether = 0xF0;  // no button of SDL's
std::mutex g_pad_holds_lock;  // SDL may read the gamepads on a thread of its own
PadHolds g_pad_holds;
bool SDLCALL pad_holds_filter(void *, SDL_Event *ev) {
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        const std::lock_guard lock(g_pad_holds_lock);
        if (g_pad_holds.button(ev->gbutton.which, ev->gbutton.button, ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_GetTicks()))
            ev->gbutton.button = kMenuTogether;
    } else if (ev->type == SDL_EVENT_GAMEPAD_REMOVED) {
        const std::lock_guard lock(g_pad_holds_lock);
        g_pad_holds.unplugged(ev->gdevice.which);
    }
    return true;
}
void pad_opened(SDL_Gamepad *pad) {
    const SDL_JoystickID id = SDL_GetGamepadID(pad);
    {
        const std::lock_guard lock(g_pad_holds_lock);
        g_pad_holds.opened(id, SDL_GetTicks());
    }
    SDL_UpdateGamepads(); // what it holds already
    // SDL sends no press for a button it already knew to be down. Its lock: no release comes in between.
    SDL_LockJoysticks();
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(pad, SDL_GamepadButton(b))) {
            const std::lock_guard lock(g_pad_holds_lock);
            g_pad_holds.button(id, b, true, SDL_GetTicks());
        }
    SDL_UnlockJoysticks();
}
bool pad_button_shown(SDL_Gamepad *pad, int button) {
    // SDL first: it takes its own lock on the gamepads, and may call the filter above with it.
    const bool down = SDL_GetGamepadButton(pad, SDL_GamepadButton(button));
    const SDL_JoystickID id = SDL_GetGamepadID(pad);
    const std::lock_guard lock(g_pad_holds_lock);
    return g_pad_holds.shown(id, button, down, SDL_GetTicks());
}

bool pad_pressed(SDL_Gamepad *g, int code) {
    if (code == PAD_LEFT_TRIGGER) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_THRESHOLD;
    if (code == PAD_RIGHT_TRIGGER) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_THRESHOLD;
    if (code == PAD_LEFTX_NEG) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX) < -TRIGGER_THRESHOLD;
    if (code == PAD_LEFTX_POS) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX) > TRIGGER_THRESHOLD;
    if (code == PAD_LEFTY_NEG) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY) < -TRIGGER_THRESHOLD;
    if (code == PAD_LEFTY_POS) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY) > TRIGGER_THRESHOLD;
    if (code == PAD_RIGHTX_NEG) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTX) < -TRIGGER_THRESHOLD;
    if (code == PAD_RIGHTX_POS) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTX) > TRIGGER_THRESHOLD;
    if (code == PAD_RIGHTY_NEG) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTY) < -TRIGGER_THRESHOLD;
    if (code == PAD_RIGHTY_POS) return SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTY) > TRIGGER_THRESHOLD;
    return code >= 0 && pad_button_shown(g, code);
}

bool matches_shortcut_key(const Settings &s, Shortcut sc, int scancode) {
    return std::find(s.shortcut_keys[sc].begin(), s.shortcut_keys[sc].end(), scancode) != s.shortcut_keys[sc].end();
}

bool matches_shortcut_pad(const Settings &s, Shortcut sc, int code) {
    if (code == kMenuTogether) return sc == SC_MENU;
    return std::find(s.shortcut_pad[sc].begin(), s.shortcut_pad[sc].end(), code) != s.shortcut_pad[sc].end();
}

// The music's and the effects' own levels: the game is told of them (game/game_settings.h)...
void send_sound_levels() {
    const Settings &s = settings();
    game::game_settings::set_levels({s.music_volume, s.effects_volume}, !s.game_levels_read);
}

// ...and may change them, on its own screen of them.
void keep_sound_levels() {
    game::game_settings::Levels levels;
    if (!game::game_settings::levels_changed(levels)) return;
    Settings &s = settings();
    s.music_volume = levels.music;
    s.effects_volume = levels.effects;
    s.game_levels_read = true;
    s.save();
}

float audio_effective_gain(const Settings &s, bool focused) {
    if (s.mute || (s.mute_in_background && !focused)) return 0.0f;
    return float(std::clamp(s.volume, 0, 100)) / 100.0f;
}

void display_metrics(SDL_Window *window, float &aspect, float &refresh_hz) {
    aspect = 16.0f / 9.0f;
    refresh_hz = 60.0f;
    SDL_DisplayID disp = window ? SDL_GetDisplayForWindow(window) : SDL_GetPrimaryDisplay();
    if (!disp) disp = SDL_GetPrimaryDisplay();
    if (const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(disp)) {
        if (mode->w > 0 && mode->h > 0) aspect = float(mode->w) / float(mode->h);
        if (mode->refresh_rate > 0.0f) refresh_hz = mode->refresh_rate;
    }
}

uint32_t gamepad_buttons(SDL_Gamepad *g, int16_t &cx, int16_t &cy) {
    const Settings &s = settings();
    uint32_t b = 0;
    bool dir[4] = {};
    for (int i = 0; i < CONTROL_COUNT; i++) {
        bool down = false;
        for (int code : s.pad_list[i]) {
            if ((i == C_ZL || i == C_ZR) &&
                (matches_shortcut_pad(s, SC_FAST_FORWARD, code) || (s.rewind && matches_shortcut_pad(s, SC_REWIND, code))))
                continue;
            if (pad_pressed(g, code)) {
                down = true;
                break;
            }
        }
        if (!down) continue;
        if (CONTROLS[i].button) b |= CONTROLS[i].button;
        else dir[i - C_CIRCLE_UP] = true;
    }
    // the left stick is always the circle pad
    int ax = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), ay = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
    constexpr int DEADZONE = 6000;
    if (std::abs(ax) > DEADZONE || std::abs(ay) > DEADZONE) {
        cx = int16_t(ax * CIRCLE_MAX / 32767);
        cy = int16_t(-ay * CIRCLE_MAX / 32767);
    }
    int x = (dir[3] ? 1 : 0) - (dir[2] ? 1 : 0), y = (dir[0] ? 1 : 0) - (dir[1] ? 1 : 0);
    if (x || y) cx = int16_t(x * CIRCLE_MAX), cy = int16_t(y * CIRCLE_MAX);
    return b;
}

// The filter and the smoothed edges on the finished screens; neither with the console's picture (pica::console_look).
int shown_filter(const Settings &s) { return pica::console_look() ? int(FILTER_SHARP) : s.filter; }
std::string shown_edges(const Settings &s) { return pica::console_look() ? "off" : s.post_aa; }

SDL_ScaleMode scale_mode() {
    if (pica::redrawn_textures() && pica::gpu::active()) return SDL_SCALEMODE_LINEAR; // its outlines have no squares to keep
    // squares stay square, and an outline keeps its smooth edge
    if (pica::text_look() != pica::TextLook::Console && shown_filter(settings()) == FILTER_NEAREST) return SDL_SCALEMODE_PIXELART;
    switch (shown_filter(settings())) {
    case FILTER_SMOOTH: return SDL_SCALEMODE_LINEAR;
    case FILTER_NEAREST: return SDL_SCALEMODE_NEAREST;
    case FILTER_LCD:
    default: return SDL_SCALEMODE_PIXELART;
    }
}

// The window's last picture, kept to fade over the ones that follow.
class PictureFade {
public:
    // Keeps what is drawn so far of the window's picture.
    void keep(SDL_Renderer *r, uint64_t serial) {
        forget();
        whole_window(r, [&] {
            if (SDL_Surface *shown = read_window(r, nullptr)) {
                before_ = SDL_CreateTextureFromSurface(r, shown);
                SDL_DestroySurface(shown);
            }
        });
        if (!before_) return;
        SDL_SetTextureBlendMode(before_, SDL_BLENDMODE_BLEND);
        clock_.start(SDL_GetTicksNS(), serial);
    }
    void draw(SDL_Renderer *r, uint64_t serial) {
        if (!before_) return;
        const float left = clock_.left(SDL_GetTicksNS(), serial);
        if (left <= 0.0f) return forget();
        SDL_SetTextureAlphaModFloat(before_, left);
        whole_window(r, [&] { SDL_RenderTexture(r, before_, nullptr, nullptr); });
    }
    void forget() {
        if (before_) SDL_DestroyTexture(std::exchange(before_, nullptr));
    }

private:
    template <typename F> static void whole_window(SDL_Renderer *r, F &&f) {
        int w = 0, h = 0;
        SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
        SDL_GetRenderLogicalPresentation(r, &w, &h, &mode);
        SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
        f();
        SDL_SetRenderLogicalPresentation(r, w, h, mode);
    }

    SDL_Texture *before_ = nullptr;
    FadeClock clock_;
};

// A picture of its window's shape, or nearly, fills it (fills_window); bars around the others.
SDL_RendererLogicalPresentation whole_or_bars(SDL_Renderer *r, float w, float h) {
    int out_w = 0, out_h = 0;
    return r && SDL_GetRenderOutputSize(r, &out_w, &out_h) && fills_window(float(out_w), float(out_h), w, h)
               ? SDL_LOGICAL_PRESENTATION_STRETCH
               : SDL_LOGICAL_PRESENTATION_LETTERBOX;
}

// The window may have another shape since the picture was given its place.
void keep_presentation(SDL_Renderer *r, SDL_RendererLogicalPresentation wanted) {
    int w = 0, h = 0;
    SDL_RendererLogicalPresentation now = SDL_LOGICAL_PRESENTATION_DISABLED;
    if (SDL_GetRenderLogicalPresentation(r, &w, &h, &now) && now != SDL_LOGICAL_PRESENTATION_DISABLED && now != wanted)
        SDL_SetRenderLogicalPresentation(r, w, h, wanted);
}

// Window pixels per logical unit of a renderer drawing with a letterboxed logical presentation
// (1 when there is none): screen rects are in logical units, the minification test needs pixels.
float output_pixels_per_unit(SDL_Renderer *r) {
    int lw = 0, lh = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    if (!r || !SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode) || mode == SDL_LOGICAL_PRESENTATION_DISABLED ||
        lw <= 0)
        return 1.0f;
    SDL_FRect rect{};
    if (!SDL_GetRenderLogicalPresentationRect(r, &rect) || !(rect.w > 0.0f)) return 1.0f;
    return rect.w / float(lw);
}

// A screen drawn less than half its size (the inset): a linear filter alone would skip some of its pixels, and the small
// letters with them. Halved first, as many times as needed; `t` otherwise. The pictures are kept for the next frame.
SDL_Texture *halved(SDL_Renderer *renderer, SDL_Texture *t, float shown_w, float shown_h) {
    static SDL_Texture *kept[3] = {};
    for (SDL_Texture *&to : kept) {
        if (shown_w <= 0 || shown_h <= 0 || float(t->w) < shown_w * 2 || float(t->h) < shown_h * 2) break;
        const int w = t->w / 2, h = t->h / 2;
        if (!to || to->w != w || to->h != h) {
            if (to) SDL_DestroyTexture(to);
            to = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
            if (!to) break;
        }
        SDL_Texture *was = SDL_GetRenderTarget(renderer);
        SDL_BlendMode blend = SDL_BLENDMODE_NONE;
        SDL_GetTextureBlendMode(t, &blend);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
        SDL_SetTextureAlphaModFloat(t, 1);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
        SDL_SetRenderTarget(renderer, to);
        SDL_RenderTexture(renderer, t, nullptr, nullptr);
        SDL_SetRenderTarget(renderer, was);
        SDL_SetTextureBlendMode(t, blend);
        SDL_SetTextureBlendMode(to, blend);
        t = to;
    }
    return t;
}

// The chosen filter, unless the screen is drawn smaller than its native size (native_w x native_h):
// then linear, so no native texel column or row is skipped (see frontend::present_needs_linear).
// A x2-x4 frame larger than its area keeps the chosen filter, so 2D sprites and text stay crisp.
SDL_ScaleMode present_scale_mode(float native_w, float native_h, float frame_h, const SDL_FRect &dst, float px_per_unit) {
    if (present_needs_linear(native_w, native_h, dst.w * px_per_unit, dst.h * px_per_unit)) return SDL_SCALEMODE_LINEAR;
    const SDL_ScaleMode mode = scale_mode();
    // The same squares, all of one size, their edge shared between two window pixels. Not in "Original": plain squares
    // that fill the window, some a window pixel larger than others when the size is not a whole number of times.
    if (settings().screens != "original" && mode == SDL_SCALEMODE_NEAREST && present_needs_even(frame_h, dst.h * px_per_unit)) return SDL_SCALEMODE_PIXELART;
    return mode;
}

// The bands around a page that is not as wide as the window (page_surround.h); `part` is the texels of `tex` it shows.
void draw_page_surround(SDL_Renderer *renderer, SDL_Texture *tex, const SDL_FRect &part, const SDL_FRect &at, float width, float height) {
    static constexpr int kIndex[6] = {0, 1, 2, 0, 2, 3};
    SDL_BlendMode was = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(tex, &was);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE); // the alpha the game leaves in its pictures says nothing
    for (const SurroundQuad &quad : page_surround({at.x, at.y, at.w, at.h}, width, height, {part.x, part.y, part.w, part.h}, float(tex->w), float(tex->h))) {
        if (quad[1].x <= quad[0].x) continue;
        SDL_Vertex v[4];
        for (size_t i = 0; i < 4; i++) v[i] = {{quad[i].x, quad[i].y}, {quad[i].light, quad[i].light, quad[i].light, 1.0f}, {quad[i].u, quad[i].v}};
        SDL_RenderGeometry(renderer, tex, v, 4, kIndex, 6);
    }
    SDL_SetTextureBlendMode(tex, was);
}

// The map to travel by: what is beside it is not its edges carried on but a picture of its own (map_sides.h).
class MapBeside {
public:
    // `tex`: the touch screen, `serial` its picture; `at`: the map in a window of `width` by `height`. False: no map there.
    bool draw(SDL_Renderer *renderer, SDL_Texture *tex, uint64_t serial, const SDL_FRect &at, float width, float height) {
        const game::map_page::OwnMap now = game::map_page::own();
        if (!now.picture || now.picture->size() != size_t(MapCanvas::kW * MapCanvas::kH)) {
            map_ = {}, shown_ = {}, seen_region_ = -1;
            return false;
        }
        const float k = at.h / MapCanvas::kH;
        // By steps: the map moves and shrinks when the small screen comes in, and the canvas takes long to make.
        const auto steps = [k](float gap) { return int(std::ceil(gap / k / 32)) * 32; };
        const int side = steps(std::max({at.x, width - at.x - at.w, 0.0f})), above = steps(std::max({at.y, height - at.y - at.h, 0.0f}));
        if (!side && !above) return true;
        if (serial != seen_ || now.region != seen_region_) {
            seen_ = serial, seen_region_ = now.region;
            const std::vector<uint32_t> screen = see(renderer, tex);
            shown_ = how(screen, *now.picture);
            // The game is already at the next map while it fades the last one out.
            if (const MapShown last = !shown_.there && map_.picture ? how(screen, *map_.picture) : MapShown{}; last.there) shown_ = last;
            else map_ = now;
        }
        if (!shown_.there) return true; // black beside it
        const bool made = map_.region == region_ && canvas_.side >= side && canvas_.above >= above;
        if (!made) canvas_ = map_canvas(*map_.picture, game::map_in_sea(map_.region), side, above), region_ = map_.region;
        if (!made || !sides_ || drawn_ != shown_) {
            drawn_ = shown_;
            const int w = canvas_.width(), h = canvas_.height();
            if (sides_ && (sides_->w != w || sides_->h != h)) SDL_DestroyTexture(std::exchange(sides_, nullptr));
            if (!sides_) sides_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
            if (!sides_) return true;
            SDL_SetTextureBlendMode(sides_, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(sides_, SDL_SCALEMODE_LINEAR);
            SDL_UpdateTexture(sides_, nullptr, map_lit(canvas_, shown_).data(), w * 4);
        }
        const SDL_FRect from = {float(canvas_.side) - at.x / k, float(canvas_.above) - at.y / k, width / k, height / k}, all = {0, 0, width, height};
        SDL_RenderTexture(renderer, sides_, &from, &all);
        return true;
    }

private:
    // The screen's first and last columns, at the game's own size, read back: how lit the map is, and what is over it.
    std::vector<uint32_t> see(SDL_Renderer *renderer, SDL_Texture *tex) {
        constexpr int kOver = MapCanvas::kOver, kW = MapCanvas::kW, kH = MapCanvas::kH;
        if (!edges_) edges_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, kMapEdges, kH);
        if (!edges_) return {};
        SDL_Texture *const was = SDL_GetRenderTarget(renderer);
        SDL_BlendMode blend = SDL_BLENDMODE_NONE;
        SDL_ScaleMode scale = SDL_SCALEMODE_LINEAR;
        float alpha = 1;
        SDL_GetTextureBlendMode(tex, &blend), SDL_GetTextureScaleMode(tex, &scale), SDL_GetTextureAlphaModFloat(tex, &alpha);
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE), SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR), SDL_SetTextureAlphaModFloat(tex, 1);
        SDL_SetRenderTarget(renderer, edges_);
        const float k = float(tex->h) / kH, first = (float(tex->w) / k - kW) / 2; // of a wide picture, its middle
        for (const int right : {0, 1}) {
            const SDL_FRect from = {(first + float(right * (kW - kOver))) * k, 0, kOver * k, float(tex->h)}, to = {float(right * kOver), 0, kOver, kH};
            SDL_RenderTexture(renderer, tex, &from, &to);
        }
        SDL_Surface *const got = read_window(renderer, nullptr);
        SDL_SetRenderTarget(renderer, was);
        SDL_SetTextureBlendMode(tex, blend), SDL_SetTextureScaleMode(tex, scale), SDL_SetTextureAlphaModFloat(tex, alpha);
        SDL_Surface *const rgba = got ? SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(got);
        if (!rgba || rgba->w != kMapEdges || rgba->h != kH) {
            SDL_DestroySurface(rgba);
            return {};
        }
        std::vector<uint32_t> screen(size_t(kMapEdges * kH));
        for (int y = 0; y < kH; y++)
            std::memcpy(&screen[size_t(y * kMapEdges)], static_cast<const uint8_t *>(rgba->pixels) + y * rgba->pitch, size_t(kMapEdges) * 4);
        SDL_DestroySurface(rgba);
        return screen;
    }
    static MapShown how(const std::vector<uint32_t> &screen, const std::vector<uint32_t> &picture) {
        constexpr int kOver = MapCanvas::kOver, kW = MapCanvas::kW;
        std::vector<uint32_t> map;
        for (int y = 0; y < MapCanvas::kH; y++)
            for (int i = 0; i < kMapEdges; i++) map.push_back(picture[size_t(y * kW + (i < kOver ? i : kW - kMapEdges + i))]);
        return map_shown(map, screen, 206); // from there on, the caravan to go in
    }

    SDL_Texture *sides_ = nullptr, *edges_ = nullptr;
    game::map_page::OwnMap map_; // on the screen
    int region_ = -1, seen_region_ = -1; // the map `canvas_` is made of; the game's
    MapCanvas canvas_;
    MapShown shown_, drawn_; // now; what `sides_` is made of
    uint64_t seen_ = 0;
};

// Subtle 4x4 LCD pixel grid multiplied over each screen when [video] filter = lcd (matches DS engine).
void overlay_lcd_mask(SDL_Renderer *renderer, SDL_Texture *&mask, const SDL_FRect &dst) {
    constexpr int kCell = 4;
    if (!mask) {
        uint32_t texels[kCell * kCell];
        for (int i = 0; i < kCell * kCell; i++) {
            const bool edge = (i % kCell == kCell - 1) || (i / kCell == kCell - 1);
            const uint32_t v = edge ? 0xB0u : 0xFFu;
            texels[i] = 0xFF000000u | (v << 16) | (v << 8) | v;
        }
        mask = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kCell, kCell);
        if (!mask) return;
        SDL_UpdateTexture(mask, nullptr, texels, kCell * 4);
        SDL_SetTextureBlendMode(mask, SDL_BLENDMODE_MOD);
        SDL_SetTextureScaleMode(mask, SDL_SCALEMODE_LINEAR);
    }
    if (dst.h > 0.0f) {
        SDL_RenderTextureTiled(renderer, mask, nullptr, dst.h / float(SCREEN_HEIGHT) / float(kCell), &dst);
    }
}

// A ring (or a disc, with inner = 0) in the renderer's units, filled with one colour.
void fill_ring(SDL_Renderer *r, float cx, float cy, float outer, float inner, SDL_FColor color) {
    constexpr int kSides = 24;
    SDL_Vertex v[kSides * 2];
    int index[kSides * 6];
    for (int i = 0; i < kSides; i++) {
        const float a = float(i) * 6.2831853f / kSides;
        const float c = std::cos(a), sn = std::sin(a);
        v[i * 2] = {{cx + c * outer, cy + sn * outer}, color, {0, 0}};
        v[i * 2 + 1] = {{cx + c * inner, cy + sn * inner}, color, {0, 0}};
        const int j = (i + 1) % kSides;
        const int quad[6] = {i * 2, i * 2 + 1, j * 2, j * 2, i * 2 + 1, j * 2 + 1};
        std::copy(quad, quad + 6, index + i * 6);
    }
    SDL_RenderGeometry(r, nullptr, v, kSides * 2, index, kSides * 6);
}

// The same navy glass and coloured face buttons as IE1/IE2. Pixel artwork
// is generated once at first use, then drawn with a small cached texture per
// shape/state (no per-frame font rasterization, no extra render target).
struct PhonePadArt {
    std::map<std::tuple<phone_skin::Shape, phone_skin::Tone, bool, bool>, SDL_Texture *> skins;
    std::map<std::string, SDL_Texture *> labels;
    SDL_Texture *upload(SDL_Renderer *renderer, int w, int h, const uint8_t *pixels) {
        SDL_Texture *tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
        if (!tex) return nullptr;
        if (!SDL_UpdateTexture(tex, nullptr, pixels, w * 4)) { SDL_DestroyTexture(tex); return nullptr; }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        return tex;
    }
    SDL_Texture *skin(SDL_Renderer *r, phone_skin::Shape shape, phone_skin::Tone tone, bool held, bool contrast) {
        if (contrast) tone = phone_skin::Tone::Blue; // all letters share the neutral high-contrast art
        auto [it, inserted] = skins.try_emplace({shape,tone,held,contrast},nullptr);
        if (inserted) {
            const auto image=phone_skin::paint(shape,tone,held,contrast);
            it->second=upload(r,image.w,image.h,image.rgba.data());
        }
        return it->second;
    }
    SDL_Texture *label(SDL_Renderer *r, const std::string &word) {
        auto [it, inserted] = labels.try_emplace(word,nullptr);
        if (inserted) {
            constexpr int w=256,h=112;
            // Existing project font, rasterised at a fixed high resolution.
            std::vector<uint8_t> coverage(size_t(w)*h,0);
            const float capital=std::min(70.0f,70.0f*210.0f/std::max(1.0f,letters::word_width(word,70)));
            const float width=letters::word_width(word,capital);
            letters::draw_word(word,capital,(w-width)/2,(w+width)/2,(h+capital)/2,coverage,w,h);
            int x0=w,y0=h,x1=0,y1=0;
            for(int y=0;y<h;++y) for(int x=0;x<w;++x) if(coverage[size_t(y)*w+x]) {
                x0=std::min(x0,x); y0=std::min(y0,y);
                x1=std::max(x1,x+1); y1=std::max(y1,y+1);
            }
            if(x1>x0 && y1>y0) {
                const int tw=x1-x0+4, th=y1-y0+4;
                std::vector<uint8_t> rgba(size_t(tw)*th*4,255);
                for(int y=0;y<th;++y) for(int x=0;x<tw;++x)
                    rgba[(size_t(y)*tw+x)*4+3]=(x>=2&&x<tw-2&&y>=2&&y<th-2)?coverage[size_t(y+y0-2)*w+x+x0-2]:0;
                it->second=upload(r,tw,th,rgba.data());
            }
        }
        return it->second;
    }
    void clear() {
        for(auto &[key,tex]:skins) if(tex) SDL_DestroyTexture(tex);
        for(auto &[key,tex]:labels) if(tex) SDL_DestroyTexture(tex);
        skins.clear(); labels.clear();
    }
};

void draw_phone_pad(SDL_Renderer *renderer, PhonePadArt &art, const phone::Geometry &geometry, const phone::Pad &pad, bool ff_active, float opacity, bool turbo_active = false, bool rewind_enabled = true, bool contrast = false,
                    const phone::ShownWords *words = nullptr) {
    using phone_skin::Tone; using phone_skin::Shape;
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode(renderer, &blend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    auto body=[&](Shape shape,Tone tone,bool held,float x,float y,float rx,float ry){
        if(SDL_Texture *tex=art.skin(renderer,shape,tone,held,contrast)) {
            SDL_SetTextureAlphaModFloat(tex,opacity);
            const SDL_FRect dst{x-rx,y-ry,rx*2,ry*2};
            SDL_RenderTexture(renderer,tex,nullptr,&dst);
        } else { // recover even if a driver refuses the small texture
            const float dark = phone_skin::ContrastInk::body / 255.0f;
            SDL_FColor c = contrast ? SDL_FColor{dark,dark,dark,opacity} : SDL_FColor{.15f,.29f,.5f,opacity};
            if (shape==Shape::Round) {
                fill_ring(renderer,x,y,rx,0,c);
                if (contrast) fill_ring(renderer,x,y,rx,rx*(1-phone_skin::ContrastInk::edge_width(held)/64.0f),{1,1,1,opacity});
            } else {
                SDL_SetRenderDrawColorFloat(renderer,c.r,c.g,c.b,c.a);
                const SDL_FRect q{x-rx,y-ry,2*rx,2*ry};
                SDL_RenderFillRect(renderer,&q);
                if (contrast) {
                    SDL_SetRenderDrawColorFloat(renderer,1,1,1,opacity);
                    SDL_RenderRect(renderer,&q);
                    if (held) {
                        const float inset=std::min(rx,ry)*.12f;
                        const SDL_FRect inner{q.x+inset,q.y+inset,q.w-2*inset,q.h-2*inset};
                        SDL_RenderRect(renderer,&inner);
                    }
                }
            }
        }
    };
    for (const phone::Button &b : geometry.buttons) {
        if (b.control == phone::Control::Rewind && !rewind_enabled) continue;
        const bool held = pad.pressed(b.control) || (ff_active && b.control == phone::Control::FastForward) ||
                          (turbo_active && b.control == phone::Control::Turbo);
        const Tone tone=b.control==phone::Control::A?Tone::Green:b.control==phone::Control::B?Tone::Red:
            b.control==phone::Control::X?Tone::Sky:b.control==phone::Control::Y?Tone::Gold:
            b.control==phone::Control::Rewind||b.control==phone::Control::FastForward||b.control==phone::Control::Turbo?Tone::Gold:Tone::Blue;
        const Shape shape=b.shape==phone::Shape::Round?Shape::Round:b.shape==phone::Shape::Cross?Shape::Cross:Shape::Pill;
        body(shape,tone,held,b.x,b.y,b.rx,b.ry);
        if (b.control==phone::Control::Circle) {
            const auto [x,y]=pad.direction(geometry,b.control);
            body(Shape::Round,Tone::Sky,held,b.x+x*b.rx*.53f,b.y+y*b.ry*.53f,b.rx*.38f,b.ry*.38f);
        } else if (shape==Shape::Cross && held) {
            const auto [dx,dy]=pad.direction(geometry,b.control);
            body(Shape::Round,Tone::Sky,true,b.x+dx*b.rx*.58f,b.y+dy*b.ry*.58f,b.rx*.13f,b.ry*.13f);
        }
        if (*b.label) {
            // With a word (phone_words.h), the letter is smaller and leaves it the room; the word takes the place of SELECT.
            const float word=words?(*words)[b.control].alpha:0;
            const float size=shape==Shape::Round?1-.2f*word:b.control==phone::Control::Select?1.0f:1-.2f*word;
            const float shown=b.control==phone::Control::Select?opacity*(1-word):opacity;
            const float at_x=b.control==phone::Control::L||b.control==phone::Control::R?b.x-b.rx*.66f*word:b.x;
            const float at_y=shape==Shape::Round?b.y-b.ry*.3f*word:b.y;
            const float n=float(std::strlen(b.label));
            if (SDL_Texture *tex=art.label(renderer,b.label)) {
                const auto rgb=phone_skin::colour(tone);
                const bool face=b.control==phone::Control::A||b.control==phone::Control::B||b.control==phone::Control::X||b.control==phone::Control::Y;
                if (contrast) SDL_SetTextureColorMod(tex,255,255,255);
                else SDL_SetTextureColorMod(tex,held||!face?236:uint8_t(rgb[0]),held||!face?245:uint8_t(rgb[1]),held||!face?255:uint8_t(rgb[2]));
                SDL_SetTextureAlphaModFloat(tex,shown);
                const float scale=size*std::min(b.rx*1.36f/tex->w,b.ry*.90f/tex->h);
                const float w=tex->w*scale,h=tex->h*scale;
                const SDL_FRect dst{at_x-w*.5f,at_y-h*.5f,w,h};
                SDL_RenderTexture(renderer,tex,nullptr,&dst);
            } else {
                // Older/failed font path remains readable.
                const float scale=size*std::max(.5f,std::min(b.ry*1.08f/8,b.rx*1.62f/(8*n)));
                float sx=1,sy=1; SDL_GetRenderScale(renderer,&sx,&sy);
                SDL_SetRenderScale(renderer,sx*scale,sy*scale);
                SDL_SetRenderDrawColorFloat(renderer,contrast?1.0f:.92f,contrast?1.0f:.97f,1,shown);
                SDL_RenderDebugText(renderer,at_x/scale-n*4,at_y/scale-4,b.label);
                SDL_SetRenderScale(renderer,sx,sy);
            }
        }
    }
    SDL_SetRenderDrawBlendMode(renderer, blend);
}

// The controller's stylus cursor over the bottom screen drawn at `dst` (showing the part
// src_x..src_x + src_w of its picture), as on the DS games: a white ring with a dark edge,
// filled in yellow while the stylus is down, clipped to the screen. Fades out a few seconds
// after its last use; not drawn while the mouse touches.
void draw_stylus_cursor(SDL_Renderer *r, const StylusCursor &st, bool mouse_touching, const SDL_FRect &dst, float src_x,
                        float src_w) {
    if (!r || mouse_touching) return;
    const float alpha = st.alpha(SDL_GetTicksNS());
    if (alpha <= 0.0f) return;
    float x = 0, y = 0;
    if (!stylus_draw_point(st.x, st.y, dst.x, dst.y, dst.w, dst.h, src_x, src_w, x, y)) return;
    const float k = dst.h / StylusCursor::kHeight; // drawing units per touch-screen pixel
    SDL_BlendMode prev_blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(r, &prev_blend);
    const bool had_clip = SDL_RenderClipEnabled(r);
    SDL_Rect prev_clip = {};
    if (had_clip) SDL_GetRenderClipRect(r, &prev_clip);
    const int cx0 = int(std::floor(dst.x)), cy0 = int(std::floor(dst.y));
    const SDL_Rect clip = {cx0, cy0, std::max(0, int(std::ceil(dst.x + dst.w)) - cx0),
                           std::max(0, int(std::ceil(dst.y + dst.h)) - cy0)};
    SDL_SetRenderClipRect(r, &clip);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const float size = std::max(6.0f * k, 7.0f);
    fill_ring(r, x, y, size + k, size * 0.45f - k * 0.5f, {0.04f, 0.08f, 0.2f, 0.85f * alpha});
    fill_ring(r, x, y, size, size * 0.45f, {1, 1, 1, alpha});
    if (st.pen) fill_ring(r, x, y, size * 0.45f, 0, {1, 0.83f, 0.3f, alpha});
    else fill_ring(r, x, y, std::max(k * 0.8f, 1.0f), 0, {1, 1, 1, alpha});
    SDL_SetRenderClipRect(r, had_clip ? &prev_clip : nullptr);
    SDL_SetRenderDrawBlendMode(r, prev_blend);
}

// A, B, X and Y as printed on the gamepad just plugged in ([gamepad] by_label; written in the settings, so that the menu,
// the hints and the launcher show the same). Not for a virtual one: a test names the places itself.
void follow_letters(SDL_Gamepad *pad) {
    if (SDL_IsJoystickVirtual(SDL_GetGamepadID(pad))) return;
    const bool nintendo = SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A;
    if (!settings().follow_pad_letters(nintendo)) return;
    LOG("[config] gamepad: A, B, X and Y follow its letters (A = %s)", nintendo ? "east" : "south");
    settings().save();
}

// What the buttons of a match act on (game/button_play.h), over the bottom screen drawn at `dst`: an
// arrow over the player they move, a smaller white one over the one a pass goes to, a frame around the button they would press.
void draw_button_play(SDL_Renderer *r, const game::button_play::View &v, const SDL_FRect &dst, float src_x, float src_w) {
    if (!r || (!v.marker && !v.target && !v.choice) || !(dst.h > 0) || !(src_w > 0)) return;
    const float kx = dst.w / src_w, ky = dst.h / float(SCREEN_HEIGHT);
    const float left = dst.x + ((src_w - float(BOTTOM_WIDTH)) / 2 - src_x) * kx;
    SDL_BlendMode prev_blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(r, &prev_blend);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const SDL_FColor dark = {0.024f, 0.055f, 0.157f, 1}, yellow = {1, 0.83f, 0.23f, 1};
    const auto over = [&](int at_x, int at_y, float size, SDL_FColor inside) {
        if (at_x < -8 || at_x >= BOTTOM_WIDTH + 8 || at_y < 0 || at_y >= SCREEN_HEIGHT + 30) return;
        const float x = left + float(at_x) * kx, y = dst.y + (float(at_y) - 42) * ky, w = size * ky;
        const auto arrow = [&](float grow, SDL_FColor c) {
            const SDL_Vertex t[3] = {{{x - w - grow, y - w * 1.6f - grow * 0.7f}, c, {}},
                                     {{x + w + grow, y - w * 1.6f - grow * 0.7f}, c, {}},
                                     {{x, y + grow * 1.6f}, c, {}}};
            SDL_RenderGeometry(r, nullptr, t, 3, nullptr, 0);
        };
        if (y - w * 1.6f >= dst.y) arrow(1.5f * ky, dark), arrow(0, inside);
    };
    if (settings().match_markers && trials_shown()) {
        auto distinct=[&](int at_x,int at_y,match_markers::Role role) {
            if (at_x < -8 || at_x >= BOTTOM_WIDTH + 8 || at_y < 0 || at_y >= SCREEN_HEIGHT + 30) return;
            const auto mesh=match_markers::geometry({dst.x,dst.y,dst.w,dst.h},
                left+float(at_x)*kx,dst.y+(float(at_y)-42)*ky,ky,role);
            SDL_Vertex vertices[72]{};
            for (int i=0;i<mesh.count;++i) for (int j=0;j<3;++j) {
                const auto &t=mesh.triangles[i];
                vertices[3*i+j]={{t.p[j].x,t.p[j].y},t.white?SDL_FColor{1,1,1,1}:dark,{}};
            }
            if (mesh.count) SDL_RenderGeometry(r,nullptr,vertices,mesh.count*3,nullptr,0);
        };
        if (v.target) distinct(v.target_x,v.target_y,match_markers::Role::PassTarget);
        if (v.marker) distinct(v.marker_x,v.marker_y,match_markers::Role::Mover);
    } else {
        if (v.target) over(v.target_x, v.target_y, 4.5f, {1, 1, 1, 1});
        if (v.marker) over(v.marker_x, v.marker_y, 6, yellow);
    }
    if (v.choice) {
        const auto frame = [&](float inset, float thick, SDL_FColor c) {
            const float x0 = left + float(std::max(v.area.x0, 0)) * kx + inset, y0 = dst.y + float(std::max(v.area.y0, 0)) * ky + inset;
            const float x1 = left + float(std::min(v.area.x1 + 1, BOTTOM_WIDTH)) * kx - inset;
            const float y1 = dst.y + float(std::min(v.area.y1 + 1, SCREEN_HEIGHT)) * ky - inset;
            SDL_SetRenderDrawColorFloat(r, c.r, c.g, c.b, c.a);
            const SDL_FRect sides[4] = {{x0, y0, x1 - x0, thick}, {x0, y1 - thick, x1 - x0, thick},
                                        {x0, y0, thick, y1 - y0}, {x1 - thick, y0, thick, y1 - y0}};
            SDL_RenderFillRects(r, sides, 4);
        };
        frame(0, 4 * ky, dark);
        frame(ky, 2 * ky, yellow);
    }
    SDL_SetRenderDrawBlendMode(r, prev_blend);
}

const char *sdl_renderer_driver_for_api(const std::string &api) {
    if (api == "d3d11") return "direct3d11";
    if (api == "d3d12") return "direct3d12";
    if (api == "metal") return "metal";
    if (api == "vulkan") return "vulkan";
    if (api == "opengl") return "opengl";
    return nullptr;
}

SDL_Window *fatal_window = nullptr;
std::string fatal_title = "IE Recomp: game stopped";
std::atomic<SDL_ThreadID> main_thread_id{0};
std::atomic<bool> main_loop_active{false};
std::atomic<bool> in_main_fatal_box{false};
enum FatalState : int { FATAL_IDLE = 0, FATAL_WRITING = 1, FATAL_READY = 2, FATAL_DISPLAYING = 3 };
std::atomic<int> fatal_state{FATAL_IDLE};
char fatal_buf[1024] = {};

void copy_fatal_message(const char *message) {
    const char *src = message ? message : "The game stopped.";
    size_t i = 0;
    for (; i + 1 < sizeof(fatal_buf) && src[i] != '\0'; ++i) fatal_buf[i] = src[i];
    fatal_buf[i] = '\0';
}

// Always displays SDL_ShowSimpleMessageBox on the main thread (never from worker/game threads).
void show_fatal(const char *message) {
    session::crashed(); // the log's end line, for a stop that is no memory fault (nothing if written)
    const char *msg = message ? message : "The game stopped.";
    const SDL_ThreadID main_id = main_thread_id.load(std::memory_order_acquire);
    if (main_id != 0 && SDL_GetCurrentThreadID() == main_id) {
        if (!in_main_fatal_box.exchange(true, std::memory_order_acq_rel)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, fatal_title.c_str(), msg, fatal_window);
        }
        return;
    }
    // Off-main thread: hand the message off lock-free to the main event loop without calling SDL UI here.
    if (!main_loop_active.load(std::memory_order_acquire)) return;
    int expected = FATAL_IDLE;
    if (fatal_state.compare_exchange_strong(expected, FATAL_WRITING, std::memory_order_acq_rel)) {
        copy_fatal_message(msg);
        fatal_state.store(FATAL_READY, std::memory_order_release);
    }
    for (int i = 0; i < 100; ++i) {
        if (fatal_state.load(std::memory_order_acquire) == FATAL_DISPLAYING) {
            // Main thread owns the message box and will terminate the process once dismissed.
            for (;;) SDL_Delay(100);
        }
        SDL_Delay(5);
    }
}

void handle_pending_fatal() {
    if (fatal_state.load(std::memory_order_acquire) != FATAL_READY) return;
    fatal_state.store(FATAL_DISPLAYING, std::memory_order_release);
    main_loop_active.store(false, std::memory_order_release);
    std::fflush(nullptr);
    if (!in_main_fatal_box.exchange(true, std::memory_order_acq_rel)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, fatal_title.c_str(), fatal_buf, fatal_window);
    }
    std::_Exit(1);
}

} // namespace

void game_frame() {
    session::frame(uint64_t(++game_frames));
    goal_replay::on_game_frame(rewind_held() && savestate::rewind_enabled());
}
int game_frame_count() { return game_frames.load(); }

bool is_headless() { return headless.load(std::memory_order_acquire); }
void set_headless(bool on) { headless.store(on, std::memory_order_release); }
bool is_benchmark_cli() { return benchmark_cli_flag.load(std::memory_order_acquire); }
void set_benchmark_cli(bool on) { benchmark_cli_flag.store(on, std::memory_order_release); }
bool is_scripted_input() { return !input_script.presses.empty() || bool(control) || title_capture.on(); }

Input input() {
    std::lock_guard lk(input_lock);
    Input in = current_input;
    input_script.apply(top_frames, in);
    control.apply(in);
    title_capture.press(top_frames, in);
    if (goal_replay::replay_input(in)) return in; // a goal replay: the input of then
    // the HID module reads the input once per update (60 a second): that count keys the recording
    const uint64_t sample = input_samples++;
    if (session::playing()) {
        const session::Pad p = session::played(sample);
        in = {};
        in.buttons = p.buttons, in.circle_x = p.circle_x, in.circle_y = p.circle_y;
        in.touching = p.touching, in.touch_x = p.touch_x, in.touch_y = p.touch_y, in.touch_beside = p.touch_beside;
        in.command = p.command;
    } else if (session::recording()) {
        session::Pad p;
        p.buttons = in.buttons & 0xCFFFu, p.circle_x = in.circle_x, p.circle_y = in.circle_y;
        p.touching = in.touching;
        if (in.touching) p.touch_x = in.touch_x, p.touch_y = in.touch_y, p.touch_beside = in.touch_beside;
        p.command = in.command;
        session::replay_record(sample, p);
    }
    if (goal_replay::switched_on()) goal_replay::log_input(in);
    return in;
}

void play_audio(const int16_t *samples, int frames) {
    if (!samples || frames <= 0) return;
    wav_dump.write(samples, frames);
    std::lock_guard lk(audio_lock);
    const bool audio_log = audio_diagnostics_enabled();
    if (!audio_stream || audio_paused) {
        if (audio_log) audio_diagnostic.break_interval();
        return;
    }
    if (audio_rewinding) {
        if (audio_log) audio_diagnostic.break_interval();
        audio_pacer.next(audio_pacer.target(), frames, 0, true);
        audio_underrun_samples.store(0, std::memory_order_relaxed);
        return;
    }

    refit_audio_device_locked();
    const int underrun = audio_underrun_samples.exchange(0, std::memory_order_relaxed);
    const bool was_gap = std::exchange(audio_gap, false);
    const int effective_underrun = was_gap ? 0 : underrun;
    const bool silent_frame = audio::is_silent_frames(samples, frames);

    // Keep the persistent mono/fade scratch buffer warm before taking the stream lock.
    if (audio_work_buf.size() < size_t(audio::kAudioChunkFrames) * 2)
        audio_work_buf.resize(size_t(audio::kAudioChunkFrames) * 2);

    SDL_LockAudioStream(audio_stream);
    const int queued_bytes = SDL_GetAudioStreamQueued(audio_stream);
    const int queued = queued_bytes / 4;
    if (audio_device_resumed && !was_gap) audio_period_min_queued = std::min(audio_period_min_queued, queued);
    if (audio_log) {
        if (audio_device_resumed && !was_gap && !audio_fast_forward && queued_bytes >= 0)
            audio_diagnostic.observe(SDL_GetTicksNS(), queued, frames);
        else audio_diagnostic.break_interval();
    }
    const uint32_t prev_underruns = audio_pacer.stats().underruns;
    const audio::AudioPacer::Decision d =
        audio_pacer.next(queued, frames, effective_underrun, audio_fast_forward, 0, silent_frame);
    if (audio_pacer.stats().underruns > prev_underruns) {
        audio_starves.fetch_add(1, std::memory_order_relaxed);
    }
    if (d.stretch) audio_longer.fetch_add(1, std::memory_order_relaxed);
    SDL_SetAudioStreamFrequencyRatio(audio_stream, float(d.ratio));
    if (d.push) {
        if (d.silence > 0) {
            play_audio_tail(audio_stream); // what play_on() was playing does not stop short
            static constexpr int kZeroChunk = 512;
            static constexpr int16_t kZeros[kZeroChunk * 2] = {};
            int rem = d.silence;
            while (rem > 0) {
                const int chunk = std::min(rem, kZeroChunk);
                SDL_PutAudioStreamData(audio_stream, kZeros, chunk * 4);
                audio_history.push(kZeros, chunk);
                rem -= chunk;
            }
        }
        if (d.fade_in) audio_stretch.reset();
        int made = 0;
        const int16_t *sound = audio_stretch.push(samples, frames, d.stretch, made);
        audio::for_each_audio_chunk(sound, made, audio_mono, d.fade_in, d.fade_out, audio_work_buf,
                                    [&](const int16_t *chunk, int n) {
                                        SDL_PutAudioStreamData(audio_stream, chunk, n * 4);
                                        audio_history.push(chunk, n);
                                    });
        audio_tail_played = d.fade_out; // nothing for play_on() to go on from
        audio_silenced = false;
    } else if (d.fade_tail) {
        play_audio_tail(audio_stream);
    }
    SDL_UnlockAudioStream(audio_stream);

    if (!audio_device_resumed && d.push) {
        SDL_ResumeAudioStreamDevice(audio_stream);
        audio_device_resumed = true;
        audio_last_log_ms = SDL_GetTicks();
        if (audio_log) audio_diagnostic.begin(SDL_GetTicksNS(), audio_diagnostic_counters());
    }
    const uint64_t now_ms = SDL_GetTicks();
    if (now_ms - audio_last_log_ms >= 5000) {
        if (audio_log) {
            const audio::AudioPacer::Stats &st = audio_pacer.stats();
            LOG("[pacing] audio: %u underruns (%.0f ms of silence), %u refills, %u dropped; queue min %.1f ms, target %.0f ms",
                st.underruns, double(st.silence_samples) * 1e3 / double(AUDIO_RATE), st.refills, st.dropped,
                audio_period_min_queued == (1 << 30) ? 0.0
                                                     : double(audio_period_min_queued) * 1e3 / double(AUDIO_RATE),
                double(audio_pacer.target()) * 1e3 / double(AUDIO_RATE));
            const auto summary = audio_diagnostic.take(SDL_GetTicksNS(), audio_diagnostic_counters());
            const auto detail = audio::telemetry::format(summary, audio_pacer.target());
            LOG("[pacing] audio detail: %s", detail.data());
        }
        audio_period_min_queued = 1 << 30;
        audio_last_log_ms = now_ms;
    }
}

void audio_fade_out() {
    std::lock_guard lk(audio_lock);
    fade_out_audio_locked();
}

void audio_restart() {
    std::lock_guard lk(audio_lock);
    restart_audio_locked();
}

void flush_audio() { wav_dump.flush(); }

void end_session(const char *reason) {
    static std::atomic<bool> ended{false};
    if (ended.exchange(true)) return;
    {
        std::lock_guard lk(audio_lock);
        if (audio_stream) {
            const audio::AudioPacer::Stats &st = audio_pacer.stats();
            LOG("[audio] %u underruns (%.0f ms of silence), %u frames dropped, %u device events; queue target %.0f ms, %u frames made longer",
                st.underruns, double(st.silence_samples) * 1e3 / double(AUDIO_RATE), st.dropped,
                audio_device_events, double(audio_pacer.target()) * 1e3 / double(AUDIO_RATE), st.longer);
        }
    }
    session::end(reason);
}

void save_screen_picture(const std::string &path) {
    // the screen the game plays on: the window's large one; with no window, the bottom one (IE3's
    // field and matches) unless only the top one shows a 3D scene
    int screen = big_screen.load(std::memory_order_acquire);
    if (screen < 0) {
        const pica::SceneInfo si = pica::scene_info();
        screen = si.top_3d_draws > 0 && si.bottom_3d_draws == 0 ? 0 : 1;
    }
    std::lock_guard lk(frame_lock);
    if (has_pixels(screen)) {
        write_png_async(frames[screen], frame_width[screen], frame_height[screen], path);
        return;
    }
    // Drawn by the GPU: the window reads it at its next frame. Also right after a quick load, which takes the GPU's
    // picture away: its size is still there, with no pixels behind it.
    std::lock_guard tl(thumbnail_lock);
    pending_thumbnail = path;
    pending_thumbnail_screen = screen;
}

bool rewind_held() {
    if (goal_replay::active()) return false; // a goal replay keeps the rewind as it was
    if (rewind_key_held.load(std::memory_order_acquire)) return true;
    std::lock_guard lk(control.lock);
    return control.rewinding;
}

std::string current_place() {
    std::lock_guard lk(place_lock);
    return last_place;
}

void present(int screen, const uint8_t *rgba, int width, int height) {
    if (screen == 0) {
        // YW2_TRACE_FROM=<frame>: turns on GPU draw tracing at a frame (to inspect one scene)
        static const int trace_from = std::getenv("YW2_TRACE_FROM") ? std::atoi(std::getenv("YW2_TRACE_FROM")) : -1;
        if (++top_frames == trace_from) log_cfg::gpu = true;
        if (trace_from >= 0 && top_frames == trace_from + 12) log_cfg::gpu = false;
    }
    frame_dump.frame(screen, rgba, width, height);
    frame_hashes.frame(screen, rgba, width, height);
    // NTR_REPLAY_HASHES=<file> (tests): "<game frame> <g|r><screen> <hash>" for each frame drawn by
    // the CPU, r for a goal replay's frames: a replay's frames against the first time's
    {
        static std::FILE *replay_hashes = [] {
            const char *path = std::getenv("NTR_REPLAY_HASHES");
            return path && *path ? std::fopen(path, "w") : nullptr;
        }();
        if (replay_hashes) {
            const bool replaying = goal_replay::phase() == goal_replay::Phase::Running;
            std::fprintf(replay_hashes, "%d %c%d %016llx\n", replaying ? goal_replay::replay_frame() : goal_replay::frame_now(),
                         replaying ? 'r' : 'g', screen, (unsigned long long)screen_hash(rgba, size_t(width) * size_t(height) * 4));
            std::fflush(replay_hashes);
        }
    }
    if (screen == 0) title_capture.frame(top_frames, rgba, width, height);
    const bool black = is_rgba_solid_black(rgba, width, height);
    if (go_watched.load(std::memory_order_relaxed))
        if (uint8_t places[sizeof go_top]; go_screens::read(rgba, width, height, places)) (screen ? go_bottom_seen : go_top_seen)(places);
    std::lock_guard lk(frame_lock);
    frames[screen].assign(rgba, rgba + size_t(width) * height * 4);
    frame_width[screen] = width, frame_height[screen] = height;
    gpu_frame[screen] = nullptr;
    frame_solid_black[screen] = black;
    frame_dirty[screen] = true;
    // with no window, YW2_CONTROL runs once both screens of a frame are in
    if (headless.load(std::memory_order_acquire)) {
        if (screen == 0) headless_bench.on_top_frame();
        if (screen == 1) {
            static uint64_t hl_last_cro_gen = UINT64_MAX;
            static uint64_t hl_last_poll_frame = UINT64_MAX;
            static std::vector<std::string> hl_mods;
            static ie3_save::Ie3MemoryState hl_mem{};
            static std::string hl_last_place;
            static bool hl_new_state = false;
            const uint64_t gen = cro::module_generation();
            const bool cro_changed = (gen != hl_last_cro_gen);
            if (cro_changed) {
                hl_last_cro_gen = gen;
                hl_mods = cro::loaded_modules();
                achievements::manager().on_cro_modules_changed(hl_mods);
            }
            const uint64_t fnum = top_frames.load(std::memory_order_relaxed);
            const bool has_ie3 = ie3_save::is_ina_main3ogre_loaded(hl_mods);
            if (!has_ie3) {
                hl_mem = {};
            } else if (cro_changed || hl_last_poll_frame == UINT64_MAX || fnum - hl_last_poll_frame >= 6) {
                hl_last_poll_frame = fnum;
                hl_mem = discord::read_live_ie3_memory_state(hl_mods);
                if (hl_mem.valid) achievements::manager().on_ie3_memory_state(hl_mem);
                // a 4v4 battle clears its flag while its end screens show: it stays one until the scene changes
                static bool hl_play_4v4 = false;
                if (hl_mem.valid && hl_mem.scene_id == ie3_save::kScenePlay) {
                    if (hl_mem.is_4v4) hl_play_4v4 = true;
                    else if (hl_play_4v4) hl_mem.is_4v4 = true;
                } else if (hl_mem.valid) {
                    hl_play_4v4 = false;
                }
                hl_new_state = true;
            }
            // the speedrun timer and the match statistics (the bot's runs, tests), as with a window
            {
                const Settings &hs = settings();
                game::text_speed::set(hs.text_speed);
                set_match_difficulty(hs.match_difficulty);
                game::ground::on.store(hs.ground_marks, std::memory_order_relaxed);
                pica::soft_shadows::on.store(hs.soft_shadows, std::memory_order_relaxed);
                pica::soft_shadows::sunny.store(hs.sunlight, std::memory_order_relaxed);
                game::button_play::wanted.store(hs.button_play, std::memory_order_relaxed);
                game::button_play::second_way.store(hs.button_style != "first", std::memory_order_relaxed);
                set_screens(hs.screens);
                set_pictures(hs);
                if (control.rewinding) speedrun::assist("rewind");
                if (control.fast_forward.load()) speedrun::assist("fast_forward");
                speedrun::frame(hs.speedrun_timer, hs.match_stats, hl_mem, hl_new_state, input().buttons,
                                false, goal_replay::active());
                hl_new_state = false;
            }
            bool story_active = achievements::manager().story_gameplay_active();
            if (!hl_mem.valid || hl_mem.scene_id == 0) {
                const pica::SceneInfo si = pica::scene_info();
                story_active = achievements::manager().on_scene_3d_state(si.bottom_3d_draws > 0, si.serial);
            }
            const std::string place = discord::place_for_ie3_state(hl_mem, hl_mods, story_active);
            session::place(discord::english_place_for_ie3_state(hl_mem, hl_mods, story_active));
            if (!place.empty() && place != hl_last_place) {
                hl_last_place = place;
                set_current_place(place);
                LOG("discord: place = %s", place.c_str());
            }
            if (control) control.tick(top_frames, save_screens, frame_hash);
        }
    }
}

void present_gpu(int screen, SDL_GPUTexture *texture, int width, int height, bool solid_black) {
    if (screen == 0) {
        static const int trace_from = std::getenv("YW2_TRACE_FROM") ? std::atoi(std::getenv("YW2_TRACE_FROM")) : -1;
        if (++top_frames == trace_from) log_cfg::gpu = true;
        if (trace_from >= 0 && top_frames == trace_from + 12) log_cfg::gpu = false;
    }
    std::lock_guard lk(frame_lock);
    gpu_frame[screen] = texture;
    frames[screen].clear(); // an older picture, whatever the size
    frame_width[screen] = width, frame_height[screen] = height;
    frame_solid_black[screen] = solid_black;
    frame_dirty[screen] = true;
}

// a dump this executable can't play: hand it to the one that can, or say why not (false)
bool hand_off_or_explain(const std::string &dump_path, std::string *problem) {
    Route r = route(dump_path);
    if (r.kind == Route::HERE) return true;
    if (r.kind == Route::OTHER) {
#if defined(__ANDROID__)
        *problem = "Android requires a matching installed game module.";
#else
        play_in(r.binary.c_str(), dump_path); // returns only on failure
        *problem = "Could not start " + r.binary + ".";
#endif
        return false;
    }
    *problem = route_problem(r);
    return false;
}

// What the game leaves for its next start when it loses the graphics card (video/gpu/card_loss.h)
std::filesystem::path card_loss_file() { return platform::data_dir() / "savestates" / "card-lost"; }

// The card whose picture never came (video/gpu/empty_picture.h)
std::filesystem::path empty_picture_file() { return platform::data_dir() / "savestates" / "card-empty"; }
std::string empty_picture_now(const std::string &card, const std::string &api) {
#ifdef CLOCKWORK_COMMIT
    return pica::gpu::empty_picture_text(card, api, CLOCKWORK_COMMIT);
#else
    return pica::gpu::empty_picture_text(card, api, "");
#endif
}

// Reads it and uses it up
pica::gpu::CardLoss take_card_loss() {
    std::error_code ec;
    std::string text;
    {
        std::ifstream in(card_loss_file());
        if (!in) return {};
        std::getline(in, text);
    }
    std::filesystem::remove(card_loss_file(), ec);
    return pica::gpu::read_card_loss(text, std::time(nullptr));
}

void run(void (*start)(const char *dump), const char *cli_dump, bool force_launcher, bool play) {
    game_start = start;
    // SDL's internal checks (on in some distributions' builds of SDL) must never stop the game
    // with a dialog, and are logged only in diagnostic/GPU-trace mode to keep normal logs clean.
    SDL_SetAssertionHandler(
        [](const SDL_AssertData *d, void *) {
            if (log_cfg::diagnostic || log_cfg::gpu)
                LOG("SDL check: %s (%s:%d, %s)", d->condition, d->filename, d->linenum, d->function);
            return SDL_ASSERTION_ALWAYS_IGNORE;
        },
        nullptr);
    Settings &s = settings();
    auto init_achievements_runtime = [&](uint64_t program_id, const KnownDump *known) {
        std::filesystem::path exe_dir;
        if (const char *base = SDL_GetBasePath(); base && *base) exe_dir = std::filesystem::path(base);
        auto &ach = achievements::manager();
        const char *tile = ie_recomp_tile_slug(program_id);
        if (!tile) {
            // No GO achievements are defined; don't load IE3 progress or open an unsupported hub session.
            ach.load_definitions({});
            ach.load_state({});
            if (known && std::strcmp(known->game, "iego") == 0) {
                hle::fs::set_save_write_callback([](const std::filesystem::path &path, uint64_t bytes) {
                    // head.ie4 exists even for a new game; only the non-empty gameplay file counts as a save.
                    if (bytes && path.filename() == "game.ie4") session::game_saved();
                });
            }
            return;
        }
        const std::filesystem::path def_path = achievements::find_definitions_path(exe_dir, platform::data_dir());
        const bool loaded = !def_path.empty() && ach.load_definitions(def_path);
        const std::filesystem::path state_path = platform::game_dir(program_id) / "achievements.json";
        ach.load_state(state_path);
        const std::string rl_game = std::string("ie-recomp--") + tile;
        const std::string rl_ver = (known && known->version && *known->version) ? known->version : "ie3_eur";
        ach.set_rl_info(rl_game, rl_ver);
        ach.init_rl_session();
        cro::set_module_loaded_callback([](const std::string &name) { achievements::manager().on_cro_loaded(name); });
        hle::fs::set_save_write_callback([](const std::filesystem::path &path, uint64_t bytes) {
            if (bytes && achievements::is_ie3_save_filename(path.filename().string())) session::game_saved();
            achievements::manager().on_save_written(path, bytes);
        });
        if (loaded) {
            LOG("achievements: loaded %d definitions (%d unlocked)", ach.total_count(), ach.unlocked_count());
        }
    };
    auto shutdown_achievements_runtime = [] {
        speedrun::shutdown(); // every exit goes through here: the run is written
        cro::set_module_loaded_callback(nullptr);
        hle::fs::set_save_write_callback(nullptr);
        auto &ach = achievements::manager();
        if (ach.total_count() > 0) {
            LOG("achievements: %d/%d unlocked (%d/%d pts)", ach.unlocked_count(), ach.total_count(),
                ach.unlocked_points(), ach.total_points());
        }
        ach.shutdown();
    };
    auto load_headless_ie_config = [&](const char *dump_path) {
        if (!dump_path) return;
        uint64_t program_id = 0;
        const KnownDump *known = nullptr;
        if (auto id = peek_program_id(dump_path)) {
            program_id = *id;
            known = find_dump(program_id);
        }
        start_session(program_id, true);
        // no window to stop it: a signal ends the session here
        std::thread([] {
            while (!termination_requested) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            end_session("terminated by signal");
            hle::fs::flush_all();
            flush_audio();
            std::fflush(nullptr);
            std::_Exit(0);
        }).detach();
        ie_set_cartridge(program_id);
        const std::filesystem::path ie_cfg_path =
            resolve_ie3_config_path(program_id, platform::config_path(), platform::data_dir(), platform::ie_recomp_mode());
        if (!ie_cfg_path.empty()) {
            s.load_ie_config(ie_cfg_path, window_title(known), 16.0f / 9.0f, 60.0f);
            send_sound_levels();
            ui::set_language_code(s.ui_language);
        }
        s.screens = "original", s.text_font = "ds"; // a scripted run reads the game's own screens
        pica::set_daylight_supported(known && std::strcmp(known->game, "ie3") == 0);
        pica::set_flat_pitch_supported(!(known && std::strcmp(known->game, "iego") == 0));
        pica::set_daylight_mode(trials_shown() ? s.sky_time : "default");
        pica::set_weather_mode(trials_shown() ? s.sky_weather : "default");
        speedrun::init(window_title(known), s.ie_ini_path.empty() ? std::string("ie3") : s.ie_ini_path.stem().string());
        init_achievements_runtime(program_id, known);
    };
    const char *env_headless = std::getenv("YW2_HEADLESS");
    if (headless.load(std::memory_order_acquire) || (env_headless && *env_headless && std::strcmp(env_headless, "0") != 0)) {
        headless.store(true, std::memory_order_release);
        if (!cli_dump) fatal("headless mode needs the dump path on the command line");
        if (std::string problem; !hand_off_or_explain(cli_dump, &problem)) fatal("%s", problem.c_str());
        load_headless_ie_config(cli_dump);
        if (int m = 0; pica::parse_widescreen_env(std::getenv("YW2_WIDESCREEN"), &m)) pica::set_widescreen_margin(m);
        if (const char *scale = std::getenv("YW2_SCALE")) pica::set_resolution_scale(std::atoi(scale));
        headless_bench.start_if_requested();
        start(cli_dump);
        end_session("the game ended");
        shutdown_achievements_runtime();
        hle::fs::flush_all();
        flush_audio();
        std::fflush(nullptr);
        std::_Exit(0);
    }
    const bool ie_mode = platform::ie_recomp_mode();
#ifdef __ANDROID__
    const bool phone_mode = true, native_phone = true;
#else
    const char *phone_test = std::getenv("NTR_PHONE_CONTROLS"); // desktop integration test only
    const bool phone_mode = phone_test && std::strcmp(phone_test, "1") == 0;
    const bool native_phone = false;
#endif
    pause_menu::set_phone_mode(phone_mode);
    // Route real fingers ourselves: a mouse generated from the first finger
    // would otherwise press the stylus while the virtual circle pad is held.
    if (phone_mode) SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    phone_lifecycle::before_init();
#endif
    fatal_title = "IE Recomp: game stopped";
    SDL_SetAppMetadata("IE Recomp", nullptr, "io.github.nassct.ierecomp");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        headless.store(true, std::memory_order_release);
        LOG("no window available; running headless");
        if (!cli_dump) fatal("no window and no dump path given");
        load_headless_ie_config(cli_dump);
        headless_bench.start_if_requested();
        start(cli_dump);
        end_session("the game ended");
        shutdown_achievements_runtime();
        hle::fs::flush_all();
        flush_audio();
        std::fflush(nullptr);
        std::_Exit(0);
    }
    // apart: no sound is no reason for no game
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) LOG("audio: no sound on this computer (%s)", SDL_GetError());
#ifdef __ANDROID__
    phone_lifecycle::install();
#endif
    SDL_SetEventFilter(pad_holds_filter, nullptr);
    main_thread_id.store(SDL_GetCurrentThreadID(), std::memory_order_release);
    // no settings yet: the PC's language, as the launcher does (owner, 2026-12-24)
    if (SDL_Locale **locales = SDL_GetPreferredLocales(nullptr)) {
        if (locales[0] && locales[0]->language) s.first_language = ie_first_language(locales[0]->language);
        SDL_free(locales);
    }
    s.load();
    if (cli_dump) {
#if defined(__ANDROID__)
        // The native host passed a private marker for an already-open SAF
        // descriptor, not a filesystem path. Never normalize or reopen it.
        s.game_path = cli_dump;
#else
        std::error_code ec;
        auto absolute = std::filesystem::absolute(cli_dump, ec);
        s.game_path = ec ? cli_dump : absolute.string();
#endif
    }

    Layout layout;
    layout.phone_enabled = phone_mode;
    phone::Pad phone_pad;
    PhonePadArt phone_art;
    phone::ShownWords phone_words;
    bool phone_manual_hidden = false, phone_gamepad = false;
    uint64_t phone_last_touch = SDL_GetTicks();
    auto phone_fade = [&] {
        if (!layout.phone_visible) return 1.0f;
        const float elapsed = float(SDL_GetTicks() - phone_last_touch) / 1000.0f;
        return phone::fade_alpha(s.touch_autohide, elapsed, phone_pad.any_held());
    };
    auto update_phone_visibility = [&] {
        const bool available = s.touch_controls != "off" && (s.touch_controls == "on" || !phone_gamepad);
        const bool next = available && !phone_manual_hidden;
        const bool handle = available && phone_manual_hidden;
        if (next != layout.phone_visible || handle != layout.phone_handle) {
            phone_pad.reset();
            phone_last_touch = SDL_GetTicks();
        }
        layout.phone_visible = next;
        layout.phone_handle = handle;
    };
    update_phone_visibility();
    phone::MenuPointer<phone::FingerId> phone_ui_pointer;
    bool phone_ui_mouse_to_imgui = false;
    phone::MenuGesture phone_menu_gesture;
    uint64_t phone_back_until = 0; // the phone's Back over a page is the game's B until then
    uint64_t phone_tap_until = 0;  // a tap over what the game says on a page is the stylus until then
    SDL_FPoint phone_tap{};
    bool resume_phone_on_foreground = false, phone_background = false;
    layout.update();
    // the controller's stylus cursor ([gamepad] cursor_stick, cursor_speed, cursor_acceleration)
    StylusCursor stylus;
    bool mouse_touching = false; // the mouse is the stylus this frame: the cursor hides
    game::button_play::View button_view; // what the buttons act on in a match, this frame
    match_hud::Scene match_scene;        // the match for our own display, this frame
    uint32_t movie_pictures = 0;         // the last count seen (pica::movie_pictures)
    uint64_t movie_until = 0;            // a movie is on screen until then
    bool movie_shown = false;
    uint64_t field_alone_until = 0;      // a moment more than the match says: a 3D scene takes a while to load
    bool hud_pressed = false;            // the mouse's button is down since our commands were shown
    int hud_command = 0;                 // Input::command
    uint64_t hud_command_until = 0;      // at least until then
    bool pen_blocked = false;            // the pad's stylus is down since our commands were shown
    auto configure_stylus = [&] {
        stylus.stick = StylusCursor::stick_from_name(s.cursor_stick.c_str());
        stylus.speed = float(std::clamp(s.cursor_speed, 1, 10));
        stylus.accelerate = s.cursor_acceleration;
    };
    configure_stylus();
    // Stacked and side by side keep the 3DS screens' shape: the window is sized in whole multiples
    // of them ([video] window_scale) and, with [video] integer_scale, the picture is enlarged by
    // whole multiples only (also in the second window), as on the DS games.
    auto scaled_layout = [&] {
        const std::string layout = s.layout_in_use();
        return !phone_mode && !s.second_window && (layout == "stacked" || layout == "side-by-side");
    };
    int applied_window_scale = 0; // the window_scale the window was last sized to (0: none)
    // start at about 85% of the desktop (the image scales with the window)
    float scale = 2.0f;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)) {
        const float fit = std::min(float(usable.w) / layout.w, float(usable.h) / layout.h);
        scale = std::clamp(fit * 0.85f, 1.0f, 6.0f);
        if (scaled_layout()) scale = std::clamp(float(std::clamp(s.window_scale, 1, 4)), 1.0f, std::max(1.0f, fit));
    }
    int window_w = int(layout.w * scale), window_h = int(layout.h * scale);
    // A desktop-only phone preview runs the exact same layout and menus with
    // a chosen phone-shaped window. It does not change the normal PC mode.
    if (phone_mode && !native_phone) {
        int pw = 0, ph = 0;
        if (const char *shape = std::getenv("NTR_PHONE_SIZE"); shape &&
            std::sscanf(shape, "%dx%d", &pw, &ph) == 2 && pw >= 320 && ph >= 320 && pw <= 4096 && ph <= 4096) {
            window_w = pw; window_h = ph;
        }
    }
    SDL_Window *window = SDL_CreateWindow("Inazuma Eleven 3",
                                          window_w, window_h,
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) fatal("cannot create window: %s", SDL_GetError());
    auto refresh_phone_window = [&] {
        if (!phone_mode) return;
        int ww = 0, wh = 0;
        if (!SDL_GetWindowSize(window, &ww, &wh) || ww <= 0 || wh <= 0) return;
        SDL_Rect safe{0, 0, ww, wh};
        SDL_GetWindowSafeArea(window, &safe);
        if (const char *cut = native_phone ? nullptr : std::getenv("NTR_PHONE_CUT")) { // left,top,right,bottom: a notch, for the tests
            int l = 0, t = 0, r = 0, b = 0;
            if (std::sscanf(cut, "%d,%d,%d,%d", &l, &t, &r, &b) == 4 && l >= 0 && t >= 0 && r >= 0 && b >= 0 && l + r < ww / 2 && t + b < wh / 2) safe = {l, t, ww - l - r, wh - t - b};
        }
        const Rect next{float(safe.x), float(safe.y), float(safe.w), float(safe.h)};
        if (layout.phone_w != ww || layout.phone_h != wh || layout.phone_safe.x != next.x || layout.phone_safe.y != next.y ||
            layout.phone_safe.w != next.w || layout.phone_safe.h != next.h) {
            phone_pad.reset();
            phone_last_touch = SDL_GetTicks();
            layout.phone_w = float(ww); layout.phone_h = float(wh); layout.phone_safe = next;
        }
    };
    refresh_phone_window();
    if (phone_mode) s.second_window = false;
    if (scaled_layout()) applied_window_scale = std::clamp(s.window_scale, 1, 4);
    // with the GPU renderer, the window's renderer shares its device, so GPU-rendered frames are
    // shown without copies
    SDL_Renderer *renderer = nullptr;
    auto main_presentation = [&] {
        return s.integer_scale && scaled_layout() ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE
                                                  : whole_or_bars(renderer, layout.w, layout.h);
    };
    SDL_GPUDevice *device = nullptr;
    std::string created_api;
    bool created_gpu = false;
    bool created_prefer_igpu = false;
    // The program started again because the graphics card stopped answering (video/gpu/card_loss.h)
    const pica::gpu::CardLoss card_loss = take_card_loss();
    bool no_card = pica::gpu::without_the_card(card_loss.times);
    if (card_loss.times) {
        resume_file::want();
        if (card_loss.empty) LOG("gpu: started again because no picture came");
        else LOG("gpu: started again after the graphics card was lost (%d in a row)%s", card_loss.times,
                 no_card ? "; drawing on the CPU this time" : "");
    }
    auto create_2d_renderer = [&] {
        if (no_card) // not through the Vulkan or Direct3D 12 it was lost with
            for (const char *name : {"direct3d11", "opengl", "software"})
                if ((renderer = SDL_CreateRenderer(window, name))) return;
        const char *driver = sdl_renderer_driver_for_api(s.video_api);
        if (driver) {
            renderer = SDL_CreateRenderer(window, driver);
            if (!renderer) LOG("video: backend %s unavailable; using default renderer", driver);
        }
        if (!renderer && !(renderer = SDL_CreateRenderer(window, nullptr)))
            fatal("cannot create a renderer: %s", SDL_GetError());
    };
    auto create_renderer = [&] {
        created_api = s.video_api;
        created_gpu = s.gpu_renderer;
        created_prefer_igpu = s.prefer_integrated_gpu;
        gpu_description.clear();
        if (!s.gpu_renderer) { // turned off by the player: once on again, the card is tried again
            std::error_code ec;
            std::filesystem::remove(empty_picture_file(), ec);
        }
        if (s.gpu_renderer && !no_card) {
            SDL_PropertiesID props = SDL_CreateProperties();
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN, true);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, s.prefer_integrated_gpu);
            // SDL turns its own checks on unless told otherwise. Since 3.4.18 they compare each viewport with the
            // size of the last target begun on the whole device, by any thread: the game's pass and the window's
            // run at the same time, so a right viewport was now and then refused, and the picture drawn too big.
            // YW2_GPU_CHECKS=1 brings them back, to look for a mistake of ours.
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN,
                                   std::getenv("YW2_GPU_CHECKS") != nullptr);
            if (s.video_api == "vulkan")
                SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
            else if (s.video_api == "metal")
                SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "metal");
            // Direct3D 12 requires DXIL shaders which the 3DS GPU backend does not bundle;
            // legacy "d3d12" configs stay on auto so SDL_GPU selects Vulkan (SPIR-V) cleanly.
            device = SDL_CreateGPUDeviceWithProperties(props);
            SDL_DestroyProperties(props);
            if (device) { // which GPU and driver: the first thing to check when it runs slowly
                SDL_PropertiesID p = SDL_GetGPUDeviceProperties(device);
                const char *name = SDL_GetStringProperty(p, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown GPU");
                const char *driver = SDL_GetStringProperty(p, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "");
                const char *version = SDL_GetStringProperty(p, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "");
                gpu_description = std::string(name) + " (" + driver + (*version ? " " : "") + version + ")";
                LOG("gpu: %s", gpu_description.c_str());
                std::string empty;
                std::getline(std::ifstream(empty_picture_file()) >> std::ws, empty);
                if (!empty.empty() && empty == empty_picture_now(gpu_description, created_api)) {
                    LOG("gpu: no picture came with this card and driver; drawing on the CPU");
                    gpu_description.clear(); // the menu names the card only when it draws
                    SDL_DestroyGPUDevice(device);
                    device = nullptr;
                    no_card = true;
                    create_2d_renderer();
                    return;
                }
            }
            if (device && !(renderer = SDL_CreateGPURenderer(device, window))) {
                gpu_description.clear();
                SDL_DestroyGPUDevice(device);
                device = nullptr;
            }
            if (!device) {
                bool gpu_driver = false;
                for (int i = 0; i < SDL_GetNumGPUDrivers(); i++) {
                    const std::string_view drv(SDL_GetGPUDriver(i));
                    gpu_driver |= (drv == "vulkan" || drv == "metal");
                }
                if (log_cfg::diagnostic || log_cfg::gpu) {
                    LOG("gpu: software renderer fallback (%s%s)", SDL_GetError(),
                        gpu_driver ? "" : "; SDL3 built without Vulkan/Metal");
                } else {
                    LOG("gpu: using software renderer (%s)", gpu_driver ? "CPU fallback" : "GPU driver unavailable");
                }
            }
        }
        if (!renderer) create_2d_renderer();
    };
    fatal_window = window;
    fatal_hook = show_fatal;

    // the launcher, unless turned off (Shift at startup or --launcher brings it back)
    bool shift = SDL_GetModState() & SDL_KMOD_SHIFT;
#if defined(__ANDROID__)
    bool have_dump = s.game_path == android_cartridge_source();
#else
    bool have_dump = !s.game_path.empty() && std::filesystem::is_regular_file(s.game_path);
#endif
    bool no_launcher = play || std::getenv("YW2_NO_LAUNCHER") != nullptr; // --play, unattended test runs
    bool launcher = !no_launcher && (s.show_launcher || force_launcher || shift || !have_dump);
    for (;;) { // until a dump this executable plays is chosen
        if (launcher) {
            if (!renderer) {
                create_renderer();
                SDL_SetRenderVSync(renderer, 1);
            }
            if (!run_launcher(window, renderer, gpu_description)) {
                hle::fs::flush_all();
                flush_audio();
                std::fflush(nullptr);
                std::_Exit(0);
            }
        }
        std::string problem;
        if (hand_off_or_explain(s.game_path, &problem)) break;
        LOG("%s", problem.c_str());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "IE Recomp", problem.c_str(), window);
        if (no_launcher) {
            hle::fs::flush_all();
            flush_audio();
            std::fflush(nullptr);
            std::_Exit(1);
        }
        launcher = true;
    }
    game_path = s.game_path;
    std::string game_id; // for its layouts
    uint64_t program_id = 0;
    const KnownDump *known = nullptr;
    if (auto id = peek_program_id(game_path)) {
        program_id = *id;
        known = find_dump(program_id);
        if (known) game_id = known->game;
    }
    const std::string title = window_title(known);
    fatal_title = title + " stopped";
    SDL_SetWindowTitle(window, title.c_str());
    load_cartridge_icon(game_path);
    set_cartridge_icon(window);

    float disp_aspect = 16.0f / 9.0f, disp_hz = 60.0f;
    display_metrics(window, disp_aspect, disp_hz);
    ie_set_cartridge(program_id);
    // NTR_GO_FOLLOW=1 (trial): the screen that has the action goes large instead, by itself
    s.both_screens = known && std::strcmp(known->game, "iego") == 0 && !std::getenv("NTR_GO_FOLLOW");
    const std::filesystem::path ie_cfg_path =
        resolve_ie3_config_path(program_id, platform::config_path(), platform::data_dir(), platform::ie_recomp_mode());
    if (!ie_cfg_path.empty()) {
        s.load_ie_config(ie_cfg_path, title, disp_aspect, disp_hz);
    } else { // one the cartridge lacks: English
        static const char *const CODES[] = {"en", "fr", "de", "it", "es"};
        s.language = ie_language_to_ctr(CODES[std::clamp(s.language, 1, 5) - 1], s.ui_language);
    }
    send_sound_levels();
    ui::set_language_code(s.ui_language);
    start_session(program_id, false);
    init_achievements_runtime(program_id, known);

    if (!renderer) {
        create_renderer();
    } else if (s.gpu_renderer != created_gpu || s.video_api != created_api ||
               s.prefer_integrated_gpu != created_prefer_igpu) { // changed in launcher or IE config
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
        if (device) SDL_DestroyGPUDevice(device), device = nullptr;
        create_renderer();
    }
    if (device && !pica::gpu::init(device)) {
        LOG("gpu: renderer unavailable; drawing on the CPU");
        gpu_description.clear();
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
        SDL_DestroyGPUDevice(device);
        device = nullptr;
        create_2d_renderer();
    }

    // apply the settings
    bool hw_vsync = false, free_running = false, presents_at_once = false;
    const auto apply_vsync = [&] {
        hw_vsync = s.vsync && !free_running && SDL_SetRenderVSync(renderer, 1);
        if (!hw_vsync) SDL_SetRenderVSync(renderer, 0);
        // Without a limit the pictures must not wait for the display. SDL's "no vsync" is a mailbox on Direct3D 12 and Vulkan, which
        // Windows may still empty once per refresh (360 pictures at most on a 360 Hz screen): immediate goes past it, and may tear.
        SDL_GPUDevice *gpu = SDL_GetGPURendererDevice(renderer);
        if (!gpu || hw_vsync || (!free_running && !presents_at_once)) return;
        const bool mailbox = !free_running && SDL_WindowSupportsGPUPresentMode(gpu, window, SDL_GPU_PRESENTMODE_MAILBOX);
        if (!mailbox && !SDL_WindowSupportsGPUPresentMode(gpu, window, SDL_GPU_PRESENTMODE_IMMEDIATE)) return;
        presents_at_once = free_running;
        SDL_SetGPUSwapchainParameters(gpu, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mailbox ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_IMMEDIATE);
    };
    apply_vsync();
    SDL_SetWindowFullscreen(window, native_phone || (!phone_mode && s.fullscreen)); // phones always use the available window
    pica::set_widescreen_margin(s.widescreen_margin);
    pica::set_resolution_scale(no_card ? 1 : s.resolution_auto ? auto_start_scale(s) : s.resolution); // (the setting stays)
    pica::set_smooth_textures(s.smooth_textures);
    pica::set_hud_scale(float(s.hud_size) / 100.0f);
    pica::set_camera_zoom(float(s.camera_zoom) / 100.0f);
    pica::set_daylight_supported(known && std::strcmp(known->game, "ie3") == 0);
    pica::set_flat_pitch_supported(!(known && std::strcmp(known->game, "iego") == 0));
    pause_menu::set_ie3_rows(!(known && std::strcmp(known->game, "iego") == 0));
    pica::set_daylight_mode(trials_shown() ? s.sky_time : "default");
    pica::set_weather_mode(trials_shown() ? s.sky_weather : "default");
    pica::set_frame_interpolation(s.frame_interpolation && s.fps_cap != 30);
    // smoothed edges on the finished screens ([video] post_aa)
    post::Passes post_passes;
    post_passes.set_renderer(renderer);
    post_passes.configure(post::aa_from_name(s.post_aa), false);
    // the same passes in the second window (its own renderer, so its own shaders and targets)
    post::Passes sub_post;
    sub_post.configure(post::aa_from_name(s.post_aa), false);
    // and for the Display page's preview, which has another size
    post::Passes view_post;
    view_post.set_renderer(renderer);
    // [accessibility] colour filter and flash limiter on the finished screens (as on the DS
    // games): a shader pass of post_passes / sub_post on the GPU renderer; without it, the
    // software renderer's frames are filtered on the CPU before they are uploaded
    a11y::ScreenFilters cpu_a11y, sub_cpu_a11y;
    std::string a11y_applied;
    auto sync_accessibility = [&]() {
        const a11y::ColorFilter filter = a11y::color_filter_from(s.color_filter);
        const int strength = std::clamp(s.color_strength, 0, 100);
        const std::string key = s.color_filter + "/" + std::to_string(strength) + (s.reduce_flashes ? "/f" : "/-");
        if (key == a11y_applied) return;
        a11y_applied = key;
        const a11y::Mat3 m = a11y::correction(filter, float(strength) / 100.0f);
        post_passes.configure_accessibility(m.data(), s.reduce_flashes);
        sub_post.configure_accessibility(m.data(), s.reduce_flashes);
        cpu_a11y.configure(filter, float(strength) / 100.0f, s.reduce_flashes, true);
        sub_cpu_a11y.configure(filter, float(strength) / 100.0f, s.reduce_flashes, true);
        static const char *const kNames[] = {"off", "protanopia", "deuteranopia", "tritanopia"};
        LOG("accessibility: colour filter %s (%d %%), flash limiter %s, on the %s", kNames[int(filter)], strength,
            s.reduce_flashes ? "on" : "off", post_passes.gpu_ready() ? "graphics card" : "processor");
    };
    sync_accessibility();
    bool ai = s.ai_upscale;
    if (const char *e = std::getenv("YW2_AI_UPSCALE")) ai = std::atoi(e) != 0; // test override
    upscale::configure(ai && pica::gpu::active(), s.ai_upscale_factor);
    if (const char *e = std::getenv("YW2_INTERP")) pica::set_frame_interpolation(std::atoi(e) != 0);
    if (const char *e = std::getenv("YW2_ZOOM")) pica::set_camera_zoom(float(std::atoi(e)) / 100.0f);
    if (const char *e = std::getenv("YW2_HUD")) pica::set_hud_scale(float(std::atoi(e)) / 100.0f);
    const bool env_scale_override = std::getenv("YW2_SCALE") != nullptr;
    if (const char *e = std::getenv("YW2_SCALE")) pica::set_resolution_scale(std::atoi(e)); // test overrides
    if (int m = 0; pica::parse_widescreen_env(std::getenv("YW2_WIDESCREEN"), &m)) pica::set_widescreen_margin(m);
    open_audio();
    const SDL_WindowID main_win_id = SDL_GetWindowID(window);
    second_win::FocusState focus;
    second_win::TouchRouter touch_router;
    auto update_audio_focus_gain = [&] {
        std::lock_guard lk(audio_lock);
        if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, focus.any()));
    };
    update_audio_focus_gain();
    layout.game = game_id;
    if (known && std::strcmp(known->game, "iego") == 0) {
        layout.go = true;
        layout.action_first = !s.both_screens;
        go_watched = true;
        pica::gpu::watch_screen(0, go_screens::kAcross, go_screens::kDown, go_top_seen);
        pica::gpu::watch_screen(1, go_screens::kAcross, go_screens::kDown, go_bottom_seen);
    }
    refresh_phone_window();
    layout.update();
    SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
    const char *rname = SDL_GetRendererName(renderer);
    LOG("window: %s renderer, %.2fx scale, fps_cap=%d", rname ? rname : "default", double(scale), s.fps_cap);
    // Localized HUD toast shown briefly over the bottom edge (screenshots, etc.)
    std::string message;
    uint64_t message_until = 0;
    auto show_message = [&](std::string text, uint64_t ms = 2800) {
        message = std::move(text), message_until = SDL_GetTicks() + ms;
    };
    std::deque<std::pair<std::string, uint64_t>> start_messages; // what the start found, one after the other
    // The disk refused the game's save (full, unplugged...), which the game may not say: the player is told, again every
    // 30 seconds while it lasts, and once when the save is written at last. It is tried again every 5 seconds, away from
    // the picture: a disk can take its time to refuse.
    uint64_t refused_told = 0, refused_tried = 0, close_asked = 0; // when (ms), 0: not
    uint32_t refused_written = 0;
    static std::atomic<bool> refused_trying{false};
    auto refused_save_tick = [&](bool hidden) { // `hidden`: no message can be seen now
        const uint64_t now = std::max<uint64_t>(SDL_GetTicks(), 1);
        if (close_asked && now - close_asked > 3000 && !pause_menu::is_open()) close_asked = 0; // the player stayed
        if (!hle::fs::save_refused()) {
            if (refused_told && !hidden) {
                if (hle::fs::refused_saves_written() != refused_written) show_message(ui::L("Your save is written now."), 4000);
                refused_told = 0; // else the game deleted that save
            }
            if (!refused_told) refused_written = hle::fs::refused_saves_written();
            refused_tried = close_asked = 0;
            return;
        }
        if (!hidden && (!refused_told || now - refused_told >= 30000)) {
            show_message(ui::L("Your save could not be written: the disk may be full. Make room and keep the game open, it tries again by itself."),
                         10000);
            refused_told = now;
        }
        if (!refused_tried) refused_tried = now;
        if (now - refused_tried < 5000 || refused_trying.exchange(true)) return;
        refused_tried = now;
        std::thread([] {
            hle::fs::retry_refused_saves();
            refused_trying.store(false);
        }).detach();
    };

    SDL_Texture *textures[2];
    for (int i = 0; i < 2; i++) {
        textures[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, WIDTHS[i],
                                        SCREEN_HEIGHT);
        if (!textures[i]) fatal("cannot create screen texture: %s", SDL_GetError());
        SDL_SetTextureScaleMode(textures[i], scale_mode());
    }

    // renderer textures wrapping the GPU renderer's frame textures
    // and the size each was made for: the GPU renderer remakes its frame textures when a frame's
    // size changes, and a new one can come back at a freed one's address; shown with the old
    // size, only its top-left part filled the screen
    struct Wrapped {
        SDL_Texture *tex = nullptr;
        int w = 0, h = 0;
    };
    std::map<SDL_GPUTexture *, Wrapped> wrapped;
    SDL_Texture *shown_gpu[2] = {nullptr, nullptr};
    SDL_GPUTexture *shown_gpu_raw[2] = {nullptr, nullptr};
    int shown_gpu_w[2] = {0, 0}, shown_gpu_h[2] = {0, 0};
    uint64_t screen_serial[2] = {0, 0};
    std::vector<SDL_GPUTexture *> pending_retire;
    auto wrap_gpu_for_renderer = [&](SDL_Renderer *target_renderer, std::map<SDL_GPUTexture *, Wrapped> &cache,
                                     SDL_GPUTexture *t, int w, int h) -> SDL_Texture * {
        if (!target_renderer || !t || !second_win::valid_frame_dims(w, h)) return nullptr;
        Wrapped &wr = cache[t];
        if (wr.tex && (wr.w != w || wr.h != h)) SDL_DestroyTexture(wr.tex), wr.tex = nullptr;
        SDL_Texture *&tex = wr.tex;
        if (!tex) {
            wr.w = w, wr.h = h;
            SDL_PropertiesID p = SDL_CreateProperties();
            SDL_SetPointerProperty(p, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, t);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_TARGET);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
            SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
            tex = SDL_CreateTextureWithProperties(target_renderer, p);
            SDL_DestroyProperties(p);
            if (!tex) {
                if (log_cfg::diagnostic || log_cfg::gpu) LOG("gpu: skipped frame wrap (%s)", SDL_GetError());
                else LOG("gpu: skipped frame wrap");
                cache.erase(t);
                return nullptr;
            }
            SDL_SetTextureScaleMode(tex, scale_mode());
        }
        return tex;
    };
    auto gpu_texture = [&](SDL_GPUTexture *t, int w, int h) -> SDL_Texture * {
        return wrap_gpu_for_renderer(renderer, wrapped, t, w, h);
    };

    // Optional second independent window ([video] second_window, roadmap 2.5.c)
    struct SecondWindow {
        SDL_Window *window = nullptr;
        SDL_WindowID id = 0;
        SDL_Renderer *renderer = nullptr;
        SDL_Texture *tex = nullptr;
        int tex_w = 0, tex_h = 0;
        int tex_screen = -1;
        uint64_t uploaded_serial = 0;
        SDL_Texture *lcd_mask = nullptr;
        std::map<SDL_GPUTexture *, Wrapped> wrapped;
        SDL_Texture *shown_gpu = nullptr;
        SDL_GPUTexture *shown_gpu_raw = nullptr;
        bool gpu_shared = false;
        float logical_w = float(BOTTOM_WIDTH);
    } sub;
    auto sub_presentation = [&] {
        return s.integer_scale ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE
                               : whole_or_bars(sub.renderer, sub.logical_w, float(SCREEN_HEIGHT));
    };

    bool paused = false;
    // The pause shortcut (as on DS): the game stops without the menu, the picture dimmed with
    // "Paused" over it; a double press freezes the picture untouched until another double press.
    // The menu shortcut opens the menu on top; closing it comes back to this pause.
    constexpr uint64_t kDoubleTapNs = 350'000'000;
    bool freeze_view = false, freeze_still = false, back_to_freeze = false;
    uint64_t freeze_began = 0, freeze_first_tap = 0;
    bool turbo_latched = false; // Auto-A switched on (the shortcut's toggle)
    FastForwardState ff_state;
    bool rewind_muted = false; // the sound is cut for a held rewind (audio_rewinding)
    ff_state.set_speed(s.fast_forward_in_use());
    // Quick saves: the slot the shortcuts use (1 to savestate::SLOTS), and rewind's settings
    int state_slot = 1;
    savestate::rewind_configure(s.rewind, s.rewind_seconds, savestate::REWIND_EVERY);
    // the phones of 2 and 3 GB keep a shorter rewind, rather than have the system end the game
    if (const int ram = SDL_GetSystemRAM(); ram > 0 && ram < 3500) savestate::rewind_set_budget(size_t(ram < 2500 ? 128 : 192) << 20);
    pause_menu::set_state_slot(state_slot);
    bool ff_active = false;
    uint64_t ff_present_counter = 0;
    uint64_t ff_last_present_ns = 0;

    BenchmarkRunner bench;
    bool bench_cli_mode = false;
    bool bench_from_menu = false;
    int bench_skip_frames = 0;
    uint64_t bench_last_pica_serial = 0;
    int bench_last_top_frames = 0;

    // The main window's title shows the frame rate, refreshed once a second, and what the shortcuts
    // are doing, as on the DS games: "<title> - 30.0 fps [>> fast forward]". The rate counts the
    // pictures shown, the in-between ones too, on the screen that has the most; fast forward, those
    // the game drew. The counter over the game ([video] show_fps) always gives the pictures shown.
    double title_fps = -1.0; // < 0: not measured yet
    double shown_fps = -1.0;
    int fps_frames_mark = 0;
    uint64_t fps_shown_mark[2] = {0, 0};
    uint64_t fps_mark_ns = 0;
    auto update_window_titles = [&] {
        std::string main_t = title;
        if (title_fps >= 0.0) {
            char buf[32];
            std::snprintf(buf, sizeof buf, " - %.1f fps", title_fps);
            main_t += buf;
        }
        if (rewind_held()) main_t += ui::L(" [<< rewinding]");
        if (ff_active) main_t += ui::L(" [>> fast forward]");
        if (turbo_latched) main_t += ui::L(" [A turbo]");
        if (bench.running()) main_t += ui::L(" [benchmark]");
        SDL_SetWindowTitle(window, main_t.c_str());
        if (sub.window) {
            const int sec = second_win::secondary_screen(layout.swapped());
            const std::string sub_t = title + " - " + ui::L(sec == 1 ? "Bottom screen" : "Top screen");
            SDL_SetWindowTitle(sub.window, sub_t.c_str());
        }
    };

    auto pick_second_display = [&]() -> SDL_DisplayID {
        const SDL_DisplayID main_disp = SDL_GetDisplayForWindow(window);
        int n = 0;
        if (SDL_DisplayID *displays = SDL_GetDisplays(&n)) {
            SDL_DisplayID other = 0;
            for (int i = 0; i < n; i++) {
                if (displays[i] != main_disp) {
                    other = displays[i];
                    break;
                }
            }
            SDL_free(displays);
            if (other) return other;
        }
        return main_disp ? main_disp : SDL_GetPrimaryDisplay();
    };

    auto close_second_window = [&] {
        if (!sub.window && !sub.renderer) return;
        const bool sub_focused = focus.secondary;
        touch_router.on_window_closed(sub.id);
        if (sub.lcd_mask) SDL_DestroyTexture(sub.lcd_mask);
        if (sub.tex) SDL_DestroyTexture(sub.tex);
        for (auto &[k, wr] : sub.wrapped) {
            if (wr.tex) SDL_DestroyTexture(wr.tex);
        }
        sub.wrapped.clear();
        sub_post.set_renderer(nullptr); // its targets belong to the renderer going away
        if (sub.renderer) SDL_DestroyRenderer(sub.renderer);
        if (sub.window) SDL_DestroyWindow(sub.window);
        sub = SecondWindow{};
        focus.set_secondary_open(false);
        if (sub_focused && window) {
            SDL_RaiseWindow(window);
            if (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) focus.set_primary(true);
        }
        update_audio_focus_gain();
    };

    auto open_second_window = [&]() -> bool {
        if (sub.window) return true;
        const int sec = second_win::secondary_screen(layout.swapped());
        const SDL_DisplayID main_disp = SDL_GetDisplayForWindow(window);
        const SDL_DisplayID target_disp = pick_second_display();
        SDL_Rect u{0, 0, 1280, 800};
        SDL_GetDisplayUsableBounds(target_disp, &u);
        int sw = 0, sh = 0;
        const char *env_sz = std::getenv("YW2_SECOND_WINDOW_SIZE");
        if (!env_sz || !*env_sz) env_sz = std::getenv("NTR_SECOND_WINDOW_SIZE");
        if (!env_sz || std::sscanf(env_sz, "%dx%d", &sw, &sh) != 2 || sw <= 0 || sh <= 0) {
            second_win::initial_size(sec, layout.top_width, 2, u.w, u.h, sw, sh, layout.bottom_width);
        }
        const std::string sub_t = title + " - " + ui::L(sec == 1 ? "Bottom screen" : "Top screen");
        sub.window = SDL_CreateWindow(sub_t.c_str(), sw, sh, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (sub.window) set_cartridge_icon(sub.window);
        if (!sub.window) {
            if (log_cfg::diagnostic) LOG("window: second window unavailable (%s)", SDL_GetError());
            else LOG("window: second window unavailable");
            return false;
        }
        if (target_disp != main_disp) {
            SDL_SetWindowPosition(sub.window, int(SDL_WINDOWPOS_CENTERED_DISPLAY(target_disp)),
                                  int(SDL_WINDOWPOS_CENTERED_DISPLAY(target_disp)));
        } else if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) {
            int mx = 0, my = 0, mw = 0, mh = 0;
            if (SDL_GetWindowPosition(window, &mx, &my) && SDL_GetWindowSize(window, &mw, &mh)) {
                if (mx + mw + 16 + sw <= u.x + u.w) SDL_SetWindowPosition(sub.window, mx + mw + 16, my);
                else if (mx - sw - 16 >= u.x) SDL_SetWindowPosition(sub.window, mx - sw - 16, my);
            }
        }
        // Share the main SDL_GPUDevice when using SDL_GPU; otherwise match the non-GPU driver.
        // VSync stays off on the second window so dual monitors never double-wait on VBlank.
        if (device) {
            sub.renderer = SDL_CreateGPURenderer(device, sub.window);
            sub.gpu_shared = (sub.renderer != nullptr);
        }
        if (!sub.renderer) {
            const char *main_drv = SDL_GetRendererName(renderer);
            if (main_drv && SDL_strcasecmp(main_drv, "gpu") != 0) sub.renderer = SDL_CreateRenderer(sub.window, main_drv);
            if (!sub.renderer) sub.renderer = SDL_CreateRenderer(sub.window, nullptr);
            sub.gpu_shared = false;
        }
        if (!sub.renderer) {
            if (log_cfg::diagnostic) LOG("window: second window renderer unavailable (%s)", SDL_GetError());
            else LOG("window: second window renderer unavailable");
            SDL_DestroyWindow(sub.window);
            sub = SecondWindow{};
            return false;
        }
        SDL_SetRenderVSync(sub.renderer, 0);
        sub_post.set_renderer(sub.renderer);
        sub.logical_w = second_win::native_screen_width(sec, layout.top_width, layout.bottom_width);
        SDL_SetRenderLogicalPresentation(sub.renderer, int(std::lround(sub.logical_w)), SCREEN_HEIGHT,
                                         sub_presentation());
        sub.id = SDL_GetWindowID(sub.window);
        focus.set_secondary_open(true);
        if (paused) SDL_RaiseWindow(window);
        LOG("window: second window opened (%dx%d, %s)", sw, sh, sub.gpu_shared ? "shared GPU" : "renderer");
        achievements::manager().unlock("second_window_pro");
        return true;
    };

    // applies a layout change without touching disk; relayout() also persists explicit user edits
    auto apply_layout = [&] {
        if (phone_mode) {
            refresh_phone_window();
            update_phone_visibility();
            s.second_window = false;
            close_second_window();
            layout.update();
            SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
            if (!native_phone && std::getenv("NTR_PHONE_TRACE")) {
                static float traced_w = 0, traced_h = 0;
                if (traced_w != layout.phone_w || traced_h != layout.phone_h) {
                    traced_w = layout.phone_w; traced_h = layout.phone_h;
                    const auto &g = layout.phone_geometry;
                    LOG("phone layout: %.0fx%.0f safe %.0f,%.0f %.0fx%.0f bottom %.1f,%.1f %.1fx%.1f",
                        layout.phone_w, layout.phone_h, g.safe.x,g.safe.y,g.safe.w,g.safe.h,
                        g.screens.rect[1].x,g.screens.rect[1].y,g.screens.rect[1].w,g.screens.rect[1].h);
                    for (const auto &b : g.buttons)
                        if (b.control == phone::Control::A || b.control == phone::Control::Circle)
                            LOG("phone layout: control %d centre %.1f,%.1f radius %.1f", int(b.control),b.x,b.y,b.rx);
                }
            }
            return;
        }
        float old_w = layout.w, old_h = layout.h;
        if (s.second_window) {
            if (!open_second_window()) {
                second_win::apply_dismiss_fallback(s.second_window, s.screen_layout);
            }
        } else {
            close_second_window();
        }
        layout.update();
        SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
        const bool windowed = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
        const int want_scale = scaled_layout() ? std::clamp(s.window_scale, 1, 4) : 0;
        if (want_scale && windowed && (want_scale != applied_window_scale || old_w != layout.w || old_h != layout.h)) {
            // the window in whole multiples of the screens, within the display's usable area
            float k = float(want_scale);
            SDL_Rect area;
            if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &area))
                k = std::clamp(k, 1.0f, std::max(1.0f, std::min(float(area.w) / layout.w, float(area.h) / layout.h)));
            SDL_SetWindowSize(window, int(layout.w * k), int(layout.h * k));
        } else if ((old_w != layout.w || old_h != layout.h) && windowed) {
            int ww, wh;
            SDL_GetWindowSize(window, &ww, &wh);
            SDL_SetWindowSize(window, ww, std::max(SCREEN_HEIGHT, int(float(ww) * layout.h / layout.w)));
        }
        if (windowed || !want_scale) applied_window_scale = want_scale;
        if (sub.window && sub.renderer) {
            const int sec = second_win::secondary_screen(layout.swapped());
            sub.logical_w = second_win::native_screen_width(sec, layout.top_width, layout.bottom_width);
            SDL_SetRenderLogicalPresentation(sub.renderer, int(std::lround(sub.logical_w)), SCREEN_HEIGHT,
                                             sub_presentation());
            update_window_titles();
        }
    };
    auto relayout = [&] {
        apply_layout();
        s.save();
    };
    auto dismiss_second_window = [&] {
        if (!sub.window) return;
        close_second_window();
        second_win::apply_dismiss_fallback(s.second_window, s.screen_layout);
        apply_layout();
        s.save();
        LOG("window: second window closed; back to hybrid layout");
    };
    auto is_second_window_event = [&](const SDL_Event &ev) -> bool {
        if (!sub.window) return false;
        if (ev.type >= SDL_EVENT_WINDOW_FIRST && ev.type <= SDL_EVENT_WINDOW_LAST) return ev.window.windowID == sub.id;
        if (ev.type == SDL_EVENT_MOUSE_MOTION) return ev.motion.windowID == sub.id;
        if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP)
            return ev.button.windowID == sub.id;
        if (ev.type == SDL_EVENT_MOUSE_WHEEL) return ev.wheel.windowID == sub.id;
        return false;
    };
    auto draw_second_window = [&](bool dim, SDL_Surface **capture_out = nullptr) {
        if (!sub.window || !sub.renderer) return;
        const bool minimized = (SDL_GetWindowFlags(sub.window) & SDL_WINDOW_MINIMIZED) != 0;
        int win_w = 0, win_h = 0, out_w = 0, out_h = 0;
        SDL_GetWindowSize(sub.window, &win_w, &win_h);
        SDL_GetCurrentRenderOutputSize(sub.renderer, &out_w, &out_h);
        if (!second_win::can_present_window(minimized, win_w, win_h, out_w, out_h)) return;
        const int sec = second_win::secondary_screen(layout.swapped());
        const float want_w = second_win::native_screen_width(sec, layout.top_width, layout.bottom_width);
        if (want_w != sub.logical_w) {
            sub.logical_w = want_w;
            SDL_SetRenderLogicalPresentation(sub.renderer, int(std::lround(sub.logical_w)), SCREEN_HEIGHT,
                                             sub_presentation());
        }
        keep_presentation(sub.renderer, sub_presentation());
        SDL_Texture *draw_tex = nullptr;
        if (shown_gpu_raw[sec] && sub.gpu_shared && second_win::valid_frame_dims(shown_gpu_w[sec], shown_gpu_h[sec])) {
            sub.shown_gpu_raw = shown_gpu_raw[sec];
            sub.shown_gpu = wrap_gpu_for_renderer(sub.renderer, sub.wrapped, shown_gpu_raw[sec], shown_gpu_w[sec],
                                                  shown_gpu_h[sec]);
            if (!sub.shown_gpu) sub.shown_gpu_raw = nullptr;
            draw_tex = sub.shown_gpu;
        } else {
            sub.shown_gpu_raw = nullptr;
            sub.shown_gpu = nullptr;
            if (!sub.tex || sub.tex_screen != sec || sub.uploaded_serial != screen_serial[sec]) {
                std::lock_guard lk(frame_lock);
                const int fw = frame_width[sec], fh = frame_height[sec];
                if (second_win::valid_frame_dims(fw, fh) && frames[sec].size() >= size_t(fw) * size_t(fh) * 4) {
                    if (!sub.tex || sub.tex_w != fw || sub.tex_h != fh) {
                        if (sub.tex) SDL_DestroyTexture(sub.tex);
                        sub.tex = SDL_CreateTexture(sub.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                                    fw, fh);
                        if (sub.tex) SDL_SetTextureScaleMode(sub.tex, scale_mode());
                        sub.tex_w = fw;
                        sub.tex_h = fh;
                    }
                    if (sub.tex) {
                        const void *px = frames[sec].data();
                        if (sub_post.accessibility_active() && !sub_post.gpu_ready())
                            px = sub_cpu_a11y.process(sec, reinterpret_cast<const uint32_t *>(frames[sec].data()), fw, fh);
                        SDL_UpdateTexture(sub.tex, nullptr, px, fw * 4);
                        sub.tex_screen = sec;
                        sub.uploaded_serial = screen_serial[sec];
                    }
                }
            }
            draw_tex = sub.tex;
        }
        SDL_SetRenderDrawColor(sub.renderer, 0, 0, 0, 255);
        SDL_RenderClear(sub.renderer);
        const SDL_FRect dst{0.0f, 0.0f, sub.logical_w, float(SCREEN_HEIGHT)};
        if (draw_tex) {
            // smoothed edges as in the main window ([video] post_aa)
            const float sub_px = output_pixels_per_unit(sub.renderer);
            float tw = 0.0f, th = 0.0f;
            SDL_GetTextureSize(draw_tex, &tw, &th);
            const SDL_ScaleMode mode = present_scale_mode(sub.logical_w, float(SCREEN_HEIGHT), th, dst, sub_px);
            const SDL_FRect src{0.0f, 0.0f, tw, th};
            if (!sub_post.draw(draw_tex, src, dst, sub_px, mode, 1.0f, sec, screen_serial[sec])) {
                SDL_SetTextureAlphaModFloat(draw_tex, 1.0f);
                SDL_SetTextureScaleMode(draw_tex, mode);
                SDL_RenderTexture(sub.renderer, draw_tex, nullptr, &dst);
            }
            if (shown_filter(s) == FILTER_LCD && !sub_post.fsr()) overlay_lcd_mask(sub.renderer, sub.lcd_mask, dst);
            if (sec == 1 && !mouse_touching) draw_button_play(sub.renderer, button_view, dst, 0.0f, sub.logical_w);
            if (sec == 1) draw_stylus_cursor(sub.renderer, stylus, mouse_touching, dst, 0.0f, sub.logical_w);
        }
        if (dim) {
            SDL_SetRenderDrawBlendMode(sub.renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(sub.renderer, 0, 0, 0, 170);
            SDL_RenderFillRect(sub.renderer, nullptr);
        }
        if (capture_out) {
            *capture_out = read_window(sub.renderer, nullptr);
        }
        static const char *sub_shot = std::getenv("YW2_SECOND_WINDOW_SHOT");
        static bool sub_shot_saved = false;
        if (!dim && sub_shot && !sub_shot_saved) {
            std::string spec = sub_shot, path = spec;
            int at = 120;
            if (auto c = spec.find(':', 2); c != std::string::npos) {
                path = spec.substr(0, c);
                at = std::atoi(spec.c_str() + c + 1);
            }
            if (top_frames >= at) {
                sub_shot_saved = true;
                if (SDL_Surface *surf = read_window(sub.renderer, nullptr)) {
                    if (SDL_SavePNG(surf, path.c_str())) LOG("second window shot saved to %s", path.c_str());
                    SDL_DestroySurface(surf);
                }
            }
        }
        SDL_ClearError();
        SDL_RenderPresent(sub.renderer);
        if (device) pica::gpu::note_failure();
    };
    apply_layout();

    SDL_Texture *lcd_mask = nullptr;
    MapBeside map_beside;
    uint64_t next_present_ns = 0;
    uint64_t last_present_ns = 0;
    // The in-between frames ([video] interpolate_3d): 60 pictures a second or, without a
    // limit (fps_cap = unlimited), as many as the PC draws; the window then does not wait for the screen,
    // but only as long as there are such frames. A window nobody sees gets the usual 60.
    const auto sync_picture_rate = [&] {
        const bool unlimited = s.fps_cap == 0 && s.frame_interpolation;
        const bool seen = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED));
        static const char *const test_rate = std::getenv("YW2_RATE");
        pica::set_picture_rate(!seen ? 60.0 : test_rate ? std::atof(test_rate) : unlimited ? 1000.0 : s.frame_interpolation ? 60.0 : double(disp_hz));
        const bool free = unlimited && pica::picture_rate() > 0;
        if (free == free_running) return;
        free_running = free;
        apply_vsync();
        next_present_ns = last_present_ns = 0;
    };
    bool pip_dragging = false, pip_moved = false;
    float pip_grab_x = 0.0f, pip_grab_y = 0.0f;
    uint64_t pip_edit_hold_until = 0;
    BlankPipTracker blank_pip_tracker;
    // black for a second: the end of a scene, not the moment between two, where the small screen would go and come
    // back and the large one move twice
    blank_pip_tracker.hide_frames = 30;
    SmallScreenLift small_lift;
    uint64_t small_lift_at = 0;
    bool screen_has_frame[2] = {false, false};
    bool screen_solid_black[2] = {false, false};
    // GO: the first picture of a place or a match comes at the console's width, the next ones at the window's: it is not shown
    int go_to_touch = 0;        // the page that waits for the stylus (1: anywhere, 2: « Next »), 0 none
    uint64_t go_touch_from = 0; // 0: A was down when it came, 1: up since, else when it was pressed, plus one
    bool go_score_stays = false; // the top screen has shown a picture ever since the last pitch
    uint64_t go_one_picture_since = 0; // the two screens became one picture, or two again, but not yet in the window
    float go_width[2] = {}; // of the last picture of each screen that counts, which the layout may not have yet
    const auto take_width = [&](int i, float logical, bool &need_layout) {
        float &width = i ? layout.bottom_width : layout.top_width;
        if (layout.go) {
            if (screen_solid_black[i] && logical < width) return; // black between two places: nothing moves for it
            go_width[i] = logical;
            if (logical < width) return; // decided below: the first picture of a scene is narrow for a moment
        }
        if (logical != width) width = logical, need_layout = true;
    };
    uint64_t go_narrow_since[2] = {}; // 0: not so; for a moment at most, all stays narrow with the wide 3D off
    bool go_waits_wide[2] = {};       // that moment, asked once a frame
    int go_behind_frames = 0; // pictures in a row with nothing to touch on GO's bottom screen
    int last_blank_game_frames = 0;
    int primary_idle_frames = 0;
    // A few times after the start, whether there is anything in the middle of the window (a band of it, read back). A
    // player who sees only black sends a log where all looks right: this tells a picture never drawn from one the
    // driver doesn't show.
    int pictures_noted = 0;
    pica::gpu::EmptyPicture empty_picture;
    uint64_t picture_looked_at = 0;
    int picture_looked_frame = 0;
    const uint64_t pictures_from = SDL_GetTicks();
    const auto note_picture = [&] {
        static constexpr int kAt[3] = {10, 30, 90}; // seconds
        if (pictures_noted >= 3 || SDL_GetTicks() - pictures_from < uint64_t(kAt[pictures_noted]) * 1000) return;
        if (SDL_GetRenderTarget(renderer)) return;
        int w = 0, h = 0;
        if (!SDL_GetCurrentRenderOutputSize(renderer, &w, &h) || w < 16 || h < 16) return;
        const int at = kAt[pictures_noted++];
        const char *drv = SDL_GetRendererName(renderer);
        if (!drv) drv = "unknown";
        // A phone has a coloured reserved area, a gap and two separate
        // screens. Sample only the real game rectangles; the chrome never
        // counts as a working picture. Desktop retains its existing check.
        // and on the way to the eyes: the window as the screen has it (Windows), and how it is shown
        const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
        LOG("picture: after %d s, on the screen %s, the game's own %s (%d looks without one); window%s%s%s%s", at, middle_on_screen(window),
            !device ? "drawn by the CPU" : empty_picture.seen() ? "seen" : "never seen", empty_picture.empty(),
            flags & SDL_WINDOW_FULLSCREEN ? " full screen" : "", flags & SDL_WINDOW_MINIMIZED ? " minimized" : "",
            flags & SDL_WINDOW_OCCLUDED ? " covered" : "", flags & SDL_WINDOW_INPUT_FOCUS ? " in front" : "");
        SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
        auto read_band=[&](SDL_Rect band) -> const char * {
            if(band.w<1 || band.h<1) return "unreadable";
            SDL_Surface *got=read_window(renderer,&band);
            SDL_Surface *rgba=got?SDL_ConvertSurface(got,SDL_PIXELFORMAT_RGBA32):nullptr;
            const char *result="unreadable";
            if(rgba) {
                bool lit=false;
                for(int y=0;y<rgba->h && !lit;++y)
                    lit=!is_rgba_solid_black(static_cast<const uint8_t *>(rgba->pixels)+size_t(y)*size_t(rgba->pitch),rgba->w,1);
                result=lit?"drawn":"black";
                SDL_DestroySurface(rgba);
            }
            if(got) SDL_DestroySurface(got);
            return result;
        };
        if (phone_mode && layout.w>0 && layout.h>0) {
            const float sx=float(w)/layout.w,sy=float(h)/layout.h;
            auto sample=[&](int i) {
                if(!layout.shown[i]) return "hidden";
                const auto &r=layout.rect[i];
                const int x0=std::clamp(int(std::ceil(r.x*sx)),0,w);
                const int x1=std::clamp(int(std::floor((r.x+r.w)*sx)),x0,w);
                const int y0=std::clamp(int(std::ceil(r.y*sy)),0,h);
                const int y1=std::clamp(int(std::floor((r.y+r.h)*sy)),y0,h);
                const int cy=(y0+y1)/2;
                const int y=std::max(y0,cy-4);
                return read_band({x0,y,x1-x0,std::min(y1,y+8)-y});
            };
            const char *top=sample(0),*bottom=sample(1);
            LOG("picture: after %d s, phone game screens top %s, bottom %s (%dx%d, %s, vsync %s)",at,top,bottom,w,h,drv,hw_vsync?"on":"off");
        } else {
            const char *result=read_band({0,h/2-4,w,8});
            if(std::strcmp(result,"unreadable")==0)
                LOG("picture: after %d s, unreadable (%dx%d, %s, vsync %s)",at,w,h,drv,hw_vsync?"on":"off");
            else LOG("picture: after %d s, the middle of the window is %s (%dx%d, %s, vsync %s)",at,result,w,h,drv,hw_vsync?"on":"off");
        }
        SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
    };

    // The gamepad's vibrations (rumble.h): one short pulse at a time, on the gamepad in the player's hands.
    RumbleMotors rumble_motors;
    SDL_JoystickID rumble_pad = 0;
    const auto rumble_stop = [&] {
        if (!rumble_motors.stop(SDL_GetTicks())) return;
        if (SDL_Gamepad *pad = SDL_GetGamepadFromID(rumble_pad)) SDL_RumbleGamepad(pad, 0, 0, 0);
    };

    auto put_away = [&](const char *reason) {
        rumble_stop(); // the process ends before SDL would
        end_session(reason);
        main_loop_active.store(false, std::memory_order_release);
        kernel::set_speed(1);
        close_second_window();
        screenshot_writer.flush_and_stop();
        if (lcd_mask) SDL_DestroyTexture(lcd_mask), lcd_mask = nullptr;
        phone_art.clear();
        pause_menu::shutdown();
        discord::shutdown();
        shutdown_achievements_runtime();
        hle::fs::flush_all();
        savestate::finish_writes();
        flush_audio();
        std::fflush(nullptr);
    };
    auto clean_shutdown = [&](int exit_code, const char *reason) {
        put_away(reason);
        std::_Exit(exit_code);
    };
    // after put_away
    auto start_again = [&] {
        if (const char *rc = std::getenv("NTR_RESTART_EXIT_CODE")) // the launcher does it
            if (const int code = std::atoi(rc); code > 0) std::_Exit(code);
#if !defined(__ANDROID__)
        play_in(clockwork_binary, game_path);
#endif
    };
    bool card_loss_told = !card_loss.times;

    pica::AutoResolution auto_res;
    AutoResolutionFeeder auto_res_feeder;
    bool auto_res_configured = false;
    pica::SkyEffort sky_effort;
    uint64_t sky_serial = 0, sky_work_ns = 0; // the pictures drawn so far, and their work
    int auto_res_start = 0; // where it started: another interface can start elsewhere
    uint64_t auto_prev_present_ns = 0;
    // The PC does not keep up with the 3D resolution chosen by hand (perf_warning.h, as on the DS
    // games): the player is told once (a notice over the game, then a question in the pause menu)
    // and offered a lower one. Nothing changes without their answer.
    SlowWarning slow;
    bool slow_started = false;
    bool slow_skip = false;          // fast forward or rewinding during this second: not judged
    int slow_from = 0, slow_to = 0;  // the offer, while it can be answered (0: none)
    bool slow_notice = false;        // the notice is waiting to be shown, or shown
    uint64_t slow_notice_since = 0;  // when it appeared (0: not yet)
    uint64_t slow_offer_until = 0;   // the menu asks until then (0: until the notice appears)
    uint64_t slow_next_second = 0;
    uint64_t slow_last_serial = 0;
    int slow_late = 0;               // frames over a frame's time in this second
    uint32_t slow_prev_starves = 0, slow_prev_longer = 0;
    uint64_t slow_test_frame = 0;    // NTR_SLOW_NOTICE=<frame>: the notice at that game frame (tests)
    if (const char *e = std::getenv("NTR_SLOW_NOTICE"); e && *e) slow_test_frame = std::strtoull(e, nullptr, 10);
    auto end_slow_offer = [&] {
        slow.stop();
        slow_from = slow_to = 0;
        slow_notice = false;
        slow_offer_until = 0;
        pause_menu::set_lower_3d_offer(0, 0, nullptr);
        pause_menu::set_slow_notice(0, 0, 0.0f);
    };
    auto restart_auto_res = [&] {
        if (slow_started) slow.restart(SDL_GetTicksNS());
        if (!auto_res_configured) return;
        auto_res.restart(SDL_GetTicksNS());
        auto_res_feeder.reset(pica::take_frame_timing().serial, top_frames.load(std::memory_order_relaxed));
    };
    auto apply_resolution_setting = [&](bool is_startup) {
        auto_prev_present_ns = 0;
        if (env_scale_override) {
            auto_res_configured = false;
            pause_menu::set_auto_resolution_scale(0);
            return;
        }
        if (s.resolution_auto) {
            if (kernel::fixed_clock()) {
                auto_res_configured = false;
                const int fixed_s = auto_start_scale(s);
                pica::set_resolution_scale(fixed_s);
                pause_menu::set_auto_resolution_scale(fixed_s);
            } else {
                const uint64_t now_ns = SDL_GetTicksNS();
                const uint64_t pica_serial = pica::take_frame_timing().serial;
                const int wanted = auto_start_scale(s);
                if (auto_res_start != wanted) auto_res_configured = false;
                if (!auto_res_configured) {
                    const int start_s = is_startup || auto_res_start != wanted ? wanted : pica::resolution_scale();
                    auto_res_start = wanted;
                    auto_res.configure(now_ns, start_s);
                    auto_res_configured = true;
                    auto_res_feeder.reset(pica_serial, top_frames.load(std::memory_order_relaxed));
                    LOG("video: 3D resolution: auto, starting at x%d", auto_res.scale());
                } else {
                    auto_res.restart(now_ns);
                    auto_res_feeder.reset(pica_serial, top_frames.load(std::memory_order_relaxed));
                }
                pica::set_resolution_scale(auto_res.scale());
                pause_menu::set_auto_resolution_scale(auto_res.scale());
            }
        } else {
            auto_res_configured = false;
            pica::set_resolution_scale(no_card && is_startup ? 1 : s.resolution);
            pause_menu::set_auto_resolution_scale(0);
        }
    };

    auto active_renderer_label = [&]() -> std::string {
        return !gpu_description.empty() ? ("SDL_GPU (" + gpu_description + ")")
                                        : (rname ? std::string(rname) : std::string("renderer"));
    };

    auto restore_benchmark_scale = [&](int scale_val, bool was_auto) {
        const int safe = std::clamp(scale_val, kBenchmarkMinScale, kBenchmarkMaxScale);
        if (env_scale_override) {
            pica::set_resolution_scale(safe);
            return;
        }
        if (was_auto) {
            s.resolution_auto = true;
            auto_res_configured = false;
            pica::set_resolution_scale(safe);
            apply_resolution_setting(false);
        } else {
            s.resolution_auto = false;
            auto_res_configured = false;
            pica::set_resolution_scale(safe);
            pause_menu::set_auto_resolution_scale(0);
        }
    };

    auto start_benchmark = [&](const BenchmarkConfig &cfg, bool cli_mode, bool from_menu) {
        const bool was_auto = s.resolution_auto;
        const int orig_scale = std::clamp(pica::resolution_scale(), kBenchmarkMinScale, kBenchmarkMaxScale);
        bench_cli_mode = cli_mode;
        bench_from_menu = from_menu;
        bench_skip_frames = from_menu ? 2 : 0;
        ff_state.set_benchmark_running(true);
        const int first_scale = bench.start(cfg, orig_scale, was_auto);
        bench.set_metadata(
            active_renderer_label(),
            discord::place_for_cro_modules(cro::loaded_modules(), achievements::manager().story_gameplay_active()));
        pica::set_resolution_scale(first_scale);
        bench_last_pica_serial = pica::take_frame_timing().serial;
        bench_last_top_frames = top_frames.load(std::memory_order_relaxed);
        update_window_titles();
        LOG("[bench] performance benchmark started (%zu scales, %u warmup + %u measured frames per scale)",
            bench.config().scales.size(), bench.config().warmup_frames, bench.config().measure_frames);
    };

    auto stop_benchmark = [&] {
        if (!bench.running()) return;
        const bool was_auto = bench.original_was_auto();
        const int orig_scale = bench.cancel();
        bench_from_menu = false;
        ff_state.set_benchmark_running(false);
        restore_benchmark_scale(orig_scale, was_auto);
        update_window_titles();
        LOG("[bench] performance benchmark stopped early; original 3D resolution restored (x%d)", orig_scale);
    };

    // Always-on Discord Rich Presence and IE Recomp in-game pause menu
    discord::start(title, known && known->version && *known->version ? known->version : "IE Recomp");
    speedrun::init(title, s.ie_ini_path.empty() ? std::string("ie3") : s.ie_ini_path.stem().string());
    uint64_t last_cro_gen = UINT64_MAX;
    bool last_story_active = false;
    std::string last_discord_place;
    std::string last_rl_presence;
    uint64_t last_ie3_poll_ms = 0;
    bool has_polled_ie3 = false;
    std::vector<std::string> cached_mods;
    ie3_save::Ie3MemoryState last_ie3_mem{};
    bool play_was_4v4 = false; // the Play scene began as a 4v4 battle
    uint64_t ie3_mem_reads = 0; // the times the game's state was read (speedrun.h: a new state)
    uint64_t ie3_mem_reads_seen = 0;
    uint64_t goal_scored_at = 0;     // the score counts a goal before the film that shows it: not offered yet
    uint64_t goal_looked_at = 0;     // the last look at it: the time of a pause is taken out
    uint32_t goal_loads = 0;         // savestate::loads() then: a rewind or a state forgets it
    uint64_t replay_offer_until = 0; // a goal: the notice offering its replay, until then (ms)
    auto sync_discord_place = [&](bool force) {
        const uint64_t gen = cro::module_generation();
        const bool cro_changed = (gen != last_cro_gen);
        if (cro_changed) {
            last_cro_gen = gen;
            cached_mods = cro::loaded_modules();
            achievements::manager().on_cro_modules_changed(cached_mods);
            has_polled_ie3 = false;
        }
        const bool has_ie3_main = ie3_save::is_ina_main3ogre_loaded(cached_mods);
        const uint64_t now_ms = SDL_GetTicks();
        const bool poll_due = has_ie3_main && (force || cro_changed || !has_polled_ie3 || (now_ms - last_ie3_poll_ms) >= 100);
        if (!has_ie3_main) {
            last_ie3_mem = {};
        } else if (poll_due) {
            last_ie3_poll_ms = now_ms;
            has_polled_ie3 = true;
            last_ie3_mem = discord::read_live_ie3_memory_state(cached_mods);
            // A 4v4 battle clears its flag while its end screens still show: it stays a 4v4 battle
            // until the scene changes (the presence showed "Match (1-0)" for a moment).
            if (last_ie3_mem.valid && last_ie3_mem.scene_id == ie3_save::kScenePlay) {
                if (last_ie3_mem.is_4v4) play_was_4v4 = true;
                else if (play_was_4v4) last_ie3_mem.is_4v4 = true;
            } else if (last_ie3_mem.valid) {
                play_was_4v4 = false;
            }
            if (last_ie3_mem.valid) {
                achievements::manager().on_ie3_memory_state(last_ie3_mem);
            }
            ++ie3_mem_reads;
            // a goal of a match, 11v11 or 4v4 (its live score, ie3_save.h): the replay is offered (as on DS)
            const bool in_match = last_ie3_mem.valid && last_ie3_mem.scene_id == ie3_save::kScenePlay;
            if (goal_replay::switched_on() && goal_replay::watch_goals(in_match ? last_ie3_mem.home_score : -1, in_match ? last_ie3_mem.away_score : -1) &&
                s.replay_offer && s.rewind)
                goal_scored_at = goal_looked_at = SDL_GetTicks(), goal_loads = savestate::loads();
            if (!in_match) goal_scored_at = 0;
        }
        if (!force && !cro_changed && !poll_due) {
            if (has_ie3_main && last_ie3_mem.valid && last_ie3_mem.scene_id != 0) return;
            if (last_story_active) return;
        }
        bool story_active = achievements::manager().story_gameplay_active();
        if (!last_ie3_mem.valid || last_ie3_mem.scene_id == 0) {
            const pica::SceneInfo si = pica::scene_info();
            story_active = achievements::manager().on_scene_3d_state(si.bottom_3d_draws > 0, si.serial);
        }
        if (!force && !cro_changed && !poll_due && story_active == last_story_active) return;
        last_story_active = story_active;
        ie3_save::Ie3MemoryState told = last_ie3_mem; // without a goal its film has not shown yet
        if (int home = 0, away = 0; told.valid && told.scene_id == ie3_save::kScenePlay && !told.is_4v4 && game::button_play::score_to_tell(home, away))
            told.home_score = uint8_t(home), told.away_score = uint8_t(away);
        const std::string place = discord::place_for_ie3_state(told, cached_mods, story_active);
        if (force || place != last_discord_place) {
            last_discord_place = place;
            discord::set_place(place);
            set_current_place(place);
            if (!place.empty()) {
                LOG("discord: place = %s", place.c_str());
            }
        }
        const std::string en_place = discord::english_place_for_ie3_state(told, cached_mods, story_active);
        session::place(en_place);
        if (!en_place.empty() && (force || en_place != last_rl_presence)) {
            last_rl_presence = en_place;
            achievements::manager().set_rl_presence(en_place);
        }
    };

    // ---- The Display page's preview (as on DS, display_preview.h). The menu opens on the next frame of the game,
    // whose GPU work is kept (video/gx_capture.h). While the page shows, that frame is drawn again each time a setting
    // changes the picture: it becomes the one the window shows, and the page shows a part of it at its real size.
    // The game's memory is put back before anything else than the menu runs.
    struct DisplayPreview {
        uint64_t asked = 0;      // the menu waits for a frame since then (0: it does not)
        bool hurry = false;      // asked for again meanwhile: it opens without the frame
        uint64_t tried = 0;      // the page waits for the game to have stopped since then
        pica::gx_capture::Tape tape;
        pica::gx_capture::Scene scene;
        bool wanted = false;     // the page was drawn: asked for by the menu, cleared once a frame
        std::string drawn;       // what the scene was last drawn with
        bool uploaded = true;    // that picture is on the window's screens
        std::string look;        // what `now` shows
        std::string first_look;  // and `before`
        SDL_Texture *now = nullptr, *before = nullptr;
        int w = 0, h = 0;
    } preview_st;
    auto drop_preview_pictures = [&] {
        for (SDL_Texture **t : {&preview_st.now, &preview_st.before})
            if (*t) SDL_DestroyTexture(*t), *t = nullptr;
        preview_st.look.clear();
        preview_st.first_look.clear();
        preview_st.w = preview_st.h = 0;
    };
    // The page is left: the memory as the game had it. The kept frame stays for a next visit, and until the game goes
    // on no thread of it may take the GPU: one that ends its work while paused would keep it (kernel.cpp, reacquire_cpu).
    auto close_preview = [&](bool game_goes_on) {
        if (game_goes_on) preview_st.scene.close();
        else preview_st.scene.put_back();
        preview_st.drawn.clear();
        preview_st.uploaded = true;
        preview_st.tried = 0;
        drop_preview_pictures();
    };
    // The kept frame with the settings of the moment, as if the game had just shown it.
    auto draw_preview_scene = [&] {
        pica::set_frame_interpolation(false);
        preview_st.scene.draw({.hide_flat = false});
        for (int i = 0; i < 2; i++) {
            const auto lcd = preview_st.scene.lcd(i);
            if (!lcd.address) continue;
            int gw = 0, gh = 0;
            bool black = false;
            if (SDL_GPUTexture *t = pica::gpu::lcd_frame(lcd.address, &gw, &gh, &black)) {
                std::lock_guard lk(frame_lock);
                gpu_frame[i] = t;
                frames[i].clear();
                frame_width[i] = gw, frame_height[i] = gh;
                frame_solid_black[i] = black;
                frame_dirty[i] = true;
                continue;
            }
            uint32_t w = i ? BOTTOM_WIDTH : TOP_WIDTH, h = SCREEN_HEIGHT, stride = 0, format = 0;
            const uint8_t *wide = pica::wide_lcd(lcd.address, &w, &h, &stride, &format);
            std::vector<uint8_t> px(size_t(w) * h * 4);
            if (wide) pica::read_lcd_host(wide, stride, format, int(w), int(h), px.data());
            else pica::read_lcd(lcd.address, lcd.stride, lcd.format, int(w), px.data());
            std::lock_guard lk(frame_lock);
            frames[i] = std::move(px);
            gpu_frame[i] = nullptr;
            frame_width[i] = int(w), frame_height[i] = int(h);
            frame_dirty[i] = true;
        }
        pica::set_frame_interpolation(s.frame_interpolation && s.fps_cap != 30);
    };
    // A screen as the window shows it, alone and at its size there.
    auto draw_preview_picture = [&](int screen, SDL_Texture *from, int w, int h) -> SDL_Texture * {
        SDL_Texture *to = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
        if (!to) return nullptr;
        SDL_SetTextureScaleMode(to, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(to, SDL_BLENDMODE_NONE);
        const a11y::Mat3 m = a11y::correction(a11y::color_filter_from(s.color_filter),
                                              float(std::clamp(s.color_strength, 0, 100)) / 100.0f);
        view_post.configure(post::aa_from_name(s.post_aa), false);
        view_post.configure_accessibility(m.data(), false);
        SDL_Texture *was = SDL_GetRenderTarget(renderer);
        SDL_SetRenderTarget(renderer, to);
        const SDL_FRect src = {0, 0, float(from->w), float(from->h)}, dst = {0, 0, float(w), float(h)};
        const SDL_ScaleMode mode =
            present_scale_mode(float(from->w) * SCREEN_HEIGHT / float(from->h), float(SCREEN_HEIGHT), src.h, dst, 1.0f);
        if (!view_post.draw(from, src, dst, 1.0f, mode, 1.0f, screen)) {
            SDL_SetTextureAlphaModFloat(from, 1.0f);
            SDL_SetTextureScaleMode(from, mode);
            SDL_RenderTexture(renderer, from, &src, &dst);
        }
        if (s.filter == FILTER_LCD) overlay_lcd_mask(renderer, lcd_mask, dst);
        SDL_SetRenderTarget(renderer, was);
        return to;
    };
    auto display_preview = [&]() -> pause_menu::Preview {
        pause_menu::Preview out;
        preview_st.wanted = true;
        if (!preview_st.scene.is_open()) {
            if (preview_st.tape.commands.empty()) return out;
            if (!preview_st.tried) preview_st.tried = SDL_GetTicks();
            if (!kernel::is_stopped()) { // the game is still ending what it did
                if (SDL_GetTicks() - preview_st.tried > 1000) preview_st.tape = {};
                out.available = !preview_st.tape.commands.empty();
                return out;
            }
            preview_st.scene.open(preview_st.tape);
        }
        out.available = true;
        // the screen of the 3D: in the towns the bottom one; without any, the large one
        const bool top_3d = preview_st.scene.has_3d(0), bottom_3d = preview_st.scene.has_3d(1);
        const int screen = top_3d == bottom_3d ? layout.first : bottom_3d ? 1 : 0;
        out.has_3d = top_3d || bottom_3d;
        char text[160];
        std::snprintf(text, sizeof text, "x%d smooth %d margin %d zoom %d font %s hd %d", pica::resolution_scale(), int(s.smooth_textures),
                      s.widescreen_margin, s.camera_zoom, s.text_font.c_str(), int(s.hd_textures));
        if (preview_st.drawn != text) {
            preview_st.drawn = text;
            preview_st.uploaded = false; // the window takes it before the menu's next frame
            draw_preview_scene();
        } else {
            preview_st.uploaded = true;
        }
        SDL_Texture *from = shown_gpu[screen] ? shown_gpu[screen] : textures[screen];
        // a screen that is not in this window (second window): as large as the one that is
        const int sized = layout.rect[screen].h > 0 ? screen : layout.first;
        const SDL_FRect &rect = layout.rect[sized], &part = layout.src[sized];
        if (preview_st.uploaded && from && rect.h > 0 && part.h > 0) {
            int out_w = 0, out_h = 0;
            SDL_GetRenderOutputSize(renderer, &out_w, &out_h);
            const float px = std::min(float(out_w) / layout.w, float(out_h) / layout.h);
            const int h = std::clamp(int(std::lround(rect.h / part.h * SCREEN_HEIGHT * px)), 1, 8192);
            const int w = std::clamp(int(std::lround(double(h) * from->w / from->h)), 1, 8192);
            if (w != preview_st.w || h != preview_st.h) drop_preview_pictures(); // nothing to compare with
            const std::string look = preview_st.drawn + " filter " + std::to_string(int(s.filter)) + " edges " + s.post_aa +
                                     " screen " + std::to_string(screen) + " in " + s.screens;
            if (look != preview_st.look) {
                SDL_Texture *made = draw_preview_picture(screen, from, w, h);
                if (preview_st.now && !preview_st.before) preview_st.before = preview_st.now;
                else if (preview_st.now) SDL_DestroyTexture(preview_st.now);
                preview_st.now = made;
                preview_st.look = look;
                if (preview_st.first_look.empty()) preview_st.first_look = look;
                preview_st.w = w, preview_st.h = h;
            }
        }
        out.now = preview_st.now;
        out.before = preview_st.look != preview_st.first_look ? preview_st.before : nullptr;
        out.w = preview_st.w, out.h = preview_st.h;
        return out;
    };

    const auto rumble_frame = [&] {
        const float strength = trials_shown() ? rumble_strength(s.rumble) : 0;
        game::button_play::rumble_wanted.store(strength > 0, std::memory_order_relaxed);
        const RumblePulse pulse = game::button_play::take_rumble();
        static const bool logged = std::getenv("NTR_RUMBLE_LOG") != nullptr;
        if (logged && pulse) LOG("[rumble] a pulse of %.1f %.1f for %d ms", double(pulse.low), double(pulse.high), pulse.ms);
        if (paused || ff_active || rewind_held() || !focus.any()) return rumble_stop();
        if (!pulse) return;
        const SDL_JoystickID id = pause_menu::held_gamepad();
        SDL_Gamepad *pad = id ? SDL_GetGamepadFromID(id) : nullptr;
        RumbleMotors::Order order;
        if (!pad || !rumble_motors.play(pulse, strength, SDL_GetTicks(), order)) return;
        rumble_pad = id;
        const bool done = SDL_RumbleGamepad(pad, order.low, order.high, order.ms);
        if (logged) LOG("[rumble] the gamepad: %d %d%s", order.low, order.high, done ? "" : ", it cannot");
    };
    // The game is about to stop on its next frame, which takes a moment to keep (up to 250 ms): the sound stops
    // now, or the last scrap of it would be heard again and again meanwhile.
    auto hush = [&] {
        rumble_stop();
        std::lock_guard lk(audio_lock);
        audio_paused = true;
        fade_out_audio_locked();
    };
    // The native menu and photo panel share the ImGui SDL backend. A focus,
    // layout or mode change must release a synthetic drag, not just forget
    // its finger ID. Send the release outside all items; a tap not yet
    // committed sends nothing. Page gestures are cancelled separately.
    auto release_phone_ui = [&] {
        if (phone_ui_pointer.finish() && phone_ui_mouse_to_imgui) {
            SDL_Event move{};
            move.type = SDL_EVENT_MOUSE_MOTION;
            move.motion.windowID = main_win_id;
            move.motion.which = SDL_TOUCH_MOUSEID;
            move.motion.x = move.motion.y = -1000.0f;
            pause_menu::handle_photo_event(move);
            SDL_Event release{};
            release.type = SDL_EVENT_MOUSE_BUTTON_UP;
            release.button.windowID = main_win_id;
            release.button.which = SDL_TOUCH_MOUSEID;
            release.button.button = SDL_BUTTON_LEFT;
            release.button.down = false;
            release.button.x = release.button.y = -1000.0f;
            pause_menu::handle_photo_event(release);
        }
        phone_ui_mouse_to_imgui = false;
    };
    auto set_game_paused = [&](bool p, bool menu = true) {
        if (!p) {
            freeze_view = back_to_freeze = false;
            close_preview(true);
            preview_st.tape = {};
        }
        if (preview_st.asked) { // paused another way meanwhile
            preview_st.asked = 0;
            pica::gx_capture::cancel();
            if (!p && !paused) { // or not at all
                std::lock_guard lk(audio_lock);
                audio_paused = false;
                restart_audio_locked();
            }
        }
        if (paused == p) return;
        paused = p;
        if (!p) {
            const std::lock_guard lock(g_pad_holds_lock);
            g_pad_holds.hide_held();
        }
        if (!p && s.ie_ini_active && !s.ie_ini_path.empty()) safe_file::keep_copy(s.ie_ini_path, safe_file::whole_ini);
        session::event("%s", !p ? "game resumed" : menu ? "pause menu opened" : "game paused");
        pip_dragging = false;
        pip_edit_hold_until = 0;
        touch_router.reset();
        phone_pad.reset();
        release_phone_ui();
        phone_last_touch = SDL_GetTicks();
        next_present_ns = 0;
        last_present_ns = 0;
        auto_prev_present_ns = 0;
        restart_auto_res();
        ff_state.set_paused(p);
        if (p && slow_notice) { // the menu asks now: the notice has done its job
            slow_notice = false;
            if (!slow_notice_since) {
                slow_notice_since = SDL_GetTicksNS();
                slow_offer_until = slow_notice_since + 72'000'000'000ull;
            }
        }
        if (p) {
            kernel::set_speed(1);
            if (ff_active) {
                ff_active = false;
                ff_present_counter = 0;
                update_window_titles();
            }
        }
        kernel::set_paused(p);
        if (p) rumble_stop();
        pause_menu::set_open(p && menu);
        discord::set_paused(p);
        {
            std::lock_guard lk(audio_lock);
            if (p) {
                audio_fast_forward = false;
                audio_paused = true;
                fade_out_audio_locked();
            } else {
                if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, focus.any()));
                audio_paused = false;
                restart_audio_locked();
            }
        }
        if (p) {
            std::lock_guard lk(input_lock);
            current_input = {};
        }
    };

    // The graphics card stopped answering: nothing can be shown any more by this process. The game, drawn on the CPU
    // meanwhile, is kept at its next safe point, and the program starts again and goes on from there.
    const uint64_t started_ms = SDL_GetTicks();
    auto start_again_without_loss = [&](bool empty = false) {
#if defined(__ANDROID__)
        fatal("The graphics card stopped answering."); // an app cannot start itself again
#else
        const bool menu = paused;
        resume_file::want();
        rewind_key_held.store(false, std::memory_order_release);
        set_game_paused(false); // a paused game reaches no safe point; and the menu's preview holds the game's pictures
        {
            std::lock_guard lk(audio_lock);
            audio_paused = true;
            fade_out_audio_locked();
        }
        {
            std::lock_guard lk(input_lock);
            current_input = {};
        }
        bool kept = false;
        for (const uint64_t until = SDL_GetTicks() + (game_frame_count() || card_loss.times ? 12000 : 1000); !kept && SDL_GetTicks() < until;) {
            kept = savestate::resume_keep(1000); // refused while the game writes its save: again then
            SDL_PumpEvents();
            if (!kept && hle::fs::save_refused()) hle::fs::retry_refused_saves(); // a disk that was full: once more
            if (!kept) SDL_Delay(20);
        }
        kernel::set_paused(true);
        const int times = pica::gpu::losses_in_a_row(card_loss.times, SDL_GetTicks() - started_ms);
        LOG("gpu: starting again after %s (%d in a row), %s", empty ? "a picture that never came" : "the loss of the graphics card", times,
            kept ? "the game goes on" : "the game could not be kept");
        {
            std::error_code ec;
            std::filesystem::create_directories(card_loss_file().parent_path(), ec);
            std::ofstream(card_loss_file()) << pica::gpu::card_loss_text({times, menu, empty}, std::time(nullptr));
        }
        put_away(empty ? "no picture came" : "the graphics card was lost"); // last: it touches what is left of the card
        start_again();
        fatal("The graphics card stopped answering, and the game could not start again.");
#endif
    };

    // The pause menu, over the next frame of the game; at once when none comes soon, or during a goal replay.
    // The game as on the 3DS and back, while it goes on (a trial: NTR_TRIALS=1, F10). Only the picture changes, no setting:
    // pica::console_look. The last picture fades over the new ones; in a second window, the change is at once.
    PictureFade look_fade;
    auto set_console_look = [&](bool on) {
        if (pica::console_look() == on) return;
        pica::set_console_look(on);
        post_passes.configure(post::aa_from_name(shown_edges(s)), false);
        sub_post.configure(post::aa_from_name(shown_edges(s)), false);
        restart_auto_res();
        LOG("video: the picture %s", on ? "as on the 3DS" : "as in the settings");
    };
    auto console_look_tick = [&](bool live) { // the window's picture is drawn, without the notices
        const uint64_t serial = screen_serial[layout.first];
        const bool asked = console_look_asked.exchange(false, std::memory_order_relaxed);
        if (!live || preview_st.asked) {
            look_fade.forget();
            if (pause_menu::is_open()) set_console_look(false); // the menu shows what its settings do
            return;
        }
        look_fade.draw(renderer, serial);
        if (!asked || !trials_shown() || phone_mode || goal_replay::active() || bench.running()) return;
        look_fade.keep(renderer, serial);
        set_console_look(!pica::console_look());
    };
    auto open_menu = [&] {
        if (preview_st.asked) preview_st.hurry = true; // pressed again: no longer waits for the picture
        if (paused || preview_st.asked) return;
        set_console_look(false);
        if (goal_replay::active()) {
            set_game_paused(true);
            return;
        }
        pica::gx_capture::request();
        preview_st.asked = std::max<uint64_t>(SDL_GetTicks(), 1);
        preview_st.hurry = false;
        hush();
    };

    // the pause shortcut: pauses, freezes on a double press, resumes (as on DS, run_pause)
    auto on_pause_shortcut = [&] {
        const uint64_t now = SDL_GetTicksNS();
        if (!paused) {
            set_game_paused(true, false);
            freeze_view = true, freeze_still = false, freeze_began = now, freeze_first_tap = 0;
        } else if (freeze_view) {
            if (!freeze_still && now - freeze_began < kDoubleTapNs) {
                freeze_still = true;
            } else if (!freeze_still || (freeze_first_tap && now - freeze_first_tap < kDoubleTapNs)) {
                set_game_paused(false);
            } else {
                freeze_first_tap = now;
            }
        }
    };
    // the menu opened over that pause closes: back to the pause, dimmed at once
    auto return_to_freeze = [&] {
        release_phone_ui();
        pause_menu::set_open(false);
        back_to_freeze = false;
        freeze_view = true, freeze_still = false, freeze_first_tap = 0;
        freeze_began = SDL_GetTicksNS() - kDoubleTapNs;
    };
    // what resumes from that pause, for its hint: the first key bound to it, else its first button
    auto pause_input_name = [&]() -> std::string {
        if (pause_menu::kit().pad && !s.shortcut_pad[SC_PAUSE].empty())
            return pause_menu::kit_pad_label(s.shortcut_pad[SC_PAUSE].front());
        for (int sc : s.shortcut_keys[SC_PAUSE])
            if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT)
                return SDL_GetKeyName(SDL_GetKeyFromScancode(SDL_Scancode(sc), SDL_KMOD_NONE, false));
        for (int code : s.shortcut_pad[SC_PAUSE])
            if (code >= 0 && code < SDL_GAMEPAD_BUTTON_COUNT)
                if (const char *name = SDL_GetGamepadStringForButton(SDL_GamepadButton(code))) return name;
        return "pause";
    };

    auto finish_benchmark = [&](const BenchmarkStep &step) {
        ff_state.set_benchmark_running(false);
        restore_benchmark_scale(step.next_scale, bench.original_was_auto());
        achievements::manager().unlock("benchmarker");
        bench.set_metadata(
            active_renderer_label(),
            discord::place_for_cro_modules(cro::loaded_modules(), achievements::manager().story_gameplay_active()));
        const BenchmarkReport &report = bench.report();
        log_benchmark_lines(report.format_log_summary());
        const std::string &out_path = bench.config().output_json_path;
        if (!out_path.empty()) {
            if (write_benchmark_report_json(out_path, report)) {
                LOG("[bench] report written to %s", out_path.c_str());
            } else {
                LOG("[bench] skipped report output for path '%s'", out_path.c_str());
            }
        }
        update_window_titles();
        if (bench_from_menu) {
            bench_from_menu = false;
            pause_menu::open_benchmark_results();
            set_game_paused(true);
        } else if (bench_cli_mode) {
            clean_shutdown(0, "benchmark complete");
        }
    };

    pause_menu::Callbacks menu_cb;
    menu_cb.preview = display_preview;
    menu_cb.on_display_changed = [&] {
        phone_manual_hidden = false;
        phone_last_touch = SDL_GetTicks();
        phone_pad.reset();
        display_metrics(window, disp_aspect, disp_hz);
        s.sync_effective_display(disp_aspect, disp_hz);
        SDL_SetWindowFullscreen(window, native_phone || (!phone_mode && s.fullscreen));
        apply_vsync();
        next_present_ns = 0;
        last_present_ns = 0;
        pica::set_widescreen_margin(s.widescreen_margin);
        if (!bench.running()) apply_resolution_setting(false);
        pica::set_smooth_textures(s.smooth_textures);
        pica::set_hud_scale(float(s.hud_size) / 100.0f);
        pica::set_camera_zoom(float(s.camera_zoom) / 100.0f);
        pica::set_frame_interpolation(s.frame_interpolation && s.fps_cap != 30);
        post_passes.configure(post::aa_from_name(shown_edges(s)), false);
        sub_post.configure(post::aa_from_name(shown_edges(s)), false);
        SDL_ScaleMode sm = scale_mode();
        for (int i = 0; i < 2; i++)
            if (textures[i]) SDL_SetTextureScaleMode(textures[i], sm);
        for (auto &[k, wr] : wrapped)
            if (wr.tex) SDL_SetTextureScaleMode(wr.tex, sm);
        if (sub.tex) SDL_SetTextureScaleMode(sub.tex, sm);
        for (auto &[k, wr] : sub.wrapped)
            if (wr.tex) SDL_SetTextureScaleMode(wr.tex, sm);
        if (s.filter != FILTER_LCD) {
            if (lcd_mask) SDL_DestroyTexture(lcd_mask), lcd_mask = nullptr;
            if (sub.lcd_mask) SDL_DestroyTexture(sub.lcd_mask), sub.lcd_mask = nullptr;
        }
        blank_pip_tracker.reset();
        small_lift.restart();
        layout.pip_up = 0.0f;
        layout.hide_blank_pip = false;
        apply_layout();
        s.save();
    };
    menu_cb.on_audio_changed = [&] {
        send_sound_levels();
        std::lock_guard lk(audio_lock);
        audio_mono = s.mono;
        const int new_lat = std::clamp(s.audio_latency, 0, 2);
        if (new_lat != audio_latency_setting) {
            audio_latency_setting = new_lat;
            audio_pacer.reset_target(audio::AudioPacer::target_for_latency(new_lat, AUDIO_RATE));
            fit_audio_device_locked();
        }
        if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, focus.any()));
    };
    menu_cb.on_language_changed = [&] {
        sync_discord_place(true);
        discord::refresh_language();
        update_window_titles();
    };
    menu_cb.benchmark_status = [&]() -> pause_menu::BenchmarkUi {
        pause_menu::BenchmarkUi ui_st;
        ui_st.available = !env_scale_override && !kernel::fixed_clock();
        ui_st.running = bench.running();
        ui_st.completed = bench.completed();
        ui_st.in_warmup = bench.in_warmup();
        ui_st.current_scale = bench.current_scale();
        ui_st.phase_index = int(bench.current_phase_index()) + 1;
        ui_st.total_phases = std::max(1, int(bench.total_phases()));
        ui_st.progress = float(bench.progress());
        const BenchmarkReport &rep = bench.report();
        ui_st.recommended_scale = rep.recommended_scale;
        ui_st.target_budget_ms = rep.target_budget_ms;
        ui_st.limited_3d = (rep.observed_3d_frames == 0);
        if (const BenchmarkScaleStats *rec = rep.find_scale(rep.recommended_scale)) {
            ui_st.recommended_mean_ms = rec->mean_ms;
            ui_st.recommended_p95_ms = rec->p95_ms;
        }
        ui_st.scales.reserve(rep.scales.size());
        for (const BenchmarkScaleStats &st : rep.scales) {
            ui_st.scales.push_back({st.scale, st.mean_ms, st.p50_ms, st.p95_ms, st.p99_ms, st.within_budget_pct,
                                    st.sustainable});
        }
        return ui_st;
    };
    menu_cb.benchmark_start = [&] {
        BenchmarkConfig cfg = BenchmarkConfig::from_env();
        start_benchmark(cfg, false, true);
    };
    menu_cb.benchmark_stop = [&] { stop_benchmark(); };
    menu_cb.benchmark_applied = [&](int scale_val) {
        LOG("[bench] applied recommended 3D resolution: x%d", scale_val);
    };
    // Under the menu's title: the cartridge's own title ("Team Ogre Attacks!"), as on the DS menu.
    pause_menu::init(window, renderer, (known && known->version && *known->version) ? std::string(known->version) : title,
                     menu_cb);
    pause_menu::set_active_renderer(active_renderer_label(), created_gpu && !device);
    apply_resolution_setting(true);
    if (benchmark_requested_from_cli_or_env()) {
        start_benchmark(BenchmarkConfig::from_env(), true, false);
    }

    // DS-parity automated pause-menu capture hook: NTR_MENU_SHOT=<frame>:<path> opens the pause
    // menu at <frame>, renders NTR_MENU_SHOT_AFTER (default 8) frames, writes PNG, and exits cleanly.
    std::string menu_shot_path;
    int menu_shot_frame = -1;
    int menu_shot_after = 8;
    bool menu_shot_opened = false;
    int menu_shot_frames = 0;
    if (const char *spec = std::getenv("NTR_MENU_SHOT"); spec && *spec) {
        if (const char *colon = std::strchr(spec, ':'); colon && colon > spec && colon[1] != '\0') {
            menu_shot_frame = std::max(0, std::atoi(spec));
            menu_shot_path = colon + 1;
        }
    }
    if (const char *after = std::getenv("NTR_MENU_SHOT_AFTER"); after && *after) {
        menu_shot_after = std::max(1, std::atoi(after));
    }

    // the game gets a large host stack: recompiled code nests as deeply as the guest's calls
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void *>(game_thread));
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "game");
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 64 << 20);
    if (!SDL_CreateThreadWithProperties(props)) fatal("cannot start the game thread: %s", SDL_GetError());
    SDL_DestroyProperties(props);

    bool capture_requested = false;
    int burst_left = 0; // Shift+F12: frames still to save, one after another
    std::filesystem::path burst_dir;

    bool replay_paused = false;  // a goal replay: Space stops it on a frame
    int replay_speed = 100;      // its speed: 100, 50 or 25 %

    std::vector<SDL_Gamepad *> pads;
    menu_cb.on_controls_reset = [&] { // the defaults have the Nintendo letters
        if (!pads.empty()) follow_letters(pads.back());
    };

    // ---- Photo mode (as on DS, roadmap 7.6): the game stopped on the picture on screen, with
    // our overlays hidden; contrast, saturation, brightness, vignette and tones; the touch screen
    // under the photo or not; a PNG in the screenshots folder.
    struct PhotoMode {
        bool active = false;
        photo::Picture base[2];               // the frozen screens, as read back
        SDL_Texture *tex[2] = {nullptr, nullptr}; // with the look
        pause_menu::PhotoPanel panel;
        bool dirty = true;
        // the free camera: the frame's GPU work, drawn again (video/gx_capture.h)
        pica::gx_capture::Scene scene;
        pica::photo::View view;
        uint64_t asked = 0;                   // waiting for a frame since then (0: not), before it opens
        bool view_dirty = false, turning = false, panning = false;
        int drawn_scale = 1;                  // of the picture on screen
        double draw_ms = 0;
        uint64_t moved_at = 0, last_tick = 0;
        std::string toast;
        uint64_t toast_until = 0;
        int native = 1;                       // the 3D resolution on screen when it opened
        int saving = 0;                       // 1 asked, 2 the notice is on screen: the photo is drawn
        std::string save_path;                // where it goes ("" the screenshots folder)
    } photo_st;
    // a picture on the GPU, or a texture of the window, read back
    auto read_texture = [&](SDL_Texture *t) -> photo::Picture {
        photo::Picture p;
        if (!t) return p;
        const int tw = int(t->w), th = int(t->h);
        SDL_Texture *rt = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, tw, th);
        if (!rt) return p;
        SDL_Texture *was = SDL_GetRenderTarget(renderer);
        float alpha = 1.0f;
        SDL_GetTextureAlphaModFloat(t, &alpha);
        SDL_SetRenderTarget(renderer, rt);
        float r = 0, g = 0, b = 0, a = 0;
        SDL_GetRenderDrawColorFloat(renderer, &r, &g, &b, &a);
        SDL_SetRenderDrawColorFloat(renderer, 0, 0, 0, 1);
        SDL_RenderClear(renderer); // a new texture holds what its memory held: an older picture, if nothing is drawn over it
        SDL_SetRenderDrawColorFloat(renderer, r, g, b, a);
        SDL_SetTextureAlphaModFloat(t, 1.0f);
        SDL_RenderTexture(renderer, t, nullptr, nullptr);
        if (SDL_Surface *got = read_window(renderer, nullptr)) {
            if (SDL_Surface *rgba = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32)) {
                p.w = rgba->w, p.h = rgba->h;
                p.rgba.resize(size_t(p.w) * size_t(p.h) * 4);
                for (int y = 0; y < p.h; y++)
                    std::memcpy(&p.rgba[size_t(y) * size_t(p.w) * 4],
                                static_cast<const uint8_t *>(rgba->pixels) + size_t(y) * size_t(rgba->pitch), size_t(p.w) * 4);
                SDL_DestroySurface(rgba);
            }
            SDL_DestroySurface(got);
        }
        SDL_SetRenderTarget(renderer, was);
        SDL_SetTextureAlphaModFloat(t, alpha);
        SDL_DestroyTexture(rt);
        return p;
    };
    auto read_screen = [&](int i) -> photo::Picture { // as shown now
        return screen_has_frame[i] ? read_texture(shown_gpu[i] ? shown_gpu[i] : textures[i]) : photo::Picture{};
    };
    // Once a second, until something was seen: does the game's own picture come out of the card (video/gpu/empty_picture.h)?
    auto look_for_picture = [&] {
        const uint64_t now = SDL_GetTicks();
        if (!device || !empty_picture.watching() || now - picture_looked_at < 1000 || SDL_GetRenderTarget(renderer)) return;
        picture_looked_at = now;
        const int frame = int(game_frame_count());
        bool drawn = false, lit = false;
        for (int i = 0; i < 2 && !lit; i++) {
            if (!screen_has_frame[i] || screen_solid_black[i]) continue;
            if (!shown_gpu[i]) return; // a film, drawn by the processor: nothing is known of the card meanwhile
            const photo::Picture p = read_texture(shown_gpu[i]);
            if (p.rgba.empty()) continue;
            drawn = true;
            lit = !is_rgba_solid_black(p.rgba.data(), p.w, p.h);
        }
        const bool went_on = frame != picture_looked_frame;
        picture_looked_frame = frame;
        if (!empty_picture.look(drawn && went_on, lit)) return;
        LOG("picture: none came from the graphics card in %d looks; the game is drawn without it from the next start on", empty_picture.empty());
        std::error_code ec;
        std::filesystem::create_directories(empty_picture_file().parent_path(), ec);
        std::ofstream out(empty_picture_file());
        out << empty_picture_now(gpu_description, created_api) << std::endl;
        if (!out) return; // the next start would not know it, and start again forever
#if !defined(__ANDROID__) // an app cannot start itself again
        start_again_without_loss(true);
#endif
    };
    // the screen the photo is of: the 3D one (in the towns it is the bottom one), else the top one
    auto photo_main = [&] { return photo_st.scene.has_3d(1) && !photo_st.scene.has_3d(0) ? 1 : 0; };
    // the frame drawn again through the free camera, at a 3D resolution
    auto photo_draw = [&](const pica::photo::View &view, int scale, photo::Picture (&out)[2]) {
        const uint64_t t0 = SDL_GetTicksNS();
        const int was = pica::resolution_scale();
        pica::set_resolution_scale(scale);
        photo_st.scene.draw(view);
        for (int i = 0; i < 2; i++) {
            const auto lcd = photo_st.scene.lcd(i);
            if (!lcd.address) continue;
            int gw = 0, gh = 0;
            if (SDL_GPUTexture *t = pica::gpu::lcd_frame(lcd.address, &gw, &gh, nullptr)) {
                out[i] = read_texture(gpu_texture(t, gw, gh));
                continue;
            }
            uint32_t w = i ? BOTTOM_WIDTH : TOP_WIDTH, h = SCREEN_HEIGHT, stride = 0, format = 0;
            const uint8_t *wide = pica::wide_lcd(lcd.address, &w, &h, &stride, &format);
            photo::Picture p;
            p.w = int(w), p.h = int(h);
            p.rgba.resize(size_t(w) * h * 4);
            if (wide) pica::read_lcd_host(wide, stride, format, p.w, p.h, p.rgba.data());
            else pica::read_lcd(lcd.address, lcd.stride, lcd.format, p.w, p.rgba.data());
            if (post_passes.accessibility_active() && !post_passes.gpu_ready())
                std::memmove(p.rgba.data(), cpu_a11y.process(i, reinterpret_cast<const uint32_t *>(p.rgba.data()), p.w, p.h),
                             p.rgba.size());
            out[i] = std::move(p);
        }
        pica::set_resolution_scale(was);
        photo_st.draw_ms = double(SDL_GetTicksNS() - t0) / 1e6;
    };
    auto photo_look = [&] {
        photo::Look l;
        l.contrast = float(photo_st.panel.contrast) / 100.0f;
        l.saturation = float(photo_st.panel.saturation) / 100.0f;
        l.brightness = float(photo_st.panel.brightness) / 100.0f;
        l.vignette = float(photo_st.panel.vignette) / 100.0f;
        l.tone = photo_st.panel.tone;
        return l;
    };
    auto photo_toast = [&](std::string text) {
        photo_st.toast = std::move(text);
        photo_st.toast_until = SDL_GetTicks() + 2800;
    };
    // the photo's 3D resolution: the size times the one on screen, at most the renderer's largest
    auto photo_out_scale = [&] {
        return photo_st.scene.is_open() ? std::min(pica::kMaxResolutionScale, photo_st.native * std::clamp(photo_st.panel.size, 1, 4)) : photo_st.native;
    };
    // with the names of the gamepad's own buttons when it was used last, else the keys
    auto photo_keys_text = [&]() -> std::string {
        const bool camera = photo_st.panel.camera;
        if (pause_menu::kit().pad) {
            const auto name = [](int code) { return pause_menu::kit_pad_label(code); };
            char text[512];
            std::string out;
            if (camera) {
                std::snprintf(text, sizeof text, ui::L("Left stick: turn · Right stick: pan · %s / %s: move · %s / %s: zoom"),
                              name(PAD_LEFT_TRIGGER).c_str(), name(PAD_RIGHT_TRIGGER).c_str(),
                              name(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER).c_str(), name(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER).c_str());
                out = std::string(text) + "\n";
            }
            std::snprintf(text, sizeof text,
                          ui::L("D-pad: settings · %s: save · %s: reset · %s: hide the panel · %s: touch screen · %s: back"),
                          name(SDL_GAMEPAD_BUTTON_SOUTH).c_str(), name(SDL_GAMEPAD_BUTTON_NORTH).c_str(),
                          name(SDL_GAMEPAD_BUTTON_WEST).c_str(), name(SDL_GAMEPAD_BUTTON_BACK).c_str(),
                          name(SDL_GAMEPAD_BUTTON_EAST).c_str());
            return out + text;
        }
        if (camera)
            return std::string(ui::L("Mouse: drag to turn, right-drag to pan, wheel to move (Shift: zoom)")) + "\n" +
                   ui::L("Keys: W A S D turn, R F move, Q E tilt, arrows pan, Page Up / Page Down zoom") + "\n" +
                   ui::L("Enter: save · Backspace: reset · H: hide the panel · B: touch screen · Esc: back");
        return ui::L("Enter or F12: save · Backspace: reset the look · T: tone · B: touch screen · H: hide the panel · Esc: back");
    };
    auto photo_reset = [&] { // the camera, or in a flat scene the look
        if (photo_st.panel.camera) {
            const bool hide_flat = photo_st.view.hide_flat;
            photo_st.view = {};
            photo_st.view.hide_flat = hide_flat;
            photo_st.view_dirty = true;
            return;
        }
        photo_st.panel.contrast = photo_st.panel.saturation = 100;
        photo_st.panel.brightness = photo_st.panel.vignette = photo_st.panel.tone = 0;
        photo_st.dirty = true;
    };
    auto close_photo = [&] {
        if (!photo_st.active) return;
        if (photo_st.scene.is_open()) { // the game's own picture back on its screens, then its memory
            photo::Picture unused[2];
            photo_draw({.hide_flat = false}, photo_st.native, unused);
            photo_st.scene.close();
        }
        pica::set_frame_interpolation(s.frame_interpolation && s.fps_cap != 30);
        photo_st.saving = 0;
        photo_st.turning = photo_st.panning = false;
        photo_st.active = false;
        for (SDL_Texture *&tex : photo_st.tex)
            if (tex) SDL_DestroyTexture(tex), tex = nullptr;
        photo_st.base[0] = photo_st.base[1] = {};
        session::event("photo mode closed");
        set_game_paused(false);
    };
    // The window is closed while the disk refuses the last save: Quit's question first, once. Closing the window again goes
    // through. SDL says the same close twice (the window's, then the program's): both within a second count for one.
    auto hold_close = [&] {
        if (termination_requested || !hle::fs::save_refused()) return false;
        const uint64_t now = std::max<uint64_t>(SDL_GetTicks(), 1);
        if (close_asked) return now - close_asked < 1000;
        close_asked = now;
        photo_st.asked = 0;
        close_photo();
        if (!paused) open_menu();
        else if (!pause_menu::is_open()) { // the pause without its menu
            freeze_view = false, back_to_freeze = true;
            pause_menu::set_open(true);
        }
        pause_menu::ask_quit();
        return true;
    };
    // Photo mode opens on the next frame, whose GPU work is kept for the free camera.
    auto open_photo = [&] {
        if (!goal_replay::switched_on()) return;
        if (photo_st.active || photo_st.asked) return;
        const goal_replay::Phase ph = goal_replay::phase();
        if (ph == goal_replay::Phase::Starting || ph == goal_replay::Phase::Ending) return;
        replay_paused = false; // the frame is drawn while the game runs
        pica::set_frame_interpolation(false);
        pica::gx_capture::request();
        photo_st.asked = SDL_GetTicks();
        preview_st.asked = 0; // this frame is the photo's
        if (paused) set_game_paused(false);
        hush();
    };
    auto open_photo_now = [&](pica::gx_capture::Tape tape) {
        photo_st.asked = 0;
        const bool kept = !tape.commands.empty();
        if (!kept) LOG("[photo] no new frame came: the picture as it is");
        if (kept) photo_st.scene.hold();
        if (!paused) set_game_paused(true, false);
        else pause_menu::set_open(false);
        photo_st.base[0] = read_screen(0);
        photo_st.base[1] = read_screen(1);
        if (photo_st.base[0].empty()) {
            LOG("[photo] nothing on the top screen at game frame %d", goal_replay::frame_now());
            photo_st.scene.close();
            set_game_paused(false);
            show_message(ui::L("Photo mode: nothing on screen right now"));
            return;
        }
        photo_st.active = true;
        photo_st.dirty = true;
        photo_st.native = photo_st.drawn_scale = std::clamp(photo_st.base[0].h / SCREEN_HEIGHT, 1, 4);
        photo_st.view = {};
        photo_st.last_tick = photo_st.moved_at = 0;
        if (kept) {
            const uint64_t until = SDL_GetTicks() + 500;
            while (!kernel::is_stopped() && SDL_GetTicks() < until) SDL_Delay(1);
            if (kernel::is_stopped()) photo_st.scene.open(std::move(tape));
            else photo_st.scene.close(), LOG("[photo] the game did not stop in time: the picture as it is");
        }
        pause_menu::PhotoPanel fresh;
        fresh.size = std::clamp(s.photo_size, 1, 4);
        fresh.show_bottom = photo_st.panel.show_bottom;
        fresh.camera = photo_st.scene.has_3d(0) || photo_st.scene.has_3d(1);
        photo_st.panel = fresh;
        photo_st.view_dirty = fresh.camera;
        photo_st.toast.clear();
        session::event("photo mode");
        LOG("[photo] open at game frame %d (%dx%d)%s", goal_replay::frame_now(), photo_st.base[0].w, photo_st.base[0].h,
            fresh.camera ? ", free camera" : "");
    };
    // the photo's picture (the look applied): the 3D screen, or both
    auto photo_picture = [&](const photo::Picture (&from)[2]) -> photo::Picture {
        photo::Picture pic = photo_st.panel.show_bottom && !from[1].empty() ? photo::compose(from[0], &from[1]) : from[photo_main()];
        photo::apply_look(pic.rgba.data(), pic.w, pic.h, photo_look()); // over the whole photo (the vignette too)
        return pic;
    };
    auto save_photo = [&](const std::string &forced_path, const photo::Picture (&from)[2]) -> bool {
        photo::Picture pic = photo_picture(from);
        if (pic.empty()) return false;
        std::string path = forced_path;
        if (path.empty()) {
            const std::filesystem::path dir = platform::shots_dir();
            std::error_code ec;
            std::filesystem::create_directories(dir, ec); // the first photo makes it
            if (!is_safe_screenshot_dir(dir)) return false;
            std::time_t now = std::time(nullptr);
            std::tm local{};
#ifdef _WIN32
            localtime_s(&local, &now);
#else
            localtime_r(&now, &local);
#endif
            char stamp[32];
            std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
            const char *stem = ie_stem(program_id);
            const std::string base = resolve_unique_screenshot_base(dir, std::string(stem ? stem : "ie3") + "-photo", stamp);
            path = (dir / (base + ".png")).string();
        }
        SDL_Surface *surf = SDL_CreateSurfaceFrom(pic.w, pic.h, SDL_PIXELFORMAT_RGBA32, pic.rgba.data(), pic.w * 4);
        const bool ok = surf && SDL_SavePNG(surf, path.c_str());
        if (surf) SDL_DestroySurface(surf);
        if (ok) LOG("[photo] %dx%d saved to %s", pic.w, pic.h, path.c_str());
        else LOG("[photo] %dx%d not written to %s", pic.w, pic.h, path.c_str());
        return ok;
    };
    // Saves the photo: at once at the 3D resolution on screen; larger, the frame is drawn again (once the notice shows).
    auto photo_save_request = [&](const std::string &path) {
        if (photo_st.saving) return;
        photo_st.save_path = path;
        photo_st.saving = 1;
        photo_toast(ui::L("Drawing the photo…"));
    };
    auto photo_save_now = [&] {
        photo_st.saving = 0;
        const int want = photo_out_scale();
        photo::Picture larger[2] = {photo_st.base[0], photo_st.base[1]};
        if (photo_st.scene.is_open() && want != photo_st.drawn_scale)
            photo_draw(photo_st.panel.camera ? photo_st.view : pica::photo::View{.hide_flat = false}, want, larger);
        photo_toast(save_photo(photo_st.save_path, larger) ? ui::L("Photo saved in the screenshots folder")
                                                           : ui::L("Could not save the photo"));
    };
    auto photo_moved = [&] {
        photo_st.view_dirty = true;
        photo_st.moved_at = SDL_GetTicks();
    };
    // The free camera's controls that act once (as on DS): mouse drags and the wheel.
    auto photo_mouse = [&](const SDL_Event &e) {
        pica::photo::View &v = photo_st.view;
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            if (e.button.button == SDL_BUTTON_LEFT) photo_st.turning = true;
            else if (e.button.button == SDL_BUTTON_RIGHT || e.button.button == SDL_BUTTON_MIDDLE) photo_st.panning = true;
        } else if (e.type == SDL_EVENT_MOUSE_MOTION && photo_st.turning) {
            v.yaw += e.motion.xrel * 0.006f;
            v.pitch = std::clamp(v.pitch + e.motion.yrel * 0.006f, -pica::photo::kMaxPitch, pica::photo::kMaxPitch);
            photo_moved();
        } else if (e.type == SDL_EVENT_MOUSE_MOTION && photo_st.panning) {
            v.pan_x -= e.motion.xrel * 0.0025f / v.zoom;
            v.pan_y += e.motion.yrel * 0.0025f / v.zoom;
            photo_moved();
        } else if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            if (SDL_GetModState() & SDL_KMOD_SHIFT) // some systems turn the wheel sideways with Shift
                v.zoom = std::clamp(v.zoom * std::pow(1.12f, e.wheel.y != 0 ? e.wheel.y : e.wheel.x), pica::photo::kMinZoom,
                                    pica::photo::kMaxZoom);
            else v.dolly = std::clamp(v.dolly + e.wheel.y * 0.06f, pica::photo::kMinDolly, pica::photo::kMaxDolly);
            photo_moved();
        }
    };
    // ... and the held ones, by time: keys by their place, every gamepad.
    auto photo_tick = [&] {
        const uint64_t now = SDL_GetTicksNS();
        const float dt = photo_st.last_tick ? std::min(0.1f, float(now - photo_st.last_tick) / 1e9f) : 0.0f;
        photo_st.last_tick = now;
        if (dt <= 0 || !photo_st.panel.camera) return;
        const bool *keys = SDL_GetKeyboardState(nullptr);
        const auto pair = [&](SDL_Scancode more, SDL_Scancode less) { return float(keys[more]) - float(keys[less]); };
        float yaw = pair(SDL_SCANCODE_D, SDL_SCANCODE_A), pitch = pair(SDL_SCANCODE_S, SDL_SCANCODE_W);
        float roll = pair(SDL_SCANCODE_E, SDL_SCANCODE_Q), dolly = pair(SDL_SCANCODE_R, SDL_SCANCODE_F);
        float px = pair(SDL_SCANCODE_RIGHT, SDL_SCANCODE_LEFT), py = pair(SDL_SCANCODE_UP, SDL_SCANCODE_DOWN);
        float zoom = pair(SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN);
        for (SDL_Gamepad *pad : pads) {
            const auto axis = [&](SDL_GamepadAxis a) {
                const float v = SDL_GetGamepadAxis(pad, a) / 32767.0f;
                return std::fabs(v) < 0.18f ? 0.0f : v;
            };
            const auto button = [&](SDL_GamepadButton b) { return float(SDL_GetGamepadButton(pad, b)); };
            yaw += axis(SDL_GAMEPAD_AXIS_LEFTX), pitch += axis(SDL_GAMEPAD_AXIS_LEFTY);
            px += axis(SDL_GAMEPAD_AXIS_RIGHTX), py -= axis(SDL_GAMEPAD_AXIS_RIGHTY);
            dolly += axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) - axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
            zoom += button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) - button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        }
        if (yaw == 0 && pitch == 0 && roll == 0 && dolly == 0 && px == 0 && py == 0 && zoom == 0) return;
        pica::photo::View &v = photo_st.view;
        v.yaw += yaw * 1.4f * dt;
        v.pitch = std::clamp(v.pitch + pitch * dt, -pica::photo::kMaxPitch, pica::photo::kMaxPitch);
        v.roll = std::clamp(v.roll + roll * 0.8f * dt, -pica::photo::kMaxRoll, pica::photo::kMaxRoll);
        v.dolly = std::clamp(v.dolly + dolly * 0.6f * dt, pica::photo::kMinDolly, pica::photo::kMaxDolly);
        v.pan_x += px * 0.5f * dt / v.zoom;
        v.pan_y += py * 0.5f * dt / v.zoom;
        v.zoom = std::clamp(v.zoom * std::pow(2.0f, zoom * dt), pica::photo::kMinZoom, pica::photo::kMaxZoom);
        photo_moved();
    };
    // The picture on screen: at the 3D resolution of the game, or x1 while the camera moves where that is too slow.
    auto photo_refresh = [&] {
        if (!photo_st.scene.is_open()) return;
        const bool moving = SDL_GetTicks() - photo_st.moved_at < 250;
        const int scale = moving && (photo_st.drawn_scale < photo_st.native || photo_st.draw_ms > 80) ? 1 : photo_st.native;
        if (!photo_st.view_dirty && (moving || scale == photo_st.drawn_scale)) return;
        photo_st.view_dirty = false;
        photo_draw(photo_st.view, scale, photo_st.base);
        photo_st.drawn_scale = scale;
        photo_st.dirty = true;
    };
    // the panel's keys (as on DS)
    auto photo_event = [&](const SDL_Event &e) {
        auto save_now = [&] { photo_save_request(""); };
        if (photo_st.panel.camera) photo_mouse(e);
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            const int sc = int(e.key.scancode);
            if (sc == SDL_SCANCODE_ESCAPE || matches_shortcut_key(s, SC_PHOTO_MODE, sc) || matches_shortcut_key(s, SC_MENU, sc))
                close_photo();
            else if (sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER || matches_shortcut_key(s, SC_SCREENSHOT, sc))
                save_now();
            else if (sc == SDL_SCANCODE_BACKSPACE) {
                photo_reset();
            } else if (sc == SDL_SCANCODE_H) {
                photo_st.panel.visible = !photo_st.panel.visible;
            } else if (sc == SDL_SCANCODE_B) {
                photo_st.panel.show_bottom = !photo_st.panel.show_bottom;
            } else if (sc == SDL_SCANCODE_T) {
                photo_st.panel.tone = (photo_st.panel.tone + 1) % 5;
                photo_st.dirty = true;
            } else if (matches_shortcut_key(s, SC_FULLSCREEN, sc)) {
                s.fullscreen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
                SDL_SetWindowFullscreen(window, native_phone || (!phone_mode && s.fullscreen));
                s.save();
            }
        } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            switch (e.gbutton.button) {
            // by their place, as in the pause menu and on the DS games: the south one confirms, the east one goes back
            case SDL_GAMEPAD_BUTTON_SOUTH: save_now(); break;
            case SDL_GAMEPAD_BUTTON_EAST: close_photo(); break;
            case SDL_GAMEPAD_BUTTON_NORTH: photo_reset(); break;
            case SDL_GAMEPAD_BUTTON_WEST: photo_st.panel.visible = !photo_st.panel.visible; break;
            case SDL_GAMEPAD_BUTTON_BACK: photo_st.panel.show_bottom = !photo_st.panel.show_bottom; break;
            case kMenuTogether:
            case SDL_GAMEPAD_BUTTON_GUIDE: close_photo(); break;
            default: break;
            }
        }
    };

    // ---- Goal replays (as on DS): goal_replay.h. The window's part: the shortcut and the menu's
    // entry, the replay's keys (pause, speed, back), slow motion, the notice.
    auto start_replay = [&] {
        if (!goal_replay::switched_on()) return;
        if (!s.rewind) {
            show_message(ui::L("Needs rewind (Game page)"));
            return;
        }
        const char *why = "";
        if (!goal_replay::start(std::clamp(s.replay_seconds, 6, 15), why)) {
            if (why && *why) show_message(ui::L(why));
            return;
        }
        replay_offer_until = goal_scored_at = 0;
        replay_paused = false;
        replay_speed = s.replay_speed;
        session::event("goal replay");
        session::replay_finish("a goal replay");
    };
    auto replay_event = [&](const SDL_Event &e) {
        constexpr int kSpeeds[] = {100, 50, 25};
        int at = 0;
        while (at < 2 && kSpeeds[at] > replay_speed) at++;
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            const int sc = int(e.key.scancode);
            if (sc == SDL_SCANCODE_ESCAPE || (phone_mode && sc == SDL_SCANCODE_AC_BACK) || matches_shortcut_key(s, SC_MENU, sc) || matches_shortcut_key(s, SC_GOAL_REPLAY, sc))
                goal_replay::stop();
            else if (sc == SDL_SCANCODE_SPACE) replay_paused = !replay_paused;
            else if (sc == SDL_SCANCODE_DOWN || sc == SDL_SCANCODE_MINUS || sc == SDL_SCANCODE_KP_MINUS)
                replay_speed = kSpeeds[std::min(2, at + 1)];
            else if (sc == SDL_SCANCODE_UP || sc == SDL_SCANCODE_EQUALS || sc == SDL_SCANCODE_KP_PLUS)
                replay_speed = kSpeeds[std::max(0, at - 1)];
            else if (matches_shortcut_key(s, SC_PHOTO_MODE, sc)) open_photo();
            else if (matches_shortcut_key(s, SC_SCREENSHOT, sc)) capture_requested = true;
            else if (matches_shortcut_key(s, SC_FULLSCREEN, sc)) {
                s.fullscreen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
                SDL_SetWindowFullscreen(window, native_phone || (!phone_mode && s.fullscreen));
                s.save();
            }
        } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            const int b = int(e.gbutton.button);
            if (b == SDL_GAMEPAD_BUTTON_EAST || b == SDL_GAMEPAD_BUTTON_BACK || matches_shortcut_pad(s, SC_MENU, b) ||
                matches_shortcut_pad(s, SC_GOAL_REPLAY, b))
                goal_replay::stop();
            else if (b == SDL_GAMEPAD_BUTTON_SOUTH) replay_paused = !replay_paused;
            else if (b == SDL_GAMEPAD_BUTTON_DPAD_DOWN) replay_speed = kSpeeds[std::min(2, at + 1)];
            else if (b == SDL_GAMEPAD_BUTTON_DPAD_UP) replay_speed = kSpeeds[std::max(0, at - 1)];
            else if (matches_shortcut_pad(s, SC_PHOTO_MODE, b)) open_photo();
        }
    };
    auto replay_notice_text = [&] {
        std::string text = std::string(ui::L("Speed")) + " " + std::to_string(replay_speed) + " %";
        if (replay_paused) text += std::string(" · ") + ui::L("Paused");
        if (phone_mode) return text + "\n" + ui::L("Touch - / +: speed · II: pause · X: back to the match");
        if (pause_menu::kit().pad) {
            char keys[256];
            std::snprintf(keys, sizeof keys, ui::L("%s: pause · D-pad up / down: speed · %s: back to the match"),
                          pause_menu::kit_pad_label(SDL_GAMEPAD_BUTTON_SOUTH).c_str(),
                          pause_menu::kit_pad_label(SDL_GAMEPAD_BUTTON_EAST).c_str());
            return text + "\n" + keys;
        }
        return text + "\n" + ui::L("Space: pause · Up / Down or + / -: speed · Esc: back to the match");
    };
    // `pad_fallback`: the button that does it on a gamepad with none bound to it
    auto shortcut_name = [&](int sc_index, const char *fallback, int pad_fallback) -> std::string {
        if (pause_menu::kit().pad)
            return pause_menu::kit_pad_label(s.shortcut_pad[sc_index].empty() ? pad_fallback : s.shortcut_pad[sc_index].front());
        for (int sc : s.shortcut_keys[sc_index])
            if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT)
                return SDL_GetKeyName(SDL_GetKeyFromScancode(SDL_Scancode(sc), SDL_KMOD_NONE, false));
        return fallback;
    };
    // tests: NTR_REPLAY_GOAL=<game frame>: a goal then (outside a match too);
    // NTR_REPLAY_AT=<game frame>: the last goal's replay starts then (rewind on);
    // NTR_PHOTO_FRAME=<game frame> with NTR_PHOTO_OUT=<path.png>: a photo then, then on;
    // NTR_PHOTO_LOOK=contrast,saturation,brightness,vignette,tone,bottom (percent): its look
    const int test_goal_at = std::getenv("NTR_REPLAY_GOAL") ? std::atoi(std::getenv("NTR_REPLAY_GOAL")) : -1;
    const int test_replay_at = std::getenv("NTR_REPLAY_AT") ? std::atoi(std::getenv("NTR_REPLAY_AT")) : -1;
    const int test_photo_at = std::getenv("NTR_PHOTO_FRAME") ? std::atoi(std::getenv("NTR_PHOTO_FRAME")) : -1;
    std::string test_photo_out = std::getenv("NTR_PHOTO_OUT") ? std::getenv("NTR_PHOTO_OUT") : "";
    bool test_goal_done = false, test_replay_done = false, test_photo_done = false, test_photo_closing = false, test_photo_asked = false;

    uint64_t last_scene = 0;
    Context candidate = CTX_OTHER;
    int candidate_frames = 0;

    int count = 0; // controllers already connected (the launcher consumed their "added" events)
    if (SDL_JoystickID *ids = SDL_GetGamepads(&count)) {
        for (int j = 0; j < count; j++)
            if (SDL_Gamepad *g = SDL_OpenGamepad(ids[j])) {
                pad_opened(g);
                pads.push_back(g);
                pause_menu::set_connected_gamepad_type(SDL_GetGamepadType(g));
                follow_letters(g);
            }
        SDL_free(ids);
    }
    // Per-gamepad rising-edge hysteresis for all 10 analog trigger and stick shortcut codes.
    std::map<SDL_JoystickID, std::array<bool, 10>> axis_shortcut_down;
    auto poll_axis_shortcut = [&](const SDL_GamepadAxisEvent &ev) -> int {
        auto &st = axis_shortcut_down[ev.which];
        auto check_dir = [&](int idx, bool high, bool low, int code) -> int {
            if (!st[size_t(idx)] && high) {
                st[size_t(idx)] = true;
                return code;
            }
            if (st[size_t(idx)] && low) st[size_t(idx)] = false;
            return PAD_NONE;
        };
        const int v = ev.value;
        constexpr int kRelease = TRIGGER_THRESHOLD / 2;
        switch (ev.axis) {
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
            return check_dir(0, v > TRIGGER_THRESHOLD, v < kRelease, PAD_LEFT_TRIGGER);
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
            return check_dir(1, v > TRIGGER_THRESHOLD, v < kRelease, PAD_RIGHT_TRIGGER);
        case SDL_GAMEPAD_AXIS_LEFTX: {
            int neg = check_dir(2, v < -TRIGGER_THRESHOLD, v > -kRelease, PAD_LEFTX_NEG);
            int pos = check_dir(3, v > TRIGGER_THRESHOLD, v < kRelease, PAD_LEFTX_POS);
            return neg != PAD_NONE ? neg : pos;
        }
        case SDL_GAMEPAD_AXIS_LEFTY: {
            int neg = check_dir(4, v < -TRIGGER_THRESHOLD, v > -kRelease, PAD_LEFTY_NEG);
            int pos = check_dir(5, v > TRIGGER_THRESHOLD, v < kRelease, PAD_LEFTY_POS);
            return neg != PAD_NONE ? neg : pos;
        }
        case SDL_GAMEPAD_AXIS_RIGHTX: {
            int neg = check_dir(6, v < -TRIGGER_THRESHOLD, v > -kRelease, PAD_RIGHTX_NEG);
            int pos = check_dir(7, v > TRIGGER_THRESHOLD, v < kRelease, PAD_RIGHTX_POS);
            return neg != PAD_NONE ? neg : pos;
        }
        case SDL_GAMEPAD_AXIS_RIGHTY: {
            int neg = check_dir(8, v < -TRIGGER_THRESHOLD, v > -kRelease, PAD_RIGHTY_NEG);
            int pos = check_dir(9, v > TRIGGER_THRESHOLD, v < kRelease, PAD_RIGHTY_POS);
            return neg != PAD_NONE ? neg : pos;
        }
        default:
            return PAD_NONE;
        }
    };
    const bool clockwork_debug_keys = !ie_mode && !s.ie_ini_active && !(known && std::strcmp(known->game, "ie3") == 0);
    // the slot the quick save shortcuts use, one up or down, with what it holds (as the DS engine)
    auto step_state_slot = [&](int delta) {
        state_slot = (state_slot - 1 + delta + savestate::SLOTS) % savestate::SLOTS + 1;
        pause_menu::set_state_slot(state_slot);
        const std::string what = savestate::describe(state_slot).text;
        char text[240];
        if (what.empty()) std::snprintf(text, sizeof text, ui::L("Slot %d is empty"), state_slot);
        else std::snprintf(text, sizeof text, ui::L("Slot %d"), state_slot);
        if (!what.empty() && std::isdigit(uint8_t(what[0]))) std::snprintf(text + std::strlen(text), sizeof text - std::strlen(text), ": %s", what.c_str());
        show_message(text);
    };
    // F8 "Report a problem", as on the DS games (their debug_dump): the game's state as [dump] lines
    // in the session log (frame, place, loaded modules, guest threads) and a screenshot beside it
    auto report_problem = [&]() {
        const std::string place = current_place();
        std::string mods;
        for (const std::string &m : cro::loaded_modules()) mods += (mods.empty() ? "" : " ") + m;
        LOG("[dump] F8, frame %d, place: %s", top_frames.load(), place.empty() ? "-" : place.c_str());
        LOG("[dump] loaded modules: %s", mods.empty() ? "-" : mods.c_str());
        log_guest_threads();
        session::event("report written (F8)");
        capture_requested = true;
    };
    auto handle_unpaused_pad_shortcut = [&](int code) {
        if (matches_shortcut_pad(s, SC_SWAP_SCREENS, code))
            s.swap_screens = !s.swap_screens, relayout();
        if (matches_shortcut_pad(s, SC_FULLSCREEN, code)) {
            s.fullscreen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
            SDL_SetWindowFullscreen(window, native_phone || (!phone_mode && s.fullscreen));
            s.save();
        }
        if (matches_shortcut_pad(s, SC_SCREENSHOT, code)) capture_requested = true;
        if (matches_shortcut_pad(s, SC_DEBUG_DUMP, code)) report_problem();
        if (matches_shortcut_pad(s, SC_FAST_FORWARD_TOGGLE, code)) ff_state.toggle();
        if (matches_shortcut_pad(s, SC_TURBO_TOGGLE, code)) turbo_latched = !turbo_latched;
        if (s.hold_toggles) { // [accessibility]: no key to keep held, a press switches (as on DS)
            if (matches_shortcut_pad(s, SC_FAST_FORWARD, code)) ff_state.toggle();
            if (matches_shortcut_pad(s, SC_TURBO, code)) turbo_latched = !turbo_latched;
        }
        if (matches_shortcut_pad(s, SC_SAVE_STATE, code)) savestate::request_save(state_slot);
        if (matches_shortcut_pad(s, SC_LOAD_STATE, code)) savestate::request_load(state_slot);
        if (matches_shortcut_pad(s, SC_STATE_SLOT_PREV, code)) step_state_slot(-1);
        if (matches_shortcut_pad(s, SC_STATE_SLOT_NEXT, code)) step_state_slot(1);
        if (!clockwork_debug_keys && matches_shortcut_pad(s, SC_PHOTO_MODE, code)) open_photo();
        // with no button bound to it, Back / View / Share while the notice offers the replay
        if (!clockwork_debug_keys && SDL_GetTicks() < replay_offer_until &&
            (matches_shortcut_pad(s, SC_GOAL_REPLAY, code) ||
             (s.shortcut_pad[SC_GOAL_REPLAY].empty() && code == SDL_GAMEPAD_BUTTON_BACK)))
            start_replay();
    };

    // View or Menu alone: a shortcut of its own (View: the last goal again) waits to know that the other does not follow.
    int pad_shortcut_waits = PAD_NONE;
    uint64_t pad_shortcut_at = 0;

    std::vector<SDL_FRect> dialogue_answers; // a dialogue's answers as drawn, in the window
    // Mouse right-drag, scroll-wheel resize, and double-click reset for the PiP small screen.
    auto handle_pip_mouse = [&](const SDL_Event &ev) -> bool {
        if (is_second_window_event(ev)) return false;
        if (!layout.has_pip()) {
            pip_dragging = false;
            return false;
        }
        const int small_idx = layout.pip_screen();
        const SDL_FRect small = layout.rect[small_idx];
        const float small_native_w = (small_idx == 0) ? layout.top_width : layout.bottom_width;
        float lx = 0.0f, ly = 0.0f;
        switch (ev.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            SDL_RenderCoordinatesFromWindow(renderer, ev.button.x, ev.button.y, &lx, &ly);
            if (!point_in_sdl_rect(small, lx, ly)) return false;
            if (ev.button.button == SDL_BUTTON_LEFT) // an answer drawn over it is what is clicked
                for (const SDL_FRect &answer : dialogue_answers)
                    if (point_in_sdl_rect(answer, ev.button.x, ev.button.y)) return false;
            // Right button always moves/resets PiP; left button also grabs when the small screen is the top screen.
            const bool grab = ev.button.button == SDL_BUTTON_RIGHT ||
                              (ev.button.button == SDL_BUTTON_LEFT && small_idx == 0);
            if (!grab) return false;
            if (ev.button.clicks >= 2) {
                s.pip_spot = "bottom-right";
                s.pip_x = 70.0f;
                s.pip_y = 65.0f;
                s.pip_size = 30;
                pip_dragging = false;
                pip_edit_hold_until = SDL_GetTicks() + 600;
                apply_layout();
                s.save();
                LOG("pip: small screen back at its default place and size");
                return true;
            }
            if (!pip_has_custom_placement(s) && layout.first == 0) {
                s.pip_size = std::clamp(int(std::lround(small.h / std::max(1.0f, layout.h) * 100.0f)), 10, 60);
            }
            pip_dragging = true;
            pip_moved = false;
            pip_grab_x = lx - small.x;
            pip_grab_y = ly - small.y;
            return true;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if (!pip_dragging) return false;
            SDL_RenderCoordinatesFromWindow(renderer, ev.motion.x, ev.motion.y, &lx, &ly);
            pip_moved = true;
            s.pip_spot = "custom";
            s.pip_x = std::clamp((lx - pip_grab_x) / std::max(1.0f, layout.w) * 100.0f, 0.0f, 100.0f);
            s.pip_y = std::clamp((ly - pip_grab_y) / std::max(1.0f, layout.h) * 100.0f, 0.0f, 100.0f);
            apply_layout();
            return true;
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (!pip_dragging) return false;
            if (ev.button.button != SDL_BUTTON_RIGHT && ev.button.button != SDL_BUTTON_LEFT) return true;
            pip_dragging = false;
            if (!pip_moved) return true; // a click: its place does not change
            const SDL_FRect cur = layout.rect[small_idx];
            const float reach = std::min(layout.w, layout.h) * 0.06f;
            s.pip_spot = "custom";
            for (int i = 0; i < int(std::size(kPipSpots)); ++i) {
                const SDL_FRect at =
                    to_sdl_rect(pip_rect_for_spot(i, layout.w, layout.h, small_native_w, float(SCREEN_HEIGHT), s.pip_size));
                if (std::fabs(at.x - cur.x) < reach && std::fabs(at.y - cur.y) < reach) {
                    s.pip_spot = kPipSpots[i].name;
                    break;
                }
            }
            if (s.pip_spot == "custom") {
                s.pip_x = std::clamp(cur.x / std::max(1.0f, layout.w) * 100.0f, 0.0f, 100.0f);
                s.pip_y = std::clamp(cur.y / std::max(1.0f, layout.h) * 100.0f, 0.0f, 100.0f);
            }
            apply_layout();
            s.save();
            return true;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            SDL_RenderCoordinatesFromWindow(renderer, ev.wheel.mouse_x, ev.wheel.mouse_y, &lx, &ly);
            if (!point_in_sdl_rect(small, lx, ly) || ev.wheel.y == 0.0f) return false;
            pip_edit_hold_until = SDL_GetTicks() + 600;
            if (!pip_has_custom_placement(s) && layout.first == 0) {
                s.pip_size = std::clamp(int(std::lround(small.h / std::max(1.0f, layout.h) * 100.0f)), 10, 60);
                s.pip_spot = (small.y < layout.h * 0.4f) ? "top-right" : "bottom-right";
            }
            const int step = (ev.wheel.y > 0.0f) ? 2 : -2;
            const int next_size = std::clamp(s.pip_size + step, 10, 60);
            if (next_size != s.pip_size) {
                s.pip_size = next_size;
                apply_layout();
                s.save();
            }
            return true;
        }
        default:
            return false;
        }
    };

    bool ach_ws_unlocked = achievements::manager().is_unlocked("widescreen_match");
    bool ach_banner_active = false;
    achievements::PopupEvent ach_banner{};
    uint64_t ach_banner_start_ms = 0;
    constexpr uint64_t kAchFadeMs = 350;
    constexpr uint64_t kAchHoldMs = 3500;
    constexpr uint64_t kAchTotalMs = kAchFadeMs * 2 + kAchHoldMs;

    ActiveScreenTracker active_screen_tracker;
    uint64_t last_focus_top_serial = 0, last_focus_bot_serial = 0;
    int top_frames_without_bot = 0, bot_frames_without_top = 0;

    // [perf]: frames that took longer than their time, reported each second (as on the DS)
    int perf_late = 0;
    double perf_worst_ms = 0.0;
    int perf_worst_frame = 0;
    uint64_t perf_last_serial = 0;
    auto perf_frame = [&](uint64_t work_ns, uint64_t present_elapsed_ns, uint64_t budget_ns) {
        const uint64_t took = std::max(work_ns, present_elapsed_ns);
        if (took <= budget_ns + budget_ns / 4) return;
        perf_late++;
        if (double(took) / 1e6 > perf_worst_ms) {
            perf_worst_ms = double(took) / 1e6;
            perf_worst_frame = game_frames.load(std::memory_order_relaxed);
        }
    };
    // What the port draws over the touch screen, in `at`. It takes a frame of the interface, which the menu needs for its
    // own clicks and keys: when the game stops, a picture of it is made, shown until it goes on.
    struct OverTouch {
        SDL_Texture *kept = nullptr;
        bool live = false;
    } dialogue_over, button_over;
    auto draw_over = [&](OverTouch &o, const SDL_FRect &at, bool live, auto &&shown, auto &&render) {
        const bool stopped = o.live && !live;
        o.live = live;
        if ((live || stopped) && o.kept) SDL_DestroyTexture(std::exchange(o.kept, nullptr));
        if ((live || stopped) && shown()) {
            SDL_FPoint a{}, b{};
            SDL_RenderCoordinatesToWindow(renderer, at.x, at.y, &a.x, &a.y);
            SDL_RenderCoordinatesToWindow(renderer, at.x + at.w, at.y + at.h, &b.x, &b.y);
            const float density = std::max(SDL_GetWindowPixelDensity(window), 1.0f);
            if (live) {
                SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
                render(SDL_FRect{a.x, a.y, b.x - a.x, b.y - a.y});
                SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
            } else if (b.x - a.x >= 1 && b.y - a.y >= 1) {
                o.kept = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                           int(std::ceil((b.x - a.x) * density)), int(std::ceil((b.y - a.y) * density)));
                if (o.kept) {
                    SDL_Texture *was = SDL_GetRenderTarget(renderer);
                    SDL_SetRenderTarget(renderer, o.kept);
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
                    SDL_RenderClear(renderer);
                    render(SDL_FRect{0, 0, b.x - a.x, b.y - a.y});
                    SDL_SetRenderTarget(renderer, was);
                    SDL_SetTextureBlendMode(o.kept, SDL_BLENDMODE_BLEND_PREMULTIPLIED); // blended over nothing
                }
            }
        }
        if (o.kept) SDL_RenderTexture(renderer, o.kept, nullptr, &at);
    };
    game::dialogue_view::View dialogue_shown;
    bool dialogue_touching = false; // the stylus is down, on the answer dialogue_pressed (-1: on none)
    int dialogue_pressed = -1;
    SDL_Point dialogue_press{};
    // The box in the look of the pages: not in a match, whose display is the game's, nor on a phone.
    auto themed_talk = [&] { return themed_menus() && !phone_mode && !s.second_window && !game::button_play::in_match(); };
    auto draw_dialogue = [&](const SDL_FRect &at, bool live) {
        draw_over(dialogue_over, at, live, [&] { return game::dialogue_view::shown(dialogue_shown); }, [&](const SDL_FRect &area) {
            std::vector<SDL_FRect> none;
            pause_menu::render_dialogue(window, renderer, dialogue_shown, area, live ? dialogue_answers : none, themed_talk());
        });
    };
    // In place of the field's bag (game/field_menu.h): a press on it is the game's X.
    SDL_FRect menu_button{}; // in the window
    bool menu_button_pressed = false, menu_page_pressed = false, menu_page_talks = false; // where the stylus was put down
    auto draw_menu_button = [&](const SDL_FRect &at, bool live) {
        float light = 0;
        draw_over(button_over, at, live, [&] { return (light = game::pages::menu_button()) > 0; }, [&](const SDL_FRect &area) {
            const SDL_FRect drawn = pause_menu::render_menu_button(renderer, area, light);
            if (live) menu_button = drawn;
        });
    };
    // What each touch button does on the screen shown now: a trial (NTR_TRIALS=1). The pad makes them room, then they are
    // drawn with the interface's letters, over it.
    const bool phone_words_on = phone_mode && trials_shown();
    bool phone_words_drawn = false; // on this picture: the window then needs no hints
    auto update_phone_words = [&](bool pad_shown, float alpha) {
        std::vector<pause_menu::TouchWord> out;
        if (pad_shown) {
            phone::WordScene scene;
            const auto talk = game::dialogue_view::talk();
            const auto place = game::field_menu::place();
            scene.talking = talk != game::dialogue_view::Talk::None, scene.choosing = talk == game::dialogue_view::Talk::Choosing;
            scene.menu = place == game::field_menu::Place::Lists, scene.field = place == game::field_menu::Place::Town;
            scene.b_walks = scene.field && game::game_settings::now().b_walks;
            phone::Words match{};
            for (const auto &h : button_view.hints)
                if (const auto c = phone::control_named(h.button); c != phone::Control::Count) match[size_t(c)] = h.text;
            phone_words.update(double(SDL_GetTicksNS()) / 1e9, phone::words_of(scene, match), phone_pad);
            for (const phone::Button &b : layout.phone_geometry.buttons) {
                const auto &word = phone_words[b.control];
                if (!word.text || word.alpha <= 0) continue;
                const bool round = b.shape == phone::Shape::Round, alone = b.control == phone::Control::Select;
                float x = 0, y = 0, edge_x = 0, edge_y = 0;
                SDL_RenderCoordinatesToWindow(renderer, b.x, b.y, &x, &y);
                SDL_RenderCoordinatesToWindow(renderer, b.x + b.rx, b.y + b.ry, &edge_x, &edge_y);
                const float rx = edge_x - x, ry = edge_y - y;
                // The round buttons are small: the word is on a plate over the foot of its own, wider than it, where nothing
                // else is. So is the one in the place of SELECT.
                out.push_back({word.text, round || alone ? x : x + rx * .2f, round ? y + ry * .66f : y,
                               rx * (round ? 2.8f : alone ? 2.4f : 1.3f), ry * (round ? .84f : 1.5f), word.alpha * alpha, s.high_contrast, round || alone,
                               alone ? 2 * rx : 0, alone ? 2 * ry : 0});
            }
        }
        phone_words_drawn = !out.empty();
        pause_menu::set_touch_words(std::move(out));
    };
    // A page of the port in the place of one of the game's screens (game/pages.h), over the whole window: it has the
    // mouse, and the keyboard while a name is typed in its search. A picture of it stands while the game is stopped, as
    // for the dialogue box.
    struct {
        bool shown = false, live = false;
        bool typing = false;
        bool keys_out = false; // the keys held when the search closed are not the game's until they are let go
        game::pages::View view;
        pause_menu::PageMouse mouse;
        SDL_Texture *kept = nullptr;
        int covered_until = 0; // in the game's frames: a page in the menus' themes stands over both screens, or did a moment ago
        uint64_t said_at = 0; // the last picture where the page was not alone behind something the game does
        phone::PageFinger finger;
    } page;
    auto letters_held = [&] { return page.typing || page.keys_out; }; // the keys held are what is typed in a page: no shortcut either
    auto lose_page_mouse = [&] { // let go where the window does not see it: a player held is not put down
        page.mouse.clicked = page.mouse.menu = page.mouse.held = false;
        page.mouse.lost = true;
    };
    auto cancel_phone_touch = [&] {
        const bool page_finger = phone_ui_pointer.mouse_down && !phone_ui_mouse_to_imgui;
        release_phone_ui();
        phone_pad.reset();
        if (page_finger) lose_page_mouse();
        page.finger = {};
        photo_st.turning = photo_st.panning = false;
    };
    auto page_event = [&](const SDL_Event &ev) { // true: the page's alone
        using namespace game;
        if (!page.shown || page.view.behind || paused) return false;
        switch (ev.type) {
        case SDL_EVENT_TEXT_INPUT: {
            const char *text = ev.text.text;
            while (const uint32_t letter = page.typing ? SDL_StepUTF8(&text, nullptr) : 0)
                if (letter <= 0xFFFF && letter != SDL_INVALID_UNICODE_CODEPOINT) pages::press(page.view, kTeamType + int(letter));
            return page.typing;
        }
        case SDL_EVENT_KEY_DOWN:
            if (!page.typing) {
                if (ev.key.key != SDLK_F || !(ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) return false;
                if (!ev.key.repeat) pages::press(page.view, kTeamSearch);
                return true;
            }
            if (page.view.kind == pages::Kind::Name) {
                const SDL_Keycode key = ev.key.key;
                if ((key >= SDLK_F1 && key <= SDLK_F12) || (key >= SDLK_F13 && key <= SDLK_F24)) return false; // they write nothing: the shortcuts stay
                if (key == SDLK_BACKSPACE) pages::press(page.view, kNameErase);
                else if (ev.key.repeat) return true;
                else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) pages::press(page.view, kNameOk);
                else if (key == SDLK_ESCAPE) pages::press(page.view, kNameBack);
                return true;
            }
            switch (ev.key.key) {
            case SDLK_BACKSPACE: pages::press(page.view, kTeamErase); break;
            case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_ESCAPE: case SDLK_DOWN: pages::press(page.view, kTeamSearchEnd); break;
            default: break;
            }
            return true;
        case SDL_EVENT_MOUSE_WHEEL:
            if (ev.wheel.windowID != main_win_id) return false;
            if (ev.wheel.y != 0) pages::press(page.view, ev.wheel.y > 0 ? kTeamPrevious : kTeamNext);
            return true;
        case SDL_EVENT_MOUSE_MOTION:
            if (ev.motion.windowID != main_win_id) return false;
            page.mouse.x = ev.motion.x, page.mouse.y = ev.motion.y, page.mouse.inside = true;
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (ev.button.windowID != main_win_id) return false;
            const bool down = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            page.mouse.x = ev.button.x, page.mouse.y = ev.button.y, page.mouse.inside = true;
            if (ev.button.button == SDL_BUTTON_LEFT) {
                page.mouse.held = down;
                page.mouse.clicked = page.mouse.clicked || down;
            } else if (ev.button.button == SDL_BUTTON_RIGHT && down) {
                page.mouse.menu = true;
            }
            if (!down) pip_dragging = false; // begun before the page
            return true;
        }
        default: return false;
        }
    };
    // A finger on a page: a tap is a click when it is lifted; one that moves takes the player under it, else the list goes with it.
    auto page_touch = [&](float x, float y, bool down, bool motion, bool cancelled) {
        using Does = phone::PageFinger::Does;
        pause_menu::PageMouse &mouse = page.mouse;
        phone::PageFinger &finger = page.finger;
        if (down) {
            finger.down(x, y);
            mouse.x = x, mouse.y = y, mouse.inside = true;
        } else if (motion) {
            const float unit = std::min(layout.phone_safe.w / 1280, layout.phone_safe.h / 720);
            const Does before = finger.does;
            const int lines = finger.move(x, y, std::max(8.0f, 16 * unit), 52 * unit);
            if (finger.does == Does::Ask && before == Does::Tap) {
                phone_ui_pointer.press();
                mouse.x = finger.start_x, mouse.y = finger.start_y, mouse.inside = mouse.held = mouse.grab = true;
                mouse.along = finger.along;
            } else if (finger.does == Does::Drag || finger.does == Does::Tap) {
                mouse.x = x, mouse.y = y;
            }
            for (int i = 0; i < std::abs(lines); i++) game::pages::press(page.view, lines > 0 ? game::kTeamPrevious : game::kTeamNext);
        } else {
            phone_ui_pointer.finish();
            if (finger.does == Does::Tap && !cancelled && (page.view.behind || page.view.talks())) phone_tap = {x, y}, phone_tap_until = SDL_GetTicks() + 120;
            else if (finger.does == Does::Tap && !cancelled) mouse.x = x, mouse.y = y, mouse.clicked = true;
            else if (finger.does == Does::Drag && !cancelled) mouse.x = x, mouse.y = y, mouse.held = false;
            else if (finger.does == Does::Drag || finger.does == Does::Ask) lose_page_mouse();
            finger.up();
        }
    };
    // Drawn over everything the game shows; the picture is taken as the game stops, before the menu needs the interface.
    auto draw_page = [&](bool live) {
        const bool stopped = page.live && !live;
        page.live = live;
        if (live) {
            const bool was = page.shown;
            page.shown = !photo_st.active && !goal_replay::active() && game::pages::shown(page.view);
            // What the game says over it is the port's dialogue box; what the page would hide is left to the game's screen.
            if (!page.shown || !page.view.behind || game::dialogue_view::shown(dialogue_shown)) page.said_at = SDL_GetTicks();
            if (page.shown && ((page.view.behind && !layout.shown[1]) || SDL_GetTicks() - page.said_at > 1500)) page.shown = false;
            if (!page.shown || page.view.behind) page.mouse = {}, page.finger = {};
            if (was && !page.shown) pause_menu::forget_page();
            if (!was && page.shown && phone_mode) phone_pad.reset(); // what the fingers held on the pad, which goes
        }
        // The entry of a name has its own keys: no keyboard of a phone over them.
        const bool own_keys = page.view.kind == game::pages::Kind::Name && pause_menu::touch_alone();
        const bool typing = live && page.shown && page.view.typing() && !own_keys;
        if (typing != page.typing) {
            if (typing) SDL_StartTextInput(window);
            else SDL_StopTextInput(window);
            page.keys_out = true;
        }
        page.typing = typing;
        if ((live || stopped) && page.kept) SDL_DestroyTexture(std::exchange(page.kept, nullptr));
        if (!page.shown || photo_st.active) return;
        int w = 0, h = 0;
        SDL_Texture *const small_screen = shown_gpu[1] ? shown_gpu[1] : textures[1];
        SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
        if (live) {
            const int area = pause_menu::render_page(window, renderer, page.view, page.mouse, small_screen);
            page.mouse.clicked = page.mouse.menu = page.mouse.lost = page.mouse.grab = false;
            if (phone_mode && page.finger.drawn(pause_menu::page_dragging())) page.mouse.inside = page.mouse.held = false; // nothing stays lit under a finger that left
            if (area >= 0) game::pages::press(page.view, area);
        } else if (stopped && SDL_GetCurrentRenderOutputSize(renderer, &w, &h) &&
                   (page.kept = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h))) {
            lose_page_mouse();
            SDL_Texture *was = SDL_GetRenderTarget(renderer);
            SDL_SetRenderTarget(renderer, page.kept);
            pause_menu::render_page(window, renderer, page.view, {}, small_screen);
            SDL_SetRenderTarget(renderer, was);
            SDL_SetTextureBlendMode(page.kept, SDL_BLENDMODE_NONE);
        }
        if (page.kept) SDL_RenderTexture(renderer, page.kept, nullptr, nullptr);
        SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
    };
    main_loop_active.store(true, std::memory_order_release);
    for (;;) {
        handle_pending_fatal();
        if (device && pica::gpu::lost()) start_again_without_loss();
        if (termination_requested) clean_shutdown(0, "terminated by signal");
        if (paused) session::idle(); // no frame is expected while the game is paused
        const uint64_t frame_start_ns = SDL_GetTicksNS();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            pause_menu::track_input_device(e);
            if (phone_mode && (e.type == SDL_EVENT_WINDOW_RESIZED || e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
                               e.type == SDL_EVENT_WINDOW_SAFE_AREA_CHANGED)) {
                if (e.window.windowID == main_win_id) {
                    cancel_phone_touch();
                    apply_layout();
                }
            }
            if (phone_mode && e.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
                // Release every held finger and suspend the game/audio before
                // Android sends the activity to the background.
                if (!phone_background) resume_phone_on_foreground = !paused;
                if (!phone_background) savestate::resume_keep(1500);
                phone_background = true;
                cancel_phone_touch();
                if (!paused) set_game_paused(true, false);
                continue;
            }
            if (phone_mode && e.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
                phone_background = false;
                if (audio_stream) SDL_ResumeAudioStreamDevice(audio_stream);
                savestate::resume_forget(); // what is kept is behind the game from now on
                if (resume_phone_on_foreground) set_game_paused(false);
                resume_phone_on_foreground = false;
                apply_layout();
                continue;
            }
            // The phone took the graphics context away while the app was behind: every picture of the window is gone and
            // the screen would stay black. The game is kept and the app closes; it opens again where it was.
            if (phone_mode && !device && e.type == SDL_EVENT_RENDER_DEVICE_RESET) {
                savestate::resume_keep(3000);
                clean_shutdown(0, "the graphics context was lost");
            }
            if (e.type == SDL_EVENT_LOW_MEMORY) { // for the rest of the session
                LOG("memory: the system is short of it; a shorter rewind");
                savestate::rewind_set_budget(size_t(32) << 20);
                continue;
            }
            if (phone_mode && e.type == SDL_EVENT_TERMINATING) clean_shutdown(0, "Android activity terminated");
            if (e.type == SDL_EVENT_QUIT) {
                if (hold_close()) continue;
                clean_shutdown(0, termination_requested ? "terminated by signal" : "closed the window");
            }
            if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (sub.window && e.window.windowID == sub.id) {
                    dismiss_second_window();
                    continue;
                }
                if (e.window.windowID == main_win_id) {
                    if (hold_close()) continue;
                    clean_shutdown(0, "closed the window");
                }
                continue;
            }
            // another display, or another refresh rate on this one
            if (e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || e.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED ||
                e.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED) {
                if (e.type != SDL_EVENT_WINDOW_DISPLAY_CHANGED || e.window.windowID == main_win_id) {
                    display_metrics(window, disp_aspect, disp_hz);
                    LOG("window: %g Hz display", double(disp_hz));
                    s.sync_effective_display(disp_aspect, disp_hz);
                    pica::set_widescreen_margin(s.widescreen_margin);
                    apply_vsync();
                    next_present_ns = 0;
                    last_present_ns = 0;
                    auto_prev_present_ns = 0;
                    restart_auto_res();
                    apply_layout();
                }
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
                if (std::none_of(pads.begin(), pads.end(),
                                 [&](SDL_Gamepad *g) { return SDL_GetGamepadID(g) == e.gdevice.which; }))
                    if (SDL_Gamepad *g = SDL_OpenGamepad(e.gdevice.which)) {
                        pad_opened(g);
                        pads.push_back(g);
                        LOG("gamepad: %s", SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?");
                        pause_menu::set_connected_gamepad_type(SDL_GetGamepadType(g));
                        follow_letters(g);
                    }
                if (phone_mode && phone_gamepad != !pads.empty()) { phone_gamepad = !pads.empty(); apply_layout(); }
                pause_menu::gamepads_changed();
                if (paused && !freeze_view) pause_menu::handle_event(e);
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                axis_shortcut_down.erase(e.gdevice.which);
                const bool played_with = pause_menu::gamepad_gone(e.gdevice.which);
                LOG("gamepad: unplugged%s", played_with ? ", the one in use" : "");
                std::erase_if(pads, [&](SDL_Gamepad *g) {
                    if (SDL_GetGamepadID(g) != e.gdevice.which) return false;
                    SDL_CloseGamepad(g);
                    return true;
                });
                if (!pads.empty()) pause_menu::set_connected_gamepad_type(SDL_GetGamepadType(pads.front()));
                if (phone_mode && phone_gamepad != !pads.empty()) { phone_gamepad = !pads.empty(); apply_layout(); }
                pause_menu::gamepads_changed();
                if (played_with && !paused && !bench.running()) open_menu(); // nobody holds the game any more
                if (paused && !freeze_view) pause_menu::handle_event(e);
                continue;
            }
            if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                if (sub.window && e.window.windowID == sub.id) focus.set_secondary(false);
                else if (e.window.windowID == main_win_id) focus.set_primary(false), lose_page_mouse();
                if (!focus.any()) {
                    pip_dragging = false;
                    touch_router.reset();
                    if (phone_mode) cancel_phone_touch();
                    auto_prev_present_ns = 0;
                    restart_auto_res();
                }
                update_audio_focus_gain();
                if (paused && !freeze_view && !is_second_window_event(e)) pause_menu::handle_event(e);
                continue;
            }
            if ((e.type == SDL_EVENT_AUDIO_DEVICE_ADDED || e.type == SDL_EVENT_AUDIO_DEVICE_REMOVED) && !e.adevice.recording) {
                audio_outputs_changed(audio_effective_gain(s, focus.any()));
                continue;
            }
            if (e.type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED && !e.adevice.recording) {
                std::lock_guard lk(audio_lock);
                if (audio_stream && e.adevice.which == SDL_GetAudioStreamDevice(audio_stream)) {
                    audio_device_events++;
                    fit_audio_device_locked();
                }
                continue;
            }
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                const bool was_focused = focus.any();
                if (sub.window && e.window.windowID == sub.id) focus.set_secondary(true);
                else if (e.window.windowID == main_win_id) focus.set_primary(true);
                if (!was_focused && focus.any()) {
                    auto_prev_present_ns = 0;
                    restart_auto_res();
                }
                update_audio_focus_gain();
                if (paused && !freeze_view && !is_second_window_event(e)) pause_menu::handle_event(e);
                continue;
            }

            // All lifecycle, hotplug and audio events were handled above.
            // A queued Back/key/gamepad shortcut in the background must not
            // unpause the kernel before Android returns to the foreground.
            if (phone_mode && phone_background) continue;
            if (phone_mode && (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION ||
                               e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED)) {
                // Android can deliver delayed fingers during transitions. A
                // fresh foreground/focused DOWN is needed to own a target.
                if (!focus.primary) continue;
                const auto finger = e.tfinger;
                if (finger.windowID && finger.windowID != main_win_id) continue;
                const phone::FingerId id{uint64_t(finger.touchID), uint64_t(finger.fingerID)};
                const bool down = e.type == SDL_EVENT_FINGER_DOWN;
                const bool motion = e.type == SDL_EVENT_FINGER_MOTION;
                const bool cancelled = e.type == SDL_EVENT_FINGER_CANCELED;
                int ww = 0, wh = 0;
                SDL_GetWindowSize(window, &ww, &wh);
                const float wx = finger.x * ww, wy = finger.y * wh;
                const bool over_game = !(paused || photo_st.active || goal_replay::active() || (page.shown && !page.view.behind));
                if (!down && !motion) { // lifted where it is not any more: a button that opened a page, a page that closed under it
                    if (!over_game) phone_pad.up(id, cancelled);
                    else if (phone_ui_pointer.owner == id) release_phone_ui();
                }
                if (down && !paused && !photo_st.active && !goal_replay::active() &&
                    SDL_GetTicks() < replay_offer_until && pause_menu::replay_notice_hit(wx,wy)) {
                    // A touch on the visible goal card is the replay shortcut.
                    // It must not also be passed to the game's touch screen.
                    phone_pad.reset();
                    start_replay();
                    continue;
                }
                if (goal_replay::active() && !photo_st.active) {
                    if (down) {
                        float x = 0, y = 0;
                        SDL_RenderCoordinatesFromWindow(renderer, wx, wy, &x, &y);
                        for (const auto &b : phone::replay_buttons(layout.phone_geometry)) {
                            if (!b.button.hit(x, y)) continue;
                            if (b.action == phone::ReplayAction::Exit) goal_replay::stop();
                            else if (b.action == phone::ReplayAction::Pause) replay_paused = !replay_paused;
                            else if (b.action == phone::ReplayAction::Slower) replay_speed = replay_speed == 100 ? 50 : 25;
                            else if (b.action == phone::ReplayAction::Faster) replay_speed = replay_speed == 25 ? 50 : 100;
                            break;
                        }
                    }
                    continue;
                }
                if (!over_game) {
                    // The native pause menu and native game pages still receive
                    // normal pointer events. Only one finger owns their pointer.
                    if (!phone_ui_pointer.accept(id, down)) continue;
                    if (paused && !freeze_view && !photo_st.active && !goal_replay::active()) {
                        auto pointer = [&](float x, float y) {
                            SDL_Event ev{};
                            ev.type = SDL_EVENT_MOUSE_MOTION;
                            ev.motion.windowID = main_win_id;
                            ev.motion.which = SDL_TOUCH_MOUSEID;
                            ev.motion.x = x; ev.motion.y = y;
                            pause_menu::handle_event(ev);
                        };
                        auto click = [&](bool press, float x, float y) {
                            pointer(x, y);
                            SDL_Event ev{};
                            ev.type = press ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                            ev.button.windowID = main_win_id;
                            ev.button.which = SDL_TOUCH_MOUSEID;
                            ev.button.button = SDL_BUTTON_LEFT;
                            ev.button.down = press;
                            ev.button.clicks = 1;
                            ev.button.x = x; ev.button.y = y;
                            pause_menu::handle_event(ev);
                        };
                        if (down) {
                            phone_menu_gesture.begin(wx, wy);
                            pointer(wx, wy);
                        } else if (motion) {
                            const auto previous = phone_menu_gesture.kind;
                            const float short_side = float(std::min(ww, wh));
                            const auto kind = phone_menu_gesture.move(wx, wy, std::max(7.0f, short_side * .017f));
                            if (kind == phone::Gesture::Horizontal) {
                                if (previous == phone::Gesture::Tap) {
                                    click(true, phone_menu_gesture.start_x, phone_menu_gesture.start_y);
                                    phone_ui_pointer.press();
                                    phone_ui_mouse_to_imgui = true;
                                }
                                pointer(wx, wy);
                            } else if (kind == phone::Gesture::Vertical) {
                                pointer(wx, wy);
                                SDL_Event wheel{};
                                wheel.type = SDL_EVENT_MOUSE_WHEEL;
                                wheel.wheel.windowID = main_win_id;
                                wheel.wheel.which = SDL_TOUCH_MOUSEID;
                                wheel.wheel.y = phone_menu_gesture.scroll(wy, short_side * .09f);
                                wheel.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
                                wheel.wheel.mouse_x = wx; wheel.wheel.mouse_y = wy;
                                pause_menu::handle_event(wheel);
                            }
                        } else {
                            const bool release = phone_ui_pointer.finish();
                            if (!cancelled && phone_menu_gesture.kind == phone::Gesture::Tap) {
                                click(true, wx, wy); click(false, wx, wy);
                            } else if (release) {
                                // Release a horizontal slider even on cancel, but outside a
                                // clickable item so cancellation cannot activate it.
                                click(false, cancelled ? -1000.0f : wx, cancelled ? -1000.0f : wy);
                            }
                            phone_ui_mouse_to_imgui = false;
                        }
                        continue;
                    }
                    if (!paused && !photo_st.active) {
                        page_touch(wx, wy, down, motion, cancelled);
                        continue;
                    }
                    if (cancelled) {
                        // A cancelled drag does not put down a held player or
                        // click a photo action at the last known coordinates.
                        cancel_phone_touch();
                        continue;
                    }
                    SDL_Event move{};
                    move.type = SDL_EVENT_MOUSE_MOTION;
                    move.motion.windowID = main_win_id;
                    move.motion.which = SDL_TOUCH_MOUSEID;
                    move.motion.x = wx; move.motion.y = wy;
                    move.motion.xrel = finger.dx * ww; move.motion.yrel = finger.dy * wh;
                    move.motion.state = (motion || down) ? SDL_BUTTON_LMASK : 0;
                    if (motion) e = move;
                    else {
                        if (down) {
                            phone_ui_pointer.press();
                            phone_ui_mouse_to_imgui = photo_st.active || (paused && !freeze_view);
                            // ImGui uses the most recent motion for a click.
                            if (paused && !freeze_view) pause_menu::handle_event(move);
                            else if (photo_st.active) pause_menu::handle_photo_event(move);
                        }
                        e = {};
                        e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                        e.button.windowID = main_win_id;
                        e.button.which = SDL_TOUCH_MOUSEID;
                        e.button.button = SDL_BUTTON_LEFT;
                        e.button.down = down;
                        e.button.clicks = 1;
                        e.button.x = wx; e.button.y = wy;
                        if (!down) {
                            phone_ui_pointer.finish();
                            phone_ui_mouse_to_imgui = false;
                        }
                    }
                } else {
                    float x = 0, y = 0;
                    SDL_RenderCoordinatesFromWindow(renderer, wx, wy, &x, &y);
                    if (down) {
                        const bool faded = phone_fade() <= 0.05f;
                        phone_last_touch = SDL_GetTicks();
                        // A hidden overlay's first non-stylus touch only wakes it.
                        const auto &r = layout.phone_geometry.screens.rect[1];
                        const bool on_screen = x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
                        if ((!faded || on_screen) && phone_pad.down(layout.phone_geometry, id, x, y))
                            android_haptic::press(s.touch_haptic && trials_shown(), SDL_GetTicks());
                    }
                    else if (motion) phone_pad.move(id, x, y);
                    else phone_pad.up(id, cancelled);
                    if (motion || !down) phone_last_touch = SDL_GetTicks();
                    if (auto action = phone_pad.action()) {
                        if (*action != phone::Control::FastForward && *action != phone::Control::Turbo) phone_pad.reset();
                        if (*action == phone::Control::Menu) open_menu();
                        else if (*action == phone::Control::Layout) {
                            s.phone_screens = layout.phone_geometry.stacked ? "side-by-side" : "stacked";
                            relayout();
                        } else if (*action == phone::Control::FastForward) {
                            ff_state.toggle();
                        } else if (*action == phone::Control::Turbo) {
                            turbo_latched = !turbo_latched;
                        } else if (*action == phone::Control::Hide) {
                            phone_manual_hidden = !phone_manual_hidden;
                            apply_layout();
                        }
                    }
                    continue;
                }
            }

            if (page_event(e)) continue;
            // photo mode: its panel and keys take every input
            if (photo_st.active) {
                if (e.type == SDL_EVENT_MOUSE_BUTTON_UP) photo_st.turning = photo_st.panning = false;
                if (!is_second_window_event(e) && !pause_menu::handle_photo_event(e)) photo_event(e);
                continue;
            }
            // a goal replay: its own keys; the game gets the input of then
            if (goal_replay::active() && !paused) {
                const bool input = e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP ||
                                   e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                                   e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                                   e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL;
                if (input) {
                    replay_event(e);
                    continue;
                }
            }

            // Rising-edge detection for analog triggers and sticks bound to shortcuts
            int axis_shortcut = PAD_NONE;
            if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) axis_shortcut = poll_axis_shortcut(e.gaxis);

            if (!pause_menu::is_capturing_binding()) {
                auto trigger_menu = [&] {
                    if (paused && pause_menu::is_modal_open()) {
                        pause_menu::dismiss_modal();
                    } else if (freeze_view) { // the menu over the pause shortcut's pause
                        release_phone_ui();
                        freeze_view = false, back_to_freeze = true;
                        pause_menu::set_open(true);
                    } else if (paused && back_to_freeze) {
                        return_to_freeze();
                    } else if (paused) {
                        set_game_paused(false);
                    } else if (!photo_st.asked) { // else photo mode opens on the next frame
                        open_menu();
                    }
                };
                if (!paused || freeze_view) {
                    bool pause_pressed = false;
                    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && !(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)))
                        pause_pressed = matches_shortcut_key(s, SC_PAUSE, int(e.key.scancode));
                    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
                        pause_pressed = matches_shortcut_pad(s, SC_PAUSE, int(e.gbutton.button));
                    if (axis_shortcut != PAD_NONE) pause_pressed = matches_shortcut_pad(s, SC_PAUSE, axis_shortcut);
                    if (pause_pressed) {
                        on_pause_shortcut();
                        continue;
                    }
                }
                if (phone_mode && e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_AC_BACK &&
                    !paused && !photo_st.active && page.shown && !page.view.behind) {
                    phone_back_until = SDL_GetTicks() + 120; // one step back in the page; the menu from the field
                    continue;
                }
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
                    (matches_shortcut_key(s, SC_MENU, int(e.key.scancode)) || (phone_mode && e.key.scancode == SDL_SCANCODE_AC_BACK))) {
                    trigger_menu();
                    continue;
                }
                if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                    matches_shortcut_pad(s, SC_MENU, int(e.gbutton.button))) {
                    trigger_menu();
                    continue;
                }
                if (axis_shortcut != PAD_NONE && matches_shortcut_pad(s, SC_MENU, axis_shortcut)) {
                    trigger_menu();
                    continue;
                }
            }

            if (paused) {
                if (!freeze_view && !is_second_window_event(e)) pause_menu::handle_event(e);
                continue;
            }

            if (handle_pip_mouse(e)) continue;

            switch (e.type) {
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (matches_shortcut_key(s, SC_FULLSCREEN, int(e.key.scancode))) {
                    s.fullscreen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
                    SDL_SetWindowFullscreen(window, native_phone || (!phone_mode && s.fullscreen));
                    s.save();
                }
                if (!(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
                    matches_shortcut_key(s, SC_FAST_FORWARD_TOGGLE, int(e.key.scancode)))
                    ff_state.toggle();
                if (!(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
                    matches_shortcut_key(s, SC_TURBO_TOGGLE, int(e.key.scancode)))
                    turbo_latched = !turbo_latched;
                if (s.hold_toggles && !(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI))) { // [accessibility]
                    if (matches_shortcut_key(s, SC_FAST_FORWARD, int(e.key.scancode))) ff_state.toggle();
                    if (matches_shortcut_key(s, SC_TURBO, int(e.key.scancode))) turbo_latched = !turbo_latched;
                }
                if (matches_shortcut_key(s, SC_SWAP_SCREENS, int(e.key.scancode)) ||
                    (clockwork_debug_keys && e.key.scancode == SDL_SCANCODE_TAB))
                    s.swap_screens = !s.swap_screens, relayout();
                if (!(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI))) {
                    if (matches_shortcut_key(s, SC_SAVE_STATE, int(e.key.scancode))) savestate::request_save(state_slot);
                    if (matches_shortcut_key(s, SC_LOAD_STATE, int(e.key.scancode))) savestate::request_load(state_slot);
                    if (matches_shortcut_key(s, SC_STATE_SLOT_PREV, int(e.key.scancode))) step_state_slot(-1);
                    if (matches_shortcut_key(s, SC_STATE_SLOT_NEXT, int(e.key.scancode))) step_state_slot(1);
                }
                if (!(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
                    matches_shortcut_key(s, SC_DEBUG_DUMP, int(e.key.scancode)))
                    report_problem();
                if (!clockwork_debug_keys && !(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI))) {
                    if (matches_shortcut_key(s, SC_PHOTO_MODE, int(e.key.scancode))) open_photo();
                    if (e.key.scancode == SDL_SCANCODE_F10 && !goal_replay::switched_on()) console_look_asked.store(true, std::memory_order_relaxed);
                    // the goal replay's shortcut, while the notice offers it (or the menu's Photo page)
                    if (matches_shortcut_key(s, SC_GOAL_REPLAY, int(e.key.scancode)) && SDL_GetTicks() < replay_offer_until)
                        start_replay();
                }
                if (matches_shortcut_key(s, SC_SCREENSHOT, int(e.key.scancode))) {
                    if (clockwork_debug_keys && (e.key.mod & SDL_KMOD_SHIFT)) { // a burst: animations
                        burst_dir = platform::data_dir() / "captures" / ("burst" + std::to_string(SDL_GetTicks()));
                        std::error_code ec;
                        std::filesystem::create_directories(burst_dir, ec);
                        burst_left = 90;
                        pica::request_draw_burst(burst_dir.string(), 60);
                    } else {
                        capture_requested = true;
                    }
                }
                if (clockwork_debug_keys && !matches_shortcut_key(s, SC_SAVE_STATE, int(e.key.scancode)) &&
                    !matches_shortcut_key(s, SC_LOAD_STATE, int(e.key.scancode)) &&
                    !matches_shortcut_key(s, SC_STATE_SLOT_PREV, int(e.key.scancode)) &&
                    !matches_shortcut_key(s, SC_STATE_SLOT_NEXT, int(e.key.scancode))) {
                    if (e.key.scancode == SDL_SCANCODE_F9) s.single_screen = !s.single_screen, relayout();
                    if (e.key.scancode == SDL_SCANCODE_F10)
                        show_message(pica::toggle_texture_dump() ? "Saving textures to dump/textures (F10 to stop)"
                                                                 : "Stopped saving textures");
                    if (e.key.scancode == SDL_SCANCODE_F8) s.picture_in_picture = !s.picture_in_picture, relayout();
                    if (e.key.scancode == SDL_SCANCODE_F6) s.smart_layout = !s.smart_layout, relayout();
                    if (e.key.scancode == SDL_SCANCODE_F5) { // the next layout for this kind of scene, in this game
                        if (!s.single_screen || !s.smart_layout || s.swap_screens) {
                            show_message("F5 changes adaptive one-screen layouts (F9 one screen, F6 adaptive)");
                        } else {
                            Context c = layout.context;
                            int next = (layout_for(game_id, c) + 1) % LAYOUT_COUNT;
                            s.layouts[game_id + "." + CONTEXT_NAMES[c]] = LAYOUT_IDS[next];
                            relayout();
                            show_message(std::string(CONTEXT_LABELS[c]) + ": " + LAYOUT_LABELS[next]);
                        }
                    }
                    if (e.key.scancode == SDL_SCANCODE_F7) {
                        s.widescreen = !s.widescreen;
                        s.widescreen_mode = s.widescreen ? "16:9" : "off";
                        s.widescreen_shape = s.widescreen_mode;
                        s.widescreen_margin = s.widescreen ? 54 : 0;
                        pica::set_widescreen_margin(s.widescreen_margin);
                        s.save();
                    }
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK || e.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
                    pad_shortcut_waits = int(e.gbutton.button);
                    pad_shortcut_at = SDL_GetTicks() + PadHolds::kWaitMs;
                } else {
                    handle_unpaused_pad_shortcut(int(e.gbutton.button));
                }
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (axis_shortcut != PAD_NONE) handle_unpaused_pad_shortcut(axis_shortcut);
                break;
            default: break;
            }
        }

        if (paused || preview_st.asked) pad_shortcut_waits = PAD_NONE; // View + Menu: the pause menu opens
        if (pad_shortcut_waits != PAD_NONE && SDL_GetTicks() >= pad_shortcut_at) handle_unpaused_pad_shortcut(std::exchange(pad_shortcut_waits, int(PAD_NONE)));

        if (phone_background) {
            if (audio_stream) SDL_PauseAudioStreamDevice(audio_stream); // not even silence: the battery
            SDL_Delay(50);
            continue;
        }
        // Keep Discord Rich Presence aligned with the real loaded IE3 CRO modules (ina_menu / ina_main*).
        sync_discord_place(false);

        keep_sound_levels();
        // The speedrun timer (Solo: IE3 has no online play) and the match statistics, as on DS. Rewind and
        // fast forward make the run assisted; a goal replay's time is not counted.
        if (!paused) {
            if (rewind_held()) speedrun::assist("rewind");
            if (ff_active) speedrun::assist("fast_forward");
        }
        speedrun::frame(s.speedrun_timer && pause_menu::ie3_rows(), s.match_stats && pause_menu::ie3_rows(), last_ie3_mem, ie3_mem_reads != ie3_mem_reads_seen,
                        paused ? 0u : input().buttons, paused, goal_replay::active());
        ie3_mem_reads_seen = ie3_mem_reads;
        rumble_frame();

        // Photo mode and goal replays: the test hooks, the replay's pace, pause and notice
        {
            const int gf = goal_replay::frame_now();
            if (goal_scored_at && savestate::loads() != goal_loads) goal_scored_at = 0;
            if (goal_scored_at) {
                const uint64_t now = SDL_GetTicks();
                if (paused) goal_scored_at += now - goal_looked_at;
                goal_looked_at = now;
            }
            if (goal_scored_at && !paused) {
                const uint64_t waited = SDL_GetTicks() - goal_scored_at;
                const bool announced = game::button_play::goal_announced.load(std::memory_order_relaxed);
                if (announced) goal_replay::mark_goal(); // the replay then has the ball going in
                const bool held = game::button_play::goal_held.load(std::memory_order_relaxed);
                if (announced || (waited > (game::button_play::score_told.load(std::memory_order_relaxed) ? 500 : 4000) && !held)) { // a goal with no film: a few seconds later (goal_hold.h)
                    goal_scored_at = 0;
                    replay_offer_until = SDL_GetTicks() + 5000;
                }
            }
            if (test_goal_at >= 0 && !test_goal_done && gf >= test_goal_at) {
                test_goal_done = true;
                goal_replay::mark_goal();
                if (s.replay_offer && s.rewind) replay_offer_until = SDL_GetTicks() + 5000;
            }
            if (test_replay_at >= 0 && !test_replay_done && gf >= test_replay_at && !goal_replay::active()) {
                test_replay_done = true;
                start_replay();
            }
            if (control && !photo_st.active && screen_has_frame[0]) {
                std::lock_guard lk(control.lock);
                if (!control.photo_file.empty()) {
                    test_photo_out = std::exchange(control.photo_file, {});
                    test_photo_done = true, test_photo_asked = test_photo_closing = false;
                    open_photo();
                }
            }
            if (test_photo_at >= 0 && !test_photo_done && gf >= test_photo_at && !test_photo_out.empty() && screen_has_frame[0]) {
                test_photo_done = true;
                open_photo();
            }
            if (test_photo_done && !test_photo_closing && !test_photo_asked && photo_st.active) {
                test_photo_asked = true;
                {
                    if (const char *look = std::getenv("NTR_PHOTO_LOOK")) {
                        int bottom = 0;
                        std::sscanf(look, "%d,%d,%d,%d,%d,%d", &photo_st.panel.contrast, &photo_st.panel.saturation,
                                    &photo_st.panel.brightness, &photo_st.panel.vignette, &photo_st.panel.tone, &bottom);
                        photo_st.panel.show_bottom = bottom != 0;
                    }
                    if (const char *size = std::getenv("NTR_PHOTO_SIZE")) photo_st.panel.size = std::clamp(std::atoi(size), 1, 4);
                    if (const char *view = std::getenv("NTR_PHOTO_VIEW")) // yaw, pitch, forward, zoom
                        std::sscanf(view, "%f,%f,%f,%f", &photo_st.view.yaw, &photo_st.view.pitch, &photo_st.view.dolly,
                                    &photo_st.view.zoom);
                    photo_st.view_dirty = photo_st.panel.camera;
                    photo_refresh();
                    photo_save_request(test_photo_out);
                    test_photo_closing = !std::getenv("NTR_PHOTO_STAY");
                }
            }
            // NTR_REPLAY_AFTER_GOAL=<frames> (tests): the replay starts that many game frames after a goal;
            // NTR_QUIT_AFTER_REPLAY=<frames>: quits that many game frames after a replay is over
            static const int replay_after_goal =
                std::getenv("NTR_REPLAY_AFTER_GOAL") ? std::atoi(std::getenv("NTR_REPLAY_AFTER_GOAL")) : -1;
            static const int quit_after_replay =
                std::getenv("NTR_QUIT_AFTER_REPLAY") ? std::atoi(std::getenv("NTR_QUIT_AFTER_REPLAY")) : -1;
            static int replayed_goal = -1, replay_over_at = -1;
            if (replay_after_goal >= 0 && goal_replay::goal_frame() >= 0 && goal_replay::goal_frame() != replayed_goal &&
                !goal_replay::active() && gf >= goal_replay::goal_frame() + replay_after_goal) {
                replayed_goal = goal_replay::goal_frame();
                start_replay();
            }
            if (quit_after_replay >= 0 && replayed_goal >= 0 && !goal_replay::active()) {
                if (replay_over_at < 0 && gf > replayed_goal) replay_over_at = gf;
                if (replay_over_at >= 0 && gf >= replay_over_at + quit_after_replay) clean_shutdown(0, "test frame reached");
            }
            // NTR_QUIT_AT=<game frame> (tests): quits there (the replayed frames not counted)
            static const int quit_at = std::getenv("NTR_QUIT_AT") ? std::atoi(std::getenv("NTR_QUIT_AT")) : -1;
            if (quit_at >= 0 && gf >= quit_at && !goal_replay::active() && !photo_st.active)
                clean_shutdown(0, "test frame reached");
            if (test_photo_closing && photo_st.active && !photo_st.saving) { // once the photo is written
                test_photo_closing = false;
                close_photo();
            }
            const goal_replay::Phase ph = goal_replay::phase();
            const bool on = ph != goal_replay::Phase::Off;
            kernel::set_slow(on && replay_speed < 100 ? (replay_speed >= 50 ? 2 : 4) : 1);
            if (!paused) kernel::set_paused(on && replay_paused && ph == goal_replay::Phase::Running);
            if (preview_st.asked) {
                pica::gx_capture::Tape tape;
                const uint64_t waited = SDL_GetTicks() - preview_st.asked;
                // a slow PC takes its time over a frame; a game that shows none is not waited for
                if (pica::gx_capture::take(tape) || preview_st.hurry ||
                    waited > (pica::gx_capture::coming() ? 1000 : 250)) {
                    LOG("[menu] waited %d ms for a frame%s", int(waited), tape.commands.empty() ? ": none came" : "");
                    if (!tape.commands.empty()) preview_st.scene.hold(); // no thread in the middle of a command
                    set_game_paused(true);
                    preview_st.tape = std::move(tape);
                }
            }
            if (photo_st.asked) { // the frame is there, or the game shows none: the picture as it is
                pica::gx_capture::Tape tape;
                if (pica::gx_capture::take(tape) || SDL_GetTicks() - photo_st.asked > 3000) {
                    pica::gx_capture::cancel();
                    open_photo_now(std::move(tape));
                }
            }
            bool failed = false;
            if (goal_replay::take_finished(failed)) {
                replay_paused = false;
                kernel::set_slow(1);
                if (!paused) kernel::set_paused(false);
                if (failed) show_message(ui::L("The replay cannot start now"));
                session::event("goal replay over");
                std::lock_guard lk(audio_lock);
                restart_audio_locked();
            }
            if (on) {
                pause_menu::set_replay_notice(ui::L("REPLAY"), replay_notice_text(), 1.0f);
            } else if (SDL_GetTicks() < replay_offer_until) {
                const double left = double(replay_offer_until - SDL_GetTicks()) / 1000.0;
                const float shown = float(std::clamp(std::min(5.0 - left, left) / 0.35, 0.0, 1.0));
                char text[200];
                if (phone_mode) std::snprintf(text, sizeof text, "%s", ui::L("Tap to watch it again"));
                else std::snprintf(text, sizeof text, ui::L("Press %s to watch it again"),
                                   shortcut_name(SC_GOAL_REPLAY, "G", SDL_GAMEPAD_BUTTON_BACK).c_str());
                pause_menu::set_replay_notice(ui::L("GOAL!"), text, 1.0f - (1.0f - shown) * (1.0f - shown));
            } else {
                pause_menu::set_replay_notice("", "", 0.0f);
            }
            if (paused && pause_menu::is_open()) {
                const char *why = goal_replay::unavailable(s.rewind);
                pause_menu::set_replay_unavailable(why && *why ? ui::L(why) : "");
            }
        }
        achievements::manager().tick_rl_session();
        if (!paused && !ach_ws_unlocked && s.widescreen && s.widescreen_margin > 0) {
            const pica::SceneInfo si = pica::scene_info();
            if (si.top_3d_draws > 0 || si.bottom_3d_draws > 0) {
                achievements::manager().unlock("widescreen_match");
                ach_ws_unlocked = true;
            }
        }

        if (std::string completed_toast; screenshot_writer.take_toast(completed_toast)) {
            show_message(std::move(completed_toast));
        }
        refused_save_tick(paused);
        if (!paused) {
            if (const auto found = std::exchange(s.ie_ini_state, safe_file::State::Good); found == safe_file::State::Repaired)
                start_messages.emplace_back(ui::L("Your settings file was damaged: the last good copy was taken back."), 8000);
            else if (found == safe_file::State::Lost)
                start_messages.emplace_back(ui::L("Your settings file was damaged: the default settings are back."), 8000);
            if (static bool looked = false; !std::exchange(looked, true) && !safe_file::room_in(platform::state_dir())) {
                LOG("[save] nothing can be written in the game's folder");
                start_messages.emplace_back(ui::L("The game cannot save: its folder is read-only, or the disk is full."), 12000);
            }
            if (const game::SaveNews news = game::take_save_news(); news == game::SaveNews::Repaired)
                start_messages.emplace_back(ui::L("Your save was damaged: the last good copy was taken back."), 10000);
            else if (news == game::SaveNews::Lost)
                start_messages.emplace_back(ui::L("Your save is damaged and there is no good copy of it. The file was put aside in the save's history folder."), 15000);
            if (!start_messages.empty() && SDL_GetTicks() >= message_until) {
                show_message(std::move(start_messages.front().first), start_messages.front().second);
                start_messages.pop_front();
            }
        }

        // smart layout: follow what the game shows, once it has shown it for a few frames (standalone Clockwork only)
        if (!paused && !s.ie_ini_active && !s.second_window && s.single_screen && s.smart_layout) {
            pica::SceneInfo scene = pica::scene_info();
            if (scene.serial != last_scene) {
                last_scene = scene.serial;
                Context c = classify(scene);
                candidate_frames = c == candidate ? candidate_frames + 1 : 0;
                candidate = c;
                // a battle's bottom screen sometimes looks like something else for a moment: leaving
                // one takes longer (about 1.5 s; two scenes a frame, top and bottom)
                int needed = layout.context == CTX_BATTLE ? 90 : 8;
                if (candidate_frames >= needed && c != layout.context) {
                    layout.context = c;
                    LOG("layout: %s scene, %s", CONTEXT_NAMES[c], LAYOUT_IDS[layout_for(game_id, c)]);
                    apply_layout();
                }
            }
        }

        if (!paused) {
            Input in;
            in.buttons = keyboard_buttons(SDL_GetKeyboardState(nullptr), in.circle_x, in.circle_y);
            if (letters_held()) { // what is typed in a page is not for the game
                int count = 0;
                const bool *keys = SDL_GetKeyboardState(&count);
                page.keys_out = page.typing || std::find(keys, keys + count, true) != keys + count;
                in = {};
            }
            {
                const auto &menu = s.shortcut_pad[SC_MENU];
                const bool alone = std::any_of(menu.begin(), menu.end(), [](int b) { return b == SDL_GAMEPAD_BUTTON_BACK || b == SDL_GAMEPAD_BUTTON_START; });
                const std::lock_guard lock(g_pad_holds_lock);
                g_pad_holds.together = !alone;
            }
            for (SDL_Gamepad *g : pads) in.buttons |= gamepad_buttons(g, in.circle_x, in.circle_y);
            // Auto-A (as on DS): A down for 3 of the game's frames, up for 3, while the shortcut is
            // held or switched on
            {
                bool turbo_held = false;
                if (focus.any() && !s.hold_toggles) {
                    const bool *ks = SDL_GetKeyboardState(nullptr);
                    if (!letters_held() && !(SDL_GetModState() & (SDL_KMOD_ALT | SDL_KMOD_GUI)))
                        for (int sc : s.shortcut_keys[SC_TURBO])
                            turbo_held = turbo_held || (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT && ks[sc]);
                    for (SDL_Gamepad *g : pads)
                        for (int code : s.shortcut_pad[SC_TURBO]) turbo_held = turbo_held || pad_pressed(g, code);
                }
                if ((turbo_held || turbo_latched) && (game_frames.load(std::memory_order_relaxed) / 3) % 2 == 0)
                    in.buttons |= BTN_A;
            }
            float mx = 0.0f, my = 0.0f;
            const uint32_t mouse_buttons = SDL_GetMouseState(&mx, &my);
            const bool ldown = !pip_dragging && ((mouse_buttons & SDL_BUTTON_LMASK) != 0);
            SDL_Window *mf = SDL_GetMouseFocus();
            SDL_WindowID ptr_wid = 0;
            float px = mx, py = my;
            if (ldown && touch_router.dragging()) {
                ptr_wid = touch_router.drag_window_id;
                if (!mf || SDL_GetWindowID(mf) != ptr_wid) {
                    SDL_Window *target_win = (sub.window && ptr_wid == sub.id) ? sub.window : window;
                    float gx = 0.0f, gy = 0.0f;
                    int wx0 = 0, wy0 = 0;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    if (target_win && SDL_GetWindowPosition(target_win, &wx0, &wy0)) {
                        px = gx - float(wx0);
                        py = gy - float(wy0);
                    }
                }
            } else if (mf) {
                ptr_wid = SDL_GetWindowID(mf);
            }
            int mw = 0, mh = 0, sw = 0, sh = 0;
            SDL_GetWindowSize(window, &mw, &mh);
            if (sub.window) SDL_GetWindowSize(sub.window, &sw, &sh);
            float fmw = float(mw), fmh = float(mh), fsw = float(sw), fsh = float(sh);
            // Integer scaling leaves wider bands than the letterboxing the touch mapping assumes:
            // map the point inside the picture's own rectangle instead.
            auto integer_frame = [&](SDL_Window *w, SDL_Renderer *r, float &ww, float &wh) {
                SDL_FRect pr{};
                int ow = 0, oh = 0, iw = 0, ih = 0;
                SDL_GetWindowSize(w, &iw, &ih);
                if (!SDL_GetRenderLogicalPresentationRect(r, &pr) || !(pr.w > 0.0f) || !(pr.h > 0.0f) ||
                    !SDL_GetCurrentRenderOutputSize(r, &ow, &oh) || iw <= 0 || ow <= 0)
                    return;
                const float d = float(ow) / float(iw); // output pixels per window point
                if (SDL_GetWindowID(w) == ptr_wid) px -= pr.x / d, py -= pr.y / d;
                ww = pr.w / d, wh = pr.h / d;
            };
            if (main_presentation() == SDL_LOGICAL_PRESENTATION_INTEGER_SCALE) integer_frame(window, renderer, fmw, fmh);
            if (sub.window && sub.renderer && sub_presentation() == SDL_LOGICAL_PRESENTATION_INTEGER_SCALE)
                integer_frame(sub.window, sub.renderer, fsw, fsh);
            float tx = 0.0f, ty = 0.0f;
            int16_t beside = 0;
            if (touch_router.map_window_point(ptr_wid, main_win_id, sub.id, layout.as_result(), fmw, fmh, fsw, fsh, px,
                                              py, layout.swapped(), ldown, tx, ty, &beside)) {
                in.touching = true;
                in.touch_x = uint16_t(tx);
                in.touch_y = uint16_t(ty);
                in.touch_beside = beside;
            }
            // The commands of a match are ours: a click takes one. The game's buttons are not drawn, so no stylus reaches
            // them until it is up again (below, the pad's too).
            const bool our_commands = match_scene.shown() && !match_scene.match.choice.commands.empty();
            if (our_commands && ldown && !hud_pressed) {
                hud_pressed = true;
                if (!mouse_touching && mf == window) {
                    const match_hud::Plan plan =
                        match_hud::plan(float(mw), float(mh), pause_menu::interface_scale(), match_scene.match.choice.commands.size());
                    hud_command = match_hud::command_at(plan, mx, my) + 1;
                    hud_command_until = SDL_GetTicks() + 100;
                }
            }
            if (!ldown) hud_pressed = false;
            if (!ldown && SDL_GetTicks() >= hud_command_until) hud_command = 0; // a tap may be shorter than a frame of the game
            in.command = uint8_t(hud_command);
            if (hud_pressed) in.touching = false;
            mouse_touching = in.touching;
            {
                // the controller's stylus: the chosen stick of the pad pushed the furthest
                configure_stylus();
                float ax = 0.0f, ay = 0.0f;
                bool touch_held = false, tap_held = false;
                if (focus.any()) {
                    const SDL_GamepadAxis gx = stylus.stick == 2 ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX;
                    const SDL_GamepadAxis gy = stylus.stick == 2 ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY;
                    for (SDL_Gamepad *g : pads) {
                        const float pxa = std::clamp(SDL_GetGamepadAxis(g, gx) / 32767.0f, -1.0f, 1.0f);
                        const float pya = std::clamp(SDL_GetGamepadAxis(g, gy) / 32767.0f, -1.0f, 1.0f);
                        if (pxa * pxa + pya * pya > ax * ax + ay * ay) ax = pxa, ay = pya;
                        for (int code : s.shortcut_pad[SC_TOUCH]) touch_held = touch_held || pad_pressed(g, code);
                        for (int code : s.shortcut_pad[SC_TOUCH_TAP]) tap_held = tap_held || pad_pressed(g, code);
                    }
                    if (!letters_held() && !(SDL_GetModState() & (SDL_KMOD_ALT | SDL_KMOD_GUI))) {
                        const bool *ks = SDL_GetKeyboardState(nullptr);
                        auto key_held = [&](int sc) { return sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT && ks[sc]; };
                        for (int sc : s.shortcut_keys[SC_TOUCH]) touch_held = touch_held || key_held(sc);
                        for (int sc : s.shortcut_keys[SC_TOUCH_TAP]) tap_held = tap_held || key_held(sc);
                    }
                }
                const bool was_down = stylus.pen;
                stylus.reach = std::max(0.0f, (layout.src[1].w - float(BOTTOM_WIDTH)) / 2);
                if (stylus.tick(ax, ay, touch_held, tap_held, SDL_GetTicksNS()) && !in.touching) {
                    in.touching = true;
                    in.touch_x = stylus.touch_x();
                    in.touch_y = stylus.touch_y();
                    in.touch_beside = stylus.touch_beside();
                    if (!was_down && log_cfg::diagnostic)
                        LOG("input: controller touch at %d,%d", int(in.touch_x), int(in.touch_y));
                }
                pen_blocked = stylus.pen && (our_commands || pen_blocked);
                if (our_commands || pen_blocked) in.touching = false;
            }
            if (phone_mode && focus.any()) {
                const Input touch = phone_pad.sample(layout.phone_geometry);
                if (!native_phone && std::getenv("NTR_PHONE_TRACE")) {
                    static Input previous{};
                    if (touch.buttons!=previous.buttons || touch.circle_x!=previous.circle_x || touch.circle_y!=previous.circle_y ||
                        touch.touching!=previous.touching || (touch.touching && (touch.touch_x!=previous.touch_x || touch.touch_y!=previous.touch_y))) {
                        LOG("phone input: buttons %04x circle %d,%d stylus %d at %d,%d",
                            unsigned(touch.buttons), int(touch.circle_x), int(touch.circle_y), int(touch.touching), int(touch.touch_x), int(touch.touch_y));
                        previous=touch;
                    }
                }
                in.buttons |= touch.buttons;
                if (SDL_GetTicks() < phone_back_until) in.buttons |= BTN_B;
                if (touch.circle_x || touch.circle_y) in.circle_x = touch.circle_x, in.circle_y = touch.circle_y;
                if (touch.touching && !our_commands) {
                    in.touching = true; in.touch_x = touch.touch_x; in.touch_y = touch.touch_y; in.touch_beside = touch.touch_beside;
                    mouse_touching = true;
                }
            }
            // The answers of a dialogue are ours to click: the game gets the stylus on its own place for the one under it,
            // nothing elsewhere, as its places are not seen. A stylus down since before the answers picks none. The mouse
            // may be beside the touch screen: in widescreen the plates go further.
            const bool tapped = phone_mode && SDL_GetTicks() < phone_tap_until;
            const bool mouse_down = (ldown && ptr_wid == main_win_id) || tapped;
            const bool pen_down = mouse_down || in.touching;
            if (pen_down && !dialogue_touching) {
                SDL_FPoint at = tapped ? phone_tap : SDL_FPoint{mx, my};
                if (!mouse_down) {
                    const SDL_FRect &to = layout.rect[1];
                    stylus_draw_point(float(in.touch_x + in.touch_beside), float(in.touch_y), to.x, to.y, to.w, to.h, layout.src[1].x, layout.src[1].w, at.x, at.y);
                    SDL_RenderCoordinatesToWindow(renderer, at.x, at.y, &at.x, &at.y);
                }
                menu_button_pressed = menu_button.w > 0 && SDL_PointInRectFloat(&at, &menu_button);
                menu_page_pressed = page.shown && page.view.over_a_menu();
                menu_page_talks = page.shown && page.view.talks();
                dialogue_pressed = -1;
                for (size_t i = 0; i < dialogue_answers.size() && i < dialogue_shown.answers.size(); i++) {
                    if (!SDL_PointInRectFloat(&at, &dialogue_answers[i])) continue;
                    dialogue_pressed = int(i);
                    dialogue_press = {dialogue_shown.answers[i].touch_x, dialogue_shown.answers[i].touch_y};
                }
            }
            dialogue_touching = pen_down;
            if (!pen_down) menu_button_pressed = menu_page_pressed = menu_page_talks = false;
            if (menu_button_pressed) {
                in.touching = false;
                in.buttons |= BTN_X;
            }
            // The game's own menu runs behind the port's, whose lines are elsewhere; and the click that closes it is not
            // one on the field.
            if (menu_page_pressed || (page.shown && page.view.over_a_menu())) in.touching = false;
            // Over a page the box is in its middle, and the page hides the touch screen: a click anywhere goes on.
            if (page.shown && dialogue_answers.empty() && ((page.view.behind && mouse_down) || (page.view.talks() && menu_page_talks && pen_down))) {
                in.touching = true;
                in.touch_x = 160, in.touch_y = 200, in.touch_beside = 0;
            }
            if (pen_down && dialogue_pressed >= 0) {
                in.touching = true;
                in.touch_x = uint16_t(dialogue_press.x), in.touch_y = uint16_t(dialogue_press.y), in.touch_beside = 0;
            } else if (!dialogue_answers.empty()) {
                in.touching = false;
            }
            // GO: before a match, pages that only the stylus leaves. A does it as well, and a click anywhere. Each page
            // wants its own press, not one that goes on from the page before or from a dialogue.
            if (layout.go) {
                const int seen = go_bottom.load(std::memory_order_relaxed);
                const int to_touch = top_frames_without_bot >= 3 ? 0 : seen & 16 ? 1 : layout.one_picture && (seen & 64) ? 2 : 0;
                const bool down = (in.buttons & BTN_A) || (to_touch == 1 && mouse_down);
                if (to_touch != go_to_touch) go_to_touch = to_touch, go_touch_from = 0;
                if (!down) go_touch_from = 1; // up, on this page: the next press counts
                else if (to_touch && go_touch_from == 1) go_touch_from = SDL_GetTicks() + 1;
                if (down && go_touch_from > 1 && SDL_GetTicks() + 1 - go_touch_from < 150 && !in.touching) {
                    in.touching = true, in.touch_beside = 0;
                    in.touch_x = to_touch == 1 ? 160 : go_screens::kNextX, in.touch_y = to_touch == 1 ? 120 : go_screens::kNextY;
                }
            }
            {
                std::lock_guard lk(input_lock);
                current_input = in;
            }
        }

        // Fast-forward (hold R2 / Tab or toggle F2): smoothly accelerate presentation pacing
        // while skipping intermediate presents and cleanly fading/muting audio via AudioPacer.
        game::text_speed::set(s.text_speed);
        set_match_difficulty(s.match_difficulty);
        game::ground::on.store(s.ground_marks && !pica::console_look(), std::memory_order_relaxed);
        pica::soft_shadows::on.store(s.soft_shadows && !pica::console_look(), std::memory_order_relaxed);
        pica::soft_shadows::sunny.store(s.sunlight && !pica::console_look(), std::memory_order_relaxed);
        game::button_play::wanted.store(s.button_play, std::memory_order_relaxed);
        game::button_play::second_way.store(s.button_style != "first", std::memory_order_relaxed);
        set_screens(s.screens);
        set_pictures(s);
        const int control_ff = control.fast_forward.load(); // "ff" from YW2_CONTROL (scripts, tests)
        const int ff_speed = control_ff ? control_ff : s.fast_forward_in_use();
        auto is_ff_held = [&]() -> bool {
            if (control_ff) return true;
            if (!focus.any() || s.hold_toggles) return false; // [accessibility] hold_toggles: presses switch it
            const SDL_Keymod mods = SDL_GetModState();
            if (!letters_held() && !(mods & (SDL_KMOD_ALT | SDL_KMOD_GUI))) {
                const bool *ks = SDL_GetKeyboardState(nullptr);
                for (int sc : s.shortcut_keys[SC_FAST_FORWARD]) {
                    if (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT && ks[sc]) return true;
                }
            }
            for (SDL_Gamepad *g : pads) {
                for (int code : s.shortcut_pad[SC_FAST_FORWARD]) {
                    if (pad_pressed(g, code)) return true;
                }
            }
            return false;
        };
        ff_state.set_speed(ff_speed);
        ff_state.set_focused(focus.any() || control_ff);
        ff_state.set_paused(paused || preview_st.asked || goal_replay::active()); // the menu asked for: at once
        ff_state.set_benchmark_running(bench.running());
        ff_state.set_held(is_ff_held());
        // Rewind (hold R / L2): the game's VBlank steps back while it is held (savestate.cpp)
        {
            bool held = false;
            if (s.rewind && !paused && focus.any()) {
                held = phone_mode && phone_pad.pressed(phone::Control::Rewind);
                const bool *ks = SDL_GetKeyboardState(nullptr);
                if (!letters_held() && !(SDL_GetModState() & (SDL_KMOD_ALT | SDL_KMOD_GUI)))
                    for (int sc : s.shortcut_keys[SC_REWIND])
                        held = held || (sc > SDL_SCANCODE_UNKNOWN && sc < SDL_SCANCODE_COUNT && ks[sc]);
                for (SDL_Gamepad *g : pads)
                    for (int code : s.shortcut_pad[SC_REWIND]) held = held || pad_pressed(g, code);
            }
            rewind_key_held.store(held, std::memory_order_release);
        }
        if (std::string m = savestate::take_message(); !m.empty()) show_message(std::move(m));
        if (!card_loss_told && (savestate::loads() || game_frame_count() > 60)) {
            card_loss_told = true;
            const bool goes_on = savestate::loads() != 0;
            show_message(ui::L(!goes_on ? "The graphics card stopped answering: the game had to start again."
                               : card_loss.empty ? "The graphics card showed no picture. The game is now drawn without it, more slowly."
                               : no_card ? "The graphics card stopped answering. The game is now drawn without it, more slowly."
                                         : "The graphics card stopped answering. The game goes on."), 6000);
            if (card_loss.menu && goes_on) set_game_paused(true);
        }
        if (savestate::take_loaded()) {
            game::pages::state_loaded();
            game::dialogue_view::state_loaded();
            std::lock_guard lk(audio_lock);
            restart_audio_locked(); // what was queued belongs to the game before the load
        }
        // Rewind: silent while held, as in the DS games (each step back would replay a scrap of old
        // sound); the sound starts again from the game's next frames once it is let go.
        // a goal replay is silent too (its states come back every 4 frames, each one a cut)
        if (const bool rw = rewind_held() || goal_replay::active(); rw != rewind_muted) {
            rewind_muted = rw;
            std::lock_guard lk(audio_lock);
            audio_rewinding = rw;
            if (rw) {
                fade_out_audio_locked();
            } else if (!audio_paused && !audio_fast_forward) {
                restart_audio_locked();
            }
        }
        const bool want_ff = ff_state.active();
        if (want_ff != ff_active) {
            ff_active = want_ff;
            if (ff_active) achievements::manager().unlock("speed_runner");
            ff_present_counter = 0;
            ff_last_present_ns = frame_start_ns;
            next_present_ns = 0;
            last_present_ns = 0;
            auto_prev_present_ns = 0;
            restart_auto_res();
            kernel::set_speed(ff_state.effective_kernel_speed());
            // the in-between frames of "3D at 60 fps" draw the scene a second time, for pictures that
            // fast forward does not show
            pica::set_frame_interpolation(!ff_active && s.frame_interpolation && s.fps_cap != 30);
            update_window_titles();
            {
                std::lock_guard lk(audio_lock);
                // as on DS: heard at its speed, by the frames that find room (AudioPacer), which also takes
                // it back to normal: what waits then is at most what waits at any other time
                audio_fast_forward = ff_active;
            }
        } else if (ff_active && kernel::speed() != ff_state.effective_kernel_speed()) {
            kernel::set_speed(ff_state.effective_kernel_speed());
        }

        // Presentation cap ([video] fps_cap = 30): present at steady 30 FPS while guest timing,
        // audio and input polling continue at full 60 Hz+. Pause menu stays at 60 FPS;
        // fast-forward skips intermediate presents at ff_speed without stalling on VSync.
        constexpr uint64_t kCap60Ns = 16'666'667ull;
        constexpr uint64_t kCap30Ns = 33'333'333ull;
        if (ff_active) {
            const uint64_t now_ns = SDL_GetTicksNS();
            if (ff_state.should_skip_present(ff_present_counter, now_ns - ff_last_present_ns,
                                             capture_requested || burst_left > 0)) {
                const uint64_t slice_ns = hw_vsync ? 1'000'000ull : (kCap60Ns / uint64_t(ff_speed));
                const uint64_t elapsed_ns = now_ns - frame_start_ns;
                if (elapsed_ns < slice_ns) SDL_DelayNS(slice_ns - elapsed_ns);
                continue;
            }
        }
        // A phone's screen of 120 pictures a second or more: one in two (one in four at 240), as the game has nothing new
        // for the others and each costs battery (but with more in-between pictures than 60 a second).
        const bool half_rate = phone_mode && hw_vsync && disp_hz > 117.0f && !(pica::pictures_move() && pica::picture_rate() > 60.5);
        const bool cap_30 = !paused && s.fps_cap == 30;
        if (!ff_active && !bench.running() && (cap_30 || half_rate) && !capture_requested && burst_left == 0) {
            const uint64_t cap_ns = cap_30 ? kCap30Ns : kCap60Ns;
            const uint64_t now_ns = SDL_GetTicksNS();
            bool present_due = true;
            uint64_t rem_ns = 0;
            if (hw_vsync) {
                const uint64_t vblank_ns = 1'000'000'000ull / uint64_t(std::clamp(disp_hz, 30.0f, 240.0f));
                // At 144 a second, 16.7 ms is over two refreshes: waiting for it would show one in three, 48 a second.
                const uint64_t refreshes = uint64_t(disp_hz / 60.0f + 0.05f);
                const uint64_t wait_ns = !cap_30                  ? (refreshes - 1) * vblank_ns + vblank_ns / 4
                                         : cap_ns > vblank_ns / 2 ? cap_ns - vblank_ns / 2
                                                                  : cap_ns / 2;
                if (last_present_ns != 0 && now_ns - last_present_ns < wait_ns) {
                    present_due = false;
                    rem_ns = wait_ns - (now_ns - last_present_ns);
                }
            } else {
                if (next_present_ns == 0) next_present_ns = now_ns;
                if (now_ns < next_present_ns) {
                    present_due = false;
                    rem_ns = next_present_ns - now_ns;
                }
            }
            if (!present_due) {
                SDL_DelayNS(std::min<uint64_t>(rem_ns, 8'000'000));
                continue;
            }
        }

        sync_picture_rate();
        const uint64_t render_start_ns = SDL_GetTicksNS();
        sync_accessibility(); // the pause menu's Accessibility page may have changed it
        bool need_layout = false;
        {
            // more than 60 pictures a second: the ones for this moment, whatever the last VBlank gave
            SDL_GPUTexture *now[2] = {};
            int nw[2] = {}, nh[2] = {};
            bool black[2] = {};
            for (int i = 0; i < 2; i++) now[i] = pica::gpu::screen_frame_now(i, &nw[i], &nh[i], &black[i]);
            std::lock_guard lk(frame_lock);
            for (int i = 0; i < 2; i++) {
                if (!now[i] || !gpu_frame[i] || gpu_frame[i] == now[i]) continue;
                gpu_frame[i] = now[i];
                frame_width[i] = nw[i], frame_height[i] = nh[i];
                frame_solid_black[i] = black[i];
                frame_dirty[i] = true;
            }
            for (int i = 0; i < 2; i++) {
                if (!frame_dirty[i]) continue;
                screen_serial[i]++;
                screen_has_frame[i] = true;
                screen_solid_black[i] = frame_solid_black[i];
                const int fw = frame_width[i], fh = frame_height[i];
                if (gpu_frame[i]) { // shown directly; just track its size for the layout
                    if (second_win::valid_frame_dims(fw, fh)) {
                        float logical = float(fw) * SCREEN_HEIGHT / float(fh);
                        take_width(i, logical, need_layout);
                        shown_gpu_raw[i] = gpu_frame[i];
                        shown_gpu_w[i] = fw;
                        shown_gpu_h[i] = fh;
                        shown_gpu[i] = gpu_texture(gpu_frame[i], fw, fh);
                        if (!shown_gpu[i]) {
                            shown_gpu_raw[i] = nullptr;
                            shown_gpu_w[i] = shown_gpu_h[i] = 0;
                        }
                    }
                    frame_dirty[i] = false;
                    continue;
                }
                shown_gpu_raw[i] = nullptr;
                shown_gpu_w[i] = shown_gpu_h[i] = 0;
                shown_gpu[i] = nullptr;
                if (!second_win::valid_frame_dims(fw, fh) || frames[i].size() < size_t(fw) * size_t(fh) * 4) {
                    frame_dirty[i] = false;
                    continue;
                }
                if (textures[i]->w != fw || textures[i]->h != fh) { // new size
                    SDL_DestroyTexture(textures[i]);
                    textures[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                                    fw, fh);
                    if (!textures[i]) fatal("cannot recreate screen texture: %s", SDL_GetError());
                    SDL_SetTextureScaleMode(textures[i], scale_mode());
                }
                // the layout is in native-resolution units. Checked on every frame: a GPU frame of
                // another width may have changed it since this texture was made, and the picture
                // would then be drawn stretched over that width
                float logical = float(fw) * SCREEN_HEIGHT / float(fh);
                take_width(i, logical, need_layout);
                const void *px = frames[i].data();
                if (post_passes.accessibility_active() && !post_passes.gpu_ready())
                    px = cpu_a11y.process(i, reinterpret_cast<const uint32_t *>(frames[i].data()), fw, fh);
                SDL_UpdateTexture(textures[i], nullptr, px, fw * 4);
                frame_dirty[i] = false;
            }
        }
        bool top_adv = false, bot_adv = false;
        if (!paused) {
            const pica::SceneInfo si = pica::scene_info();
            top_adv = si.top_serial != last_focus_top_serial;
            bot_adv = si.bottom_serial != last_focus_bot_serial;
            if (top_adv || bot_adv) {
                if (top_adv && !bot_adv) ++top_frames_without_bot, bot_frames_without_top = 0;
                else if (bot_adv && !top_adv) ++bot_frames_without_top, top_frames_without_bot = 0;
                else top_frames_without_bot = bot_frames_without_top = 0;
                last_focus_top_serial = si.top_serial;
                last_focus_bot_serial = si.bottom_serial;
                if (layout.help_card != si.bottom_card) layout.help_card = si.bottom_card, need_layout = true;
                // Guard against a frozen/black screen retaining stale 3D counts if it stops transferring.
                constexpr int kStaleScreenFrames = 3;
                const bool go_page = layout.action_first && go_screens::page(si.top_3d_draws, si.bottom_3d_draws,
                                                                                   (go_bottom.load(std::memory_order_relaxed) & 1) && !screen_solid_black[1]); // a page that fades is still one
                const bool top_3d = si.top_3d_draws > 0 && !go_page && bot_frames_without_top < kStaleScreenFrames;
                // GO: a match being prepared behind its lessons draws its pitch under the background
                // (for a moment already: a match that fades to black stays where it is)
                constexpr int kBehindFrames = 10;
                if (!layout.action_first || !(go_bottom.load(std::memory_order_relaxed) & 1)) go_behind_frames = 0;
                else if (go_behind_frames < kBehindFrames) ++go_behind_frames;
                const bool go_behind = go_behind_frames >= kBehindFrames;
                const bool bot_3d = si.bottom_3d_draws > 0 && top_frames_without_bot < kStaleScreenFrames && !go_behind;
                // Avoid double-counting a single game frame when top and bottom transfers land on
                // separate 60 Hz ticks: advance on top updates, or on bottom updates when top has no 3D.
                if (top_adv || !top_3d) {
                    const bool top_black = !screen_has_frame[0] || screen_solid_black[0];
                    const bool bot_black = !screen_has_frame[1] || screen_solid_black[1] || go_behind;
                    // GO: a match fades to black as it starts, under a score that stays
                    // (a film or a logo comes after a black picture there, and goes big at once)
                    if (bot_3d) go_score_stays = true;
                    else if (top_black) go_score_stays = false;
                    active_screen_tracker.picture_frames = layout.action_first && go_score_stays ? 20 : 2;
                    if (active_screen_tracker.update(top_3d, bot_3d, top_black, bot_black)) {
                        layout.top_3d_focus = active_screen_tracker.top_3d_focus;
                        need_layout = true;
                        LOG("layout: active 3D focus -> %s screen", layout.top_3d_focus ? "top" : "bottom");
                    }
                    if (const bool words = layout.action_first && layout.top_3d_focus && !top_3d &&
                                           (go_bottom.load(std::memory_order_relaxed) & 4);
                        words != layout.film_words) {
                        layout.film_words = words;
                        need_layout = true;
                    }
                }
            }
        }
        if (layout.go) {
            const pica::SceneInfo si = pica::scene_info();
            const bool page = go_screens::page(si.top_3d_draws, si.bottom_3d_draws, false);
            if (const bool one = si.top_3d_draws == 0 && si.bottom_3d_draws == 0 && top_frames_without_bot < 3 && (go_bottom.load(std::memory_order_relaxed) & 32); one == layout.one_picture) {
                go_one_picture_since = 0;
            } else if (!go_one_picture_since) {
                go_one_picture_since = SDL_GetTicks();
            } else if (SDL_GetTicks() - go_one_picture_since >= 50) { // (the two screens' pictures may be a frame apart)
                layout.one_picture = one, go_one_picture_since = 0, need_layout = true;
            }
            for (int i = 0; i < 2; i++) {
                const bool narrow = (i == layout.first || !layout.action_first) && shape_width(s.widescreen_shape) > float(WIDTHS[i]) + 1 &&
                                    (i ? si.bottom_3d_draws > 0 : si.top_3d_draws > 0 && !page) && go_width[i] > 0 && go_width[i] < float(WIDTHS[i]) + 1;
                if (!narrow) go_narrow_since[i] = 0;
                else if (!go_narrow_since[i]) go_narrow_since[i] = SDL_GetTicks();
                go_waits_wide[i] = go_narrow_since[i] && SDL_GetTicks() - go_narrow_since[i] < 120;
                float &width = i ? layout.bottom_width : layout.top_width;
                if (go_width[i] > 0 && go_width[i] < width && !go_waits_wide[i]) width = go_width[i], need_layout = true;
            }
        }
        if (need_layout) apply_layout();
        if (!paused) {
            const bool single_pip_eligible = !s.second_window && layout.framed && s.picture_in_picture;
            const int small_idx = layout.pip_screen();
            bool pip_hovered = false;
            if (single_pip_eligible && !blank_pip_tracker.hidden && layout.has_pip() && focus.primary &&
                SDL_GetMouseFocus() == window) {
                float mx = 0.0f, my = 0.0f, lx = 0.0f, ly = 0.0f;
                SDL_GetMouseState(&mx, &my);
                SDL_RenderCoordinatesFromWindow(renderer, mx, my, &lx, &ly);
                pip_hovered = point_in_sdl_rect(layout.rect[small_idx], lx, ly);
            }
            const bool pip_interacting = pip_dragging || pip_hovered || (SDL_GetTicks() < pip_edit_hold_until);
            // (GO's first film plays before its bottom screen has had any picture)
            const bool secondary_black =
                screen_has_frame[small_idx]
                    ? screen_solid_black[small_idx] ||
                          (small_idx == 1 && layout.action_first && (go_bottom.load(std::memory_order_relaxed) & (layout.film_words && s.pip_spot == "bottom-right" ? 2 | 8 : 2)))
                    : layout.action_first;
            const bool primary_adv = (layout.first == 0) ? top_adv : bot_adv;
            const bool secondary_adv = (small_idx == 0) ? top_adv : bot_adv;
            const int cur_gf = game_frames.load(std::memory_order_relaxed);
            const bool gf_adv = (cur_gf != last_blank_game_frames);
            if (primary_adv) {
                primary_idle_frames = 0;
                last_blank_game_frames = cur_gf;
            } else if (gf_adv || secondary_adv) {
                if (primary_idle_frames < 4) ++primary_idle_frames;
                last_blank_game_frames = cur_gf;
            }
            // both black: between two scenes, which says nothing of the small screen: it stays as it is
            const bool between_scenes = !screen_has_frame[layout.first] || screen_solid_black[layout.first];
            const bool frame_tick =
                !between_scenes && (primary_adv || (primary_idle_frames >= 2 && (secondary_adv || gf_adv)));
            if (!single_pip_eligible || pip_interacting || !secondary_black ||
                small_idx != blank_pip_tracker.tracked_screen || frame_tick || layout.film_words) {
                // a film without words: their black strip goes at once, it is over the picture
                blank_pip_tracker.hide_frames = layout.film_words ? 1 : 2;
                if (blank_pip_tracker.update(secondary_black, single_pip_eligible, pip_interacting, small_idx) ||
                    layout.hide_blank_pip != blank_pip_tracker.hidden) {
                    layout.hide_blank_pip = blank_pip_tracker.hidden;
                    layout.update();
                    if (log_cfg::diagnostic)
                        LOG("layout: secondary pip %s", layout.hide_blank_pip ? "auto-hidden (blank)" : "shown");
                }
            }
        }
        if (!paused) {
            const uint64_t now = SDL_GetTicksNS();
            const float dt = small_lift_at ? float(double(now - small_lift_at) / 1e9) : 0.0f;
            small_lift_at = now;
            // not under the mouse that holds it, and no touch that changes place while the stylus is down
            // Under a page of the menus' themes there is nothing to read, nor just after it, while the game's screens change.
            if (page.shown && !page.view.behind && pause_menu::theme_look()) page.covered_until = game_frames.load(std::memory_order_relaxed) + 16;
            if (!pip_dragging && !mouse_touching && small_lift.update(dt, game_frames.load(std::memory_order_relaxed) >= page.covered_until && game::button_play::reading())) {
                layout.pip_up = small_lift.up();
                layout.update();
            }
        }
        match_scene = {};
        if (game::button_play::native_match.load(std::memory_order_relaxed) && !photo_st.active && !goal_replay::active()) {
            match_scene.match = game::button_play::match_shown(match_scene.line);
            if (!paused && match_scene.match.scene) field_alone_until = SDL_GetTicks() + 1000;
        }
        if (const bool alone = game::button_play::native_match.load(std::memory_order_relaxed) &&
                               (paused ? layout.field_alone : SDL_GetTicks() < field_alone_until);
            alone != layout.field_alone) {
            layout.field_alone = alone;
            apply_layout();
        }
        if (const uint32_t n = pica::movie_pictures.load(std::memory_order_relaxed); n != movie_pictures) {
            movie_pictures = n;
            movie_until = SDL_GetTicks() + 300;
        }
        if (!paused) movie_shown = SDL_GetTicks() < movie_until;
        keep_presentation(renderer, main_presentation());
        const float px_per_unit = output_pixels_per_unit(renderer);
        // Only the space behind the two unchanged game screens; no image filter.
        if (phone_mode && layout.phone_visible && !paused && !photo_st.active) SDL_SetRenderDrawColor(renderer, 5, 12, 27, 255);
        else SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        {
            const float a0 = layout.shown[0] ? layout.rect[0].w * layout.rect[0].h : 0.0f;
            const float a1 = layout.shown[1] ? layout.rect[1].w * layout.rect[1].h : 0.0f;
            big_screen.store(a1 > a0 ? 1 : 0, std::memory_order_release);
        }
        if (photo_st.active) photo_tick(), photo_refresh();
        if (photo_st.active && photo_st.dirty) { // the look on copies of the frozen screens
            photo_st.dirty = false;
            const photo::Look look = photo_look();
            for (int i = 0; i < 2; i++) {
                photo::Picture pic = photo_st.base[i];
                if (pic.empty()) continue;
                photo::apply_look(pic.rgba.data(), pic.w, pic.h, look);
                if (!photo_st.tex[i] || photo_st.tex[i]->w != pic.w || photo_st.tex[i]->h != pic.h) {
                    if (photo_st.tex[i]) SDL_DestroyTexture(photo_st.tex[i]);
                    photo_st.tex[i] =
                        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, pic.w, pic.h);
                    if (photo_st.tex[i]) SDL_SetTextureScaleMode(photo_st.tex[i], SDL_SCALEMODE_LINEAR);
                }
                if (photo_st.tex[i]) SDL_UpdateTexture(photo_st.tex[i], nullptr, pic.rgba.data(), pic.w * 4);
            }
        }
        button_view = photo_st.active || goal_replay::active() ? game::button_play::View{} : game::button_play::shown();
        if (photo_st.active) { // the photo over the whole window (as on DS), the touch screen under it when asked
            SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            int ow = 0, oh = 0;
            SDL_GetRenderOutputSize(renderer, &ow, &oh);
            const bool both = photo_st.panel.show_bottom && photo_st.tex[1];
            SDL_Texture *t = photo_st.tex[both ? 0 : photo_main()];
            if (t && ow > 0 && oh > 0) {
                const float w = float(t->w) / float(t->h), h = both ? 2.0f : 1.0f; // in heights of a screen
                const float k = std::min(float(ow) / w, float(oh) / h);
                const SDL_FRect at = {(float(ow) - w * k) / 2, (float(oh) - h * k) / 2, w * k, k};
                SDL_RenderTexture(renderer, t, nullptr, &at);
                const float bw = w * float(BOTTOM_WIDTH) / float(TOP_WIDTH); // as in the file (photo::compose)
                const SDL_FRect under = {(float(ow) - bw * k) / 2, at.y + k, bw * k, k};
                if (both) SDL_RenderTexture(renderer, photo_st.tex[1], nullptr, &under);
            }
            SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
        }
        // the port's dialogue box, of its own interface or in a theme; a photo and a replay have the game's picture alone
        const bool live = !paused && !pause_menu::is_open();
        if (live) game::dialogue_view::set_on((game::button_play::native_match.load(std::memory_order_relaxed) || themed_talk()) && layout.shown[1] && !photo_st.active && !goal_replay::active());
        dialogue_answers.clear();
        menu_button = {};
        for (int i : {layout.first, 1 - layout.first}) {
            if (!layout.shown[i] || photo_st.active) continue;
            // (the small screen stays where it is, if the layout is wide already: a score over a pitch that fades in would blink)
            if (go_waits_wide[i] || (layout.action_first && go_waits_wide[layout.first] && (!layout.framed || (layout.first ? layout.bottom_width : layout.top_width) < float(WIDTHS[layout.first]) + 1))) continue;
            // GO: between two scenes, no frame around nothing
            if (layout.action_first && layout.framed && i != layout.first && screen_solid_black[0] && screen_solid_black[1]) continue;
            if (page.shown && page.view.kind == game::pages::Kind::Menu && layout.framed && i != layout.first) continue; // the inset would show through its veil
            if (pause_menu::is_open() && layout.framed && i != layout.first) continue; // it would stick out behind the pause menu
            SDL_Texture *t = shown_gpu[i] ? shown_gpu[i] : textures[i];
            if (!t) continue;
            if (layout.framed && i != layout.first && layout.src[i].h > 0) {
                const float whole = float(SCREEN_HEIGHT) / layout.src[i].h * layout.rect[i].h * px_per_unit; // all of its rows
                t = halved(renderer, t, whole * float(t->w) / float(t->h), whole);
            }
            // the source rect is in native pixels; frames may be rendered larger
            float k = float(t->h) / SCREEN_HEIGHT;
            SDL_FRect src = {layout.src[i].x * k, layout.src[i].y * k, layout.src[i].w * k, layout.src[i].h * k};
            const SDL_ScaleMode mode = present_scale_mode(layout.src[i].w, layout.src[i].h, src.h, layout.rect[i], px_per_unit);
            if (!post_passes.draw(t, src, layout.rect[i], px_per_unit, mode, layout.alpha[i], i, screen_serial[i])) {
                SDL_SetTextureAlphaModFloat(t, layout.alpha[i]);
                SDL_SetTextureScaleMode(t, mode);
                SDL_RenderTexture(renderer, t, &src, &layout.rect[i]);
            }
            // a 4:3 page in a wide window, or a pitch that ends before its edge; not with the colours for colour-blind
            // players, which only the picture gets
            if (i == 1 && layout.framed && i == layout.first && s.widescreen_margin > 0 && !movie_shown && !page.shown && !goal_replay::active() && !post_passes.accessibility_active()) {
                const pica::SceneInfo scene = pica::scene_info();
                const float margin = (layout.src[1].w - float(BOTTOM_WIDTH)) / 2, unit = layout.rect[1].w / layout.src[1].w;
                const float left = std::max(0.0f, scene.bottom_left + margin), right = std::min(layout.src[1].w, scene.bottom_right + margin);
                // a widened town has no edge: only a page (no margin) and a pitch have
                const float whole = float(BOTTOM_WIDTH);
                const SDL_FRect map_at = {layout.rect[1].x + margin * unit, layout.rect[1].y, whole * unit, layout.rect[1].h};
                const bool map = layout.src[1].h >= SCREEN_HEIGHT && map_beside.draw(renderer, t, screen_serial[1], map_at, layout.w, layout.h);
                if (!map && right > left && (margin <= 0.0f || scene.bottom_pitch))
                    draw_page_surround(renderer, t, {src.x + left * k, src.y, (right - left) * k, src.h},
                                       {layout.rect[1].x + left * unit, layout.rect[1].y, (right - left) * unit, layout.rect[1].h}, layout.w, layout.h);
            }
            if (shown_filter(s) == FILTER_LCD && !post_passes.fsr()) overlay_lcd_mask(renderer, lcd_mask, layout.rect[i]);
            if (i == 1 && !page.shown) draw_menu_button(layout.rect[1], live);
            if (i == 1 && !mouse_touching) draw_button_play(renderer, button_view, layout.rect[1], layout.src[1].x, layout.src[1].w);
            const bool nothing = game_frames.load(std::memory_order_relaxed) < page.covered_until && game::pages::dark(); // black between two pages
            if (layout.framed && i != layout.first && layout.src[i].h >= SCREEN_HEIGHT && !nothing) { // frame the inset (not a film's words)
                SDL_SetRenderDrawColor(renderer, 255, 255, 255, 160);
                SDL_RenderRect(renderer, &layout.rect[i]);
            }
        }
        if (live) {
            const bool ours = !photo_st.active && !goal_replay::active();
            // Android counts a window in the screen's own dots, several to a point. NTR_PHONE_SCALE says how many, for the tests.
            static const char *const asked_scale = std::getenv("NTR_PHONE_SCALE");
            const float dots = std::max(1.0f, asked_scale && !native_phone ? float(std::atof(asked_scale)) : SDL_GetWindowDisplayScale(window) / std::max(0.1f, SDL_GetWindowPixelDensity(window)));
            const bool fits = !phone_mode || pause_menu::page_fits(layout.phone_safe.w / dots, layout.phone_safe.h / dots);
            if (phone_mode) pause_menu::set_page_touch({!phone_gamepad, layout.phone_safe.x, layout.phone_safe.y, layout.phone_safe.w, layout.phone_safe.h});
            game::pages::set_on(ours && game::button_play::native_match.load(std::memory_order_relaxed), ours && !s.second_window && fits ? pause_menu::theme_look() : 0, layout.shown[1]); // the second window shows the game's own menus
        }
        draw_page(live);
        if (layout.shown[1] && !photo_st.active && (!page.shown || page.view.behind)) {
            const float width = std::min(layout.w, layout.h * 4 / 3); // over a page: in its middle
            draw_dialogue(page.shown ? SDL_FRect{(layout.w - width) / 2, 0, width, layout.h} : layout.rect[1], live);
            if (!page.shown && layout.src[1].h >= SCREEN_HEIGHT) draw_stylus_cursor(renderer, stylus, mouse_touching, layout.rect[1], layout.src[1].x, layout.src[1].w);
        }
        {
            // a quick save's picture of a screen drawn by the GPU: read through a target
            std::string thumb;
            int ts = 0;
            {
                std::lock_guard tl(thumbnail_lock);
                thumb.swap(pending_thumbnail);
                ts = pending_thumbnail_screen;
            }
            SDL_Texture *t = shown_gpu[ts] ? shown_gpu[ts] : textures[ts];
            if (!thumb.empty() && t) {
                const int tw = int(t->w), th = int(t->h);
                if (SDL_Texture *rt = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, tw, th)) {
                    SDL_Texture *was = SDL_GetRenderTarget(renderer);
                    float alpha = 1.0f;
                    SDL_GetTextureAlphaModFloat(t, &alpha);
                    SDL_SetRenderTarget(renderer, rt);
                    SDL_SetTextureAlphaModFloat(t, 1.0f);
                    SDL_RenderTexture(renderer, t, nullptr, nullptr);
                    if (SDL_Surface *got = read_window(renderer, nullptr)) {
                        if (SDL_Surface *rgba = SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32)) {
                            std::vector<uint8_t> px(size_t(rgba->w) * rgba->h * 4);
                            for (int y = 0; y < rgba->h; y++)
                                std::memcpy(&px[size_t(y) * rgba->w * 4],
                                            static_cast<const uint8_t *>(rgba->pixels) + size_t(y) * rgba->pitch,
                                            size_t(rgba->w) * 4);
                            write_png_async(std::move(px), rgba->w, rgba->h, thumb);
                            SDL_DestroySurface(rgba);
                        }
                        SDL_DestroySurface(got);
                    }
                    SDL_SetRenderTarget(renderer, was);
                    SDL_SetTextureAlphaModFloat(t, alpha);
                    SDL_DestroyTexture(rt);
                }
            }
        }
        SDL_Surface *captured_sub_surf = nullptr;
        if (sub.window && sub.renderer) {
            const bool want_sub_capture = capture_requested && !clockwork_debug_keys;
            draw_second_window(paused, want_sub_capture ? &captured_sub_surf : nullptr);
        }
        if (live) look_for_picture();
        if (live) note_picture();
        console_look_tick(live);
        pause_menu::set_touch_words({});
        phone_words_drawn = false;
        if (phone_mode && live && !photo_st.active && !goal_replay::active() && !(page.shown && !page.view.behind))
            if (const float alpha = layout.phone_handle ? 1.0f : phone_fade() * s.touch_opacity / 100.0f; alpha > 0.0f) {
                if (phone_words_on) update_phone_words(layout.phone_visible, phone_fade());
                draw_phone_pad(renderer, phone_art, layout.phone_geometry, phone_pad, ff_active, alpha, turbo_latched, s.rewind, s.high_contrast,
                               phone_words_on ? &phone_words : nullptr);
            }
        if (phone_mode && goal_replay::active() && !photo_st.active) {
            phone::Geometry playback;
            for (const auto &b : phone::replay_buttons(layout.phone_geometry)) playback.buttons.push_back(b.button);
            draw_phone_pad(renderer, phone_art, playback, phone_pad, false, 1.0f, false, true, s.high_contrast);
        }
        // YW2_WINDOW_SCREENSHOT=<prefix>:<frame>[:<every>:<count>]: saves what the window shows
        // at game frame <frame> (then every <every> frames, <count> times) as <prefix>N.png, then quits
        static const char *window_shot = std::getenv("YW2_WINDOW_SCREENSHOT");
        static int shots_taken = 0;
        if (window_shot) {
            std::string spec = window_shot, prefix = spec;
            int at = 600, every = 1, count = 1;
            if (auto c = spec.find(':', 2); c != std::string::npos) {
                prefix = spec.substr(0, c);
                std::sscanf(spec.c_str() + c + 1, "%d:%d:%d", &at, &every, &count);
            }
            if (top_frames >= at + shots_taken * every) {
                std::string file = prefix + std::to_string(shots_taken) + ".png";
                SDL_Surface *surface = read_window(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, file.c_str())) {
                    if (log_cfg::diagnostic) LOG("window screenshot %s (%s)", file.c_str(), SDL_GetError());
                    else LOG("window screenshot skipped for %s", file.c_str());
                }
                if (surface) SDL_DestroySurface(surface);
                if (++shots_taken >= count) {
                    if (captured_sub_surf) SDL_DestroySurface(captured_sub_surf);
                    clean_shutdown(0, "window shots taken");
                }
            }
        }
        if (control)
            control.tick(top_frames, [&](const std::string &file) {
                SDL_Surface *surface = read_window(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, file.c_str())) {
                    if (log_cfg::diagnostic) LOG("control shot %s (%s)", file.c_str(), SDL_GetError());
                    else LOG("control shot skipped for %s", file.c_str());
                }
                if (surface) SDL_DestroySurface(surface);
            }, [&](int screen) {
                std::lock_guard lk(frame_lock);
                return frame_hash(screen);
            });
        if (burst_left > 0) {
            if (SDL_Surface *surface = read_window(renderer, nullptr)) {
                char file[16];
                std::snprintf(file, sizeof file, "%03d.png", 90 - burst_left);
                SDL_SavePNG(surface, (burst_dir / file).string().c_str());
                SDL_DestroySurface(surface);
            }
            if (--burst_left == 0) LOG("captured %s", burst_dir.string().c_str());
        }
        if (capture_requested) { // F12: non-blocking clean PNG in shots_dir() (--captures-dir / captures/)
            capture_requested = false;
            if (!clockwork_debug_keys) {
                const std::filesystem::path dir = platform::shots_dir();
                if (!is_safe_screenshot_dir(dir)) {
                    if (captured_sub_surf) SDL_DestroySurface(captured_sub_surf), captured_sub_surf = nullptr;
                    show_message(ui::L("Could not save the screenshot"));
                } else {
                    std::time_t now = std::time(nullptr);
                    std::tm local{};
#ifdef _WIN32
                    localtime_s(&local, &now);
#else
                    localtime_r(&now, &local);
#endif
                    char stamp[32];
                    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
                    const char *stem = ie_stem(program_id);
                    const bool has_sub = (captured_sub_surf != nullptr);
                    const std::vector<std::string> suffixes = has_sub ? std::vector<std::string>{"", "-bottom"}
                                                                      : std::vector<std::string>{""};
                    const std::string base =
                        resolve_unique_screenshot_base(dir, stem ? stem : "ie3", stamp, suffixes);
                    ScreenshotWriter::Job job;
                    job.dir = dir;
                    job.base_name = base;
                    if (SDL_Surface *main_surf = read_window(renderer, nullptr)) {
                        job.items.push_back({dir / (base + ".png"), main_surf});
                    }
                    if (captured_sub_surf) {
                        job.items.push_back({dir / (base + "-bottom.png"), captured_sub_surf});
                        captured_sub_surf = nullptr;
                    }
                    if (job.items.empty()) {
                        show_message(ui::L("Could not save the screenshot"));
                    } else {
                        screenshot_writer.enqueue(std::move(job));
                    }
                }
            } else {
                if (captured_sub_surf) SDL_DestroySurface(captured_sub_surf), captured_sub_surf = nullptr;
                auto dir = platform::data_dir() / "captures";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                std::string name = std::to_string(SDL_GetTicks());
                if (SDL_Surface *surface = read_window(renderer, nullptr)) {
                    SDL_SavePNG(surface, (dir / (name + ".png")).string().c_str());
                    SDL_DestroySurface(surface);
                }
                pica::request_draw_log((dir / (name + "_draws.txt")).string());
                log_cfg::save_recent((dir / (name + "_recent.txt")).string().c_str());
                if (std::FILE *f = std::fopen((dir / (name + "_threads.txt")).string().c_str(), "w")) {
                    kernel::dump_threads(f);
                    std::fclose(f);
                }
                pica::SceneInfo scene = pica::scene_info();
                std::ofstream f(dir / (name + ".txt"));
                f << "context " << CONTEXT_NAMES[classify(scene)] << "\ntop_draws " << scene.top_draws << "\ntop_3d_draws "
                  << scene.top_3d_draws << "\nbottom_draws " << scene.bottom_draws << "\nbottom_textures";
                for (uint64_t t : scene.bottom_textures) f << " " << std::hex << t << std::dec;
                f << "\n";
                LOG("captured %s", (dir / name).string().c_str());
            }
        }
        if (!paused) {
            const uint64_t now_ms = SDL_GetTicks();
            if (!ach_banner_active) {
                achievements::PopupEvent next_ev;
                if (achievements::manager().pop_popup(next_ev, ui::language_code())) {
                    LOG("achievements: unlocked %s (%d/%d)", next_ev.id.c_str(),
                        achievements::manager().unlocked_count(), achievements::manager().total_count());
                    if (s.achievement_popups && !achievements::manager().rl_quiet_toasts()) {
                        ach_banner = std::move(next_ev);
                        ach_banner_start_ms = now_ms;
                        ach_banner_active = true;
                    }
                }
            }
            pause_menu::AchievementToast ach_toast;
            const pause_menu::AchievementToast *ach_toast_ptr = nullptr;
            if (ach_banner_active) {
                const uint64_t elapsed = now_ms - ach_banner_start_ms;
                if (elapsed >= kAchTotalMs) {
                    ach_banner_active = false;
                } else {
                    float t = 1.0f;
                    if (elapsed < kAchFadeMs) t = float(elapsed) / float(kAchFadeMs);
                    else if (elapsed > kAchFadeMs + kAchHoldMs)
                        t = float(kAchTotalMs - elapsed) / float(kAchFadeMs);
                    t = std::clamp(t, 0.0f, 1.0f);
                    const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
                    ach_toast.title = ui::L_file(ach_banner.name.c_str());
                    ach_toast.description = ui::L_file(ach_banner.description.c_str());
                    ach_toast.points = ach_banner.points;
                    ach_toast.shown = eased;
                    ach_toast_ptr = &ach_toast;
                }
            }

            // the slowdown notice: kNoticeS over the game, then the menu still asks for kOfferS
            float notice_shown = 0.0f;
            if (slow_notice) {
                constexpr double kNoticeS = 12, kOfferS = 60, kSlideS = 0.35;
                const uint64_t tnow = SDL_GetTicksNS();
                if (!slow_notice_since) {
                    slow_notice_since = tnow;
                    slow_offer_until = tnow + uint64_t((kNoticeS + kOfferS) * 1e9);
                }
                const double t = double(tnow - slow_notice_since) / 1e9;
                if (t > kNoticeS) slow_notice = false;
                const float linear = float(std::clamp(std::min(t, kNoticeS - t) / kSlideS, 0.0, 1.0));
                notice_shown = 1.0f - (1.0f - linear) * (1.0f - linear);
            }
            control_art::update();
            pause_menu::set_slow_notice(slow_from, slow_to, notice_shown);
            const std::string active_toast = (!message.empty() && now_ms < message_until) ? message : std::string();
            std::string hud_badge;
            if (bench.running()) {
                char bbuf[64];
                const int pct = int(std::lround(bench.progress() * 100.0));
                std::snprintf(bbuf, sizeof bbuf, "\xC3\x97%d  %d%%", bench.current_scale(), pct);
                hud_badge = std::string(ui::L("Performance benchmark")) + " " + bbuf;
            } else if (rewind_key_held.load(std::memory_order_acquire)) {
                hud_badge = "<<"; // rewinding
            } else {
                hud_badge = ff_state.hud_badge();
            }
            // over the field alone: not on the 3D scene, nor with the touch screen in another window
            const bool field_elsewhere = !layout.shown[1] || layout.first != 1;
            game::button_play::field_elsewhere.store(field_elsewhere, std::memory_order_relaxed);
            // a goal's band and a duel's totals stand on that scene, alone in its window
            if (match_scene.match.film() ? !layout.shown[0] || layout.first != 0 : field_elsewhere) match_scene = {};
            match_scene.mover = button_view.player;
            match_scene.view_w = layout.src[1].w / 1.25f;
            if (match_scene.shown() && layout.src[1].w > 0) { // the console's own 320x240 of a picture that may show more, as draw_button_play
                const SDL_FRect &to = layout.rect[1], &from = layout.src[1];
                const float k = to.w / from.w, left = to.x + ((from.w - float(BOTTOM_WIDTH)) / 2 - from.x) * k;
                float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                SDL_RenderCoordinatesToWindow(renderer, left, to.y, &x0, &y0);
                SDL_RenderCoordinatesToWindow(renderer, left + float(BOTTOM_WIDTH) * k, to.y + to.h, &x1, &y1);
                match_scene.touch = {x0, y0, x1 - x0, y1 - y0};
            }
            const bool match_drawn = match_scene.shown();
            if (!paused) game::match_hide::on.store(match_drawn, std::memory_order_relaxed);
            pause_menu::set_match(match_scene);
            const bool speedrun_hud = pause_menu::hud_speedrun_wanted() && !photo_st.active;
            const bool fps_shown = s.show_fps && shown_fps >= 0 && !photo_st.active;
            pause_menu::set_fps_counter(fps_shown ? shown_fps : -1, page.shown);
            // what the buttons do in a match, where the window shows nothing of the game
            std::vector<std::pair<int, const char *>> button_hints;
            Rect hints_area{};
            if (!button_view.hints.empty() && !phone_words_drawn) { // else the touch buttons say it
                const auto to_window = [&](float lx, float ly, float &wx, float &wy) {
                    SDL_RenderCoordinatesToWindow(renderer, lx, ly, &wx, &wy);
                };
                Rect on_window[2]{};
                for (int i = 0; i < 2; i++) {
                    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    to_window(layout.rect[i].x, layout.rect[i].y, x0, y0);
                    to_window(layout.rect[i].x + layout.rect[i].w, layout.rect[i].y + layout.rect[i].h, x1, y1);
                    on_window[i] = {x0, y0, x1 - x0, y1 - y0};
                }
                int ww = 0, wh = 0;
                SDL_GetWindowSize(window, &ww, &wh);
                const float score = match_drawn ? match_hud::plan(float(ww), float(wh), pause_menu::interface_scale(), 0).score.h : 0; // ours
                hints_area = free_band({0, score, float(ww), float(wh) - score}, layout.as_result(), on_window);
                if (hints_area.w > 0)
                    for (const auto &h : button_view.hints)
                        for (const auto &[name, control] : {std::pair{"A", C_A}, {"B", C_B}, {"X", C_X}, {"Y", C_Y}, {"L", C_L}, {"R", C_R}, {"SELECT", C_SELECT}})
                            if (std::strcmp(h.button, name) == 0) button_hints.emplace_back(control, h.text);
            }
            const bool hints_shown = !button_hints.empty();
            pause_menu::set_button_hints(std::move(button_hints), hints_area.x, hints_area.y, hints_area.w, hints_area.h);
            if (!active_toast.empty() || !hud_badge.empty() || ach_toast_ptr != nullptr || notice_shown > 0.0f ||
                goal_replay::active() || SDL_GetTicks() < replay_offer_until || speedrun_hud || hints_shown || match_drawn || fps_shown || phone_words_drawn) {
                SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
                pause_menu::render_hud_overlay(window, renderer, active_toast, hud_badge, ach_toast_ptr);
                SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
            }
        }
        // NTR_REPLAY_SHOT=<file.png> (tests): the window during a goal replay, 200 frames before its end
        static const char *replay_shot = std::getenv("NTR_REPLAY_SHOT");
        static bool replay_shot_taken = false;
        if (replay_shot) {
            if (!replay_shot_taken && goal_replay::phase() == goal_replay::Phase::Running &&
                goal_replay::replay_frame() >= goal_replay::replay_end_frame() - 200) {
                replay_shot_taken = true;
                SDL_Surface *surface = read_window(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, replay_shot)) LOG("replay shot skipped for %s", replay_shot);
                if (surface) SDL_DestroySurface(surface);
            }
        }
        if (game::pages::settings_asked()) {
            pause_menu::open_game_page();
            open_menu();
        }
        if (!menu_shot_path.empty() && !menu_shot_opened && top_frames >= menu_shot_frame) {
            menu_shot_opened = true;
            open_menu();
        }
        // the control folder's "wshot <name>": the window with the overlays drawn on it
        if (control && !paused) {
            std::string path;
            {
                std::lock_guard lk(control.lock);
                path.swap(control.window_shot);
            }
            if (!path.empty()) {
                // the overlays went straight to the window, over the screens: read without the logical size
                SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
                SDL_Surface *surface = read_window(renderer, nullptr);
                SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
                if (!surface || !SDL_SavePNG(surface, path.c_str())) LOG("control: window shot skipped for %s", path.c_str());
                if (surface) SDL_DestroySurface(surface);
            }
        }
        // the control folder's "menu <page> <name>"
        static std::string control_menu_shot;
        static int control_menu_frames = 0;
        if (control && control_menu_shot.empty()) {
            std::lock_guard lk(control.lock);
            if (!control.menu_page.empty() && !paused) {
#ifdef _WIN32
                _putenv_s("NTR_UI_PAGE", control.menu_page.c_str());
#else
                setenv("NTR_UI_PAGE", control.menu_page.c_str(), 1);
#endif
                control_menu_shot = (control.dir / (control.menu_name + ".png")).string();
                control_menu_frames = 0;
                control.menu_page.clear();
                open_menu();
            }
        }
        if (photo_st.active) {
            const int out_scale = photo_out_scale(), shown = std::max(1, photo_st.base[0].h / SCREEN_HEIGHT);
            const bool both = photo_st.panel.show_bottom && !photo_st.base[1].empty();
            photo_st.panel.out_w = photo_st.base[both ? 0 : photo_main()].w / shown * out_scale;
            photo_st.panel.out_h = photo_st.base[0].h / shown * out_scale * (both ? 2 : 1);
            photo_st.panel.sized = photo_st.scene.is_open();
            photo_st.panel.zoom = photo_st.view.zoom;
            photo_st.panel.roll_deg = photo_st.view.roll * 57.29578f;
            photo_st.panel.hide_flat = photo_st.view.hide_flat;
            photo_st.panel.keys = photo_keys_text();
            const pause_menu::PhotoPanel before = photo_st.panel;
            SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            const std::string toast = SDL_GetTicks() < photo_st.toast_until ? photo_st.toast : std::string();
            const pause_menu::PhotoAction pa = pause_menu::render_photo_panel(window, renderer, photo_st.panel, toast);
            SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
            const pause_menu::PhotoPanel &now = photo_st.panel;
            if (now.contrast != before.contrast || now.saturation != before.saturation || now.brightness != before.brightness ||
                now.vignette != before.vignette || now.tone != before.tone)
                photo_st.dirty = true;
            if (now.zoom != before.zoom || now.roll_deg != before.roll_deg || now.hide_flat != before.hide_flat) {
                photo_st.view.zoom = now.zoom;
                photo_st.view.roll = now.roll_deg / 57.29578f;
                photo_st.view.hide_flat = now.hide_flat;
                photo_moved();
            }
            if (now.size != before.size) {
                s.photo_size = now.size;
                s.save();
            }
            if (photo_st.saving == 1) photo_st.saving = 2; // the notice goes on screen with this frame
            else if (photo_st.saving) photo_save_now();
            if (pa == pause_menu::PhotoAction::Save) photo_save_request("");
            else if (pa == pause_menu::PhotoAction::Reset) {
                photo_reset();
            } else if (pa == pause_menu::PhotoAction::Close) {
                close_photo();
            }
            // NTR_PHOTO_SHOT=<file.png> (tests): the window in photo mode, a moment after it opened, then quit
            static const char *photo_shot = std::getenv("NTR_PHOTO_SHOT");
            static int photo_shot_frames = 0;
            if (photo_shot && photo_st.active && !photo_st.saving && ++photo_shot_frames == 40) {
                SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
                SDL_Surface *surface = read_window(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, photo_shot)) LOG("photo shot skipped for %s", photo_shot);
                if (surface) SDL_DestroySurface(surface);
                if (captured_sub_surf) SDL_DestroySurface(captured_sub_surf);
                clean_shutdown(0, "photo shot taken");
            }
        } else if (freeze_view) {
            if (!freeze_still && SDL_GetTicksNS() - freeze_began >= kDoubleTapNs) { // dimmed, "Paused"
                SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
                pause_menu::render_paused(window, renderer, pause_input_name());
                SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
            }
        } else if (paused) {
            SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            preview_st.wanted = false;
            pause_menu::Action act = pause_menu::render(window, renderer);
            if (!preview_st.wanted || act != pause_menu::Action::None) close_preview(false);
            if (!control_menu_shot.empty() && ++control_menu_frames >= 8) {
                SDL_Surface *surface = read_window(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, control_menu_shot.c_str()))
                    LOG("control: menu shot skipped for %s", control_menu_shot.c_str());
                if (surface) SDL_DestroySurface(surface);
                control_menu_shot.clear();
                act = pause_menu::Action::Resume;
            }
            if (menu_shot_opened && ++menu_shot_frames >= menu_shot_after) {
                SDL_Surface *surface = read_window(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, menu_shot_path.c_str())) {
                    if (log_cfg::diagnostic) LOG("menu shot %s (%s)", menu_shot_path.c_str(), SDL_GetError());
                    else LOG("menu shot skipped for %s", menu_shot_path.c_str());
                }
                if (surface) SDL_DestroySurface(surface);
                if (captured_sub_surf) SDL_DestroySurface(captured_sub_surf);
                clean_shutdown(0, "menu shot taken");
            }
            SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), main_presentation());
            if (act == pause_menu::Action::Resume && back_to_freeze) {
                return_to_freeze();
            } else if (act == pause_menu::Action::Resume) {
                set_game_paused(false);
            } else if (act == pause_menu::Action::SaveState || act == pause_menu::Action::LoadState) {
                // as on the DS: the menu closes, and the game saves or loads at its next safe point
                state_slot = pause_menu::chosen_state_slot();
                pause_menu::set_state_slot(state_slot);
                if (act == pause_menu::Action::SaveState) savestate::request_save(state_slot);
                else savestate::request_load(state_slot);
                set_game_paused(false);
            } else if (act == pause_menu::Action::PhotoMode) {
                back_to_freeze = false;
                open_photo(); // the menu closes; the game stays stopped on the picture
            } else if (act == pause_menu::Action::GoalReplay) {
                set_game_paused(false);
                start_replay();
            } else if (act == pause_menu::Action::DeleteState) {
                const int slot = pause_menu::chosen_state_slot();
                if (!savestate::delete_slot(slot)) show_message(ui::L("Could not erase slot ") + std::to_string(slot));
                pause_menu::refresh_state_slots();
            } else if (act == pause_menu::Action::Restart) {
                put_away("restarted from the menu");
                start_again();
                // On Android the launcher owns the game Activity and its verified
                // document. Exit the isolated process instead of execing a PC
                // binary with a transient descriptor source marker.
                std::fflush(nullptr);
                std::_Exit(0);
            } else if (act == pause_menu::Action::Quit) {
                clean_shutdown(0, "quit from the menu");
            }
        }
        const uint64_t pre_present_ns = SDL_GetTicksNS() - render_start_ns;
        SDL_ClearError();
        SDL_RenderPresent(renderer); // (true even when the card is gone)
        if (device) pica::gpu::note_failure();
        last_present_ns = SDL_GetTicksNS();
        if (ff_active) ff_last_present_ns = last_present_ns;
        const uint64_t sdl_total_present_ns = last_present_ns - render_start_ns;
        const uint64_t present_elapsed_ns = auto_prev_present_ns ? (last_present_ns - auto_prev_present_ns) : 0;
        auto_prev_present_ns = last_present_ns;
        if (bench.running()) {
            if (!paused && !ff_active && focus.any()) {
                const pica::FrameTiming ft = pica::take_frame_timing();
                const int cur_top = top_frames.load(std::memory_order_relaxed);
                const bool has_pica = (ft.serial != bench_last_pica_serial);
                const bool has_frame = has_pica || (cur_top != bench_last_top_frames);
                if (bench_skip_frames > 0) {
                    if (has_frame) {
                        bench_skip_frames--;
                        bench_last_pica_serial = ft.serial;
                        bench_last_top_frames = cur_top;
                    }
                } else if (has_frame) {
                    bench_last_pica_serial = ft.serial;
                    bench_last_top_frames = cur_top;
                    uint64_t work_ns = 0, scaled_ns = 0;
                    if (has_pica) {
                        pica::effective_auto_work_ns(ft.work_ns, ft.scaled_ns, ft.cmd_ns, pre_present_ns,
                                                     sdl_total_present_ns, present_elapsed_ns, kCap30Ns, hw_vsync,
                                                     work_ns, scaled_ns);
                    } else {
                        work_ns = hw_vsync ? pre_present_ns : sdl_total_present_ns;
                        scaled_ns = 0;
                    }
                    const int active_scale = has_pica ? ft.scale : pica::resolution_scale();
                    const BenchmarkStep step = bench.record_frame(double(work_ns) / 1e6, double(scaled_ns) / 1e6,
                                                                  has_pica && ft.drew_3d, active_scale);
                    if (step.phase_finished && !step.completed) {
                        LOG("[bench] phase x%d finished: mean %.2f ms, p95 %.2f ms, within budget %.1f%% -> %s; switching to x%d",
                            step.finished_phase.scale, step.finished_phase.mean_ms, step.finished_phase.p95_ms,
                            step.finished_phase.within_budget_pct,
                            step.finished_phase.sustainable ? "sustainable" : "over budget", step.next_scale);
                    }
                    if (step.completed) {
                        finish_benchmark(step);
                    } else if (step.scale_changed) {
                        pica::set_resolution_scale(step.next_scale);
                    }
                }
            }
        } else if (!s.resolution_auto && !env_scale_override && !kernel::fixed_clock() && !paused && !ff_active &&
                   focus.any()) {
            // the slowdown warning's measure: each new frame's work and its part at the 3D resolution
            const pica::FrameTiming ft = pica::take_frame_timing();
            const uint64_t budget_ns = (s.fps_cap == 30) ? kCap30Ns : kCap60Ns;
            if (ft.serial != slow_last_serial) {
                slow_last_serial = ft.serial;
                uint64_t work_ns = 0, scaled_ns = 0;
                pica::effective_auto_work_ns(ft.work_ns, ft.scaled_ns, ft.cmd_ns, pre_present_ns, sdl_total_present_ns,
                                             present_elapsed_ns, budget_ns, hw_vsync, work_ns, scaled_ns);
                slow.frame(work_ns, scaled_ns);
                if (std::max(work_ns, present_elapsed_ns) > budget_ns + budget_ns / 4) slow_late++;
                perf_frame(work_ns, present_elapsed_ns, budget_ns);
            }
        }
        // The weather that the processor draws: lighter when it does not keep up (video/sky_effort.h).
        if (const auto [serial, all_ns] = pica::drawn_so_far(); serial != sky_serial) {
            if (pica::sky_shown() && !pica::gpu::active() && !kernel::fixed_clock() && !bench.running() && !paused && !ff_active &&
                sky_effort.drawn(last_present_ns, all_ns - sky_work_ns, serial - sky_serial))
                LOG("video: weather %s (a picture takes %.1f ms to draw)", sky_effort.light() ? "made lighter" : "whole again", double(sky_effort.mean_ns()) / 1e6);
            pica::set_sky_ease(sky_effort.ease());
            sky_serial = serial, sky_work_ns = all_ns;
        }
        // Not judged now (another window in front, the menu, fast forward): the work of these frames goes, or
        // the next one judged would count it all (« 2000 ms » in the log, a warning for nothing).
        if (!bench.running() && (paused || ff_active || !focus.any())) pica::take_frame_timing();
        if (ff_active || rewind_held()) slow_skip = true;
        {
            const uint64_t now = SDL_GetTicksNS();
            const int frames = top_frames.load(std::memory_order_relaxed);
            const auto mark = [&] {
                fps_mark_ns = now;
                fps_frames_mark = frames;
                for (int i = 0; i < 2; i++) fps_shown_mark[i] = screen_serial[i];
            };
            if (!fps_mark_ns || paused) { // the menu's pictures are not the game's
                mark();
            } else if (now - fps_mark_ns >= 1'000'000'000ull) {
                const uint64_t shown = std::max(screen_serial[0] - fps_shown_mark[0], screen_serial[1] - fps_shown_mark[1]);
                shown_fps = double(shown) * 1e9 / double(now - fps_mark_ns);
                title_fps = ff_active ? double(frames - fps_frames_mark) * 1e9 / double(now - fps_mark_ns) : shown_fps;
                mark();
                update_window_titles();
            }
        }
        {
            // once a second: judge the second, end an offer that can no longer be answered, and
            // tell the player when the PC does not keep up (perf_warning.h)
            const uint64_t now = SDL_GetTicksNS();
            if (!slow_started) {
                slow.configure(now);
                slow_started = true;
                slow_next_second = now + SlowWarning::kSecond;
                slow_prev_starves = audio_starves.load(std::memory_order_relaxed);
                slow_prev_longer = audio_longer.load(std::memory_order_relaxed);
            }
            if (now >= slow_next_second) {
                slow_next_second = now + SlowWarning::kSecond;
                const uint32_t starves_now = audio_starves.load(std::memory_order_relaxed);
                const int starves = int(starves_now - slow_prev_starves);
                slow_prev_starves = starves_now;
                const uint32_t longer_now = audio_longer.load(std::memory_order_relaxed);
                const int longer = int(longer_now - std::exchange(slow_prev_longer, longer_now));
                const int late = slow_late;
                slow_late = 0;
                if (perf_late) {
                    const double limit_ms = ((s.fps_cap == 30) ? kCap30Ns : kCap60Ns) * 1.25 / 1e6;
                    LOG("[perf] %d frames took longer than %.1f ms in the last second (worst %.1f ms, frame %d)",
                        perf_late, limit_ms, perf_worst_ms, perf_worst_frame);
                    session::slow_second();
                    perf_late = 0;
                    perf_worst_ms = 0.0;
                }
                if (starves > 0 && !paused) {
                    double target_ms = 0.0;
                    {
                        std::lock_guard alk(audio_lock);
                        target_ms = double(audio_pacer.target()) * 1e3 / double(AUDIO_RATE);
                    }
                    LOG("[audio] the sound ran out %d times in the last second (queue target %.0f ms)", starves,
                        target_ms);
                }
                const int configured = s.resolution_auto ? 0 : std::clamp(s.resolution, 1, pica::kMaxResolutionScale);
                if (slow_from) {
                    if (configured != slow_from) {
                        LOG("[perf] the 3D resolution was changed by hand (now %s): the offer of x%d is withdrawn",
                            configured ? ("x" + std::to_string(configured)).c_str() : "auto", slow_to);
                        end_slow_offer();
                    } else if (slow_offer_until && now > slow_offer_until && !paused) {
                        LOG("[perf] no answer to the offer of x%d: x%d kept; not asked again this session", slow_to,
                            slow_from);
                        end_slow_offer();
                    }
                }
                const bool judged = !slow_skip && !pica::console_look() && !s.resolution_auto && !env_scale_override && !bench.running() &&
                                    !kernel::fixed_clock() && !paused && focus.any();
                slow_skip = false;
                int from = 0, to = 0;
                if (slow_test_frame && uint64_t(top_frames.load(std::memory_order_relaxed)) >= slow_test_frame &&
                    !slow.done()) {
                    slow_test_frame = 0;
                    from = configured;
                    for (int n : SlowWarning::kSteps)
                        if (n >= SlowWarning::kLowestOffer && n < from) to = n;
                    slow.stop();
                    if (to) LOG("[perf] NTR_SLOW_NOTICE: the notice is shown for the tests");
                } else if (slow.second(now, judged ? configured : 0, late, starves + longer / 10,
                                       (s.fps_cap == 30) ? 33'333'333ull : 16'666'667ull)) {
                    from = slow.from();
                    to = slow.to();
                    LOG("[perf] the PC is not keeping up with the 3D resolution x%d (%d of the last %d seconds with "
                        "late frames or sound gaps; a frame's work %.1f ms, %.1f ms of it at the 3D resolution): "
                        "the player is offered x%d",
                        from, slow.slow_seconds(), SlowWarning::kWindow, slow.work_ns() / 1e6, slow.scaled_ns() / 1e6,
                        to);
                }
                if (to) {
                    slow_from = from;
                    slow_to = to;
                    slow_notice = true;
                    slow_notice_since = 0;
                    slow_offer_until = 0;
                    pause_menu::set_lower_3d_offer(from, to, [&](bool lowered) {
                        if (!slow_from) return;
                        if (lowered) LOG("[perf] the player switched the 3D resolution from x%d to x%d", slow_from, slow_to);
                        else LOG("[perf] the player kept the 3D resolution at x%d; not asked again this session", slow_from);
                        end_slow_offer();
                    });
                }
            }
        }
        if (!bench.running() && !pica::console_look() && s.resolution_auto && auto_res_configured && !env_scale_override &&
            !kernel::fixed_clock() && !paused && !ff_active && focus.any()) {
            const pica::FrameTiming ft = pica::take_frame_timing();
            const int cur_top = top_frames.load(std::memory_order_relaxed);
            const uint64_t budget_ns = (s.fps_cap == 30) ? kCap30Ns : kCap60Ns;
            const int prev_scale = auto_res.scale();
            if (ft.serial != perf_last_serial) {
                perf_last_serial = ft.serial;
                uint64_t work_ns = 0, scaled_ns = 0;
                pica::effective_auto_work_ns(ft.work_ns, ft.scaled_ns, ft.cmd_ns, pre_present_ns, sdl_total_present_ns,
                                             present_elapsed_ns, budget_ns, hw_vsync, work_ns, scaled_ns);
                perf_frame(work_ns, present_elapsed_ns, budget_ns);
            }
            auto_res_feeder.judge_pictures = !pica::gpu::active();
            if (auto_res_feeder.observe(auto_res, last_present_ns, ft, cur_top, pica::resolution_scale(),
                                        pre_present_ns, sdl_total_present_ns, present_elapsed_ns, budget_ns,
                                        hw_vsync)) {
                pica::set_resolution_scale(auto_res.scale());
                pause_menu::set_auto_resolution_scale(auto_res.scale());
                LOG("video: 3D resolution (auto): x%d -> x%d (work %.1f ms, scaled %.1f ms, budget %.1f ms)",
                    prev_scale, auto_res.scale(), auto_res.work_ns() / 1e6, auto_res.scaled_ns() / 1e6,
                    double(budget_ns) / 1e6);
            }
        }
        // Safely destroy wrappers and release GPU LCD textures retired by the GPU thread once no
        // screen references them (prevents both cross-thread UAF and wrapped/VRAM leaks).
        pica::gpu::take_retired_lcd_textures(pending_retire);
        if (!pending_retire.empty()) {
            std::vector<SDL_GPUTexture *> still_in_use;
            {
                std::lock_guard lk(frame_lock);
                for (SDL_GPUTexture *t : pending_retire) {
                    for (int i = 0; i < 2; i++) {
                        if (gpu_frame[i] == t) {
                            gpu_frame[i] = nullptr;
                            frame_dirty[i] = false;
                        }
                    }
                }
            }
            for (SDL_GPUTexture *t : pending_retire) {
                if (t == shown_gpu_raw[0] || t == shown_gpu_raw[1] || t == sub.shown_gpu_raw) {
                    still_in_use.push_back(t);
                    continue;
                }
                if (auto it = wrapped.find(t); it != wrapped.end()) {
                    if (it->second.tex) SDL_DestroyTexture(it->second.tex);
                    wrapped.erase(it);
                }
                if (auto it = sub.wrapped.find(t); it != sub.wrapped.end()) {
                    if (it->second.tex) SDL_DestroyTexture(it->second.tex);
                    sub.wrapped.erase(it);
                }
                pica::gpu::release_lcd_texture(t);
            }
            pending_retire.swap(still_in_use);
        }
        if (!hw_vsync) {
            if (!paused && !ff_active && !bench.running() && s.fps_cap == 30) {
                if (next_present_ns == 0 || last_present_ns > next_present_ns + kCap30Ns * 2)
                    next_present_ns = last_present_ns + kCap30Ns;
                else
                    next_present_ns += kCap30Ns;
            } else {
                const double rate = paused || ff_active || !pica::pictures_move() ? 0.0 : pica::picture_rate();
                const uint64_t target_ns = ff_active ? (kCap60Ns / uint64_t(ff_speed))
                                           : rate    ? uint64_t(1e9 / rate)
                                                     : kCap60Ns;
                if (next_present_ns == 0 || last_present_ns > next_present_ns + target_ns * 2)
                    next_present_ns = frame_start_ns + target_ns;
                else
                    next_present_ns += target_ns;
                // (a picture that took long is not made up for: the next ones would show nothing new)
                if (rate) next_present_ns = std::max(next_present_ns, last_present_ns);
                if (last_present_ns < next_present_ns) SDL_DelayNS(next_present_ns - last_present_ns);
            }
        }
    }
}

} // namespace frontend
