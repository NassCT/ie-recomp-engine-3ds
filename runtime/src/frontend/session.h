#pragma once
// Session logs, history and input recordings, as the DS engine writes them (its runtime/src/diag.cpp),
// so that the IE Recomp launcher and RecompLauncher read IE3's like the DS games'.
//
// A run of the game is one session, named after its start time (YYYY-MM-DD_HH-MM-SS, local time,
// "-2", "-3"... when that name is taken). Its files live under logs/ in the data folder; only the 20
// newest sessions are kept:
//
//   logs/sessions/<session>.log   every line the engine logged (log.h), each prefixed with the game
//                                 frame and the time; NTR_LOG_FILE=<path> writes it there instead
//                                 (empty: no file), NTR_LOG_MAX_BYTES caps it (16 MiB by default)
//   logs/replays/<session>.txt    the player's input (below), plus <session>.sav, the save it began with
//   logs/history.txt              never pruned: a line when a player's session starts and one when it
//                                 ends. A start line with no end line means the process was killed
//                                 or crashed.
//
// [session] lines in the log record what the player did (the game's saves, savestates, pause menu,
// rewind, places). The end line gives the duration, the frames, the reason, the game's saves, the
// seconds with FPS drops, the hangs and the last place. A watchdog notes when no frame came for 5 s
// ("[watchdog] ...", then "[dump] ..." lines: the guest threads) and when frames come again.
//
// Input recording: a player's session writes its input, one range per change, keyed on the HID
// update it was read at (60 a second, the game's own input clock):
//   <from>-<to>:A+B+UP+CIRCLE@<x>,<y>+TOUCH@<x>,<y>
// NTR_REPLAY=<file> plays such a file back instead of the player's input (NTR_RECORD=1 also records a
// scripted or headless run). Scripted runs (YW2_CONTROL, YW2_PRESS, NTR_REPLAY) and headless ones
// are not written to history.txt.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace session {

struct Options {
    std::filesystem::path logs;   // <data>/logs
    bool tracked = false;         // a player's session: history.txt and the [session] start/end lines
    bool record = false;          // write logs/replays/<session>.txt
    bool watchdog = false;        // the 5 s watchdog
    uint64_t stall_ms = 5000;     // the watchdog's threshold (tests use less)
    std::string version;          // "v0.1.0" or "dev"
};

// opens the session's log file (and the recording); call once the game is about to start
void begin(const Options &o);
// the session's base file name ("2026-12-20_14-03-22")
const std::string &id();
// key/value pairs of the start line ("game", "mods", "save"), in the order first given
void info(const std::string &key, const std::string &value);
// a frame the game drew: the watchdog's heartbeat, and the start line once the first comes
void frame(uint64_t game_frame);
// the game is paused or in a menu on purpose: no frame is expected (the watchdog waits)
void idle();
// "[session] <text>"
void event(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
// the game wrote its save (a burst of writes within 60 frames is one save)
void game_saved();
void savestate(bool saved, int slot);
// a second with late frames (counted in the end line)
void slow_second();
// the place shown on the end line ("last screen: ..."); logged as "screen: ..." when it changes
void place(const std::string &where);
// the end line (once); reason as on the DS: "closed the window", "quit from the menu"...
void end(const char *reason);
// the end line with the reason "crashed", from a fault handler: waits at most half a second for
// another thread to let go of the session, writes nothing then, and stops no thread
void crashed();
// what the watchdog logs after its note (the guest threads)
void set_dump(std::function<void()> dump);
// stops the watchdog (end() does it too)
void stop_watchdog();
// the folder logs/ under a data folder
std::filesystem::path logs_dir(const std::filesystem::path &data);
// "v<version>" from version.txt beside the executable or one folder up (bin/ in the kit), else
// from `built` (the VERSION the executable was built from: the launcher runs a copy of clockwork
// in its game folder, with no version.txt), else "dev"
std::string build_version(const std::filesystem::path &exe_dir, const char *built = nullptr);

// ---- input recording and playback ----
struct Pad {
    uint32_t buttons = 0;          // frontend::BTN_* bits
    int16_t circle_x = 0, circle_y = 0;
    bool touching = false;
    uint16_t touch_x = 0, touch_y = 0;
    int16_t touch_beside = 0; // frontend::Input::touch_beside
    uint8_t command = 0; // frontend::Input::command
    bool operator==(const Pad &) const = default;
};
// the save the session began with (copied as <session>.sav), or none for a new game
void replay_initial_save(const std::filesystem::path &save);
// the input read at HID update `sample`
void replay_record(uint64_t sample, const Pad &pad);
// ends the recording (a savestate load or a rewind: what follows cannot be replayed from the start)
void replay_finish(const char *why);
bool recording();
// "<from>-<to>:A+B+CIRCLE@x,y+TOUCH@x,y+COMMAND@n" lines; false if the file cannot be read
bool load_recording(const std::filesystem::path &path);
bool playing();
// the recorded input at HID update `sample` (nothing held outside the ranges)
Pad played(uint64_t sample);
// parses one range line (tests)
bool parse_range(const std::string &line, uint64_t &from, uint64_t &to, Pad &pad);
std::string format_pad(const Pad &pad);

// tests: forget everything (the files stay)
void reset_for_test();

} // namespace session
