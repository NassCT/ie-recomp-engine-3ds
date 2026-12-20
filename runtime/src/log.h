#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>

// printf-style logging: one line to stderr (what the launcher keeps in logs/game/) and, once the
// session has opened it, to the session log (logs/sessions/<session>.log, frontend/session.h), each
// line there prefixed with the game frame and the time ("    123 14:03:22| ..."). Lines logged
// before the file opens are kept in memory and written first. Use LOG_TRACE for anything per-call
// that can be noisy.
#define LOG(...) log_cfg::line(__VA_ARGS__)

namespace log_cfg {
int line(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
// the game frame written at the start of the file's lines
void set_frame(uint64_t frame);
uint64_t frame();
// starts copying lines to `path` (truncated); false if it cannot be written. max_bytes: a ceiling,
// after which one note is written and the rest goes to stderr only (0: none)
bool open_file(const std::filesystem::path &path, uint64_t max_bytes);
// stops the copy for good (lines kept in memory are dropped)
void close_file();
// with no file to come (NTR_LOG_FILE empty): drop the lines kept in memory
void discard_file();
// tests: close the file and accept a new one
void reset_file_for_test();
// a fault report's last line (no newline in `text`): to stderr and to the file, prefixed like the
// others unless another thread holds the file (then raw, rather than wait for it)
void line_nowait(const char *text);
// async-signal-safe: raw bytes to the file, if open (fault reports)
void write_raw(const char *data, size_t len);

// set from RECOMP_TRACE (comma-separated: svc, ipc, gpu, dsp)
extern bool svc;
extern bool ipc;
extern bool gpu;
extern bool dsp;
extern bool diagnostic;
void init();

// svc and ipc lines not printed are kept in memory (the last minute or so), for a capture to save:
// what the game was doing when something went wrong in a long session. YW2_NO_RECENT turns it off
extern bool recent;
void remember(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
void save_recent(const char *path);
size_t recent_capacity();
size_t recent_line_size();
size_t format_recent_line(char *dst, size_t cap, double seconds, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    ;
void reset_recent_for_test(bool enable);
}

#define LOG_SVC(...) \
    (log_cfg::svc ? (void)LOG("[svc] " __VA_ARGS__) : log_cfg::recent ? log_cfg::remember("[svc] " __VA_ARGS__) : (void)0)
#define LOG_IPC(...) \
    (log_cfg::ipc ? (void)LOG("[ipc] " __VA_ARGS__) : log_cfg::recent ? log_cfg::remember("[ipc] " __VA_ARGS__) : (void)0)
#define LOG_GPU(...) (log_cfg::gpu ? (void)LOG("[gpu] " __VA_ARGS__) : (void)0)
#define LOG_DSP(...) (log_cfg::dsp ? (void)LOG("[dsp] " __VA_ARGS__) : (void)0)

// prints this thread's recent guest calls (RECOMP_TRACE_CALLS builds)
void print_trace();

// stops the process with a message
[[noreturn]] void fatal(const char *fmt, ...);
// also shows fatal messages (the frontend sets it to show a message box)
extern void (*fatal_hook)(const char *message);
