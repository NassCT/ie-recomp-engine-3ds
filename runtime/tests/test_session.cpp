// Session logs, history and input recordings (frontend/session.h), in the DS engine's formats.
#include "frontend/session.h"
#include "log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace {
int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

std::string read_all(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    // the recording and the history are text files, as on the DS engine: CRLF on Windows
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

bool contains(const std::string &hay, const std::string &needle) { return hay.find(needle) != std::string::npos; }

fs::path fresh_dir(const char *name) {
    fs::path d = fs::temp_directory_path() / (std::string("ie3_test_session_") + name + "_" + std::to_string(std::rand()));
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

void test_parse_and_format() {
    session::Pad p;
    p.buttons = 1u << 0 | 1u << 6 | 1u << 15; // A, UP, ZR
    p.circle_x = -156, p.circle_y = 40;
    p.touching = true, p.touch_x = 160, p.touch_y = 120;
    p.command = 3;
    const std::string text = session::format_pad(p);
    check(text == "A+UP+ZR+CIRCLE@-156,40+TOUCH@160,120+COMMAND@3", "format_pad");
    uint64_t from = 0, to = 0;
    session::Pad back;
    check(session::parse_range("12-30:" + text, from, to, back), "parse_range ok");
    check(from == 12 && to == 30 && back == p, "parse_range round trip");
    // beside the 4:3 area, in widescreen
    p.touch_x = 0, p.touch_beside = -40;
    check(session::format_pad(p).find("TOUCH@-40,120") != std::string::npos, "format_pad beside the left edge");
    check(session::parse_range("1-2:" + session::format_pad(p), from, to, back) && back == p, "round trip on the left");
    p.touch_x = 319, p.touch_beside = 50;
    check(session::parse_range("1-2:" + session::format_pad(p), from, to, back) && back == p, "round trip on the right");
    check(!session::parse_range("30-12:A", from, to, back), "reversed range refused");
    check(!session::parse_range("1-2:JUMP", from, to, back), "unknown name refused");
}

void test_go_initial_save_pair() {
    // These are synthetic bytes, not game data. Both pieces, with the original names in the replay,
    // must survive for playback from a separate save directory.
    session::reset_for_test();
    const fs::path data = fresh_dir("go-save-pair");
    fs::create_directories(data);
    const auto head = data / "head.ie4", game = data / "game.ie4";
    std::ofstream(head, std::ios::binary) << "HEAD";
    std::ofstream(game, std::ios::binary) << "GAME";
    session::Options o;
    o.logs = session::logs_dir(data);
    o.record = true;
    session::begin(o);
    session::replay_initial_save(game);
    session::end("test complete");
    const auto id = session::id();
    const auto folder = o.logs / "replays";
    check(read_all(folder / (id + ".head-ie4")) == "HEAD", "GO header copied");
    check(read_all(folder / (id + ".game-ie4")) == "GAME", "GO gameplay file copied");
    check(contains(read_all(folder / (id + ".txt")), "# save " + id + ".head-ie4 as head.ie4 and " + id + ".game-ie4 as game.ie4"), "GO replay names both files");
    session::reset_for_test();
    // An orphan gameplay file is not a complete replay snapshot.
    const auto incomplete = data / "incomplete";
    fs::create_directories(incomplete);
    std::ofstream(incomplete / "game.ie4", std::ios::binary) << "GAME";
    o.logs = session::logs_dir(incomplete);
    session::begin(o);
    session::replay_initial_save(incomplete / "game.ie4");
    session::end("test complete");
    const auto incomplete_id = session::id();
    const auto incomplete_folder = o.logs / "replays";
    check(!fs::exists(incomplete_folder / (incomplete_id + ".head-ie4")), "no orphan GO header copy");
    check(!fs::exists(incomplete_folder / (incomplete_id + ".game-ie4")), "no orphan GO gameplay copy");
    check(contains(read_all(incomplete_folder / (incomplete_id + ".txt")), "# initial save pair could not be copied"), "incomplete pair not marked replayable");
    session::reset_for_test();
    fs::remove_all(data);
}

void test_session_files() {
    session::reset_for_test();
    const fs::path data = fresh_dir("files");
    const fs::path logs = session::logs_dir(data);
    // 25 older sessions: only the 20 newest stay, this one included
    fs::create_directories(logs / "sessions");
    fs::create_directories(logs / "replays");
    for (int i = 0; i < 25; i++) {
        char name[64];
        std::snprintf(name, sizeof name, "2000-01-01_00-00-%02d", i);
        std::ofstream(logs / "sessions" / (std::string(name) + ".log")) << "old\n";
        std::ofstream(logs / "replays" / (std::string(name) + ".txt")) << "old\n";
    }
    const fs::path save = data / "ina3O_save.dat";
    std::ofstream(save, std::ios::binary) << "SAVE";

    LOG("before the session: kept for the file");
    session::Options o;
    o.logs = logs;
    o.tracked = true;
    o.record = true;
    o.watchdog = true;
    o.stall_ms = 150;
    o.version = "v9.9.9";
    session::info("game", "ie3ogre");
    session::begin(o);
    session::set_dump([] { LOG("[dump] thread 1 waiting"); });
    session::info("save", "saves/ie3ogre/save/ina3O_save.dat");
    session::replay_initial_save(save);
    check(session::recording(), "recording");

    session::Pad a;
    a.buttons = 1;
    session::replay_record(0, {});
    session::replay_record(10, a);
    session::replay_record(15, {});
    session::frame(1);
    session::game_saved();
    session::frame(20);
    session::game_saved(); // the same save: within 60 frames
    session::frame(200);
    session::game_saved(); // a second one
    session::savestate(true, 2);
    session::slow_second();
    session::place("Chapter 2 · Hidden Hill");
    session::place("");
    session::place("Chapter 2 · Hidden Hill"); // a blank between two of the same: one line
    std::this_thread::sleep_for(std::chrono::milliseconds(450)); // the watchdog sees no frame
    session::frame(201);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    session::savestate(false, 2); // ends the recording
    check(!session::recording(), "a savestate load ends the recording");
    session::end("closed the window");
    session::end("twice"); // once only

    const std::string id = session::id();
    check(id.size() >= 19, "session id");
    const std::string log = read_all(logs / "sessions" / (id + ".log"));
    check(contains(log, "| before the session: kept for the file"), "early lines are written first");
    check(contains(log, "      1 ") && contains(log, "| [session] start  v9.9.9  game: ie3ogre  mods: none  save: "
                                                     "saves/ie3ogre/save/ina3O_save.dat"),
          "start line with its frame prefix");
    check(contains(log, "[session] the game saved (1 this session)"), "first save");
    check(contains(log, "[session] the game saved (2 this session)"), "second save");
    check(!contains(log, "(3 this session)"), "a burst is one save");
    check(contains(log, "[session] savestate saved to slot 2"), "savestate saved");
    check(contains(log, "[session] savestate loaded from slot 2 (the input recording ends here)"), "savestate loaded");
    {
        size_t n = 0, at = 0;
        while ((at = log.find("[session] screen: Chapter 2", at)) != std::string::npos) n++, at++;
        check(n == 1, "one screen line");
    }
    check(contains(log, "[watchdog] no frame for 0 s after frame 200: the game may be stuck"), "watchdog note");
    check(contains(log, "[dump] thread 1 waiting"), "watchdog dump");
    check(contains(log, "[watchdog] frames are coming again"), "watchdog recovery");
    // the watchdog may count one more hang on a slow machine: the 100 ms after frame 201 are not a frame
    const bool end_ok = contains(log, "reason: closed the window  game saves: 2  savestates: 1 saved, 1 loaded  "
                                      "seconds with FPS drops: 1  hangs: ") &&
                        contains(log, "  last screen: Chapter 2 \xC2\xB7 Hidden Hill");
    check(end_ok, "end line");
    if (!end_ok) {
        const size_t at = log.find("[session] end");
        std::fprintf(stderr, "  end line was: %s\n",
                     at == std::string::npos ? "(none)" : log.substr(at, log.find('\n', at) - at).c_str());
    }
    check(!contains(log, "twice"), "one end line");
    for (const char *word : {"error", "failed", "missing", "not found"})
        check(!contains(log, word), "no troubleshooting word in a normal session log");

    const std::string history = read_all(logs / "history.txt");
    check(contains(history, "  " + id + "  start  v9.9.9  game: ie3ogre"), "history start");
    check(contains(history, "  " + id + "  end  0h00m00s  201 frames  reason: closed the window"), "history end");

    const std::string rec = read_all(logs / "replays" / (id + ".txt"));
    check(contains(rec, "# save " + id + ".sav (the game's ina3O_save.dat)"), "recording names its save");
    check(contains(rec, "\n10-14:A\n"), "recorded range");
    check(contains(rec, "# ends here: a savestate was loaded"), "recording end reason");
    check(read_all(logs / "replays" / (id + ".sav")) == "SAVE", "save copied");

    size_t kept = 0;
    for (const auto &e : fs::directory_iterator(logs / "sessions")) kept += e.path().extension() == ".log";
    check(kept == 20, "20 sessions kept");
    check(!fs::exists(logs / "replays" / "2000-01-01_00-00-00.txt"), "old recordings pruned");

    // playback of that recording
    check(session::load_recording(logs / "replays" / (id + ".txt")), "load_recording");
    check(session::playing(), "playing");
    check(session::played(9) == session::Pad{}, "nothing before the range");
    check(session::played(10).buttons == 1 && session::played(14).buttons == 1, "inside the range");
    check(session::played(15) == session::Pad{}, "nothing after the range");
    session::reset_for_test();
    fs::remove_all(data);
}

void test_untracked_and_log_file_env() {
    session::reset_for_test();
    const fs::path data = fresh_dir("env");
    const fs::path custom = data / "custom.log";
#ifdef _WIN32
    _putenv_s("NTR_LOG_FILE", custom.string().c_str());
#else
    setenv("NTR_LOG_FILE", custom.string().c_str(), 1);
#endif
    session::Options o;
    o.logs = session::logs_dir(data);
    session::begin(o);
    session::frame(5);
    LOG("headless line");
    session::end("the game ended");
    const std::string log = read_all(custom);
    check(contains(log, "      5 ") && contains(log, "| headless line"), "NTR_LOG_FILE gets the log");
    check(!contains(log, "[session] start") && !contains(log, "[session] end"), "no start/end when not tracked");
    check(!fs::exists(o.logs / "history.txt"), "no history when not tracked");
    check(!fs::exists(o.logs / "replays"), "no recording unless asked");
#ifdef _WIN32
    _putenv_s("NTR_LOG_FILE", "");
#else
    unsetenv("NTR_LOG_FILE");
#endif
    session::reset_for_test();
    fs::remove_all(data);
}

// a fault handler's end line: once, with the frame prefix, in the history too
void test_crashed() {
    session::reset_for_test();
    const fs::path data = fresh_dir("crashed");
    session::Options o;
    o.logs = session::logs_dir(data);
    o.tracked = true;
    o.version = "v9.9.9";
    session::info("game", "ie3ogre");
    session::begin(o);
    session::frame(3);
    session::crashed();
    session::crashed();
    session::end("closed the window");
    const std::string id = session::id();
    const std::string log = read_all(o.logs / "sessions" / (id + ".log"));
    check(contains(log, "| [session] start  v9.9.9  game: ie3ogre"), "crash: start line");
    check(contains(log, "| [session] end  0h00m00s  3 frames  reason: crashed  game saves: 0  last screen: none"),
          "crash: end line");
    check(log.find("reason:") == log.rfind("reason:"), "crash: one end line");
    const std::string history = read_all(o.logs / "history.txt");
    check(contains(history, "  " + id + "  end  0h00m00s  3 frames  reason: crashed"), "crash: history end");
    session::reset_for_test();
    fs::remove_all(data);
}

void test_build_version() {
    const fs::path d = fresh_dir("version");
    fs::create_directories(d / "bin");
    check(session::build_version(d / "bin") == "dev", "no version.txt: dev");
    check(session::build_version(d / "bin", "0.2.0") == "v0.2.0", "no version.txt: the built version");
    std::ofstream(d / "version.txt") << "0.1.0\n";
    check(session::build_version(d / "bin") == "v0.1.0", "the kit's version.txt");
    check(session::build_version(d / "bin", "0.2.0") == "v0.1.0", "version.txt before the built version");
    fs::remove_all(d);
}
} // namespace

int main() {
    test_parse_and_format();
    test_go_initial_save_pair();
    test_session_files();
    test_untracked_and_log_file_env();
    test_crashed();
    test_build_version();
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("test_session: all checks passed\n");
    return 0;
}
