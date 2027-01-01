#include "session.h"

#include "../log.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>

namespace session {
namespace {

namespace fs = std::filesystem;

constexpr size_t kKeptSessions = 20;
constexpr uint64_t kSaveBurstFrames = 60;
constexpr uint64_t kDefaultLogLimit = 16ull << 20;

// the pad's names by bit (frontend::BTN_*); unnamed bits are not recorded
const char *const kPadNames[16] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN",
                                   "R", "L", "X", "Y",      nullptr, nullptr, "ZL", "ZR"};

std::recursive_mutex g_lock;

struct Record {
    Options opt;
    std::string id;
    bool begun = false, started = false, finished = false;
    uint64_t begin_ms = 0;
    std::vector<std::pair<std::string, std::string>> facts;
    uint64_t prev_save_frame = 0;
    int saves = 0, states_saved = 0, states_loaded = 0, slow_seconds = 0, hangs = 0;
    std::string place, logged_place;
};
Record g;

struct Recorder {
    std::FILE *out = nullptr;
    Pad held;
    uint64_t held_from = 0, last = 0;
    bool any = false;
};
Recorder g_rec;

struct Range {
    uint64_t from, to;
    Pad pad;
};
struct Player {
    bool on = false;
    std::vector<Range> ranges;
    size_t next = 0;
};
Player g_play;

uint64_t steady_ms() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

std::string local_time(const char *format) {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    const bool ok = localtime_s(&tm, &now) == 0;
#else
    const bool ok = localtime_r(&now, &tm) != nullptr;
#endif
    char text[32] = "";
    if (!ok || std::strftime(text, sizeof text, format, &tm) == 0) return "0000-00-00_00-00-00";
    return text;
}

fs::path session_file(const char *folder, const std::string &name, const char *ext) {
    return g.opt.logs / folder / (name + ext);
}

std::FILE *open_file(const fs::path &p, const char *mode) {
#ifdef _WIN32
    std::wstring wmode(mode, mode + std::strlen(mode));
    return _wfopen(p.c_str(), wmode.c_str());
#else
    return std::fopen(p.c_str(), mode);
#endif
}

void prune_old_sessions() {
    std::error_code ec;
    std::vector<std::string> logs;
    for (const fs::directory_entry &e : fs::directory_iterator(g.opt.logs / "sessions", ec))
        if (e.path().extension() == ".log") logs.push_back(e.path().stem().string());
    if (logs.size() <= kKeptSessions) return;
    std::sort(logs.begin(), logs.end());
    const std::string cutoff = logs[logs.size() - kKeptSessions];
    std::vector<fs::path> doomed;
    for (const char *folder : {"sessions", "replays"})
        for (const fs::directory_entry &e : fs::directory_iterator(g.opt.logs / folder, ec))
            if (e.path().stem().string() < cutoff) doomed.push_back(e.path());
    for (const fs::path &p : doomed) fs::remove(p, ec);
}

void append_history(const std::string &text) {
    std::FILE *f = open_file(g.opt.logs / "history.txt", "a");
    if (!f) return;
    const std::string when = local_time("%Y-%m-%d %H:%M:%S");
    std::fprintf(f, "%s  %s  %s\n", when.c_str(), g.id.c_str(), text.c_str());
    std::fclose(f);
}

void write_start_line() {
    std::lock_guard lk(g_lock);
    if (g.started || !g.opt.tracked) return;
    g.started = true;
    std::string line = "start  " + g.opt.version;
    for (const auto &f : g.facts) line += "  " + f.first + ": " + f.second;
    LOG("[session] %s", line.c_str());
    append_history(line);
}

void flush_input(uint64_t end) {
    Recorder &r = g_rec;
    if (!r.out || end <= r.held_from) return;
    if (r.held == Pad{}) return;
    std::fprintf(r.out, "%llu-%llu:%s\n", (unsigned long long)r.held_from, (unsigned long long)(end - 1),
                 format_pad(r.held).c_str());
    std::fflush(r.out);
}

// ---- the watchdog ----
std::atomic<uint64_t> g_last_ms{0}; // 0 until the first frame
std::atomic<uint64_t> g_frame{0};
std::function<void()> g_dump;

struct Watchdog {
    std::mutex m;
    std::condition_variable cv;
    bool stop = false;
    std::thread worker;

    void start(uint64_t stall_ms) {
        std::lock_guard lk(m);
        if (worker.joinable()) return;
        stop = false;
        worker = std::thread([this, stall_ms] { run(stall_ms); });
    }
    void shutdown() {
        std::thread t;
        {
            std::lock_guard lk(m);
            stop = true;
            if (worker.joinable() && worker.get_id() != std::this_thread::get_id()) t = std::move(worker);
        }
        cv.notify_all();
        if (t.joinable()) t.join();
    }
    void run(uint64_t stall_ms) {
        bool stalled_before = false;
        const auto tick = std::chrono::milliseconds(std::clamp<uint64_t>(stall_ms / 5, 20, 1000));
        uint64_t looked = steady_ms(), awake = 0;
        std::unique_lock lk(m);
        while (!stop) {
            if (cv.wait_for(lk, tick, [this] { return stop; })) break;
            lk.unlock();
            // This thread did not run either: the computer slept. The frames have a full delay to come back.
            const uint64_t now = steady_ms(), away = now - std::exchange(looked, now);
            if (away > 5000) {
                awake = now;
                LOG("[session] the computer slept, or the program was stopped, for %llu s", (unsigned long long)(away / 1000));
            }
            const uint64_t last = g_last_ms.load(std::memory_order_acquire);
            if (last != 0) {
                const bool stalled = now > std::max(last, awake) + stall_ms;
                if (stalled && !stalled_before) {
                    LOG("[watchdog] no frame for %llu s after frame %llu: the game may be stuck",
                        (unsigned long long)(stall_ms / 1000), (unsigned long long)g_frame.load());
                    if (g_dump) g_dump();
                    std::lock_guard rl(g_lock);
                    g.hangs++;
                } else if (!stalled && stalled_before) {
                    LOG("[watchdog] frames are coming again");
                }
                stalled_before = stalled;
            }
            lk.lock();
        }
    }
    ~Watchdog() { shutdown(); }
};
Watchdog &watchdog() {
    static Watchdog w;
    return w;
}

bool env_set(const char *name, std::string &out) {
    if (const char *v = std::getenv(name)) {
        out = v;
        return true;
    }
    return false;
}

} // namespace

fs::path logs_dir(const fs::path &data) { return (data.empty() ? fs::path(".") : data) / "logs"; }

std::string build_version(const fs::path &exe_dir, const char *built) {
    for (const fs::path &p : {exe_dir / "version.txt", exe_dir.parent_path() / "version.txt"}) {
        std::ifstream in(p);
        std::string line;
        if (!in || !std::getline(in, line)) continue;
        while (!line.empty() && std::isspace(uint8_t(line.back()))) line.pop_back();
        if (!line.empty()) return "v" + line;
    }
    if (built && *built) return std::string("v") + built;
    return "dev";
}

void begin(const Options &o) {
    std::lock_guard lk(g_lock);
    if (g.begun) return;
    g.begun = true;
    g.opt = o;
    if (g.opt.version.empty()) g.opt.version = "dev";
    g.begin_ms = steady_ms();
    std::error_code ec;
    fs::create_directories(g.opt.logs / "sessions", ec);
    const std::string base = local_time("%Y-%m-%d_%H-%M-%S");
    for (int attempt = 1; g.id.empty(); ++attempt) {
        std::string candidate = attempt == 1 ? base : base + "-" + std::to_string(attempt);
        if (!fs::exists(session_file("sessions", candidate, ".log"), ec) &&
            !fs::exists(session_file("replays", candidate, ".txt"), ec))
            g.id = candidate;
    }
    uint64_t limit = kDefaultLogLimit;
    if (const char *e = std::getenv("NTR_LOG_MAX_BYTES"); e && *e >= '0' && *e <= '9') {
        char *end = nullptr;
        const unsigned long long v = std::strtoull(e, &end, 10);
        if (end && *end == '\0' && v > 0) limit = v;
    }
    std::string custom;
    if (env_set("NTR_LOG_FILE", custom)) {
        if (custom.empty()) log_cfg::discard_file();
        else log_cfg::open_file(fs::path(custom), limit);
    } else {
        log_cfg::open_file(session_file("sessions", g.id, ".log"), limit);
        prune_old_sessions();
    }
    if (g.opt.tracked) info("mods", "none");
    if (g.opt.record) {
        fs::create_directories(g.opt.logs / "replays", ec);
        g_rec.out = open_file(session_file("replays", g.id, ".txt"), "w");
        if (g_rec.out) {
            const std::string shown = "logs/replays/" + g.id;
            std::fprintf(g_rec.out, "# Session recording (input per HID update, 60 a second).\n");
            std::fprintf(g_rec.out,
                         "# Replay: copy the initial save listed below into the save folder of a spare data folder, then\n"
                         "#   NTR_REPLAY=%s.txt clockwork --play --data-dir <that folder> <dump>\n",
                         shown.c_str());
            std::fprintf(g_rec.out, "# clock %s\n", local_time("%Y-%m-%d %H:%M:%S").c_str());
            std::fflush(g_rec.out);
        }
    }
    if (g.opt.watchdog) watchdog().start(g.opt.stall_ms);
}

const std::string &id() { return g.id; }

void info(const std::string &key, const std::string &value) {
    std::lock_guard lk(g_lock);
    auto it = std::find_if(g.facts.begin(), g.facts.end(), [&](const auto &f) { return f.first == key; });
    if (it != g.facts.end()) it->second = value;
    else g.facts.emplace_back(key, value);
}

void frame(uint64_t game_frame) {
    g_frame.store(game_frame, std::memory_order_release);
    g_last_ms.store(steady_ms(), std::memory_order_release);
    log_cfg::set_frame(game_frame);
    if (g.opt.tracked && !g.started) write_start_line();
}

void idle() {
    if (g_last_ms.load(std::memory_order_acquire) != 0) g_last_ms.store(steady_ms(), std::memory_order_release);
}

void event(const char *fmt, ...) {
    char text[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    LOG("[session] %s", text);
}

void game_saved() {
    std::lock_guard lk(g_lock);
    const uint64_t f = g_frame.load(std::memory_order_acquire);
    const bool continuing = g.saves != 0 && f - g.prev_save_frame < kSaveBurstFrames;
    g.prev_save_frame = f;
    if (continuing) return;
    g.saves++;
    event("the game saved (%d this session)", g.saves);
}

void savestate(bool saved, int slot) {
    std::lock_guard lk(g_lock);
    if (saved) {
        g.states_saved++;
        event("savestate saved to slot %d", slot);
        return;
    }
    g.states_loaded++;
    event("savestate loaded from slot %d (the input recording ends here)", slot);
    replay_finish("a savestate was loaded");
}

void slow_second() {
    std::lock_guard lk(g_lock);
    g.slow_seconds++;
}

void place(const std::string &where) {
    std::lock_guard lk(g_lock);
    if (where == g.place) return;
    g.place = where;
    if (where.empty() || where == g.logged_place) return; // a blank between two of the same
    g.logged_place = where;
    event("screen: %s", where.c_str());
}

namespace {
// the end line's text, after "[session] " (g_lock held)
std::string end_text(const char *reason) {
    const uint64_t secs = (steady_ms() - g.begin_ms) / 1000;
    char text[1024];
    int n = std::snprintf(text, sizeof text, "end  %lluh%02llum%02llus  %llu frames  reason: %s  game saves: %d",
                          (unsigned long long)(secs / 3600), (unsigned long long)(secs / 60 % 60),
                          (unsigned long long)(secs % 60), (unsigned long long)g_frame.load(), reason, g.saves);
    auto add = [&](const char *fmt, auto... args) {
        if (n >= 0 && size_t(n) < sizeof text) n += std::snprintf(text + n, sizeof text - size_t(n), fmt, args...);
    };
    if (g.states_saved || g.states_loaded) add("  savestates: %d saved, %d loaded", g.states_saved, g.states_loaded);
    if (g.slow_seconds) add("  seconds with FPS drops: %d", g.slow_seconds);
    if (g.hangs) add("  hangs: %d", g.hangs);
    add("  last screen: %s", g.logged_place.empty() ? "none" : g.logged_place.c_str());
    return text;
}
} // namespace

void end(const char *reason) {
    {
        std::lock_guard lk(g_lock);
        if (!g.begun || g.finished) return;
        g.finished = true;
    }
    watchdog().shutdown();
    std::lock_guard lk(g_lock);
    replay_finish(nullptr);
    if (!g.opt.tracked) return;
    if (!g.started) write_start_line();
    const std::string text = end_text(reason);
    LOG("[session] %s", text.c_str());
    append_history(text);
}

void crashed() {
    // the faulting thread may hold the lock (it is recursive: then this goes on) or another thread
    // may (wait a little, then give up rather than hang the report)
    std::unique_lock lk(g_lock, std::defer_lock);
    for (int i = 0; i < 50 && !lk.try_lock(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!lk.owns_lock() || !g.begun || g.finished || !g.opt.tracked) return;
    g.finished = true;
    if (!g.started) {
        g.started = true;
        std::string line = "[session] start  " + g.opt.version;
        for (const auto &f : g.facts) line += "  " + f.first + ": " + f.second;
        log_cfg::line_nowait(line.c_str());
        append_history(line.substr(10));
    }
    const std::string text = end_text("crashed");
    log_cfg::line_nowait(("[session] " + text).c_str());
    append_history(text);
}

void set_dump(std::function<void()> dump) { g_dump = std::move(dump); }

void stop_watchdog() { watchdog().shutdown(); }

// ---- recording ----

std::string format_pad(const Pad &p) {
    std::string out;
    auto add = [&](const std::string &s) {
        if (!out.empty()) out += '+';
        out += s;
    };
    for (int bit = 0; bit < 16; bit++)
        if ((p.buttons & (1u << bit)) && kPadNames[bit]) add(kPadNames[bit]);
    if (p.circle_x || p.circle_y) add("CIRCLE@" + std::to_string(p.circle_x) + "," + std::to_string(p.circle_y));
    if (p.touching) add("TOUCH@" + std::to_string(p.touch_x + p.touch_beside) + "," + std::to_string(p.touch_y));
    if (p.command) add("COMMAND@" + std::to_string(p.command));
    return out;
}

bool parse_range(const std::string &line, uint64_t &from, uint64_t &to, Pad &pad) {
    pad = {};
    unsigned long long a = 0, b = 0;
    int used = 0;
    if (std::sscanf(line.c_str(), "%llu-%llu:%n", &a, &b, &used) != 2 || used == 0 || b < a) return false;
    from = a, to = b;
    std::string rest = line.substr(size_t(used));
    while (!rest.empty() && std::isspace(uint8_t(rest.back()))) rest.pop_back();
    size_t pos = 0;
    while (pos <= rest.size()) {
        size_t end = rest.find('+', pos);
        if (end == std::string::npos) end = rest.size();
        const std::string item = rest.substr(pos, end - pos);
        pos = end + 1;
        if (item.empty()) continue;
        int x = 0, y = 0;
        if (item.rfind("CIRCLE@", 0) == 0) {
            if (std::sscanf(item.c_str() + 7, "%d,%d", &x, &y) != 2) return false;
            pad.circle_x = int16_t(std::clamp(x, -32768, 32767)), pad.circle_y = int16_t(std::clamp(y, -32768, 32767));
            continue;
        }
        if (item.rfind("TOUCH@", 0) == 0) {
            if (std::sscanf(item.c_str() + 6, "%d,%d", &x, &y) != 2) return false;
            pad.touching = true, pad.touch_x = uint16_t(std::clamp(x, 0, 319)), pad.touch_y = uint16_t(std::clamp(y, 0, 239));
            pad.touch_beside = int16_t(std::clamp(x - pad.touch_x, -120, 120)); // in widescreen
            continue;
        }
        if (item.rfind("COMMAND@", 0) == 0) {
            if (std::sscanf(item.c_str() + 8, "%d", &x) != 1) return false;
            pad.command = uint8_t(std::clamp(x, 0, 10)); // game::match_view::kMostCommands
            continue;
        }
        bool known = false;
        for (int bit = 0; bit < 16; bit++)
            if (kPadNames[bit] && item == kPadNames[bit]) pad.buttons |= 1u << bit, known = true;
        if (!known) return false;
    }
    return true;
}

void replay_initial_save(const fs::path &save) {
    std::lock_guard lk(g_lock);
    if (!g_rec.out) return;
    std::error_code ec;
    if (save.empty() || !fs::is_regular_file(save, ec)) {
        std::fprintf(g_rec.out, "# save none (new game)\n");
    } else if (save.filename() == "game.ie4") {
        // GO stores its header and player state separately. A recording needs both, never just one.
        const auto head = save.parent_path() / "head.ie4";
        const auto head_copy = session_file("replays", g.id, ".head-ie4");
        const auto game_copy = session_file("replays", g.id, ".game-ie4");
        const bool head_ok = fs::is_regular_file(head, ec) && !ec &&
                             fs::copy_file(head, head_copy, fs::copy_options::none, ec) && !ec;
        const bool game_ok = head_ok && fs::copy_file(save, game_copy, fs::copy_options::none, ec) && !ec;
        if (head_ok && game_ok) {
            std::fprintf(g_rec.out, "# save %s.head-ie4 as head.ie4 and %s.game-ie4 as game.ie4\n", g.id.c_str(), g.id.c_str());
        } else {
            // Do not present an incomplete pair as a replayable save, or touch a pre-existing copy.
            if (head_ok) fs::remove(head_copy, ec);
            std::fprintf(g_rec.out, "# initial save pair could not be copied\n");
        }
    } else {
        std::fprintf(g_rec.out, "# save %s.sav (the game's %s)\n", g.id.c_str(), save.filename().string().c_str());
        fs::copy_file(save, session_file("replays", g.id, ".sav"), fs::copy_options::overwrite_existing, ec);
    }
    std::fflush(g_rec.out);
}

void replay_record(uint64_t sample, const Pad &pad) {
    std::lock_guard lk(g_lock);
    Recorder &r = g_rec;
    if (!r.out) return;
    r.last = sample;
    if (r.any && pad == r.held) return;
    flush_input(sample);
    r.held = pad;
    r.held_from = sample;
    r.any = true;
}

void replay_finish(const char *why) {
    std::lock_guard lk(g_lock);
    Recorder &r = g_rec;
    if (!r.out) return;
    flush_input(r.last + 1);
    if (why) std::fprintf(r.out, "# ends here: %s\n", why);
    std::fclose(r.out);
    r.out = nullptr;
}

bool recording() { return g_rec.out != nullptr; }

bool load_recording(const fs::path &path) {
    std::ifstream in(path);
    if (!in) return false;
    g_play = {};
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        Range r{};
        if (parse_range(line, r.from, r.to, r.pad)) g_play.ranges.push_back(r);
    }
    std::sort(g_play.ranges.begin(), g_play.ranges.end(), [](const Range &a, const Range &b) { return a.from < b.from; });
    g_play.on = true;
    return true;
}

bool playing() { return g_play.on; }

Pad played(uint64_t sample) {
    Player &p = g_play;
    while (p.next < p.ranges.size() && p.ranges[p.next].to < sample) p.next++;
    if (p.next < p.ranges.size() && p.ranges[p.next].from <= sample) return p.ranges[p.next].pad;
    return {};
}

void reset_for_test() {
    watchdog().shutdown();
    std::lock_guard lk(g_lock);
    if (g_rec.out) std::fclose(g_rec.out);
    g_rec = {};
    g_play = {};
    g = {};
    g_last_ms = 0;
    g_frame = 0;
    g_dump = nullptr;
    log_cfg::reset_file_for_test();
}

} // namespace session
