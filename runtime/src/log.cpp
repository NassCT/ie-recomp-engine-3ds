#include "log.h"

#include "recomp.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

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

// ---- the session log file ----
namespace {
constexpr size_t kEarlyLimit = 256u << 10; // lines kept before the file opens

struct FileSink {
    std::mutex lock;
    std::FILE *file = nullptr;
    bool closed = false;     // closed for good: lines go to stderr only
    bool capped = false;     // the size ceiling was reached
    uint64_t written = 0, max_bytes = 0;
    std::string early;       // prefixed lines logged before the file opened
    bool early_full = false;
    std::time_t stamp_second = -1;
    char stamp[16] = "";
};
FileSink &sink() {
    static FileSink s;
    return s;
}
std::atomic<uint64_t> g_frame{0};
std::atomic<int> g_fd{-1};

bool local_tm(std::time_t when, std::tm &out) {
#ifdef _WIN32
    return localtime_s(&out, &when) == 0;
#else
    return localtime_r(&when, &out) != nullptr;
#endif
}

// "<frame> HH:MM:SS| " (s.lock held)
std::string prefix(FileSink &s) {
    const std::time_t now = std::time(nullptr);
    if (now != s.stamp_second) {
        s.stamp_second = now;
        std::tm tm{};
        if (!local_tm(now, tm) || std::strftime(s.stamp, sizeof s.stamp, "%H:%M:%S", &tm) == 0)
            std::snprintf(s.stamp, sizeof s.stamp, "00:00:00");
    }
    char buf[48];
    std::snprintf(buf, sizeof buf, "%7llu %s| ", (unsigned long long)g_frame.load(std::memory_order_relaxed), s.stamp);
    return buf;
}

void put_locked(FileSink &s, const std::string &text) {
    if (!s.file || s.capped) return;
    if (s.max_bytes && s.written + text.size() > s.max_bytes) {
        s.capped = true;
        char note[128];
        std::snprintf(note, sizeof note, "[log] session log file limit (%llu bytes) reached; further file output paused\n",
                      (unsigned long long)s.max_bytes);
        const std::string last = prefix(s) + note;
        std::fwrite(last.data(), 1, last.size(), s.file);
        std::fflush(s.file);
        return;
    }
    if (std::fwrite(text.data(), 1, text.size(), s.file) == text.size()) s.written += text.size();
    std::fflush(s.file);
}

// (s.lock held)
void to_file_locked(FileSink &s, const char *text, size_t len) {
    if (s.closed) return;
    std::string out;
    // one prefix per line (a message may hold several)
    size_t pos = 0;
    while (pos < len) {
        const char *nl = static_cast<const char *>(std::memchr(text + pos, '\n', len - pos));
        const size_t end = nl ? size_t(nl - text) + 1 : len;
        out += prefix(s);
        out.append(text + pos, end - pos);
        if (!nl) out += '\n';
        pos = end;
    }
    if (s.file) {
        put_locked(s, out);
    } else if (!s.early_full) {
        if (s.early.size() + out.size() > kEarlyLimit) s.early_full = true;
        else s.early += out;
    }
}

void to_file(const char *text, size_t len) {
    FileSink &s = sink();
    std::lock_guard lk(s.lock);
    to_file_locked(s, text, len);
}
} // namespace

int line(const char *fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    int n = std::vsnprintf(buf, sizeof buf - 1, fmt, args);
    va_end(args);
    if (n < 0) return n;
    size_t len = std::min(size_t(n), sizeof buf - 2);
    buf[len++] = '\n';
    buf[len] = '\0';
    std::fwrite(buf, 1, len, stderr);
    to_file(buf, len - 1);
    return int(len);
}

void line_nowait(const char *text) {
    const size_t len = std::strlen(text);
#ifdef _WIN32
    (void)!_write(2, text, unsigned(len));
    (void)!_write(2, "\n", 1);
#else
    (void)!::write(2, text, len);
    (void)!::write(2, "\n", 1);
#endif
    FileSink &s = sink();
    std::unique_lock lk(s.lock, std::try_to_lock);
    if (lk.owns_lock()) {
        to_file_locked(s, text, len);
    } else {
        write_raw(text, len);
        write_raw("\n", 1);
    }
}

void set_frame(uint64_t frame) { g_frame.store(frame, std::memory_order_relaxed); }
uint64_t frame() { return g_frame.load(std::memory_order_relaxed); }

bool open_file(const std::filesystem::path &path, uint64_t max_bytes) {
    FileSink &s = sink();
    std::lock_guard lk(s.lock);
    if (s.file || s.closed) return s.file != nullptr;
#ifdef _WIN32
    s.file = _wfopen(path.c_str(), L"wb");
#else
    s.file = std::fopen(path.c_str(), "wb");
#endif
    if (!s.file) return false;
    s.max_bytes = max_bytes;
#ifdef _WIN32
    g_fd.store(_fileno(s.file), std::memory_order_release);
#else
    g_fd.store(fileno(s.file), std::memory_order_release);
#endif
    std::string early;
    early.swap(s.early);
    put_locked(s, early);
    return true;
}

void close_file() {
    FileSink &s = sink();
    std::lock_guard lk(s.lock);
    g_fd.store(-1, std::memory_order_release);
    if (s.file) std::fclose(s.file);
    s.file = nullptr;
    s.closed = true;
    s.early.clear();
}

void reset_file_for_test() {
    FileSink &s = sink();
    std::lock_guard lk(s.lock);
    g_fd.store(-1, std::memory_order_release);
    if (s.file) std::fclose(s.file);
    s.file = nullptr;
    s.closed = s.capped = s.early_full = false;
    s.written = 0;
    s.early.clear();
}

void discard_file() {
    FileSink &s = sink();
    std::lock_guard lk(s.lock);
    if (s.file) return;
    s.closed = true;
    s.early.clear();
}

void write_raw(const char *data, size_t len) {
    const int fd = g_fd.load(std::memory_order_acquire);
    if (fd < 0 || !data) return;
    while (len > 0) {
#ifdef _WIN32
        const int n = _write(fd, data, unsigned(len));
#else
        const ssize_t n = ::write(fd, data, len);
#endif
        if (n <= 0) break;
        data += n;
        len -= size_t(n);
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
    log_cfg::line("fatal: %s", message);
    std::fflush(stderr);
    if (fatal_hook) fatal_hook(message);
    // _Exit: other host threads may be blocked inside the kernel, so skip static destructors
    std::_Exit(1);
}
