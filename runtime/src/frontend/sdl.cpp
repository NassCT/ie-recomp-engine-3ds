// SDL3 frontend: the launcher, then one window with both screens (stacked or one large),
// keyboard, controller and mouse-as-touch input with the user's bindings, and audio output.
//
// Rendering is done by the software PICA200 rasterizer into guest memory; this side only
// uploads the two finished 400x240/320x240 images each frame, so SDL_Renderer on whichever
// backend the platform prefers (Metal, D3D, Vulkan, OpenGL) is all that is needed.
#include "audio/audio_pacer.h"
#include "discord.h"
#include "dump.h"
#include "frontend.h"
#include "games.h"
#include "handoff.h"
#include "hle/fs.h"
#include "ie_config.h"
#include "launcher.h"
#include "pause_menu.h"
#include "ui/ui_lang.h"
#include "kernel/kernel.h"
#include "log.h"
#include "settings.h"
#include "video/gpu/gpu.h"
#include "video/pica.h"
#include "video/res_auto.h"
#include "video/upscale.h"
#include "platform.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace frontend {
namespace {

constexpr int WIDTHS[2] = {TOP_WIDTH, BOTTOM_WIDTH};
constexpr int CIRCLE_MAX = 156;

std::mutex frame_lock;
std::vector<uint8_t> frames[2] = {std::vector<uint8_t>(TOP_WIDTH * SCREEN_HEIGHT * 4),
                                  std::vector<uint8_t>(BOTTOM_WIDTH * SCREEN_HEIGHT * 4)};
int frame_width[2] = {TOP_WIDTH, BOTTOM_WIDTH}, frame_height[2] = {SCREEN_HEIGHT, SCREEN_HEIGHT};
// frames rendered on the GPU: the texture to show instead of `frames`
SDL_GPUTexture *gpu_frame[2] = {nullptr, nullptr};
bool frame_dirty[2] = {false, false};

std::mutex input_lock;
Input current_input;

void (*game_start)(const char *dump);
std::string gpu_description; // the GPU in use, for the log and the launcher
std::string game_path;

// YW2_DUMP_FRAMES=<dir>[:every]: saves screens as PNG (for headless testing)
struct FrameDump {
    std::string dir;
    int every = 60;
    int count[2] = {0, 0};

    FrameDump() {
        const char *env = std::getenv("YW2_DUMP_FRAMES");
        if (!env || !*env) return;
        dir = env;
        if (auto colon = dir.rfind(':'); colon != std::string::npos && colon > 1) {
            every = std::max(1, std::atoi(dir.c_str() + colon + 1));
            dir.resize(colon);
        }
    }

    void frame(int screen, const uint8_t *rgba, int width, int height) {
        if (dir.empty()) return;
        int n = count[screen]++;
        if (n % every) return;
        SDL_Surface *s = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32,
                                               const_cast<uint8_t *>(rgba), width * 4);
        if (!s) return;
        std::string path = dir + "/" + (screen ? "bottom_" : "top_") + std::to_string(n / every) + ".png";
        if (!SDL_SavePNG(s, path.c_str())) LOG("frame dump: %s", SDL_GetError());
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

// YW2_CONTROL=<dir>: input driven step by step from outside, for unattended play. Lines appended to
// <dir>/cmd run in order: "hold <buttons> <frames>" (buttons joined by +: a b x y l r start select
// up down left right, cup cdown cleft cright), "tap <x> <y> <frames>" (bottom screen), "wait <frames>",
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
// <dir>/status says how many lines are done, the VBlank and the game frame.
struct Control {
    std::filesystem::path dir;
    std::mutex lock;
    Input held;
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
        if (held.touching) in.touching = true, in.touch_x = held.touch_x, in.touch_y = held.touch_y;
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
                held = {}, held.touching = true, held.touch_x = uint16_t(a), held.touch_y = uint16_t(b);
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
std::atomic<int> top_frames{0};
std::atomic<bool> headless{false};

// the hash of what a screen shows (frame_lock held)
uint64_t frame_hash(int screen) {
    return screen_hash(frames[screen].data(), size_t(frame_width[screen]) * frame_height[screen] * 4);
}

// both screens as one PNG, the bottom one centred under the top one (frame_lock held)
void save_screens(const std::string &file) {
    int w = std::max(frame_width[0], frame_width[1]), h = frame_height[0] + frame_height[1];
    std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
    for (size_t i = 0; i < size_t(w) * h; i++) rgba[i * 4 + 3] = 255;
    for (int screen = 0; screen < 2; screen++) {
        int x0 = (w - frame_width[screen]) / 2, y0 = screen ? frame_height[0] : 0;
        for (int y = 0; y < frame_height[screen]; y++)
            std::memcpy(&rgba[(size_t(y0 + y) * w + x0) * 4], &frames[screen][size_t(y) * frame_width[screen] * 4],
                        size_t(frame_width[screen]) * 4);
    }
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba.data(), w * 4);
    if (!s || !SDL_SavePNG(s, file.c_str())) LOG("control shot %s: %s", file.c_str(), SDL_GetError());
    if (s) SDL_DestroySurface(s);
}

// audio: an SDL stream that resamples the DSP's 32728 Hz output to the device rate, paced by
// AudioPacer with 4-5 ms anti-click fades and a mirrored underrun tail.
// Lock order: audio_lock -> SDL_LockAudioStream(audio_stream). SDL's get callback runs with the
// stream lock held and NEVER acquires audio_lock.
SDL_AudioStream *audio_stream = nullptr;
constexpr int AUDIO_RATE = 32728;
audio::AudioPacer audio_pacer{audio::AudioPacer::target_for_latency(1, AUDIO_RATE), 1.0, AUDIO_RATE};
audio::AudioHistory audio_history; // protected by SDL_LockAudioStream(audio_stream)
std::atomic<int> audio_underrun_samples{0};
bool audio_tail_played = true;         // protected by SDL_LockAudioStream(audio_stream)
bool audio_gap = true;                 // protected by audio_lock
bool audio_mono = false;               // protected by audio_lock
bool audio_paused = false;             // protected by audio_lock
bool audio_fast_forward = false;       // protected by audio_lock
int audio_latency_setting = 1;         // protected by audio_lock
uint32_t audio_period_underruns = 0;   // protected by audio_lock
int audio_period_min_queued = 1 << 30; // protected by audio_lock
uint64_t audio_last_log_ms = 0;        // protected by audio_lock
std::vector<int16_t> audio_work_buf;   // protected by audio_lock (persistent chunk scratch)
std::mutex audio_lock;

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

// Called inside SDL's stream get callback (stream lock already held): appends a short mirrored
// fade-to-zero tail when the device runs dry so audio never hard-cuts.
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
}

void fit_audio_device_locked() {
    if (!audio_stream) return;
    SDL_AudioSpec spec{};
    int frames = 0;
    const SDL_AudioDeviceID dev = SDL_GetAudioStreamDevice(audio_stream);
    if (!dev || !SDL_GetAudioDeviceFormat(dev, &spec, &frames) || spec.freq <= 0) return;
    const double block = double(frames) * double(AUDIO_RATE) / double(spec.freq);
    audio_pacer.set_min_target(int(2.0 * block + double(AUDIO_RATE) / 60.0));
    const char *driver = SDL_GetCurrentAudioDriver();
    const char *name = SDL_GetAudioDeviceName(dev);
    LOG("audio: %s, %s, %d Hz, %d ch, blocks of %d samples (%.1f ms), target %.0f ms",
        driver ? driver : "?", name ? name : "?", spec.freq, spec.channels, frames,
        double(frames) * 1e3 / double(spec.freq), double(audio_pacer.target()) * 1e3 / double(AUDIO_RATE));
}

// Replaces any queued audio with a 4-5 ms linear fade-out so pause/menu open and DSP sleep never click.
void fade_out_audio_locked() {
    if (!audio_stream) return;
    SDL_LockAudioStream(audio_stream);
    if (!audio_tail_played) {
        const int queued = std::min(SDL_GetAudioStreamQueued(audio_stream) / 4, audio::AudioHistory::kSize);
        SDL_ClearAudioStream(audio_stream);
        int16_t fade[audio::kDefaultFadeSamples * 2];
        const int len = audio::prepare_pause_fade(audio_history, queued, fade, audio::kDefaultFadeSamples);
        if (len > 0) SDL_PutAudioStreamData(audio_stream, fade, len * 4);
        audio_tail_played = true;
    }
    SDL_UnlockAudioStream(audio_stream);
}

void restart_audio_locked() {
    audio_pacer.restart();
    audio_underrun_samples.store(0, std::memory_order_relaxed);
    audio_gap = true;
}

void open_audio() {
    const Settings &s = settings();
    std::lock_guard lk(audio_lock);
    audio_latency_setting = std::clamp(s.audio_latency, 0, 2);
    audio_pacer.reset_target(audio::AudioPacer::target_for_latency(audio_latency_setting, AUDIO_RATE));
    audio_mono = s.mono;
    audio_paused = false;
    audio_fast_forward = false;
    audio_period_underruns = 0;
    audio_period_min_queued = 1 << 30;
    audio_last_log_ms = SDL_GetTicks();
    if (audio_work_buf.size() < size_t(audio::kAudioChunkFrames) * 2)
        audio_work_buf.resize(size_t(audio::kAudioChunkFrames) * 2);
    // the chosen device, by name, if it's there
    SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    if (!s.audio_device.empty()) {
        int n = 0;
        if (SDL_AudioDeviceID *ids = SDL_GetAudioPlaybackDevices(&n)) {
            for (int i = 0; i < n; i++)
                if (const char *name = SDL_GetAudioDeviceName(ids[i]); name && s.audio_device == name) device = ids[i];
            SDL_free(ids);
        }
        if (device == SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK) LOG("audio: %s isn't there; using the default", s.audio_device.c_str());
    }
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, AUDIO_RATE};
    audio_stream = SDL_OpenAudioDeviceStream(device, &spec, nullptr, nullptr);
    if (!audio_stream) {
        LOG("no audio output (%s)", SDL_GetError());
        return;
    }
    SDL_LockAudioStream(audio_stream);
    audio_history.clear();
    audio_tail_played = true;
    SDL_UnlockAudioStream(audio_stream);
    SDL_SetAudioStreamGetCallback(
        audio_stream,
        [](void *, SDL_AudioStream *stream, int additional, int) {
            if (additional < 256) return;
            if (audio_underrun_samples.load(std::memory_order_relaxed) < (1 << 28))
                audio_underrun_samples.fetch_add(additional / 4, std::memory_order_relaxed);
            play_audio_tail(stream);
        },
        nullptr);
    fit_audio_device_locked();
    restart_audio_locked();
    SDL_ResumeAudioStreamDevice(audio_stream);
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
    // or a battle (busy controls below). The map draws each Yo-kai and NPC marker on its own, so
    // a crowded map reaches battle-like draw counts (15) from few textures (5); battle controls
    // need many different ones too
    if (s.top_3d_draws > 0) {
        if (s.bottom_draws > 14 && s.bottom_textures.size() >= 8) return CTX_BATTLE;
        return s.bottom_draws >= 4 ? CTX_FIELD : CTX_SCENE;
    }
    // a menu (Yo-kai Pad and friends): just a backdrop on top, the menu below
    if (s.top_draws <= 3 && s.bottom_draws >= 4) return CTX_MENU;
    // 2D on both: a menu whose top screen shows something too (Blasters' team beside the Yo-kai Pad)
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

// Each game's layouts, by what it shows: its screens are set up differently. Changed with F5 and
// remembered per game (Settings::layouts). The games share one so far; a game whose screens work
// differently gets its own entry.
struct LayoutProfile {
    const char *game; // GameInfo::id
    LayoutKind for_context[CTX_COUNT];
};
// Menus keep the field's layout (the bottom screen small in the corner) instead of zooming in on
// it (L_MENU): switching back and forth as menus open and close was distracting. F5 still picks
// L_MENU for a game's menus
//                                     other      field       scene        menu    battle      dual
constexpr LayoutProfile YW2_PROFILE = {"yw2", {L_DEFAULT, L_MINIMAP, L_TOP_ONLY, L_MINIMAP, L_CONTROLS, L_DEFAULT}};
constexpr LayoutProfile PROFILES[] = {
    YW2_PROFILE,
    // Blasters' bottom screen is always its map: a busy one reads as battle controls, but stays small
    {"blasters", {L_DEFAULT, L_MINIMAP, L_TOP_ONLY, L_MINIMAP, L_MINIMAP, L_DEFAULT}},
    // Yo-kai Watch 3's battles: the controls top right, where its map is, so the bottom screen
    // stays put when a battle's bottom screen briefly looks like the map
    {"yw3", {L_DEFAULT, L_MINIMAP, L_TOP_ONLY, L_MINIMAP, L_CONTROLS_TOP, L_DEFAULT}},
};

LayoutKind profile_layout(const std::string &game, Context c) {
    for (const LayoutProfile &p : PROFILES)
        if (game == p.game) return p.for_context[c];
    return YW2_PROFILE.for_context[c];
}

// the layout for a kind of scene in a game: the player's choice (F5), or the game's profile
LayoutKind layout_for(const std::string &game, Context c) {
    const Settings &s = settings();
    if (auto it = s.layouts.find(game + "." + CONTEXT_NAMES[c]); it != s.layouts.end())
        for (int k = 0; k < LAYOUT_COUNT; k++)
            if (it->second == LAYOUT_IDS[k]) return LayoutKind(k);
    return profile_layout(game, c);
}

struct PipSpot {
    const char *name;
    float fx, fy;
};
constexpr PipSpot kPipSpots[] = {
    {"top-left", 0.0f, 0.0f},     {"top-center", 0.5f, 0.0f},    {"top-right", 1.0f, 0.0f},
    {"middle-left", 0.0f, 0.5f},  {"middle-right", 1.0f, 0.5f},
    {"bottom-left", 0.0f, 1.0f},  {"bottom-center", 0.5f, 1.0f}, {"bottom-right", 1.0f, 1.0f},
};

bool point_in_rect(const SDL_FRect &r, float x, float y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

bool pip_has_custom_placement(const Settings &s) {
    return s.pip_spot != "bottom-right" || s.pip_size != 30;
}

SDL_FRect pip_rect_for_spot(int spot_idx, float canvas_w, float canvas_h, float small_w, float small_h, int size_pct) {
    constexpr float kMargin = 4.0f;
    float h = canvas_h * (float(std::clamp(size_pct, 10, 60)) / 100.0f);
    float w = h * (small_w / small_h);
    const float max_w = std::max(16.0f, canvas_w - 2.0f * kMargin);
    const float max_h = std::max(16.0f, canvas_h - 2.0f * kMargin);
    if (w > max_w) {
        h *= max_w / w;
        w = max_w;
    }
    if (h > max_h) {
        w *= max_h / h;
        h = max_h;
    }
    const float free_x = std::max(0.0f, canvas_w - w - 2.0f * kMargin);
    const float free_y = std::max(0.0f, canvas_h - h - 2.0f * kMargin);
    const PipSpot &sp = kPipSpots[std::clamp(spot_idx, 0, int(std::size(kPipSpots)) - 1)];
    return {kMargin + sp.fx * free_x, kMargin + sp.fy * free_y, w, h};
}

SDL_FRect pip_rect_from_settings(const Settings &s, float canvas_w, float canvas_h, float small_w, float small_h) {
    constexpr float kMargin = 4.0f;
    if (s.pip_spot == "custom") {
        SDL_FRect base = pip_rect_for_spot(7, canvas_w, canvas_h, small_w, small_h, s.pip_size);
        float max_x = std::max(kMargin, canvas_w - base.w - kMargin);
        float max_y = std::max(kMargin, canvas_h - base.h - kMargin);
        base.x = std::clamp((s.pip_x / 100.0f) * canvas_w, kMargin, max_x);
        base.y = std::clamp((s.pip_y / 100.0f) * canvas_h, kMargin, max_y);
        return base;
    }
    int spot_idx = 7; // bottom-right
    for (int i = 0; i < int(std::size(kPipSpots)); ++i) {
        if (s.pip_spot == kPipSpots[i].name) {
            spot_idx = i;
            break;
        }
    }
    return pip_rect_for_spot(spot_idx, canvas_w, canvas_h, small_w, small_h, s.pip_size);
}

struct Layout {
    float top_width = TOP_WIDTH; // the top screen's current width (wider in widescreen)
    Context context = CTX_OTHER;
    std::string game; // GameInfo::id, for its layout profile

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

    void update() {
        const Settings &s = settings();
        const float W[2] = {top_width, float(BOTTOM_WIDTH)}, H = float(SCREEN_HEIGHT);
        src[0] = {0, 0, W[0], H}, src[1] = {0, 0, W[1], H};
        alpha[0] = alpha[1] = 1;
        framed = false;
        LayoutKind kind = s.single_screen && s.smart_layout && !s.swap_screens ? layout_for(game, context) : L_DEFAULT;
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
            shown[1] = s.picture_in_picture;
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
        if (!s.single_screen) {
            if (s.screen_layout == "side-by-side") {
                float gap = 4.0f;
                int left = s.swap_screens ? 1 : 0, right = 1 - left;
                w = W[left] + gap + W[right];
                h = H;
                rect[left] = {0, 0, W[left], H};
                rect[right] = {W[left] + gap, 0, W[right], H};
                shown[0] = shown[1] = true;
                first = left;
                return;
            }
            int top = s.swap_screens ? 1 : 0, bot = 1 - top;
            w = std::max(W[0], W[1]), h = 2 * H;
            rect[top] = {(w - W[top]) / 2, 0, W[top], H};
            rect[bot] = {(w - W[bot]) / 2, H, W[bot], H};
            shown[0] = shown[1] = true;
            first = top;
            return;
        }
        int big = s.swap_screens ? 1 : 0, small = 1 - big;
        w = W[0], h = H;
        rect[big] = {(w - W[big]) / 2, 0, W[big], H};
        rect[small] = pip_rect_from_settings(s, w, h, W[small], H);
        shown[big] = true, shown[small] = s.picture_in_picture;
        first = big;
        framed = true;
    }

    // a window point to bottom-screen coordinates; false if it isn't on the bottom screen
    bool touch_at(float lx, float ly, float &tx, float &ty) const {
        const SDL_FRect &r = rect[1], &c = src[1];
        if (!shown[1] || lx < r.x || ly < r.y || lx >= r.x + r.w || ly >= r.y + r.h) return false;
        tx = c.x + (lx - r.x) * c.w / r.w, ty = c.y + (ly - r.y) * c.h / r.h;
        return tx >= 0 && ty >= 0 && tx < BOTTOM_WIDTH && ty < SCREEN_HEIGHT;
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
    return code >= 0 && SDL_GetGamepadButton(g, SDL_GamepadButton(code));
}

bool matches_shortcut_key(const Settings &s, Shortcut sc, int scancode) {
    return std::find(s.shortcut_keys[sc].begin(), s.shortcut_keys[sc].end(), scancode) != s.shortcut_keys[sc].end();
}

bool matches_shortcut_pad(const Settings &s, Shortcut sc, int code) {
    return std::find(s.shortcut_pad[sc].begin(), s.shortcut_pad[sc].end(), code) != s.shortcut_pad[sc].end();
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
            if ((i == C_ZL || i == C_ZR) && matches_shortcut_pad(s, SC_FAST_FORWARD, code)) continue;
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

SDL_ScaleMode scale_mode() {
    switch (settings().filter) {
    case FILTER_SMOOTH: return SDL_SCALEMODE_LINEAR;
    case FILTER_NEAREST: return SDL_SCALEMODE_NEAREST;
    case FILTER_LCD:
    default: return SDL_SCALEMODE_PIXELART;
    }
}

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

const char *sdl_renderer_driver_for_api(const std::string &api) {
    if (api == "d3d11") return "direct3d11";
    if (api == "d3d12") return "direct3d12";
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

void game_frame() { game_frames++; }
int game_frame_count() { return game_frames.load(); }

bool is_headless() { return headless.load(std::memory_order_acquire); }
void set_headless(bool on) { headless.store(on, std::memory_order_release); }
bool is_scripted_input() { return !input_script.presses.empty() || bool(control) || title_capture.on(); }

Input input() {
    std::lock_guard lk(input_lock);
    Input in = current_input;
    input_script.apply(top_frames, in);
    control.apply(in);
    title_capture.press(top_frames, in);
    return in;
}

void play_audio(const int16_t *samples, int frames) {
    if (!samples || frames <= 0) return;
    wav_dump.write(samples, frames);
    std::lock_guard lk(audio_lock);
    if (!audio_stream || audio_paused) return;
    if (audio_fast_forward) {
        audio_pacer.next(audio_pacer.target(), frames, 0, true);
        audio_underrun_samples.store(0, std::memory_order_relaxed);
        return;
    }

    const int underrun = audio_underrun_samples.exchange(0, std::memory_order_relaxed);
    const bool was_gap = std::exchange(audio_gap, false);
    const int effective_underrun = was_gap ? 0 : underrun;
    if (effective_underrun > 0) audio_period_underruns++;

    // Keep the persistent mono/fade scratch buffer warm before taking the stream lock.
    if (audio_work_buf.size() < size_t(audio::kAudioChunkFrames) * 2)
        audio_work_buf.resize(size_t(audio::kAudioChunkFrames) * 2);

    SDL_LockAudioStream(audio_stream);
    const int queued = SDL_GetAudioStreamQueued(audio_stream) / 4;
    audio_period_min_queued = std::min(audio_period_min_queued, queued);
    const audio::AudioPacer::Decision d = audio_pacer.next(queued, frames, effective_underrun);
    SDL_SetAudioStreamFrequencyRatio(audio_stream, float(d.ratio));
    if (d.push) {
        if (d.silence > 0) {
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
        audio::for_each_audio_chunk(samples, frames, audio_mono, d.fade_in, d.fade_out, audio_work_buf,
                                    [&](const int16_t *chunk, int n) {
                                        SDL_PutAudioStreamData(audio_stream, chunk, n * 4);
                                        audio_history.push(chunk, n);
                                    });
        audio_tail_played = false;
    }
    SDL_UnlockAudioStream(audio_stream);

    static const bool audio_log = [] {
        const char *e = std::getenv("YW2_AUDIO_LOG");
        return e && *e && std::strcmp(e, "0") != 0;
    }();
    const uint64_t now_ms = SDL_GetTicks();
    if (now_ms - audio_last_log_ms >= 5000) {
        if (audio_log || audio_period_underruns > 0) {
            const audio::AudioPacer::Stats &st = audio_pacer.stats();
            LOG("audio: %u underruns (%.0f ms of silence), %u refills, %u dropped; queue min %.1f ms, target %.0f ms",
                st.underruns, double(st.silence_samples) * 1e3 / double(AUDIO_RATE), st.refills, st.dropped,
                audio_period_min_queued == (1 << 30) ? 0.0
                                                     : double(audio_period_min_queued) * 1e3 / double(AUDIO_RATE),
                double(audio_pacer.target()) * 1e3 / double(AUDIO_RATE));
        }
        audio_period_underruns = 0;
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

void present(int screen, const uint8_t *rgba, int width, int height) {
    if (screen == 0) {
        // YW2_TRACE_FROM=<frame>: turns on GPU draw tracing at a frame (to inspect one scene)
        static const int trace_from = std::getenv("YW2_TRACE_FROM") ? std::atoi(std::getenv("YW2_TRACE_FROM")) : -1;
        if (++top_frames == trace_from) log_cfg::gpu = true;
        if (trace_from >= 0 && top_frames == trace_from + 12) log_cfg::gpu = false;
    }
    frame_dump.frame(screen, rgba, width, height);
    frame_hashes.frame(screen, rgba, width, height);
    if (screen == 0) title_capture.frame(top_frames, rgba, width, height);
    std::lock_guard lk(frame_lock);
    frames[screen].assign(rgba, rgba + size_t(width) * height * 4);
    frame_width[screen] = width, frame_height[screen] = height;
    gpu_frame[screen] = nullptr;
    frame_dirty[screen] = true;
    // with no window, YW2_CONTROL runs once both screens of a frame are in
    if (headless.load(std::memory_order_acquire) && screen == 1 && control)
        control.tick(top_frames, save_screens, frame_hash);
}

void present_gpu(int screen, SDL_GPUTexture *texture, int width, int height) {
    if (screen == 0) {
        static const int trace_from = std::getenv("YW2_TRACE_FROM") ? std::atoi(std::getenv("YW2_TRACE_FROM")) : -1;
        if (++top_frames == trace_from) log_cfg::gpu = true;
        if (trace_from >= 0 && top_frames == trace_from + 12) log_cfg::gpu = false;
    }
    std::lock_guard lk(frame_lock);
    gpu_frame[screen] = texture;
    frame_width[screen] = width, frame_height[screen] = height;
    frame_dirty[screen] = true;
}

// a dump this executable can't play: hand it to the one that can, or say why not (false)
bool hand_off_or_explain(const std::string &dump_path, std::string *problem) {
    Route r = route(dump_path);
    if (r.kind == Route::HERE) return true;
    if (r.kind == Route::OTHER) {
        play_in(r.binary.c_str(), dump_path); // returns only on failure
        *problem = "Could not start " + r.binary + ".";
        return false;
    }
    *problem = route_problem(r);
    return false;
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
    auto load_headless_ie_config = [&](const char *dump_path) {
        if (!dump_path) return;
        uint64_t program_id = 0;
        const KnownDump *known = nullptr;
        if (auto id = peek_program_id(dump_path)) {
            program_id = *id;
            known = find_dump(program_id);
        }
        const std::filesystem::path ie_cfg_path =
            resolve_ie3_config_path(program_id, platform::config_path(), platform::data_dir(), platform::ie_recomp_mode());
        if (!ie_cfg_path.empty()) {
            s.load_ie_config(ie_cfg_path, window_title(known), 16.0f / 9.0f, 60.0f);
            ui::set_language_code(s.ui_language);
        }
    };
    const char *env_headless = std::getenv("YW2_HEADLESS");
    if (headless.load(std::memory_order_acquire) || (env_headless && *env_headless && std::strcmp(env_headless, "0") != 0)) {
        headless.store(true, std::memory_order_release);
        if (!cli_dump) fatal("headless mode needs the dump path on the command line");
        if (std::string problem; !hand_off_or_explain(cli_dump, &problem)) fatal("%s", problem.c_str());
        load_headless_ie_config(cli_dump);
        if (std::getenv("YW2_WIDESCREEN")) pica::set_widescreen(true);
        if (const char *scale = std::getenv("YW2_SCALE")) pica::set_resolution_scale(std::atoi(scale));
        start(cli_dump);
        hle::fs::flush_all();
        flush_audio();
        std::fflush(nullptr);
        std::_Exit(0);
    }
    const bool ie_mode = platform::ie_recomp_mode();
    fatal_title = "IE Recomp: game stopped";
    SDL_SetAppMetadata("IE Recomp", nullptr, "io.github.nassct.ierecomp");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        headless.store(true, std::memory_order_release);
        LOG("no window available; running headless");
        if (!cli_dump) fatal("no window and no dump path given");
        load_headless_ie_config(cli_dump);
        start(cli_dump);
        hle::fs::flush_all();
        flush_audio();
        std::fflush(nullptr);
        std::_Exit(0);
    }
    main_thread_id.store(SDL_GetCurrentThreadID(), std::memory_order_release);
    s.load();
    if (cli_dump) {
        std::error_code ec;
        auto absolute = std::filesystem::absolute(cli_dump, ec);
        s.game_path = ec ? cli_dump : absolute.string();
    }

    Layout layout;
    layout.update();
    // start at about 85% of the desktop (the image scales with the window)
    float scale = 2.0f;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable))
        scale = std::clamp(std::min(float(usable.w) / layout.w, float(usable.h) / layout.h) * 0.85f, 1.0f, 6.0f);
    SDL_Window *window = SDL_CreateWindow("Inazuma Eleven 3",
                                          int(layout.w * scale), int(layout.h * scale),
                                          SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) fatal("cannot create window: %s", SDL_GetError());
    // with the GPU renderer, the window's renderer shares its device, so GPU-rendered frames are
    // shown without copies
    SDL_Renderer *renderer = nullptr;
    SDL_GPUDevice *device = nullptr;
    std::string created_api;
    auto create_renderer = [&] {
        created_api = s.video_api;
        gpu_description.clear();
        if (s.gpu_renderer) {
            SDL_PropertiesID props = SDL_CreateProperties();
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
            SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_PREFERLOWPOWER_BOOLEAN, s.prefer_integrated_gpu);
            if (s.video_api == "vulkan")
                SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
            else if (s.video_api == "d3d12")
                SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12");
            device = SDL_CreateGPUDeviceWithProperties(props);
            SDL_DestroyProperties(props);
            if (device) { // which GPU and driver: the first thing to check when it runs slowly
                SDL_PropertiesID p = SDL_GetGPUDeviceProperties(device);
                const char *name = SDL_GetStringProperty(p, SDL_PROP_GPU_DEVICE_NAME_STRING, "unknown GPU");
                const char *driver = SDL_GetStringProperty(p, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "");
                const char *version = SDL_GetStringProperty(p, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "");
                gpu_description = std::string(name) + " (" + driver + (*version ? " " : "") + version + ")";
                LOG("gpu: %s", gpu_description.c_str());
            }
            if (device && !(renderer = SDL_CreateGPURenderer(device, window))) {
                SDL_DestroyGPUDevice(device);
                device = nullptr;
            }
            if (!device) {
                bool vulkan = false;
                for (int i = 0; i < SDL_GetNumGPUDrivers(); i++)
                    vulkan |= std::string_view(SDL_GetGPUDriver(i)) == "vulkan";
                if (log_cfg::diagnostic || log_cfg::gpu) {
                    LOG("gpu: software renderer fallback (%s%s)", SDL_GetError(),
                        vulkan ? "" : "; SDL3 built without Vulkan");
                } else {
                    LOG("gpu: using software renderer (%s)", vulkan ? "CPU fallback" : "Vulkan driver unavailable");
                }
            }
        }
        if (!renderer) {
            const char *driver = sdl_renderer_driver_for_api(s.video_api);
            if (driver) {
                renderer = SDL_CreateRenderer(window, driver);
                if (!renderer) LOG("video: backend %s unavailable; using default renderer", driver);
            }
            if (!renderer && !(renderer = SDL_CreateRenderer(window, nullptr)))
                fatal("cannot create a renderer: %s", SDL_GetError());
        }
    };
    create_renderer();
    fatal_window = window;
    fatal_hook = show_fatal;
    SDL_SetRenderVSync(renderer, 1);

    // the launcher, unless turned off (Shift at startup or --launcher brings it back)
    bool shift = SDL_GetModState() & SDL_KMOD_SHIFT;
    bool have_dump = !s.game_path.empty() && std::filesystem::is_regular_file(s.game_path);
    bool no_launcher = play || std::getenv("YW2_NO_LAUNCHER") != nullptr; // --play, unattended test runs
    bool launcher = !no_launcher && (s.show_launcher || force_launcher || shift || !have_dump);
    for (;;) { // until a dump this executable plays is chosen
        if (launcher && !run_launcher(window, renderer, gpu_description)) {
            hle::fs::flush_all();
            flush_audio();
            std::fflush(nullptr);
            std::_Exit(0);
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

    float disp_aspect = 16.0f / 9.0f, disp_hz = 60.0f;
    display_metrics(window, disp_aspect, disp_hz);
    const std::filesystem::path ie_cfg_path =
        resolve_ie3_config_path(program_id, platform::config_path(), platform::data_dir(), platform::ie_recomp_mode());
    if (!ie_cfg_path.empty()) {
        s.load_ie_config(ie_cfg_path, title, disp_aspect, disp_hz);
    }
    ui::set_language_code(s.ui_language);

    if (s.gpu_renderer != (device != nullptr) || s.video_api != created_api) { // changed in launcher or IE config
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
        if (device) SDL_DestroyGPUDevice(device), device = nullptr;
        create_renderer();
    }
    if (device && !pica::gpu::init(device)) LOG("GPU renderer unavailable; drawing on the CPU");

    // apply the settings
    bool hw_vsync = s.vsync && SDL_SetRenderVSync(renderer, 1);
    if (!hw_vsync) SDL_SetRenderVSync(renderer, 0);
    SDL_SetWindowFullscreen(window, s.fullscreen); // the game's own choice, whatever the launcher was
    pica::set_widescreen_margin(s.widescreen_margin);
    pica::set_resolution_scale(s.resolution_auto ? pica::AutoResolution::kStartScale : s.resolution);
    pica::set_hud_scale(float(s.hud_size) / 100.0f);
    pica::set_camera_zoom(float(s.camera_zoom) / 100.0f);
    pica::set_frame_interpolation(s.frame_interpolation && s.fps_cap != 30);
    bool ai = s.ai_upscale;
    if (const char *e = std::getenv("YW2_AI_UPSCALE")) ai = std::atoi(e) != 0; // test override
    upscale::configure(ai && pica::gpu::active(), s.ai_upscale_factor);
    if (const char *e = std::getenv("YW2_INTERP")) pica::set_frame_interpolation(std::atoi(e) != 0);
    if (const char *e = std::getenv("YW2_ZOOM")) pica::set_camera_zoom(float(std::atoi(e)) / 100.0f);
    if (const char *e = std::getenv("YW2_HUD")) pica::set_hud_scale(float(std::atoi(e)) / 100.0f);
    const bool env_scale_override = std::getenv("YW2_SCALE") != nullptr;
    if (const char *e = std::getenv("YW2_SCALE")) pica::set_resolution_scale(std::atoi(e)); // test overrides
    if (const char *e = std::getenv("YW2_WIDESCREEN")) pica::set_widescreen(std::atoi(e) != 0);
    open_audio();
    bool window_focused = true;
    {
        std::lock_guard lk(audio_lock);
        if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, window_focused));
    }
    layout.game = game_id;
    layout.update();
    SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), SDL_LOGICAL_PRESENTATION_LETTERBOX);
    const char *rname = SDL_GetRendererName(renderer);
    LOG("window: %s renderer, %.2fx scale, fps_cap=%d", rname ? rname : "default", double(scale), s.fps_cap);
    // a line of text over the game for a moment (F5 says which layout it chose)
    std::string message;
    uint64_t message_until = 0;
    auto show_message = [&](std::string text) { message = std::move(text), message_until = SDL_GetTicks() + 2500; };
    // applies a layout change without touching disk; relayout() also persists explicit user edits
    auto apply_layout = [&] {
        float old_h = layout.h;
        layout.update();
        SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), SDL_LOGICAL_PRESENTATION_LETTERBOX);
        if (old_h != layout.h && !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) {
            int ww, wh;
            SDL_GetWindowSize(window, &ww, &wh);
            SDL_SetWindowSize(window, ww, int(float(ww) * layout.h / layout.w));
        }
    };
    auto relayout = [&] {
        apply_layout();
        s.save();
    };
    apply_layout();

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
    std::vector<SDL_GPUTexture *> pending_retire;
    auto gpu_texture = [&](SDL_GPUTexture *t, int w, int h) -> SDL_Texture * {
        Wrapped &wr = wrapped[t];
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
            tex = SDL_CreateTextureWithProperties(renderer, p);
            SDL_DestroyProperties(p);
            if (!tex) {
                LOG("cannot show a GPU frame: %s", SDL_GetError());
                wrapped.erase(t);
                return nullptr;
            }
            SDL_SetTextureScaleMode(tex, scale_mode());
        }
        return tex;
    };

    SDL_Texture *lcd_mask = nullptr;
    uint64_t next_present_ns = 0;
    uint64_t last_present_ns = 0;
    bool pip_dragging = false;
    float pip_grab_x = 0.0f, pip_grab_y = 0.0f;

    pica::AutoResolution auto_res;
    bool auto_res_configured = false;
    uint64_t auto_prev_present_ns = 0;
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
                const int fixed_s = pica::AutoResolution::kStartScale;
                pica::set_resolution_scale(fixed_s);
                pause_menu::set_auto_resolution_scale(fixed_s);
            } else {
                const uint64_t now_ns = SDL_GetTicksNS();
                if (!auto_res_configured) {
                    const int start_s = is_startup ? pica::AutoResolution::kStartScale : pica::resolution_scale();
                    auto_res.configure(now_ns, start_s);
                    auto_res_configured = true;
                    (void)pica::take_frame_timing();
                    LOG("video: 3D resolution: auto, starting at x%d", auto_res.scale());
                } else {
                    auto_res.restart(now_ns);
                    (void)pica::take_frame_timing();
                }
                pica::set_resolution_scale(auto_res.scale());
                pause_menu::set_auto_resolution_scale(auto_res.scale());
            }
        } else {
            auto_res_configured = false;
            pica::set_resolution_scale(s.resolution);
            pause_menu::set_auto_resolution_scale(0);
        }
    };

    // Always-on Discord Rich Presence and IE Recomp in-game pause menu
    discord::start(title, known && known->version && *known->version ? known->version : "IE Recomp");
    pause_menu::Callbacks menu_cb;
    menu_cb.on_display_changed = [&] {
        display_metrics(window, disp_aspect, disp_hz);
        s.sync_effective_display(disp_aspect, disp_hz);
        SDL_SetWindowFullscreen(window, s.fullscreen);
        hw_vsync = s.vsync && SDL_SetRenderVSync(renderer, 1);
        if (!hw_vsync) SDL_SetRenderVSync(renderer, 0);
        next_present_ns = 0;
        last_present_ns = 0;
        pica::set_widescreen_margin(s.widescreen_margin);
        apply_resolution_setting(false);
        pica::set_hud_scale(float(s.hud_size) / 100.0f);
        pica::set_camera_zoom(float(s.camera_zoom) / 100.0f);
        pica::set_frame_interpolation(s.frame_interpolation && s.fps_cap != 30);
        SDL_ScaleMode sm = scale_mode();
        for (int i = 0; i < 2; i++)
            if (textures[i]) SDL_SetTextureScaleMode(textures[i], sm);
        for (auto &[k, wr] : wrapped)
            if (wr.tex) SDL_SetTextureScaleMode(wr.tex, sm);
        if (s.filter != FILTER_LCD && lcd_mask) {
            SDL_DestroyTexture(lcd_mask);
            lcd_mask = nullptr;
        }
        apply_layout();
        s.save();
    };
    menu_cb.on_audio_changed = [&] {
        std::lock_guard lk(audio_lock);
        audio_mono = s.mono;
        const int new_lat = std::clamp(s.audio_latency, 0, 2);
        if (new_lat != audio_latency_setting) {
            audio_latency_setting = new_lat;
            audio_pacer.reset_target(audio::AudioPacer::target_for_latency(new_lat, AUDIO_RATE));
            fit_audio_device_locked();
        }
        if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, window_focused));
    };
    menu_cb.on_language_changed = [&] { discord::refresh_language(); };
    pause_menu::init(window, renderer, title, menu_cb);
    pause_menu::set_active_renderer(!gpu_description.empty()
                                        ? ("SDL_GPU (" + gpu_description + ")")
                                        : (rname ? std::string(rname) : std::string()));
    apply_resolution_setting(true);

    bool paused = false;
    bool ff_toggle = false;
    bool ff_active = false;
    uint64_t ff_present_counter = 0;
    uint64_t ff_last_present_ns = 0;
    auto set_game_paused = [&](bool p) {
        if (paused == p) return;
        paused = p;
        pip_dragging = false;
        next_present_ns = 0;
        last_present_ns = 0;
        auto_prev_present_ns = 0;
        if (auto_res_configured) auto_res.restart(SDL_GetTicksNS());
        if (p) {
            kernel::set_speed(1);
            if (ff_active) {
                ff_active = false;
                ff_present_counter = 0;
                SDL_SetWindowTitle(window, title.c_str());
            }
        }
        kernel::set_paused(p);
        pause_menu::set_open(p);
        discord::set_paused(p);
        {
            std::lock_guard lk(audio_lock);
            if (p) {
                audio_fast_forward = false;
                audio_paused = true;
                fade_out_audio_locked();
            } else {
                if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, window_focused));
                audio_paused = false;
                restart_audio_locked();
            }
        }
        if (p) {
            std::lock_guard lk(input_lock);
            current_input = {};
        }
    };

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

    uint64_t last_scene = 0;
    Context candidate = CTX_OTHER;
    int candidate_frames = 0;

    std::vector<SDL_Gamepad *> pads;
    int count = 0; // controllers already connected (the launcher consumed their "added" events)
    if (SDL_JoystickID *ids = SDL_GetGamepads(&count)) {
        for (int j = 0; j < count; j++)
            if (SDL_Gamepad *g = SDL_OpenGamepad(ids[j])) {
                pads.push_back(g);
                pause_menu::set_connected_gamepad_type(SDL_GetGamepadType(g));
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
    auto handle_unpaused_pad_shortcut = [&](int code) {
        if (matches_shortcut_pad(s, SC_SWAP_SCREENS, code))
            s.swap_screens = !s.swap_screens, relayout();
        if (matches_shortcut_pad(s, SC_FULLSCREEN, code)) {
            s.fullscreen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
            SDL_SetWindowFullscreen(window, s.fullscreen);
            s.save();
        }
        if (matches_shortcut_pad(s, SC_SCREENSHOT, code)) capture_requested = true;
        if (matches_shortcut_pad(s, SC_FAST_FORWARD_TOGGLE, code)) ff_toggle = !ff_toggle;
    };

    // Mouse right-drag, scroll-wheel resize, and double-click reset for the PiP small screen.
    auto handle_pip_mouse = [&](const SDL_Event &ev) -> bool {
        if (!layout.has_pip()) {
            pip_dragging = false;
            return false;
        }
        const int small_idx = layout.pip_screen();
        const SDL_FRect small = layout.rect[small_idx];
        const float small_native_w = (small_idx == 0) ? layout.top_width : float(BOTTOM_WIDTH);
        float lx = 0.0f, ly = 0.0f;
        switch (ev.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            SDL_RenderCoordinatesFromWindow(renderer, ev.button.x, ev.button.y, &lx, &ly);
            if (!point_in_rect(small, lx, ly)) return false;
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
                apply_layout();
                s.save();
                LOG("pip: small screen back at its default place and size");
                return true;
            }
            if (!pip_has_custom_placement(s)) {
                s.pip_size = std::clamp(int(std::lround(small.h / std::max(1.0f, layout.h) * 100.0f)), 10, 60);
            }
            pip_dragging = true;
            pip_grab_x = lx - small.x;
            pip_grab_y = ly - small.y;
            return true;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if (!pip_dragging) return false;
            SDL_RenderCoordinatesFromWindow(renderer, ev.motion.x, ev.motion.y, &lx, &ly);
            s.pip_spot = "custom";
            s.pip_x = std::clamp((lx - pip_grab_x) / std::max(1.0f, layout.w) * 100.0f, 0.0f, 100.0f);
            s.pip_y = std::clamp((ly - pip_grab_y) / std::max(1.0f, layout.h) * 100.0f, 0.0f, 100.0f);
            apply_layout();
            return true;
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (!pip_dragging) return false;
            if (ev.button.button != SDL_BUTTON_RIGHT && ev.button.button != SDL_BUTTON_LEFT) return true;
            pip_dragging = false;
            const SDL_FRect cur = layout.rect[small_idx];
            const float reach = std::min(layout.w, layout.h) * 0.06f;
            s.pip_spot = "custom";
            for (int i = 0; i < int(std::size(kPipSpots)); ++i) {
                const SDL_FRect at = pip_rect_for_spot(i, layout.w, layout.h, small_native_w, float(SCREEN_HEIGHT), s.pip_size);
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
            if (!point_in_rect(small, lx, ly) || ev.wheel.y == 0.0f) return false;
            if (!pip_has_custom_placement(s)) {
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

    main_loop_active.store(true, std::memory_order_release);
    for (;;) {
        handle_pending_fatal();
        const uint64_t frame_start_ns = SDL_GetTicksNS();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            pause_menu::track_input_device(e);
            if (e.type == SDL_EVENT_QUIT) {
                main_loop_active.store(false, std::memory_order_release);
                kernel::set_speed(1);
                if (lcd_mask) SDL_DestroyTexture(lcd_mask), lcd_mask = nullptr;
                pause_menu::shutdown();
                hle::fs::flush_all();
                flush_audio();
                std::fflush(nullptr);
                std::_Exit(0);
            }
            if (e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) {
                display_metrics(window, disp_aspect, disp_hz);
                s.sync_effective_display(disp_aspect, disp_hz);
                pica::set_widescreen_margin(s.widescreen_margin);
                hw_vsync = s.vsync && SDL_SetRenderVSync(renderer, 1);
                if (!hw_vsync) SDL_SetRenderVSync(renderer, 0);
                next_present_ns = 0;
                last_present_ns = 0;
                auto_prev_present_ns = 0;
                if (auto_res_configured) auto_res.restart(SDL_GetTicksNS());
                apply_layout();
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
                if (std::none_of(pads.begin(), pads.end(),
                                 [&](SDL_Gamepad *g) { return SDL_GetGamepadID(g) == e.gdevice.which; }))
                    if (SDL_Gamepad *g = SDL_OpenGamepad(e.gdevice.which)) {
                        pads.push_back(g);
                        pause_menu::set_connected_gamepad_type(SDL_GetGamepadType(g));
                    }
                if (paused) pause_menu::handle_event(e);
                continue;
            }
            if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                axis_shortcut_down.erase(e.gdevice.which);
                std::erase_if(pads, [&](SDL_Gamepad *g) {
                    if (SDL_GetGamepadID(g) != e.gdevice.which) return false;
                    SDL_CloseGamepad(g);
                    return true;
                });
                if (!pads.empty()) pause_menu::set_connected_gamepad_type(SDL_GetGamepadType(pads.front()));
                if (paused) pause_menu::handle_event(e);
                continue;
            }
            if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                window_focused = false;
                pip_dragging = false;
                auto_prev_present_ns = 0;
                if (auto_res_configured) auto_res.restart(SDL_GetTicksNS());
                {
                    std::lock_guard lk(audio_lock);
                    if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, window_focused));
                }
                if (paused) pause_menu::handle_event(e);
                continue;
            }
            if (e.type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED && !e.adevice.recording) {
                std::lock_guard lk(audio_lock);
                if (audio_stream && e.adevice.which == SDL_GetAudioStreamDevice(audio_stream))
                    fit_audio_device_locked();
                continue;
            }
            if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                window_focused = true;
                auto_prev_present_ns = 0;
                if (auto_res_configured) auto_res.restart(SDL_GetTicksNS());
                {
                    std::lock_guard lk(audio_lock);
                    if (audio_stream) SDL_SetAudioStreamGain(audio_stream, audio_effective_gain(s, window_focused));
                }
                if (paused) pause_menu::handle_event(e);
                continue;
            }

            // Rising-edge detection for analog triggers and sticks bound to shortcuts
            int axis_shortcut = PAD_NONE;
            if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) axis_shortcut = poll_axis_shortcut(e.gaxis);

            if (!pause_menu::is_capturing_binding()) {
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
                    matches_shortcut_key(s, SC_MENU, int(e.key.scancode))) {
                    set_game_paused(!paused);
                    continue;
                }
                if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                    matches_shortcut_pad(s, SC_MENU, int(e.gbutton.button))) {
                    set_game_paused(!paused);
                    continue;
                }
                if (axis_shortcut != PAD_NONE && matches_shortcut_pad(s, SC_MENU, axis_shortcut)) {
                    set_game_paused(!paused);
                    continue;
                }
            }

            if (paused) {
                pause_menu::handle_event(e);
                continue;
            }

            if (handle_pip_mouse(e)) continue;

            switch (e.type) {
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (matches_shortcut_key(s, SC_FULLSCREEN, int(e.key.scancode))) {
                    s.fullscreen = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
                    SDL_SetWindowFullscreen(window, s.fullscreen);
                    s.save();
                }
                if (!(e.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) &&
                    matches_shortcut_key(s, SC_FAST_FORWARD_TOGGLE, int(e.key.scancode)))
                    ff_toggle = !ff_toggle;
                if (matches_shortcut_key(s, SC_SWAP_SCREENS, int(e.key.scancode)) ||
                    (clockwork_debug_keys && e.key.scancode == SDL_SCANCODE_TAB))
                    s.swap_screens = !s.swap_screens, relayout();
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
                if (clockwork_debug_keys) {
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
                        s.widescreen_margin = s.widescreen ? 14 : 0;
                        pica::set_widescreen_margin(s.widescreen_margin);
                        s.save();
                    }
                }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                handle_unpaused_pad_shortcut(int(e.gbutton.button));
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (axis_shortcut != PAD_NONE) handle_unpaused_pad_shortcut(axis_shortcut);
                break;
            default: break;
            }
        }

        // smart layout: follow what the game shows, once it has shown it for a few frames
        if (!paused && s.single_screen && s.smart_layout) {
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
            for (SDL_Gamepad *g : pads) in.buttons |= gamepad_buttons(g, in.circle_x, in.circle_y);
            float mx, my, lx, ly;
            if (!pip_dragging && (SDL_GetMouseState(&mx, &my) & SDL_BUTTON_LMASK)) {
                SDL_RenderCoordinatesFromWindow(renderer, mx, my, &lx, &ly);
                float tx, ty;
                if (layout.touch_at(lx, ly, tx, ty)) {
                    in.touching = true;
                    in.touch_x = uint16_t(tx), in.touch_y = uint16_t(ty);
                }
            }
            {
                std::lock_guard lk(input_lock);
                current_input = in;
            }
        }

        // Fast-forward (hold R2 / Tab or toggle F2): smoothly accelerate presentation pacing
        // while skipping intermediate presents and cleanly fading/muting audio via AudioPacer.
        const int ff_speed = clamp_fast_forward_speed(s.fast_forward_speed);
        auto is_ff_held = [&]() -> bool {
            if (!window_focused) return false;
            const SDL_Keymod mods = SDL_GetModState();
            if (!(mods & (SDL_KMOD_ALT | SDL_KMOD_GUI))) {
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
        const bool want_ff = !paused && (ff_toggle || is_ff_held());
        if (want_ff != ff_active) {
            ff_active = want_ff;
            ff_present_counter = 0;
            ff_last_present_ns = frame_start_ns;
            next_present_ns = 0;
            last_present_ns = 0;
            auto_prev_present_ns = 0;
            if (auto_res_configured) auto_res.restart(SDL_GetTicksNS());
            kernel::set_speed(ff_active ? ff_speed : 1);
            SDL_SetWindowTitle(window, (ff_active ? (title + ui::L(" [>> fast forward]")) : title).c_str());
            {
                std::lock_guard lk(audio_lock);
                audio_fast_forward = ff_active;
                if (ff_active) {
                    fade_out_audio_locked();
                } else if (!audio_paused) {
                    restart_audio_locked();
                }
            }
        } else if (ff_active && kernel::speed() != ff_speed) {
            kernel::set_speed(ff_speed);
        }

        // Presentation cap ([video] fps_cap = 30): present at steady 30 FPS while guest timing,
        // audio and input polling continue at full 60 Hz+. Pause menu stays at 60 FPS;
        // fast-forward skips intermediate presents at ff_speed without stalling on VSync.
        constexpr uint64_t kCap60Ns = 16'666'667ull;
        constexpr uint64_t kCap30Ns = 33'333'333ull;
        if (ff_active && !capture_requested && burst_left == 0) {
            const uint64_t now_ns = SDL_GetTicksNS();
            const bool skip_present = (++ff_present_counter % uint64_t(ff_speed) != 0) &&
                                      (now_ns - ff_last_present_ns < 50'000'000ull);
            if (skip_present) {
                const uint64_t slice_ns = hw_vsync ? 1'000'000ull : (kCap60Ns / uint64_t(ff_speed));
                const uint64_t elapsed_ns = now_ns - frame_start_ns;
                if (elapsed_ns < slice_ns) SDL_DelayNS(slice_ns - elapsed_ns);
                continue;
            }
        }
        if (!paused && !ff_active && s.fps_cap == 30 && !capture_requested && burst_left == 0) {
            const uint64_t now_ns = SDL_GetTicksNS();
            bool present_due = true;
            uint64_t rem_ns = 0;
            if (hw_vsync) {
                const uint64_t vblank_ns = 1'000'000'000ull / uint64_t(std::clamp(disp_hz, 30.0f, 240.0f));
                const uint64_t wait_ns = (kCap30Ns > vblank_ns / 2) ? (kCap30Ns - vblank_ns / 2) : (kCap30Ns / 2);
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

        const uint64_t render_start_ns = SDL_GetTicksNS();
        bool need_layout = false;
        {
            std::lock_guard lk(frame_lock);
            for (int i = 0; i < 2; i++) {
                if (!frame_dirty[i]) continue;
                if (gpu_frame[i]) { // shown directly; just track its size for the layout
                    float logical = float(frame_width[i]) * SCREEN_HEIGHT / float(frame_height[i]);
                    if (i == 0 && logical != layout.top_width) layout.top_width = logical, need_layout = true;
                    shown_gpu_raw[i] = gpu_frame[i];
                    shown_gpu[i] = gpu_texture(gpu_frame[i], frame_width[i], frame_height[i]);
                    if (!shown_gpu[i]) shown_gpu_raw[i] = nullptr;
                    frame_dirty[i] = false;
                    continue;
                }
                shown_gpu_raw[i] = nullptr;
                shown_gpu[i] = nullptr;
                if (textures[i]->w != frame_width[i] || textures[i]->h != frame_height[i]) { // new size
                    SDL_DestroyTexture(textures[i]);
                    textures[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                                    frame_width[i], frame_height[i]);
                    if (!textures[i]) fatal("cannot recreate screen texture: %s", SDL_GetError());
                    SDL_SetTextureScaleMode(textures[i], scale_mode());
                }
                // the layout is in native-resolution units. Checked on every frame: a GPU frame of
                // another width may have changed it since this texture was made, and the picture
                // would then be drawn stretched over that width
                if (i == 0) {
                    float logical = float(frame_width[0]) * SCREEN_HEIGHT / float(frame_height[0]);
                    if (logical != layout.top_width) layout.top_width = logical, need_layout = true;
                }
                SDL_UpdateTexture(textures[i], nullptr, frames[i].data(), frame_width[i] * 4);
                frame_dirty[i] = false;
            }
        }
        if (need_layout) apply_layout();
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        for (int i : {layout.first, 1 - layout.first}) {
            if (!layout.shown[i]) continue;
            SDL_Texture *t = shown_gpu[i] ? shown_gpu[i] : textures[i];
            if (!t) continue;
            // the source rect is in native pixels; frames may be rendered larger
            float k = float(t->h) / SCREEN_HEIGHT;
            SDL_FRect src = {layout.src[i].x * k, layout.src[i].y * k, layout.src[i].w * k, layout.src[i].h * k};
            SDL_SetTextureAlphaModFloat(t, layout.alpha[i]);
            SDL_RenderTexture(renderer, t, &src, &layout.rect[i]);
            if (s.filter == FILTER_LCD) overlay_lcd_mask(renderer, lcd_mask, layout.rect[i]);
            if (layout.framed && i != layout.first) { // frame the inset
                SDL_SetRenderDrawColor(renderer, 255, 255, 255, 160);
                SDL_RenderRect(renderer, &layout.rect[i]);
            }
        }
        if (!paused && !message.empty() && SDL_GetTicks() < message_until) { // in logical units, over the bottom edge
            float tw = float(message.size()) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE, th = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
            float x = std::max(2.0f, (layout.w - tw) / 2), y = layout.h - th - 8;
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 10, 30, 70, 210);
            SDL_FRect box{x - 4, y - 3, tw + 8, th + 6};
            SDL_RenderFillRect(renderer, &box);
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_RenderDebugText(renderer, x, y, message.c_str());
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
                SDL_Surface *surface = SDL_RenderReadPixels(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, file.c_str())) LOG("window screenshot %s: %s", file.c_str(), SDL_GetError());
                if (surface) SDL_DestroySurface(surface);
                if (++shots_taken >= count) {
                    kernel::set_speed(1);
                    hle::fs::flush_all();
                    flush_audio();
                    std::fflush(nullptr);
                    std::_Exit(0);
                }
            }
        }
        if (control)
            control.tick(top_frames, [&](const std::string &file) {
                SDL_Surface *surface = SDL_RenderReadPixels(renderer, nullptr);
                if (!surface || !SDL_SavePNG(surface, file.c_str())) LOG("control shot %s: %s", file.c_str(), SDL_GetError());
                if (surface) SDL_DestroySurface(surface);
            }, [&](int screen) {
                std::lock_guard lk(frame_lock);
                return frame_hash(screen);
            });
        if (burst_left > 0) {
            if (SDL_Surface *surface = SDL_RenderReadPixels(renderer, nullptr)) {
                char file[16];
                std::snprintf(file, sizeof file, "%03d.png", 90 - burst_left);
                SDL_SavePNG(surface, (burst_dir / file).string().c_str());
                SDL_DestroySurface(surface);
            }
            if (--burst_left == 0) LOG("captured %s", burst_dir.string().c_str());
        }
        if (capture_requested) { // F12: clean PNG in shots_dir() in IE Recomp mode, or debug dump in Clockwork mode
            capture_requested = false;
            if (platform::ie_recomp_mode() || s.ie_ini_active) {
                auto dir = platform::shots_dir();
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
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
                std::string base = std::string(stem ? stem : "ie3") + "-" + stamp;
                auto file = dir / (base + ".png");
                if (std::filesystem::exists(file, ec))
                    file = dir / (base + "-" + std::to_string(SDL_GetTicks()) + ".png");
                if (SDL_Surface *surface = SDL_RenderReadPixels(renderer, nullptr)) {
                    if (SDL_SavePNG(surface, file.string().c_str()))
                        LOG("screenshot saved to %s", file.string().c_str());
                    SDL_DestroySurface(surface);
                }
            } else {
                auto dir = platform::data_dir() / "captures";
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                std::string name = std::to_string(SDL_GetTicks());
                if (SDL_Surface *surface = SDL_RenderReadPixels(renderer, nullptr)) {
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
        if (paused) {
            SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            pause_menu::Action act = pause_menu::render(window, renderer);
            SDL_SetRenderLogicalPresentation(renderer, int(layout.w), int(layout.h), SDL_LOGICAL_PRESENTATION_LETTERBOX);
            if (act == pause_menu::Action::Resume) {
                set_game_paused(false);
            } else if (act == pause_menu::Action::Restart) {
                main_loop_active.store(false, std::memory_order_release);
                kernel::set_speed(1);
                if (lcd_mask) SDL_DestroyTexture(lcd_mask), lcd_mask = nullptr;
                pause_menu::shutdown();
                hle::fs::flush_all();
                flush_audio();
                if (const char *rc = std::getenv("NTR_RESTART_EXIT_CODE")) {
                    int code = std::atoi(rc);
                    if (code > 0) {
                        std::fflush(nullptr);
                        std::_Exit(code);
                    }
                }
                play_in(clockwork_binary, game_path);
                std::fflush(nullptr);
                std::_Exit(0);
            } else if (act == pause_menu::Action::Quit) {
                main_loop_active.store(false, std::memory_order_release);
                kernel::set_speed(1);
                if (lcd_mask) SDL_DestroyTexture(lcd_mask), lcd_mask = nullptr;
                pause_menu::shutdown();
                hle::fs::flush_all();
                flush_audio();
                std::fflush(nullptr);
                std::_Exit(0);
            }
        }
        const uint64_t pre_present_ns = SDL_GetTicksNS() - render_start_ns;
        SDL_RenderPresent(renderer);
        last_present_ns = SDL_GetTicksNS();
        if (ff_active) ff_last_present_ns = last_present_ns;
        const uint64_t sdl_total_present_ns = last_present_ns - render_start_ns;
        const uint64_t present_elapsed_ns = auto_prev_present_ns ? (last_present_ns - auto_prev_present_ns) : 0;
        auto_prev_present_ns = last_present_ns;
        if (s.resolution_auto && auto_res_configured && !env_scale_override && !kernel::fixed_clock() && !paused &&
            !ff_active && window_focused) {
            const pica::FrameTiming ft = pica::take_frame_timing();
            const uint64_t budget_ns = (s.fps_cap == 30) ? kCap30Ns : kCap60Ns;
            uint64_t work_ns = 0, scaled_ns = 0;
            pica::effective_auto_work_ns(ft.work_ns, ft.scaled_ns, ft.cmd_ns, pre_present_ns, sdl_total_present_ns,
                                         present_elapsed_ns, budget_ns, hw_vsync, work_ns, scaled_ns);
            const int shown_scale = ft.serial != 0 ? ft.scale : pica::resolution_scale();
            const int prev_scale = auto_res.scale();
            if (auto_res.frame(last_present_ns, work_ns, scaled_ns, ft.drew_3d, shown_scale, budget_ns)) {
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
                if (t == shown_gpu_raw[0] || t == shown_gpu_raw[1]) {
                    still_in_use.push_back(t);
                    continue;
                }
                if (auto it = wrapped.find(t); it != wrapped.end()) {
                    if (it->second.tex) SDL_DestroyTexture(it->second.tex);
                    wrapped.erase(it);
                }
                pica::gpu::release_lcd_texture(t);
            }
            pending_retire.swap(still_in_use);
        }
        if (!hw_vsync) {
            if (!paused && !ff_active && s.fps_cap == 30) {
                if (next_present_ns == 0 || last_present_ns > next_present_ns + kCap30Ns * 2)
                    next_present_ns = last_present_ns + kCap30Ns;
                else
                    next_present_ns += kCap30Ns;
            } else {
                const uint64_t target_ns = ff_active ? (kCap60Ns / uint64_t(ff_speed)) : kCap60Ns;
                if (next_present_ns == 0 || last_present_ns > next_present_ns + target_ns * 2)
                    next_present_ns = frame_start_ns + target_ns;
                else
                    next_present_ns += target_ns;
                if (last_present_ns < next_present_ns) SDL_DelayNS(next_present_ns - last_present_ns);
            }
        }
    }
}

} // namespace frontend
