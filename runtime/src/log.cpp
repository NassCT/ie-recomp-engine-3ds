#include "log.h"

#include "recomp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace log_cfg {
bool svc = false;
bool ipc = false;
bool gpu = false;
bool dsp = false;
bool diagnostic = false;

bool recent = false;

namespace {
constexpr size_t RECENT_LINES = 1u << 12; // 4096 lines x 128 B = 512 KiB
constexpr size_t LINE = 128;
std::unique_ptr<std::array<char, LINE>[]> lines;
std::atomic<bool> recent_ready{false};
size_t next_line = 0;
std::mutex recent_lock;
const auto start = std::chrono::steady_clock::now();

size_t format_recent_line_v(char *dst, size_t cap, double seconds, const char *fmt, va_list args) {
    if (!dst || cap == 0) return 0;
    dst[0] = '\0';
    if (cap == 1) return 0;
    int n = std::snprintf(dst, cap, "%9.3f ", seconds);
    size_t used = n > 0 ? std::min(size_t(n), cap - 1) : 0;
    if (used < cap - 1 && fmt) {
        int m = std::vsnprintf(dst + used, cap - used, fmt, args);
        if (m > 0) used = std::min(used + size_t(m), cap - 1);
        else if (m < 0) dst[used] = '\0';
    }
    dst[used] = '\0';
    return used;
}
} // namespace

size_t recent_capacity() { return RECENT_LINES; }
size_t recent_line_size() { return LINE; }

size_t format_recent_line(char *dst, size_t cap, double seconds, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    size_t n = format_recent_line_v(dst, cap, seconds, fmt, args);
    va_end(args);
    return n;
}

void remember(const char *fmt, ...) {
    if (!recent_ready.load(std::memory_order_acquire)) return;
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::array<char, LINE> buf{};
    va_list args;
    va_start(args, fmt);
    format_recent_line_v(buf.data(), LINE, s, fmt, args);
    va_end(args);
    std::lock_guard lk(recent_lock);
    if (!lines) return;
    lines[next_line++ % RECENT_LINES] = buf;
}

void save_recent(const char *path) {
    if (!path || !*path || !recent || !recent_ready.load(std::memory_order_acquire)) return;
    std::vector<std::array<char, LINE>> snapshot;
    {
        std::lock_guard lk(recent_lock);
        if (!lines) return;
        size_t n = std::min(next_line, RECENT_LINES);
        snapshot.reserve(n);
        for (size_t i = next_line - n; i < next_line; i++) snapshot.push_back(lines[i % RECENT_LINES]);
    }
    std::FILE *f = std::fopen(path, "w");
    if (!f) return;
    for (const auto &entry : snapshot) std::fprintf(f, "%s\n", entry.data());
    std::fclose(f);
}

void reset_recent_for_test(bool enable) {
    std::lock_guard lk(recent_lock);
    next_line = 0;
    if (enable) {
        if (!lines) lines = std::make_unique<std::array<char, LINE>[]>(RECENT_LINES);
        recent = true;
        recent_ready.store(true, std::memory_order_release);
    } else {
        recent = false;
        recent_ready.store(false, std::memory_order_release);
        lines.reset();
    }
}

void init() {
    if (!std::getenv("YW2_NO_RECENT")) {
        std::lock_guard lk(recent_lock);
        if (!lines) lines = std::make_unique<std::array<char, LINE>[]>(RECENT_LINES);
        recent = true;
        recent_ready.store(true, std::memory_order_release);
    }
    const char *diag = std::getenv("NTR_DIAGNOSTIC");
    const char *t = std::getenv("RECOMP_TRACE");
    diagnostic = (diag && *diag && *diag != '0') || (t && *t);
    if (!t) return;
    svc = std::strstr(t, "svc") != nullptr;
    ipc = std::strstr(t, "ipc") != nullptr;
    gpu = std::strstr(t, "gpu") != nullptr;
    dsp = std::strstr(t, "dsp") != nullptr;
}
} // namespace log_cfg

namespace {
// last function entries on this thread (RECOMP_TRACE_CALLS builds)
constexpr int TRACE_LEN = 64;
struct TraceEntry {
    uint32_t addr, lr, sp;
};
thread_local TraceEntry trace[TRACE_LEN];
thread_local unsigned trace_pos = 0;

} // namespace

void print_trace() {
    if (!trace_pos) return;
    std::fprintf(stderr, "recent calls on this thread (oldest first):\n");
    unsigned n = trace_pos < TRACE_LEN ? trace_pos : TRACE_LEN;
    for (unsigned i = trace_pos - n; i < trace_pos; i++) {
        const TraceEntry &e = trace[i % TRACE_LEN];
        std::fprintf(stderr, "  %08x  (lr=%08x sp=%08x)\n", e.addr, e.lr, e.sp);
    }
}
extern "C" void recomp_trace_enter(const Ctx *ctx, uint32_t addr) {
    trace[trace_pos++ % TRACE_LEN] = {addr, ctx->r[14], ctx->r[13]};
}

void (*fatal_hook)(const char *message) = nullptr;

void fatal(const char *fmt, ...) {
    std::fflush(stdout);
    print_trace();
    char message[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(message, sizeof message, fmt, args);
    va_end(args);
    std::fprintf(stderr, "fatal: %s\n", message);
    std::fflush(stderr);
    if (fatal_hook) fatal_hook(message);
    // _Exit: other host threads may be blocked inside the kernel, so skip static destructors
    std::_Exit(1);
}
