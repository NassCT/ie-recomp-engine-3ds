#include "game/screen_wait.h"
#include "dump.h"
#include "game_code.h"
#include "hle/cro.h"
#include "game/save_file.h"
#include "game/save_store.h"
#include "hle/fs.h"
#include "hle/service.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "platform.h"
#include "recomp.h"
#include "video/gpu/gpu.h"

#include <atomic>
#include <chrono>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

// Internal testable helpers defined in runtime/src/hle/fs.cpp
namespace hle::fs {
std::optional<std::filesystem::path> resolve_archive_path(const std::filesystem::path &root, uint32_t path_type,
                                                          const std::vector<uint8_t> &raw);
bool is_safe_delete_target(const std::filesystem::path &root, const std::filesystem::path &target);
void format_short_name_83(const std::string &name, uint8_t stem_out[8], uint8_t ext_out[3]);
} // namespace hle::fs

namespace hle {
void register_fs();
void register_apt();
}

// ---- minimal runtime stubs for standalone CLOCKWORK_TESTS_ONLY linking ----

namespace log_cfg {
bool svc = false;
bool ipc = false;
bool gpu = false;
bool dsp = false;
bool diagnostic = false;
bool recent = false;
void init() {}
void remember(const char *, ...) {}
int line(const char *fmt, ...) {
    std::va_list ap;
    va_start(ap, fmt);
    const int n = std::vfprintf(stderr, fmt, ap);
    va_end(ap);
    std::fputc('\n', stderr);
    return n;
}
void save_recent(const char *) {}
} // namespace log_cfg

void (*fatal_hook)(const char *) = nullptr;

[[noreturn]] void fatal(const char *fmt, ...) {
    std::va_list ap;
    va_start(ap, fmt);
    std::fprintf(stderr, "fatal in test_kernel_fs: ");
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
    std::abort();
}

void print_trace() {}

namespace {
std::atomic<uint64_t> g_mock_cro_gen{1};
std::atomic<uint64_t> g_mock_cro_lookup_calls{0};
std::atomic<uint32_t> g_mock_cro_addr{0};
std::atomic<RecompFn> g_mock_cro_fn{nullptr};
std::atomic<uint64_t> g_gpu_invalidations{0};
std::atomic<uint64_t> g_tex_cache_invalidations{0};
} // namespace

namespace cro {
RecompFn lookup(uint32_t addr) {
    g_mock_cro_lookup_calls.fetch_add(1, std::memory_order_relaxed);
    if (addr == g_mock_cro_addr.load(std::memory_order_acquire))
        return g_mock_cro_fn.load(std::memory_order_acquire);
    return nullptr;
}
uint64_t code_generation() { return g_mock_cro_gen.load(std::memory_order_acquire); }
} // namespace cro

namespace pica {
void invalidate_texture_cache(uint32_t, uint32_t) {
    g_tex_cache_invalidations.fetch_add(1, std::memory_order_relaxed);
}
namespace gpu {
void invalidate(uint32_t, uint32_t) { g_gpu_invalidations.fetch_add(1, std::memory_order_relaxed); }
} // namespace gpu
} // namespace pica

namespace frontend {
void flush_audio() {}
void end_session(const char *) {}
} // namespace frontend

struct Dump::Update {};
Dump::Dump(const std::filesystem::path &, const std::filesystem::path &) {}
Dump::~Dump() = default;
uint64_t Dump::update_romfs_size() const { return 0; }
uint64_t Dump::read_update_romfs(uint64_t, void *, uint64_t) { return 0; }
uint64_t Dump::read_romfs(uint64_t, void *, uint64_t) { return 0; }

namespace {
std::filesystem::path g_test_state_dir;
bool g_test_ie_recomp_mode = true;
std::map<std::string, std::shared_ptr<hle::Service>> g_services;
std::map<std::string, std::shared_ptr<hle::Service> (*)()> g_dynamic; // what a savestate makes again
} // namespace

Dump &dump() {
    static Dump d({}, {});
    return d;
}

namespace platform {
std::filesystem::path state_dir() { return g_test_state_dir; }
std::filesystem::path data_dir() { return g_test_state_dir; }
std::filesystem::path game_dir(uint64_t) { return g_test_state_dir / "game"; }
bool ie_recomp_mode() { return g_test_ie_recomp_mode; }
} // namespace platform

namespace hle {
void register_service(std::initializer_list<const char *> names, std::shared_ptr<Service> service) {
    for (const char *n : names) g_services[n] = service;
}
std::shared_ptr<Service> find_port(const std::string &name) {
    auto it = g_services.find(name);
    return it == g_services.end() ? nullptr : it->second;
}
std::shared_ptr<Service> get_service(const std::string &name) { return find_port(name); }
void handle_request(std::unique_lock<std::mutex> &, Ctx *, Service &) {}
[[noreturn]] void unimplemented(const Service &s, const Request &req) {
    fatal("unimplemented %s %#x", s.name.c_str(), req.id());
}
void Request::push_static_buffer(Response &, uint32_t, const void *, uint32_t) {}
uint32_t Request::static_buffer_size(uint32_t) const { return 0; }
void register_dynamic(const char *kind, std::shared_ptr<Service> (*make)()) { g_dynamic[kind] = make; }
void service_ref(state::Io &, std::shared_ptr<Service> &) {}
bool is_valid_shared_font(const std::vector<uint8_t> &) { return false; }
bool relocate_shared_font(std::vector<uint8_t> &, uint32_t) { return false; }
std::vector<uint8_t> synthesize_shared_font() { return {}; }
} // namespace hle

// ---- synthetic guest code table for live svcCreateThread / svcExitThread tests ----

namespace {

constexpr uint32_t GUEST_SCRATCH_BASE = 0x08000000u;
constexpr uint32_t GUEST_WORKER_SVC_EXIT = 0x00101000u;
constexpr uint32_t GUEST_WORKER_RETURN_EXIT = 0x00101010u;
constexpr uint32_t GUEST_WORKER_HOLD_MUTEX = 0x00101020u;
constexpr uint32_t GUEST_WORKER_WAIT_EVENT_EXIT = 0x00101030u;
constexpr uint32_t GUEST_WORKER_HOOKED = 0x00101040u;
constexpr uint32_t GUEST_HOOKED = 0x00101050u;
constexpr uint32_t GUEST_WORKER_IDLE_LOOP = 0x00101060u;
constexpr uint32_t GUEST_WORKER_TICKER = 0x00101070u;
constexpr uint32_t IDLE_COUNTER = GUEST_SCRATCH_BASE + 0x100u;

std::atomic<uint32_t> g_worker_runs{0};
std::atomic<uint32_t> g_last_worker_tls{0};

void guest_worker_svc_exit(Ctx *ctx) {
    // r0 holds a guest address to write our TLS into, proving guest code ran and exited via svc 0x09.
    if (ctx->r[0]) mem::write32(ctx->r[0], ctx->tls);
    g_last_worker_tls.store(ctx->tls, std::memory_order_release);
    g_worker_runs.fetch_add(1, std::memory_order_acq_rel);
    recomp_svc(ctx, 0x09, GUEST_WORKER_SVC_EXIT + 4);
    // Unreachable: svcExitThread must unwind and terminate this host thread.
    std::abort();
}

void guest_worker_return_exit(Ctx *ctx) {
    if (ctx->r[0]) mem::write32(ctx->r[0], ctx->tls);
    g_last_worker_tls.store(ctx->tls, std::memory_order_release);
    g_worker_runs.fetch_add(1, std::memory_order_acq_rel);
}

void guest_worker_hold_mutex_and_exit(Ctx *ctx) {
    // r0 = mutex handle; acquire it via WaitSynchronization1, then exit via svcExitThread without releasing.
    uint32_t mutex_h = ctx->r[0];
    ctx->r[0] = mutex_h;
    ctx->r[2] = 0xFFFFFFFFu;
    ctx->r[3] = 0xFFFFFFFFu;
    recomp_svc(ctx, 0x24, GUEST_WORKER_HOLD_MUTEX + 4);
    CHECK(ctx->r[0] == kernel::RESULT_OK);
    recomp_svc(ctx, 0x09, GUEST_WORKER_HOLD_MUTEX + 8);
    std::abort();
}

void guest_worker_wait_event_then_exit(Ctx *ctx) {
    // r0 = event handle; block on it, then exit via svcExitThread once signaled.
    uint32_t ev_h = ctx->r[0];
    ctx->r[0] = ev_h;
    ctx->r[2] = 0xFFFFFFFFu;
    ctx->r[3] = 0xFFFFFFFFu;
    recomp_svc(ctx, 0x24, GUEST_WORKER_WAIT_EVENT_EXIT + 4);
    CHECK(ctx->r[0] == kernel::RESULT_OK);
    g_worker_runs.fetch_add(1, std::memory_order_acq_rel);
    recomp_svc(ctx, 0x09, GUEST_WORKER_WAIT_EVENT_EXIT + 8);
    std::abort();
}

// A game function that calls another through a pointer the runtime hooks (kernel::add_call_hook), and
// what each part of it waits for: r0 = an event, signalled once per step.
std::atomic<int> g_hook_step{0};

void wait_step(Ctx *ctx, uint32_t event, int step) {
    g_hook_step.store(step, std::memory_order_release);
    ctx->r[0] = event;
    ctx->r[2] = 0xFFFFFFFFu;
    ctx->r[3] = 0xFFFFFFFFu;
    recomp_svc(ctx, 0x24, GUEST_WORKER_HOOKED + 4);
    CHECK(ctx->r[0] == kernel::RESULT_OK);
    ctx->r[0] = event;
}

void guest_hooked(Ctx *ctx) { wait_step(ctx, ctx->r[0], 2); }

void guest_worker_hooked(Ctx *ctx) {
    const uint32_t event = ctx->r[0];
    recomp_call_indirect(ctx, GUEST_HOOKED); // the hook waits itself, then leaves the function to the caller
    ctx->r[0] = event;
    recomp_call_indirect(ctx, GUEST_HOOKED); // the hook runs the function
    wait_step(ctx, event, 3);
    recomp_svc(ctx, 0x09, GUEST_WORKER_HOOKED + 8);
    std::abort();
}

bool test_call_hook(Ctx *ctx, uint32_t target, RecompFn fn) {
    static int calls = 0;
    CHECK(target == GUEST_HOOKED && fn == guest_hooked);
    if (++calls == 1) {
        wait_step(ctx, ctx->r[0], 1);
        return false;
    }
    fn(ctx);
    return true;
}

// A thread that turns until another one has changed a counter, three times, and the one that changes it.
std::atomic<int> g_idle_turns{0};

void guest_worker_idle_loop(Ctx *ctx) {
    constexpr uint32_t AFTER_COUNTER = GUEST_WORKER_IDLE_LOOP + 8;
    for (uint32_t seen = 0; seen < 3;) {
        kernel::expect_idle_loop(ctx, AFTER_COUNTER);
        ctx->r[13] -= 16; // the function's push
        // as IE3 does before its loop: a call to the system, and a loop of its own. Neither is the wait
        recomp_svc(ctx, 0x28, GUEST_WORKER_IDLE_LOOP + 4); // GetSystemTick
        ctx->r[14] = 0;
        RECOMP_PREEMPT(ctx);
        for (;;) {
            ctx->r[14] = AFTER_COUNTER;
            ctx->r[0] = mem::read32(IDLE_COUNTER);
            ctx->r[1] = seen;
            g_idle_turns.fetch_add(1, std::memory_order_relaxed);
            if (ctx->r[0] != ctx->r[1]) break;
            RECOMP_PREEMPT(ctx);
        }
        seen = ctx->r[0];
        ctx->r[13] += 16;
    }
    // a wait that is over at once: the caller's first branch back ends what was told
    kernel::expect_idle_loop(ctx, AFTER_COUNTER);
    ctx->r[0] = 1, ctx->r[1] = 0, ctx->r[14] = 0;
    RECOMP_PREEMPT(ctx);
    CHECK(!recomp_load_preempt(recomp_preempt_flag));
    recomp_svc(ctx, 0x09, GUEST_WORKER_IDLE_LOOP + 12);
    std::abort();
}

void guest_worker_ticker(Ctx *ctx) {
    const uint32_t event = ctx->r[0]; // signalled by the host, as the screen's interrupt is
    for (int i = 0; i < 3; i++) {
        ctx->r[0] = event, ctx->r[2] = 0xFFFFFFFFu, ctx->r[3] = 0xFFFFFFFFu;
        recomp_svc(ctx, 0x24, GUEST_WORKER_TICKER + 4);
        mem::write32(IDLE_COUNTER, mem::read32(IDLE_COUNTER) + 1);
    }
    recomp_svc(ctx, 0x09, GUEST_WORKER_TICKER + 8);
    std::abort();
}

const RecompEntry g_test_functions[] = {
    {GUEST_WORKER_SVC_EXIT, guest_worker_svc_exit},
    {GUEST_WORKER_RETURN_EXIT, guest_worker_return_exit},
    {GUEST_WORKER_HOLD_MUTEX, guest_worker_hold_mutex_and_exit},
    {GUEST_WORKER_WAIT_EVENT_EXIT, guest_worker_wait_event_then_exit},
    {GUEST_WORKER_HOOKED, guest_worker_hooked},
    {GUEST_HOOKED, guest_hooked},
    {GUEST_WORKER_IDLE_LOOP, guest_worker_idle_loop},
    {GUEST_WORKER_TICKER, guest_worker_ticker},
};

} // namespace

namespace game_code {
const RecompEntry *functions() { return g_test_functions; }
size_t function_count() { return sizeof(g_test_functions) / sizeof(g_test_functions[0]); }
} // namespace game_code

// ---- unit tests ----

namespace {

std::vector<uint8_t> ascii_bytes(const char *s, size_t n) {
    return std::vector<uint8_t>(reinterpret_cast<const uint8_t *>(s), reinterpret_cast<const uint8_t *>(s) + n);
}

std::vector<uint8_t> ascii_str(const std::string &s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

std::vector<uint8_t> utf16_str(const std::string &s) {
    std::vector<uint8_t> out;
    out.reserve((s.size() + 1) * 2);
    for (unsigned char c : s) {
        out.push_back(c);
        out.push_back(0);
    }
    out.push_back(0);
    out.push_back(0);
    return out;
}

void test_memory_safety_before_and_after_init() {
    // 3DS-12: before mem::init(), is_committed and guest_address must safely return false.
    CHECK(!mem::is_committed(GUEST_SCRATCH_BASE));
    uint32_t guest_out = 0xDEADBEEFu;
    int dummy = 0;
    CHECK(!mem::guest_address(&dummy, &guest_out));
    CHECK(!mem::guest_address(nullptr, &guest_out));

    // page_up overflow guards.
    CHECK(mem::page_up(0) == 0);
    CHECK(mem::page_up(1) == mem::PAGE);
    CHECK(mem::page_up(mem::PAGE) == mem::PAGE);
    CHECK(mem::page_up(UINT64_MAX) == (UINT64_MAX & ~uint64_t(mem::PAGE - 1)));
    CHECK(mem::page_up(UINT64_MAX - 10) == (UINT64_MAX & ~uint64_t(mem::PAGE - 1)));

    // Initialize guest memory (and verify idempotency).
    mem::init();
    mem::init();
    CHECK(recomp_mem != nullptr);
    CHECK(mem::guest_address(mem::ptr(GUEST_SCRATCH_BASE + 0x123u), &guest_out));
    CHECK(guest_out == GUEST_SCRATCH_BASE + 0x123u);
    CHECK(!mem::guest_address(&dummy, &guest_out));

    // Commit/decommit concurrent stress across distinct pages.
    constexpr uint32_t BASE_A = GUEST_SCRATCH_BASE + 0x10000u;
    constexpr uint32_t BASE_B = GUEST_SCRATCH_BASE + 0x20000u;
    std::atomic<bool> stop{false};
    std::thread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            (void)mem::is_committed(BASE_A);
            (void)mem::is_committed(BASE_B);
        }
    });
    std::thread mutator([&] {
        for (int i = 0; i < 64; i++) {
            mem::commit(BASE_B, mem::PAGE);
            CHECK(mem::is_committed(BASE_B));
            mem::write32(BASE_B, uint32_t(i + 1));
            CHECK(mem::read32(BASE_B) == uint32_t(i + 1));
            mem::decommit(BASE_B, mem::PAGE);
            CHECK(!mem::is_committed(BASE_B));
        }
    });
    for (int i = 0; i < 64; i++) {
        mem::commit(BASE_A, mem::PAGE);
        CHECK(mem::is_committed(BASE_A));
        mem::write32(BASE_A, 0xCAFE0000u + uint32_t(i));
        CHECK(mem::read32(BASE_A) == 0xCAFE0000u + uint32_t(i));
        mem::decommit(BASE_A, mem::PAGE);
        CHECK(!mem::is_committed(BASE_A));
    }
    mutator.join();
    stop.store(true, std::memory_order_release);
    reader.join();

    // Commit scratch space and TLS page 0 for subsequent kernel/FS tests.
    mem::commit(GUEST_SCRATCH_BASE, 4 * mem::PAGE);
    mem::commit(mem::TLS_BASE, mem::PAGE);
}

void test_fs_hardening() {
    namespace stdfs = std::filesystem;
    const stdfs::path root = stdfs::temp_directory_path() / "ie3_test_kernel_fs_archive";
    std::error_code ec;
    stdfs::remove_all(root, ec);
    stdfs::create_directories(root / "sdmc" / "subdir", ec);
    CHECK(!ec);

    const stdfs::path sdmc = root / "sdmc";

    // 3DS-16: path sanitization — valid paths
    auto p_ok = hle::fs::resolve_archive_path(sdmc, 3 /*PATH_ASCII*/, ascii_str("/subdir/save.bin"));
    CHECK(p_ok.has_value() && *p_ok == (sdmc / "subdir" / "save.bin"));

    auto p_utf16 = hle::fs::resolve_archive_path(sdmc, 4 /*PATH_UTF16*/, utf16_str("/slot1.sav"));
    CHECK(p_utf16.has_value() && *p_utf16 == (sdmc / "slot1.sav"));

    auto p_empty = hle::fs::resolve_archive_path(sdmc, 1 /*PATH_EMPTY*/, {});
    CHECK(p_empty.has_value() && *p_empty == sdmc);

    // Reject Windows backslash traversal, drive letters, POSIX parent traversal, control chars, invalid path types
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("..\\secret")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("foo\\..\\bar")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("\\etc\\passwd")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("C:\\Windows\\win.ini")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("C:/foo")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("file:stream")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("..")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("/../outside")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("a/../../outside")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 3, ascii_str("bad\nname")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 0 /*PATH_INVALID*/, ascii_str("/a")).has_value());
    CHECK(!hle::fs::resolve_archive_path(sdmc, 2 /*PATH_BINARY*/, ascii_str("/a")).has_value());
    CHECK(!hle::fs::resolve_archive_path(stdfs::path{}, 3, ascii_str("/a")).has_value());

    // Embedded NUL in PATH_ASCII stops parsing at first NUL (cannot smuggle "..")
    auto p_nul = hle::fs::resolve_archive_path(sdmc, 3, ascii_bytes(".\0.", 3));
    CHECK(p_nul.has_value() && *p_nul == sdmc);
    auto p_nul2 = hle::fs::resolve_archive_path(sdmc, 3, ascii_bytes("good\0/../evil", 13));
    CHECK(p_nul2.has_value() && *p_nul2 == (sdmc / "good"));

    // Reject DeleteDirectoryRecursively on root, empty, ".", or parent-escaping paths
    CHECK(!hle::fs::is_safe_delete_target(sdmc, sdmc));
    CHECK(!hle::fs::is_safe_delete_target(sdmc, sdmc / ""));
    CHECK(!hle::fs::is_safe_delete_target(sdmc, sdmc / "."));
    CHECK(!hle::fs::is_safe_delete_target(sdmc, stdfs::path{}));
    CHECK(!hle::fs::is_safe_delete_target(stdfs::path{}, sdmc / "subdir"));
    CHECK(!hle::fs::is_safe_delete_target(sdmc, sdmc.parent_path()));
    CHECK(!hle::fs::is_safe_delete_target(sdmc, sdmc.parent_path() / "other"));
    CHECK(hle::fs::is_safe_delete_target(sdmc, sdmc / "subdir"));

    // Live FsUser IPC test for DeleteDirectoryRecursively (0x0807) on a real temporary SDMC archive
    g_test_state_dir = root;
    g_test_ie_recomp_mode = true;
    {
        std::ofstream(sdmc / "keep.txt") << "alive";
        std::ofstream(sdmc / "subdir" / "nested.txt") << "nested";
    }
    hle::register_fs();
    auto fs_svc = hle::find_port("fs:USER");
    CHECK(fs_svc != nullptr);

    auto run_fs_ipc = [&](const std::vector<uint32_t> &words, uint32_t *out_words) {
        uint32_t cmd_buf[64]{};
        for (size_t i = 0; i < words.size() && i < 64; i++) cmd_buf[i] = words[i];
        hle::Request req{};
        req.cmd = cmd_buf;
        std::memcpy(req.in, cmd_buf, sizeof cmd_buf);
        fs_svc->handle(req);
        if (out_words) std::memcpy(out_words, cmd_buf, sizeof cmd_buf);
        return cmd_buf[1]; // result code
    };

    // OpenArchive(SDMC = 9, PATH_EMPTY = 1, size = 0)
    uint32_t out[64]{};
    uint32_t r = run_fs_ipc({(0x080Cu << 16) | (3u << 6) | 2u, 9u /*SDMC*/, 1u, 0u, 0u, 0u}, out);
    CHECK(r == kernel::RESULT_OK);
    uint32_t arch_lo = out[2], arch_hi = out[3];

    auto try_delete_recursive = [&](const std::string &guest_path, uint32_t path_type = 3u) {
        uint32_t path_addr = GUEST_SCRATCH_BASE + 0x100u;
        std::memset(mem::ptr(path_addr), 0, 128);
        if (!guest_path.empty()) std::memcpy(mem::ptr(path_addr), guest_path.data(), guest_path.size());
        uint32_t size = uint32_t(guest_path.size() + 1);
        return run_fs_ipc(
            {(0x0807u << 16) | (5u << 6) | 2u, 0u, arch_lo, arch_hi, path_type, size, 0u, path_addr}, nullptr);
    };

    // Every dangerous delete path must fail and leave archive root intact!
    CHECK(try_delete_recursive("/") != kernel::RESULT_OK);
    CHECK(try_delete_recursive("", 1u /*PATH_EMPTY*/) != kernel::RESULT_OK);
    CHECK(try_delete_recursive(".") != kernel::RESULT_OK);
    CHECK(try_delete_recursive("/.") != kernel::RESULT_OK);
    CHECK(try_delete_recursive("..") != kernel::RESULT_OK);
    CHECK(try_delete_recursive("..\\") != kernel::RESULT_OK);
    CHECK(try_delete_recursive("/../sdmc") != kernel::RESULT_OK);
    CHECK(stdfs::exists(sdmc / "keep.txt", ec) && !ec);
    CHECK(stdfs::exists(sdmc / "subdir" / "nested.txt", ec) && !ec);

    // Legitimate child directory deletion succeeds without harming sibling files.
    CHECK(try_delete_recursive("/subdir") == kernel::RESULT_OK);
    CHECK(!stdfs::exists(sdmc / "subdir", ec));
    CHECK(stdfs::exists(sdmc / "keep.txt", ec) && !ec);

    // CreateDirectory (0x0809) on archive root returns ERR_DIR_ALREADY_EXISTS (used by IE3 save init)
    // without mutating disk, rejects traversal, and creates valid child directories.
    auto try_create_dir = [&](const std::string &guest_path, uint32_t path_type = 3u) {
        uint32_t path_addr = GUEST_SCRATCH_BASE + 0x100u;
        std::memset(mem::ptr(path_addr), 0, 128);
        if (!guest_path.empty()) std::memcpy(mem::ptr(path_addr), guest_path.data(), guest_path.size());
        uint32_t size = uint32_t(guest_path.size() + 1);
        return run_fs_ipc(
            {(0x0809u << 16) | (6u << 6) | 2u, 0u, arch_lo, arch_hi, path_type, size, 0u, 0u, path_addr}, nullptr);
    };
    constexpr uint32_t kErrDirAlreadyExists = 0xC82044B9u;
    constexpr uint32_t kErrPathNotFound = 0xC8804478u;
    CHECK(try_create_dir("/") == kErrDirAlreadyExists);
    CHECK(try_create_dir("", 1u /*PATH_EMPTY*/) == kErrDirAlreadyExists);
    CHECK(try_create_dir("/../escape") == kErrPathNotFound);
    CHECK(try_create_dir("/created_dir") == kernel::RESULT_OK);
    CHECK(stdfs::is_directory(sdmc / "created_dir", ec) && !ec);
    CHECK(try_create_dir("/created_dir") == kErrDirAlreadyExists);

    // unsigned char case handling for 8.3 short names (no signed char UB on 0x80..0xFF)
    uint8_t stem[8]{}, ext[3]{};
    hle::fs::format_short_name_83("save01.dat", stem, ext);
    CHECK(std::memcmp(stem, "SAVE01\0\0", 8) == 0);
    CHECK(std::memcmp(ext, "DAT", 3) == 0);

    std::string high_bytes;
    high_bytes.push_back(char(0xE9));
    high_bytes.push_back(char(0xFF));
    high_bytes.push_back(char(0x80));
    high_bytes += "ab.";
    high_bytes.push_back(char(0xFE));
    high_bytes += "z";
    hle::fs::format_short_name_83(high_bytes, stem, ext);
    CHECK(stem[0] == 0xE9 && stem[1] == 0xFF && stem[2] == 0x80 && stem[3] == 'A' && stem[4] == 'B');
    CHECK(ext[0] == 0xFE && ext[1] == 'Z' && ext[2] == 0);

    stdfs::remove_all(root, ec);
}

void test_tls_allocator_and_validation_helpers() {
    // Pure TlsSlotAllocator checks
    kernel::TlsSlotAllocator alloc;
    CHECK(alloc.active_count() == 0);

    std::vector<uint32_t> slots;
    for (uint32_t i = 0; i < kernel::MAX_TLS_SLOTS; i++) {
        auto r = alloc.alloc();
        CHECK(r.has_value());
        CHECK(r->slot == i);
        CHECK(r->address == mem::TLS_BASE + i * kernel::TLS_SLOT_SIZE);
        CHECK(r->needs_commit == ((i % 8) == 0));
        slots.push_back(r->slot);
    }
    CHECK(alloc.active_count() == kernel::MAX_TLS_SLOTS);
    CHECK(!alloc.alloc().has_value()); // exhausted

    // Freeing all 8 slots of page 0 must NEVER request decommit of page 0.
    for (uint32_t i = 0; i < 8; i++) {
        auto fr = alloc.release(i);
        CHECK(!fr.can_decommit);
    }
    // Re-allocating reuses lowest free slot 0.
    auto reused = alloc.alloc();
    CHECK(reused.has_value() && reused->slot == 0);
    alloc.release(0);

    // Freeing slots 8..15 (page 1): can_decommit fires ONLY on the last slot of page 1!
    for (uint32_t i = 8; i < 15; i++) {
        auto fr = alloc.release(i);
        CHECK(!fr.can_decommit);
    }
    auto fr_last = alloc.release(15);
    CHECK(fr_last.can_decommit && fr_last.page_addr == mem::TLS_BASE + mem::PAGE);

    // WaitSynchronizationN validator
    CHECK(kernel::validate_wait_sync_n(GUEST_SCRATCH_BASE, 0) == kernel::RESULT_OK);
    CHECK(kernel::validate_wait_sync_n(GUEST_SCRATCH_BASE, kernel::MAX_WAIT_HANDLES) == kernel::RESULT_OK);
    CHECK(kernel::validate_wait_sync_n(GUEST_SCRATCH_BASE, kernel::MAX_WAIT_HANDLES + 1) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(kernel::validate_wait_sync_n(GUEST_SCRATCH_BASE, 256) == kernel::RESULT_INVALID_COMBINATION);
    CHECK(kernel::validate_wait_sync_n(GUEST_SCRATCH_BASE, 0xFFFFFFFFu) == kernel::RESULT_INVALID_COMBINATION);
    CHECK(kernel::validate_wait_sync_n(0xFFFFFFFCu, 2) == kernel::RESULT_INVALID_COMBINATION);

    // Semaphore overflow guard
    kernel::Semaphore sem(INT32_MAX - 1, INT32_MAX);
    int32_t prev = 0;
    CHECK(sem.release(100, &prev) == kernel::RESULT_OK);
    CHECK(prev == INT32_MAX - 1);
    CHECK(sem.count == INT32_MAX);
    CHECK(sem.release(-1, &prev) == kernel::RESULT_INVALID_COMBINATION);
    CHECK(sem.release(INT32_MIN, &prev) == kernel::RESULT_INVALID_COMBINATION);
    CHECK(sem.count == INT32_MAX);
}

int64_t query_active_threads_via_svc(Ctx &ctx, kernel::Handle res_limit) {
    uint32_t names_addr = GUEST_SCRATCH_BASE + 0x200u;
    uint32_t out_addr = GUEST_SCRATCH_BASE + 0x220u;
    mem::write32(names_addr, 2u); // ResourceLimit thread count
    ctx.r[0] = out_addr;
    ctx.r[1] = res_limit;
    ctx.r[2] = names_addr;
    ctx.r[3] = 1u;
    recomp_svc(&ctx, 0x3A, 0x100000); // GetResourceLimitCurrentValues
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    int64_t val = 0;
    std::memcpy(&val, mem::ptr(out_addr), sizeof val);
    return val;
}

void test_kernel_svcs_threads_and_pause() {
    // Establish a main thread in the kernel for live SVC tests.
    std::shared_ptr<kernel::Thread> main_thread;
    {
        std::unique_lock lk(kernel::k().lock);
        main_thread = kernel::create_thread(0, 0, GUEST_SCRATCH_BASE + 0x4000u, 0x30, /*spawn_host=*/false);
        CHECK(main_thread != nullptr);
        kernel::k().current = main_thread.get();
        main_thread->state = kernel::ThreadState::Running;
    }
    Ctx &ctx = main_thread->ctx;

    // Acquire ResourceLimit handle
    ctx.r[0] = 0;
    ctx.r[1] = kernel::CURRENT_PROCESS;
    recomp_svc(&ctx, 0x38, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle res_limit = ctx.r[1];
    CHECK(query_active_threads_via_svc(ctx, res_limit) == 1);

    // ---- 3DS-11: WaitSynchronizationN cap & zero-timeout ----
    ctx.r[0] = 0;
    ctx.r[1] = GUEST_SCRATCH_BASE;
    ctx.r[2] = kernel::MAX_WAIT_HANDLES + 1;
    ctx.r[3] = 0;
    ctx.r[4] = 0;
    recomp_svc(&ctx, 0x25, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[0] = 0;
    ctx.r[1] = 0xFFFFFFFCu;
    ctx.r[2] = 2;
    ctx.r[3] = 0;
    ctx.r[4] = 0;
    recomp_svc(&ctx, 0x25, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[0] = 0;
    ctx.r[1] = GUEST_SCRATCH_BASE;
    ctx.r[2] = 0;
    ctx.r[3] = 0;
    ctx.r[4] = 0;
    recomp_svc(&ctx, 0x25, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_TIMEOUT);

    // ---- 3DS-11: ReleaseSemaphore signed overflow guard & validation ----
    ctx.r[1] = uint32_t(-1);
    ctx.r[2] = 10;
    recomp_svc(&ctx, 0x15, 0x100000); // invalid negative initial
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[1] = uint32_t(INT32_MAX - 1);
    ctx.r[2] = uint32_t(INT32_MAX);
    recomp_svc(&ctx, 0x15, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle sem_h = ctx.r[1];

    ctx.r[1] = sem_h;
    ctx.r[2] = 1000; // would overflow int32_t if unguarded
    recomp_svc(&ctx, 0x16, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(ctx.r[1] == uint32_t(INT32_MAX - 1));

    ctx.r[1] = sem_h;
    ctx.r[2] = uint32_t(-5);
    recomp_svc(&ctx, 0x16, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[0] = sem_h;
    recomp_svc(&ctx, 0x23, 0x100000); // CloseHandle
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    // ---- 3DS-11: ArbitrateAddress timeout == 0 non-blocking ----
    recomp_svc(&ctx, 0x21, 0x100000); // CreateAddressArbiter
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle arb_h = ctx.r[1];
    uint32_t arb_addr = GUEST_SCRATCH_BASE + 0x300u;
    mem::write32(arb_addr, 0u);

    // type 3 (WAIT_IF_LESS_THAN_TIMEOUT), timeout == 0 -> RESULT_TIMEOUT immediately, value unchanged
    ctx.r[0] = arb_h;
    ctx.r[1] = arb_addr;
    ctx.r[2] = 3u;
    ctx.r[3] = 1u;
    ctx.r[4] = 0u;
    ctx.r[5] = 0u;
    recomp_svc(&ctx, 0x22, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_TIMEOUT);
    CHECK(mem::read32(arb_addr) == 0u);

    // type 4 (DECREMENT_AND_WAIT_IF_LESS_THAN_TIMEOUT), timeout == 0 -> decrements and returns RESULT_TIMEOUT
    ctx.r[0] = arb_h;
    ctx.r[1] = arb_addr;
    ctx.r[2] = 4u;
    ctx.r[3] = 1u;
    ctx.r[4] = 0u;
    ctx.r[5] = 0u;
    recomp_svc(&ctx, 0x22, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_TIMEOUT);
    CHECK(mem::read32(arb_addr) == 0xFFFFFFFFu);

    // Unaligned address rejected
    ctx.r[0] = arb_h;
    ctx.r[1] = arb_addr + 1u;
    ctx.r[2] = 3u;
    ctx.r[3] = 1u;
    ctx.r[4] = 0u;
    ctx.r[5] = 0u;
    recomp_svc(&ctx, 0x22, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[0] = arb_h;
    recomp_svc(&ctx, 0x23, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    // ---- 3DS-11: MapMemoryBlock + real UnmapMemoryBlock ----
    kernel::Handle shm_h = 0;
    constexpr uint32_t SHM_ADDR = 0x10010000u;
    {
        std::unique_lock lk(kernel::k().lock);
        auto sm = std::make_shared<kernel::SharedMemory>();
        sm->size = 2 * mem::PAGE;
        sm->name = "test_shm";
        shm_h = kernel::add_handle(sm);
    }
    ctx.r[0] = shm_h;
    ctx.r[1] = SHM_ADDR;
    ctx.r[2] = 3u;
    ctx.r[3] = 3u;
    recomp_svc(&ctx, 0x1F, 0x100000); // MapMemoryBlock
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(mem::is_committed(SHM_ADDR));
    CHECK(mem::is_committed(SHM_ADDR + mem::PAGE));

    // Wrong address rejected on UnmapMemoryBlock
    ctx.r[0] = shm_h;
    ctx.r[1] = SHM_ADDR + mem::PAGE;
    recomp_svc(&ctx, 0x20, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);
    CHECK(mem::is_committed(SHM_ADDR));

    // Proper UnmapMemoryBlock decommits pages and removes region
    ctx.r[0] = shm_h;
    ctx.r[1] = SHM_ADDR;
    recomp_svc(&ctx, 0x20, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(!mem::is_committed(SHM_ADDR));
    CHECK(!mem::is_committed(SHM_ADDR + mem::PAGE));

    ctx.r[2] = SHM_ADDR;
    recomp_svc(&ctx, 0x02, 0x100000); // QueryMemory -> MEMSTATE_FREE (0)
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(ctx.r[4] == 0u);

    ctx.r[0] = shm_h;
    recomp_svc(&ctx, 0x23, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    // ---- 3DS-01: Sequential thread create/exit recycling (OS exit + TLS reuse + ResourceLimit) ----
    uint32_t marker_addr = GUEST_SCRATCH_BASE + 0x400u;
    g_worker_runs.store(0, std::memory_order_relaxed);
    std::weak_ptr<kernel::Thread> last_weak;
    for (int i = 0; i < 60; i++) {
        mem::write32(marker_addr, 0u);
        ctx.r[0] = 0x28u; // higher priority than main (0x30)
        ctx.r[1] = (i % 2 == 0) ? GUEST_WORKER_SVC_EXIT : GUEST_WORKER_RETURN_EXIT;
        ctx.r[2] = marker_addr;
        ctx.r[3] = GUEST_SCRATCH_BASE + 0x3000u;
        ctx.r[4] = 0u;
        recomp_svc(&ctx, 0x08, 0x100000); // CreateThread
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        kernel::Handle th_h = ctx.r[1];

        {
            std::unique_lock lk(kernel::k().lock);
            last_weak = kernel::get<kernel::Thread>(th_h);
        }

        // Wait on thread completion
        ctx.r[0] = th_h;
        ctx.r[2] = 0xFFFFFFFFu;
        ctx.r[3] = 0xFFFFFFFFu;
        recomp_svc(&ctx, 0x24, 0x100000); // WaitSynchronization1
        CHECK(ctx.r[0] == kernel::RESULT_OK);

        // TLS slot 1 must be recycled every single time (never creeping up unboundedly!)
        CHECK(mem::read32(marker_addr) == mem::TLS_BASE + kernel::TLS_SLOT_SIZE);
        // Active thread count must drop right back to 1 (main thread only)
        CHECK(query_active_threads_via_svc(ctx, res_limit) == 1);

        ctx.r[0] = th_h;
        recomp_svc(&ctx, 0x23, 0x100000); // CloseHandle
        CHECK(ctx.r[0] == kernel::RESULT_OK);
    }
    CHECK(g_worker_runs.load(std::memory_order_acquire) == 60u);

    // Wait briefly for detached OS thread to unwind & release its local shared_ptr<Thread>.
    for (int spin = 0; spin < 200 && !last_weak.expired(); spin++)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(last_weak.expired());

    // ---- 3DS-01: Concurrent threads across multiple TLS pages -> page decommit on exit ----
    ctx.r[1] = 1u; // Sticky event
    recomp_svc(&ctx, 0x17, 0x100000); // CreateEvent
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle gate_ev = ctx.r[1];

    std::vector<kernel::Handle> concurrent_threads;
    std::vector<std::weak_ptr<kernel::Thread>> concurrent_weak;
    g_worker_runs.store(0, std::memory_order_relaxed);
    for (int i = 0; i < 16; i++) {
        ctx.r[0] = 0x28u;
        ctx.r[1] = GUEST_WORKER_WAIT_EVENT_EXIT;
        ctx.r[2] = gate_ev;
        ctx.r[3] = GUEST_SCRATCH_BASE + 0x3000u;
        ctx.r[4] = 0u;
        recomp_svc(&ctx, 0x08, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        concurrent_threads.push_back(ctx.r[1]);
        std::unique_lock lk(kernel::k().lock);
        concurrent_weak.push_back(kernel::get<kernel::Thread>(ctx.r[1]));
    }
    CHECK(query_active_threads_via_svc(ctx, res_limit) == 17);
    // 17 live threads occupy slots 0..16 -> TLS pages 0, 1, and 2 are committed!
    CHECK(mem::is_committed(mem::TLS_BASE));
    CHECK(mem::is_committed(mem::TLS_BASE + mem::PAGE));
    CHECK(mem::is_committed(mem::TLS_BASE + 2 * mem::PAGE));

    // Signal event so all 16 worker threads wake and exit via svcExitThread.
    ctx.r[0] = gate_ev;
    recomp_svc(&ctx, 0x18, 0x100000); // SignalEvent
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    for (kernel::Handle th_h : concurrent_threads) {
        ctx.r[0] = th_h;
        ctx.r[2] = 0xFFFFFFFFu;
        ctx.r[3] = 0xFFFFFFFFu;
        recomp_svc(&ctx, 0x24, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        ctx.r[0] = th_h;
        recomp_svc(&ctx, 0x23, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
    }
    CHECK(g_worker_runs.load(std::memory_order_acquire) == 16u);
    CHECK(query_active_threads_via_svc(ctx, res_limit) == 1);
    // Higher TLS pages 1 and 2 must be cleanly decommitted once their slots are all released!
    CHECK(mem::is_committed(mem::TLS_BASE));
    CHECK(!mem::is_committed(mem::TLS_BASE + mem::PAGE));
    CHECK(!mem::is_committed(mem::TLS_BASE + 2 * mem::PAGE));
    for (auto &w : concurrent_weak) {
        for (int spin = 0; spin < 200 && !w.expired(); spin++)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(w.expired());
    }

    ctx.r[0] = gate_ev;
    recomp_svc(&ctx, 0x23, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    // ---- 3DS-01: Thread exiting via svcExitThread releases held Mutex ----
    ctx.r[1] = 0u; // initially unlocked
    recomp_svc(&ctx, 0x13, 0x100000); // CreateMutex
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle mtx_h = ctx.r[1];

    ctx.r[0] = 0x28u;
    ctx.r[1] = GUEST_WORKER_HOLD_MUTEX;
    ctx.r[2] = mtx_h;
    ctx.r[3] = GUEST_SCRATCH_BASE + 0x3000u;
    ctx.r[4] = 0u;
    recomp_svc(&ctx, 0x08, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle holder_h = ctx.r[1];

    ctx.r[0] = holder_h;
    ctx.r[2] = 0xFFFFFFFFu;
    ctx.r[3] = 0xFFFFFFFFu;
    recomp_svc(&ctx, 0x24, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    // Mutex must be free for main thread to acquire with timeout == 0!
    ctx.r[0] = mtx_h;
    ctx.r[2] = 0u;
    ctx.r[3] = 0u;
    recomp_svc(&ctx, 0x24, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    ctx.r[0] = mtx_h;
    recomp_svc(&ctx, 0x14, 0x100000); // ReleaseMutex
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    ctx.r[0] = holder_h;
    recomp_svc(&ctx, 0x23, 0x100000);
    ctx.r[0] = mtx_h;
    recomp_svc(&ctx, 0x23, 0x100000);

    // ---- 3DS-01: Stale arm_wait_timeout after thread destruction must not UAF ----
    {
        std::unique_lock lk(kernel::k().lock);
        auto temp_t = std::make_shared<kernel::Thread>(kernel::cpu_at(kernel::MAX_GUEST_CPUS - 1));
        temp_t->wait_id = 42;
        temp_t->state = kernel::ThreadState::Waiting;
        kernel::arm_wait_timeout(temp_t.get(), 0); // immediately due
        temp_t.reset(); // destroy Thread before timer fires!
        kernel::run_due_timers(); // must safely lock weak_ptr -> null and skip!
    }

    // ---- 3DS-10: set_paused() does NOT take k().lock, sets atomic preempt flag, and ticks() is monotonic ----
    {
        std::unique_lock lk(kernel::k().lock);
        std::atomic<bool> pause_done{false};
        std::thread ui_thread([&] {
            kernel::set_paused(true);
            CHECK(kernel::is_paused());
            CHECK(recomp_load_preempt(recomp_preempt_flag) != 0u);
            kernel::set_paused(false);
            CHECK(!kernel::is_paused());
            pause_done.store(true, std::memory_order_release);
        });
        ui_thread.join();
        CHECK(pause_done.load(std::memory_order_acquire));
    }

    // Monotonicity of kernel::ticks() under concurrent pause/unpause churn
    {
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            uint64_t prev = kernel::ticks();
            while (!stop.load(std::memory_order_acquire)) {
                uint64_t now = kernel::ticks();
                CHECK(now >= prev);
                prev = now;
            }
        });
        for (int i = 0; i < 200; i++) {
            kernel::set_paused(true);
            kernel::set_paused(false);
        }
        stop.store(true, std::memory_order_release);
        reader.join();
        CHECK(!kernel::is_paused());
    }

    ctx.r[0] = res_limit;
    recomp_svc(&ctx, 0x23, 0x100000);
}

void test_kernel_speed_scaling() {
    // 3DS-58: default speed is 1, clamped to [1, 10]
    CHECK(kernel::speed() == 1);
    kernel::set_speed(0);
    CHECK(kernel::speed() == 1);
    kernel::set_speed(-5);
    CHECK(kernel::speed() == 1);
    kernel::set_speed(4);
    CHECK(kernel::speed() == 4);
    kernel::set_speed(10);
    CHECK(kernel::speed() == 10);
    kernel::set_speed(99);
    CHECK(kernel::speed() == 10);
    kernel::set_speed(1);
    CHECK(kernel::speed() == 1);

    // Pure wait scaling helper
    CHECK(kernel::scale_wait_ns(0, 4) == 0);
    CHECK(kernel::scale_wait_ns(1, 4) == 1);
    CHECK(kernel::scale_wait_ns(16'000'000ull, 1) == 16'000'000ull);
    CHECK(kernel::scale_wait_ns(16'000'000ull, 4) == 4'000'000ull);
    CHECK(kernel::scale_wait_ns(16'000'000ull, 10) == 1'600'000ull);
    CHECK(kernel::scale_wait_ns(16'000'000ull, 0) == 16'000'000ull);
    CHECK(kernel::scale_wait_ns(16'000'000ull, 99) == 1'600'000ull);

    // set_speed() must NOT block on k().lock
    {
        std::unique_lock lk(kernel::k().lock);
        std::atomic<bool> done{false};
        std::thread ui([&] {
            kernel::set_speed(6);
            CHECK(kernel::speed() == 6);
            kernel::set_speed(1);
            CHECK(kernel::speed() == 1);
            done.store(true, std::memory_order_release);
        });
        ui.join();
        CHECK(done.load(std::memory_order_acquire));
    }

    // Strict monotonicity of ticks() under concurrent speed and pause churn
    {
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            uint64_t prev = kernel::ticks();
            while (!stop.load(std::memory_order_acquire)) {
                uint64_t now = kernel::ticks();
                CHECK(now >= prev);
                prev = now;
            }
        });
        for (int i = 0; i < 150; i++) {
            kernel::set_speed((i % 10) + 1);
            if (i % 5 == 0) {
                kernel::set_paused(true);
                kernel::set_speed(1);
                kernel::set_paused(false);
            }
        }
        kernel::set_speed(1);
        stop.store(true, std::memory_order_release);
        reader.join();
    }

    // Physical wall-clock acceleration of ticks() and scheduled timers (when not in fixed_clock mode)
    if (!kernel::fixed_clock()) {
        kernel::set_speed(1);
        bool fired = false;
        {
            std::unique_lock lk(kernel::k().lock);
            kernel::schedule_timer(120'000'000ull, [&] { fired = true; });
        }
        const auto slept_from = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        {
            std::unique_lock lk(kernel::k().lock);
            kernel::run_due_timers();
        }
        // (a busy machine may sleep past the deadline: then the timer is right to fire)
        CHECK(!fired || std::chrono::steady_clock::now() - slept_from >= std::chrono::milliseconds(110));

        // At 8x speed, 30 ms wall-clock advances virtual time by ~240 ms (> 120 ms deadline)
        uint64_t t0 = kernel::ticks();
        kernel::set_speed(8);
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        uint64_t t1 = kernel::ticks();
        kernel::set_speed(1);
        uint64_t dt_ns = kernel::ticks_to_ns(t1 - t0);
        CHECK(dt_ns >= 150'000'000ull);
        {
            std::unique_lock lk(kernel::k().lock);
            kernel::run_due_timers();
        }
        CHECK(fired);
    }
    kernel::set_speed(1);
}

static void test_datetime_computation() {
    // 1970-01-01 00:00:00 UTC == 2208988800 s since 1900-01-01 00:00:00
    CHECK(kernel::compute_datetime_ms(0, 0) == 2208988800000ull);
    // UTC+2 (+7200 s) adds 7200000 ms
    CHECK(kernel::compute_datetime_ms(1'000'000ll, 7200) == 2208988800000ull + 1'000'000ull + 7'200'000ull);
    // UTC-5 (-18000 s) subtracts 18000000 ms
    CHECK(kernel::compute_datetime_ms(1'700'000'000'000ll, -18000) ==
          2208988800000ull + 1'700'000'000'000ull - 18'000'000ull);
    // Underflow before 1900 clamps to 0
    CHECK(kernel::compute_datetime_ms(-3'000'000'000'000ll, 0) == 0ull);
}

static void test_recomp_fpscr_and_exclusive_monitor() {
    constexpr uint32_t RMODE_RN = 0u << 22;
    constexpr uint32_t RMODE_RP = 1u << 22;
    constexpr uint32_t RMODE_RM = 2u << 22;
    constexpr uint32_t RMODE_RZ = 3u << 22;

    // Ties-to-even (RN) and just-below-0.5 edge case
    CHECK(int32_t(vfp_to_s32(0.5, RMODE_RN, 0)) == 0);
    CHECK(int32_t(vfp_to_s32(1.5, RMODE_RN, 0)) == 2);
    CHECK(int32_t(vfp_to_s32(2.5, RMODE_RN, 0)) == 2);
    CHECK(int32_t(vfp_to_s32(-0.5, RMODE_RN, 0)) == 0);
    CHECK(int32_t(vfp_to_s32(-1.5, RMODE_RN, 0)) == -2);
    CHECK(int32_t(vfp_to_s32(-2.5, RMODE_RN, 0)) == -2);
    CHECK(int32_t(vfp_to_s32(0.49999999999999994, RMODE_RN, 0)) == 0);

    // FPSCR RMode RP (+Inf), RM (-Inf), RZ (zero)
    CHECK(int32_t(vfp_to_s32(1.1, RMODE_RP, 0)) == 2);
    CHECK(int32_t(vfp_to_s32(-1.1, RMODE_RP, 0)) == -1);
    CHECK(int32_t(vfp_to_s32(1.9, RMODE_RM, 0)) == 1);
    CHECK(int32_t(vfp_to_s32(-1.1, RMODE_RM, 0)) == -2);
    CHECK(int32_t(vfp_to_s32(1.9, RMODE_RZ, 0)) == 1);
    CHECK(int32_t(vfp_to_s32(-1.9, RMODE_RZ, 0)) == -1);

    // round_zero=1 overrides FPSCR RMode (VCVT always truncates)
    CHECK(int32_t(vfp_to_s32(1.9, RMODE_RP, 1)) == 1);
    CHECK(int32_t(vfp_to_s32(-1.9, RMODE_RM, 1)) == -1);

    // Unsigned, NaN, and saturation
    CHECK(vfp_to_u32(1.1, RMODE_RP, 0) == 2u);
    CHECK(vfp_to_u32(1.9, RMODE_RM, 0) == 1u);
    CHECK(vfp_to_u32(-0.5, RMODE_RN, 0) == 0u);
    CHECK(vfp_to_s32(double(NAN), RMODE_RP, 0) == 0u);
    CHECK(vfp_to_u32(double(NAN), RMODE_RP, 0) == 0u);
    CHECK(vfp_to_s32(double(INFINITY), RMODE_RN, 0) == 0x7FFFFFFFu);
    CHECK(vfp_to_s32(-double(INFINITY), RMODE_RN, 0) == 0x80000000u);
    CHECK(vfp_to_u32(double(INFINITY), RMODE_RN, 0) == 0xFFFFFFFFu);
    CHECK(vfp_to_u32(-double(INFINITY), RMODE_RN, 0) == 0u);

    // Exclusive monitor: preserved when recomp_preempt does not switch, cleared by SVC and preemption
    kernel::Thread *cur = kernel::current_thread();
    CHECK(cur != nullptr);
    Ctx &ctx = cur->ctx;

    ctx.excl_valid = 1;
    ctx.excl_addr = 0x14000000u;
    recomp_preempt(&ctx); // no higher-priority thread ready -> no switch -> reservation stays valid
    CHECK(ctx.excl_valid == 1u);

    // SVC clears exclusive monitor
    recomp_svc(&ctx, 0x28, 0x100000); // svcGetSystemTick
    CHECK(ctx.excl_valid == 0u);

    // Preemption by a higher-priority thread clears exclusive monitor
    ctx.excl_valid = 1;
    ctx.excl_addr = 0x14000000u;
    // Create higher-priority worker (priority 0x20 < main's 0x30) directly without calling SVC
    // (which would itself clear excl_valid), then let recomp_preempt switch to it.
    {
        std::unique_lock lk(kernel::k().lock);
        auto hi = kernel::create_thread(GUEST_WORKER_SVC_EXIT, 0u, 0x10004000u, 0x20, true);
        CHECK(hi != nullptr);
        kernel::make_ready(hi.get());
    }
    CHECK(recomp_load_preempt(recomp_preempt_flag) != 0u);
    recomp_preempt(&ctx); // switches to hi, which exits, then resumes main
    CHECK(ctx.excl_valid == 0u);
}

static void mock_cro_fn_v1(Ctx *) {}
static void mock_cro_fn_v2(Ctx *) {}

static void test_cro_lookup_cache_and_invalidation() {
    constexpr uint32_t CRO_ADDR = 0x09100040u;
    constexpr uint32_t CRO_COLLIDE_ADDR = CRO_ADDR + (4096u * 4u); // same (addr >> 2) & 0xFFF slot

    g_mock_cro_addr.store(CRO_ADDR, std::memory_order_release);
    g_mock_cro_fn.store(mock_cro_fn_v1, std::memory_order_release);
    g_mock_cro_gen.fetch_add(1, std::memory_order_acq_rel);
    g_mock_cro_lookup_calls.store(0, std::memory_order_relaxed);

    // First lookup misses cache -> calls cro::lookup once.
    CHECK(kernel::lookup(CRO_ADDR) == mock_cro_fn_v1);
    CHECK(g_mock_cro_lookup_calls.load() == 1u);

    // 1000 repeated lookups (including Thumb LSB=1) hit thread_local cache with ZERO cro::lookup calls!
    for (int i = 0; i < 1000; i++) {
        CHECK(kernel::lookup(CRO_ADDR | uint32_t(i & 1)) == mock_cro_fn_v1);
    }
    CHECK(g_mock_cro_lookup_calls.load() == 1u);

    // Static .code lookup also caches cleanly without calling cro::lookup.
    CHECK(kernel::lookup(GUEST_WORKER_SVC_EXIT) == guest_worker_svc_exit);
    CHECK(kernel::lookup(GUEST_WORKER_SVC_EXIT | 1u) == guest_worker_svc_exit);
    CHECK(g_mock_cro_lookup_calls.load() == 1u);

    // Colliding address with same slot index must NOT return the cached CRO_ADDR entry.
    CHECK(kernel::lookup(CRO_COLLIDE_ADDR) == nullptr);
    CHECK(g_mock_cro_lookup_calls.load() == 2u);

    // Unload CRO (bump code_generation, clear fn) -> cached entry immediately invalidated!
    g_mock_cro_fn.store(nullptr, std::memory_order_release);
    g_mock_cro_gen.fetch_add(1, std::memory_order_acq_rel);
    CHECK(kernel::lookup(CRO_ADDR) == nullptr);
    CHECK(g_mock_cro_lookup_calls.load() == 3u);

    // Reload CRO at same address with new fn -> resolves new pointer and caches it!
    g_mock_cro_fn.store(mock_cro_fn_v2, std::memory_order_release);
    g_mock_cro_gen.fetch_add(1, std::memory_order_acq_rel);
    CHECK(kernel::lookup(CRO_ADDR) == mock_cro_fn_v2);
    CHECK(g_mock_cro_lookup_calls.load() == 4u);
    for (int i = 0; i < 200; i++) CHECK(kernel::lookup(CRO_ADDR) == mock_cro_fn_v2);
    CHECK(g_mock_cro_lookup_calls.load() == 4u);

    g_mock_cro_fn.store(nullptr, std::memory_order_release);
    g_mock_cro_gen.fetch_add(1, std::memory_order_acq_rel);
}

// No savestate while a hook of the runtime is on a guest thread's stack: the state would hold pointers
// to this process's memory and the compiler's stack guard, and stop the program when loaded.
static void test_no_state_inside_a_call_hook() {
    kernel::Thread *cur = kernel::current_thread();
    CHECK(cur != nullptr);
    Ctx &ctx = cur->ctx;
    ctx.r[1] = 0; // one shot
    recomp_svc(&ctx, 0x17, 0x100000); // CreateEvent
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    const kernel::Handle event = ctx.r[1];
    kernel::add_call_hook({GUEST_HOOKED}, test_call_hook); // stays: no other test calls that function
    ctx.r[0] = 0x28u;
    ctx.r[1] = GUEST_WORKER_HOOKED;
    ctx.r[2] = event;
    ctx.r[3] = GUEST_SCRATCH_BASE + 0x3000u;
    ctx.r[4] = 0u;
    recomp_svc(&ctx, 0x08, 0x100000); // CreateThread
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    const kernel::Handle worker = ctx.r[1];

    // busy threads seen each time the worker waits: in the hook, in the function the hook left to its
    // caller, in the function the hook runs, and outside
    const auto next = [&](int step) {
        while (g_hook_step.load(std::memory_order_acquire) != step) {
            ctx.r[0] = 1000000u, ctx.r[1] = 0u;
            recomp_svc(&ctx, 0x0A, 0x100000); // SleepThread
        }
        const int busy = kernel::busy_threads();
        g_hook_step.store(0, std::memory_order_release);
        ctx.r[0] = event;
        recomp_svc(&ctx, 0x18, 0x100000); // SignalEvent
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        return busy;
    };
    const int in_hook = next(1), after_hook = next(2), run_by_hook = next(2), outside = next(3);
    CHECK(in_hook == outside + 1);
    CHECK(after_hook == outside);
    CHECK(run_by_hook == outside + 1);

    ctx.r[0] = worker, ctx.r[2] = 0xFFFFFFFFu, ctx.r[3] = 0xFFFFFFFFu;
    recomp_svc(&ctx, 0x24, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    for (kernel::Handle h : {worker, event}) {
        ctx.r[0] = h;
        recomp_svc(&ctx, 0x23, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
    }
}

// A loop that only waits for a thread of higher priority sleeps instead of turning, and ends as soon.
static void test_idle_loop_sleeps() {
    kernel::Thread *cur = kernel::current_thread();
    CHECK(cur != nullptr);
    Ctx &ctx = cur->ctx;
    mem::write32(IDLE_COUNTER, 0);
    ctx.r[1] = 0; // one shot
    recomp_svc(&ctx, 0x17, 0x100000); // CreateEvent
    const kernel::Handle event = ctx.r[1];
    kernel::Handle threads[2];
    const struct { uint32_t priority, entry, stack; } made[2] = {{0x20u, GUEST_WORKER_TICKER, 0x3000u}, {0x28u, GUEST_WORKER_IDLE_LOOP, 0x6000u}};
    const auto started = std::chrono::steady_clock::now();
    std::thread screen([&] {
        for (int i = 0; i < 3; i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            std::lock_guard lk(kernel::k().lock);
            std::dynamic_pointer_cast<kernel::Event>(kernel::get_handle(event))->signal();
        }
    });
    for (int i = 0; i < 2; i++) {
        ctx.r[0] = made[i].priority, ctx.r[1] = made[i].entry, ctx.r[2] = event, ctx.r[3] = GUEST_SCRATCH_BASE + made[i].stack, ctx.r[4] = 0u;
        recomp_svc(&ctx, 0x08, 0x100000); // CreateThread
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        threads[i] = ctx.r[1];
    }
    for (kernel::Handle h : threads) {
        ctx.r[0] = h, ctx.r[2] = 0xFFFFFFFFu, ctx.r[3] = 0xFFFFFFFFu;
        recomp_svc(&ctx, 0x24, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        ctx.r[0] = h;
        recomp_svc(&ctx, 0x23, 0x100000);
    }
    screen.join();
    ctx.r[0] = event;
    recomp_svc(&ctx, 0x23, 0x100000);
    CHECK(mem::read32(IDLE_COUNTER) == 3u);
    CHECK(std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(85));
    CHECK(g_idle_turns.load() >= 4 && g_idle_turns.load() < 1000); // turning: millions
}

// The game's wait, found by its code, whatever its addresses; not when a second place looks the same.
static void test_screen_wait_found() {
    const uint32_t wait[] = {0xE92D4070u, 0xEBFFD802u, 0xE59F5054u, 0xE59F4054u, 0xE1A00005u, 0xEB01955Fu,
                             0xE59411D4u, 0xE1510000u, 0x0AFFFFFAu, 0xEBFFCF02u};
    std::vector<uint32_t> code(40, 0xE1A00000u);
    CHECK(game::screen_wait::find(code.data(), uint32_t(code.size()), 0x100000u) == 0u);
    std::copy(std::begin(wait), std::end(wait), code.begin() + 7);
    CHECK(game::screen_wait::find(code.data(), uint32_t(code.size()), 0x100000u) == 0x100000u + 7 * 4);
    CHECK(game::screen_wait::find(code.data(), 12u, 0x100000u) == 0u); // cut short
    std::copy(std::begin(wait), std::end(wait), code.begin() + 25);
    CHECK(game::screen_wait::find(code.data(), uint32_t(code.size()), 0x100000u) == 0u);
}

static void test_shared_memory_reclaim_new_svcs_and_bounds() {
    kernel::Thread *cur = kernel::current_thread();
    CHECK(cur != nullptr);
    Ctx &ctx = cur->ctx;

    // 1. Shared memory virtual address arena strictly below LINEAR_BASE (0x14000000) with reclaim.
    // Cycle 80 MiB (> 64 MiB arena capacity) via MapMemoryBlock(addr=0) + UnmapMemoryBlock.
    constexpr uint32_t BLOCK_SZ = 0x00400000u; // 4 MiB
    for (int i = 0; i < 20; i++) {
        kernel::Handle h = 0;
        std::shared_ptr<kernel::SharedMemory> sm;
        {
            std::unique_lock lk(kernel::k().lock);
            sm = std::make_shared<kernel::SharedMemory>();
            sm->size = BLOCK_SZ;
            sm->name = "reclaim_test";
            h = kernel::add_handle(sm);
        }
        ctx.r[0] = h;
        ctx.r[1] = 0u; // let kernel pick inside [0x10000000, LINEAR_BASE)
        ctx.r[2] = 3u;
        ctx.r[3] = 3u;
        recomp_svc(&ctx, 0x1F, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        CHECK(sm->mapped);
        CHECK(sm->address >= 0x10000000u && uint64_t(sm->address) + BLOCK_SZ <= mem::LINEAR_BASE);
        CHECK(mem::is_committed(sm->address));

        ctx.r[0] = h;
        ctx.r[1] = sm->address;
        recomp_svc(&ctx, 0x20, 0x100000); // UnmapMemoryBlock
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        CHECK(!sm->mapped);

        ctx.r[0] = h;
        recomp_svc(&ctx, 0x23, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
    }

    // Fill the entire 64 MiB shared arena without unmapping -> next allocation must return OUT_OF_MEMORY
    // instead of overflowing into mem::LINEAR_BASE (0x14000000).
    std::vector<std::pair<kernel::Handle, std::shared_ptr<kernel::SharedMemory>>> live_shm;
    for (int i = 0; i < 16; i++) {
        std::unique_lock lk(kernel::k().lock);
        auto sm = std::make_shared<kernel::SharedMemory>();
        sm->size = BLOCK_SZ;
        sm->name = "fill_test";
        live_shm.push_back({kernel::add_handle(sm), sm});
    }
    for (auto &[h, sm] : live_shm) {
        ctx.r[0] = h;
        ctx.r[1] = 0u;
        ctx.r[2] = 3u;
        ctx.r[3] = 3u;
        recomp_svc(&ctx, 0x1F, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        CHECK(sm->address >= 0x10000000u && uint64_t(sm->address) + BLOCK_SZ <= mem::LINEAR_BASE);
    }
    {
        kernel::Handle extra_h = 0;
        {
            std::unique_lock lk(kernel::k().lock);
            auto extra = std::make_shared<kernel::SharedMemory>();
            extra->size = mem::PAGE;
            extra->name = "overflow_test";
            extra_h = kernel::add_handle(extra);
        }
        ctx.r[0] = extra_h;
        ctx.r[1] = 0u;
        ctx.r[2] = 3u;
        ctx.r[3] = 3u;
        recomp_svc(&ctx, 0x1F, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OUT_OF_MEMORY);
        ctx.r[0] = extra_h;
        recomp_svc(&ctx, 0x23, 0x100000);
    }
    for (auto &[h, sm] : live_shm) {
        ctx.r[0] = h;
        ctx.r[1] = sm->address;
        recomp_svc(&ctx, 0x20, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
        ctx.r[0] = h;
        recomp_svc(&ctx, 0x23, 0x100000);
    }
    CHECK(kernel::k().shared_alloc.used() == 0u);

    // 2. New SVCs: 0x0D GetThreadAffinityMask, 0x0E SetThreadAffinityMask, 0x0F GetThreadIdealProcessor,
    //    0x10 SetThreadIdealProcessor, 0x11 GetProcessorID, and 0x2E/0x52/0x53/0x54 data cache ops.
    constexpr uint32_t AFF_ADDR = GUEST_SCRATCH_BASE + 0x500u;
    *mem::ptr(AFF_ADDR) = 0xAAu;
    ctx.r[0] = AFF_ADDR;
    ctx.r[1] = kernel::CURRENT_THREAD;
    ctx.r[2] = 2u;
    recomp_svc(&ctx, 0x0D, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(*mem::ptr(AFF_ADDR) == 0x01u);

    *mem::ptr(AFF_ADDR) = 0x03u;
    ctx.r[0] = kernel::CURRENT_THREAD;
    ctx.r[1] = AFF_ADDR;
    ctx.r[2] = 2u;
    recomp_svc(&ctx, 0x0E, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    *mem::ptr(AFF_ADDR) = 0x00u;
    ctx.r[0] = AFF_ADDR;
    ctx.r[1] = kernel::CURRENT_THREAD;
    ctx.r[2] = 2u;
    recomp_svc(&ctx, 0x0D, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(*mem::ptr(AFF_ADDR) == 0x03u);

    // Uncommitted affinity pointer rejected safely
    ctx.r[0] = 0x09990000u;
    ctx.r[1] = kernel::CURRENT_THREAD;
    ctx.r[2] = 2u;
    recomp_svc(&ctx, 0x0D, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[0] = kernel::CURRENT_THREAD;
    ctx.r[1] = 0x09990000u;
    ctx.r[2] = 2u;
    recomp_svc(&ctx, 0x0E, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    ctx.r[1] = kernel::CURRENT_THREAD;
    recomp_svc(&ctx, 0x0F, 0x100000); // GetThreadIdealProcessor -> r1 = 0
    CHECK(ctx.r[0] == kernel::RESULT_OK && ctx.r[1] == 0u);

    ctx.r[0] = kernel::CURRENT_THREAD;
    ctx.r[1] = 0u;
    recomp_svc(&ctx, 0x10, 0x100000); // SetThreadIdealProcessor
    CHECK(ctx.r[0] == kernel::RESULT_OK);

    ctx.r[0] = 0xDEADBEEFu;
    recomp_svc(&ctx, 0x11, 0x100000); // GetProcessorID -> r0 = 0
    CHECK(ctx.r[0] == 0u);

    for (uint32_t cache_svc : {0x2Eu, 0x52u, 0x53u, 0x54u}) {
        ctx.r[0] = kernel::CURRENT_PROCESS;
        ctx.r[1] = GUEST_SCRATCH_BASE;
        ctx.r[2] = mem::PAGE;
        recomp_svc(&ctx, cache_svc, 0x100000);
        CHECK(ctx.r[0] == kernel::RESULT_OK);
    }

    // 3. ControlMemory(MEMOP_FREE) on linear heap invalidates BOTH GPU and software texture cache.
    ctx.r[0] = 0x10003u; // MEMOP_COMMIT | MEMOP_LINEAR
    ctx.r[1] = 0u;
    ctx.r[3] = 2 * mem::PAGE;
    ctx.r[4] = 3u;
    recomp_svc(&ctx, 0x01, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    const uint32_t lin_addr = ctx.r[1];

    const uint64_t gpu_inv_before = g_gpu_invalidations.load();
    const uint64_t tex_inv_before = g_tex_cache_invalidations.load();
    ctx.r[0] = 1u; // MEMOP_FREE
    ctx.r[1] = lin_addr;
    ctx.r[3] = 2 * mem::PAGE;
    recomp_svc(&ctx, 0x01, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    CHECK(g_gpu_invalidations.load() == gpu_inv_before + 1u);
    CHECK(g_tex_cache_invalidations.load() == tex_inv_before + 1u);

    // 4. Bounds-checked guest pointers in svc.cpp (uncommitted addresses rejected with RESULT_INVALID_COMBINATION)
    // MEMOP_MAP from uncommitted source
    ctx.r[0] = 4u; // MEMOP_MAP
    ctx.r[1] = 0x0F000000u;
    ctx.r[2] = 0x09990000u; // uncommitted
    ctx.r[3] = mem::PAGE;
    ctx.r[4] = 3u;
    recomp_svc(&ctx, 0x01, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    // WaitSynchronizationN with uncommitted handle array
    ctx.r[0] = 0u;
    ctx.r[1] = 0x09990000u;
    ctx.r[2] = 1u;
    ctx.r[3] = 0u;
    ctx.r[4] = 0u;
    recomp_svc(&ctx, 0x25, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    // ArbitrateAddress with uncommitted address
    recomp_svc(&ctx, 0x21, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_OK);
    kernel::Handle arb_h = ctx.r[1];
    ctx.r[0] = arb_h;
    ctx.r[1] = 0x09990000u;
    ctx.r[2] = 3u;
    ctx.r[3] = 1u;
    ctx.r[4] = 0u;
    ctx.r[5] = 0u;
    recomp_svc(&ctx, 0x22, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);
    ctx.r[0] = arb_h;
    recomp_svc(&ctx, 0x23, 0x100000);

    // GetResourceLimitValues with uncommitted names/out
    ctx.r[0] = 0x09990000u;
    ctx.r[2] = 0x09990100u;
    ctx.r[3] = 1u;
    recomp_svc(&ctx, 0x39, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    // ConnectToPort with uncommitted string pointer
    ctx.r[1] = 0x09990000u;
    recomp_svc(&ctx, 0x2D, 0x100000);
    CHECK(ctx.r[0] == kernel::RESULT_INVALID_COMBINATION);

    // 5. Bounds-checked guest pointers in fs.cpp File::Read/Write and Directory::Read
    auto fs_svc = hle::get_service("fs:USER");
    CHECK(fs_svc != nullptr);
    auto run_fs = [&](hle::Service &s, const std::vector<uint32_t> &words, uint32_t *out = nullptr) {
        uint32_t cmd[64]{};
        for (size_t i = 0; i < words.size() && i < 64; i++) cmd[i] = words[i];
        hle::Request req{};
        req.cmd = cmd;
        std::memcpy(req.in, cmd, sizeof cmd);
        s.handle(req);
        if (out) std::memcpy(out, cmd, sizeof cmd);
        return cmd[1];
    };
    g_test_state_dir = std::filesystem::temp_directory_path() / "ie3_test_kernel_fs_bounds";
    std::error_code ec;
    std::filesystem::remove_all(g_test_state_dir, ec);
    uint32_t fs_out[64]{};
    // Open SDMC archive (9)
    CHECK(run_fs(*fs_svc, {(0x080Cu << 16) | (3u << 6) | 2u, 9u, 1u, 0u, 0u, 0u}, fs_out) == kernel::RESULT_OK);
    const uint32_t a_lo = fs_out[2], a_hi = fs_out[3];
    // OpenFile /bounds.bin with create|write|read (flags = 7)
    constexpr uint32_t PATH_ADDR = GUEST_SCRATCH_BASE + 0x600u;
    std::memcpy(mem::ptr(PATH_ADDR), "/bounds.bin", 12);
    CHECK(run_fs(*fs_svc,
                 {(0x0802u << 16) | (7u << 6) | 2u, 0u, a_lo, a_hi, 3u, 12u, 7u, 0u, 0u, PATH_ADDR},
                 fs_out) == kernel::RESULT_OK);
    auto file_sess = kernel::get<kernel::Session>(fs_out[3]);
    CHECK(file_sess != nullptr && file_sess->service != nullptr);
    // File::Write with uncommitted src -> RESULT_INVALID_COMBINATION
    CHECK(run_fs(*file_sess->service, {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 64u, 0u, 0u, 0x09990000u}) ==
          kernel::RESULT_INVALID_COMBINATION);
    // File::Read with uncommitted dest -> RESULT_INVALID_COMBINATION
    CHECK(run_fs(*file_sess->service, {(0x0802u << 16) | (3u << 6) | 2u, 0u, 0u, 64u, 0u, 0x09990000u}) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_fs(*file_sess->service, {(0x0808u << 16)}) == kernel::RESULT_OK); // Close

    // OpenDirectory "/" and Directory::Read with uncommitted dest -> RESULT_INVALID_COMBINATION
    std::memcpy(mem::ptr(PATH_ADDR), "/", 2);
    CHECK(run_fs(*fs_svc, {(0x080Bu << 16) | (4u << 6) | 2u, a_lo, a_hi, 3u, 2u, 0u, PATH_ADDR}, fs_out) ==
          kernel::RESULT_OK);
    auto dir_sess = kernel::get<kernel::Session>(fs_out[3]);
    CHECK(dir_sess != nullptr && dir_sess->service != nullptr);
    CHECK(run_fs(*dir_sess->service, {(0x0801u << 16) | (1u << 6) | 2u, 4u, 0u, 0x09990000u}) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_fs(*dir_sess->service, {(0x0802u << 16)}) == kernel::RESULT_OK); // Close
    std::filesystem::remove_all(g_test_state_dir, ec);
}

void test_save_archive_nonzero_write_callback() {
    auto fs_svc = hle::get_service("fs:USER");
    CHECK(fs_svc != nullptr);
    auto run_fs = [&](hle::Service &s, const std::vector<uint32_t> &words, uint32_t *out = nullptr) {
        uint32_t cmd[64]{};
        for (size_t i = 0; i < words.size() && i < 64; i++) cmd[i] = words[i];
        hle::Request req{};
        req.cmd = cmd;
        std::memcpy(req.in, cmd, sizeof cmd);
        s.handle(req);
        if (out) std::memcpy(out, cmd, sizeof cmd);
        return cmd[1];
    };

    static std::atomic<int> cb_calls{0};
    static uint64_t last_bytes = 0;
    static std::string last_file;
    cb_calls.store(0, std::memory_order_relaxed);
    last_bytes = 0;
    last_file.clear();
    hle::fs::set_save_write_callback([](const std::filesystem::path &path, uint64_t bytes) {
        cb_calls.fetch_add(1, std::memory_order_acq_rel);
        last_bytes = bytes;
        last_file = path.filename().string();
    });

    g_test_state_dir = std::filesystem::temp_directory_path() / "ie3_test_kernel_fs_save_zero";
    std::error_code ec;
    std::filesystem::remove_all(g_test_state_dir, ec);

    // Format and open SAVE_DATA archive (id = 4), matching IE3 first-boot flow.
    uint32_t fs_out[64]{};
    CHECK(run_fs(*fs_svc, {(0x084Cu << 16) | (1u << 6), 4u /*SAVE_DATA*/}, fs_out) == kernel::RESULT_OK);
    CHECK(run_fs(*fs_svc, {(0x080Cu << 16) | (3u << 6) | 2u, 4u /*SAVE_DATA*/, 1u, 0u, 0u, 0u}, fs_out) ==
          kernel::RESULT_OK);
    const uint32_t a_lo = fs_out[2], a_hi = fs_out[3];

    // 1) Simulate IE3 first-boot pre-allocation: write 65,536 zero bytes to /ina3O_save.dat, Flush, Close.
    constexpr uint32_t PATH_ADDR = GUEST_SCRATCH_BASE + 0x600u;
    constexpr uint32_t BUF_ADDR = GUEST_SCRATCH_BASE + 0x1000u;
    const char *save_name = "/ina3O_save.dat";
    std::memcpy(mem::ptr(PATH_ADDR), save_name, std::strlen(save_name) + 1);
    std::memset(mem::ptr(BUF_ADDR), 0, 4096);

    CHECK(run_fs(*fs_svc,
                 {(0x0802u << 16) | (7u << 6) | 2u, 0u, a_lo, a_hi, 3u, uint32_t(std::strlen(save_name) + 1), 7u, 0u,
                  0u, PATH_ADDR},
                 fs_out) == kernel::RESULT_OK);
    auto f_zero = kernel::get<kernel::Session>(fs_out[3]);
    CHECK(f_zero != nullptr && f_zero->service != nullptr);
    for (uint32_t off = 0; off < 65536; off += 4096) {
        CHECK(run_fs(*f_zero->service,
                     {(0x0803u << 16) | (4u << 6) | 2u, off, 0u, 4096u, 0u, 0u, BUF_ADDR}) == kernel::RESULT_OK);
    }
    CHECK(run_fs(*f_zero->service, {(0x0809u << 16)}) == kernel::RESULT_OK); // Flush
    CHECK(run_fs(*f_zero->service, {(0x0808u << 16)}) == kernel::RESULT_OK); // Close
    // All-zero pre-allocated save must NEVER fire save_write_cb (1.7.c-30).
    CHECK(cb_calls.load(std::memory_order_acquire) == 0);

    // 2) Real player save write containing non-zero bytes fires save_write_cb cleanly.
    CHECK(run_fs(*fs_svc,
                 {(0x0802u << 16) | (7u << 6) | 2u, 0u, a_lo, a_hi, 3u, uint32_t(std::strlen(save_name) + 1), 7u, 0u,
                  0u, PATH_ADDR},
                 fs_out) == kernel::RESULT_OK);
    auto f_real = kernel::get<kernel::Session>(fs_out[3]);
    CHECK(f_real != nullptr && f_real->service != nullptr);
    std::memcpy(mem::ptr(BUF_ADDR), "IE3SAVE!", 8);
    CHECK(run_fs(*f_real->service,
                 {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 256u, 0u, 0u, BUF_ADDR}) == kernel::RESULT_OK);
    CHECK(run_fs(*f_real->service, {(0x0809u << 16)}) == kernel::RESULT_OK); // Flush
    CHECK(run_fs(*f_real->service, {(0x0808u << 16)}) == kernel::RESULT_OK); // Close
    CHECK(cb_calls.load(std::memory_order_acquire) >= 1);
    CHECK(last_file == "ina3O_save.dat");
    CHECK(last_bytes >= 256);

    CHECK(run_fs(*fs_svc, {(0x080Eu << 16) | (2u << 6), a_lo, a_hi}) == kernel::RESULT_OK); // CloseArchive
    hle::fs::set_save_write_callback(nullptr);
    std::filesystem::remove_all(g_test_state_dir, ec);
}

// The game's save goes through the project's own file (game/save_store.h): the same requests as the
// game's, on the real files.
void test_save_store() {
    namespace stdfs = std::filesystem;
    auto fs_svc = hle::get_service("fs:USER");
    auto run = [&](hle::Service &s, const std::vector<uint32_t> &words, uint32_t *out = nullptr) {
        uint32_t cmd[64]{};
        for (size_t i = 0; i < words.size() && i < 64; i++) cmd[i] = words[i];
        hle::Request req{};
        req.cmd = cmd;
        std::memcpy(req.in, cmd, sizeof cmd);
        s.handle(req);
        if (out) std::memcpy(out, cmd, sizeof cmd);
        return cmd[1];
    };
    const auto file = [](const stdfs::path &p) {
        std::ifstream in(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    std::error_code ec;
    g_test_state_dir = stdfs::temp_directory_path() / "ie3_test_kernel_fs_save_zero" /* the runtime reads it once */;
    stdfs::remove_all(g_test_state_dir, ec);
    game::install_save_store("test");

    uint32_t out[64]{};
    const std::vector<uint32_t> format = {(0x084Cu << 16) | (1u << 6), 4u};
    CHECK(run(*fs_svc, format) == kernel::RESULT_OK);
    CHECK(run(*fs_svc, {(0x080Cu << 16) | (3u << 6) | 2u, 4u, 1u, 0u, 0u, 0u}, out) == kernel::RESULT_OK);
    const uint32_t lo = out[2], hi = out[3];
    constexpr uint32_t PATH = GUEST_SCRATCH_BASE + 0x600u, BUF = GUEST_SCRATCH_BASE + 0x1000u;
    const std::string name = "/ina3O_save.dat";
    std::memcpy(mem::ptr(PATH), name.c_str(), name.size() + 1);
    const auto open = [&] {
        CHECK(run(*fs_svc, {(0x0802u << 16) | (7u << 6) | 2u, 0u, lo, hi, 3u, uint32_t(name.size() + 1), 3u, 0u, 0u, PATH},
                  out) == kernel::RESULT_OK);
        return kernel::get<kernel::Session>(out[3])->service;
    };
    // CreateFile, then the image in parts
    CHECK(run(*fs_svc, {(0x0808u << 16) | (8u << 6) | 2u, 0u, lo, hi, 3u, uint32_t(name.size() + 1), 0u, 65536u, 0u, 0u,
                        PATH}) == kernel::RESULT_OK);
    stdfs::path dat;
    for (const auto &e : stdfs::recursive_directory_iterator(g_test_state_dir)) {
        if (e.path().filename() == "ina3O_save.dat") dat = e.path();
    }
    CHECK(!dat.empty());
    const stdfs::path ours = dat.parent_path() / "ina3O_save.iesave";
    const auto same = [&](char first) {
        const std::string bytes = file(dat);
        const game::Decoded d = game::decode(file(ours));
        CHECK(bytes.size() == 65536 && bytes[0] == first);
        CHECK(d.status == game::DecodeStatus::Ok && std::string(d.image.begin(), d.image.end()) == bytes);
    };
    auto f = open();
    CHECK(run(*f, {(0x0804u << 16)}, out) == kernel::RESULT_OK && out[2] == 65536);
    std::memset(mem::ptr(BUF), 'a', 4096);
    for (uint32_t at = 0; at < 65536; at += 4096) {
        CHECK(run(*f, {(0x0803u << 16) | (4u << 6) | 2u, at, 0u, 4096u, 0u, 0u, BUF}) == kernel::RESULT_OK);
    }
    CHECK(file(dat)[0] == 0); // half a save never reaches the disk
    CHECK(run(*f, {(0x0808u << 16)}) == kernel::RESULT_OK);
    same('a');

    // past the end: refused, nothing changes
    f = open();
    CHECK(run(*f, {(0x0803u << 16) | (4u << 6) | 2u, 65535u, 0u, 2u, 0u, 0u, BUF}) != kernel::RESULT_OK);
    std::memset(mem::ptr(BUF), 'b', 4096);
    CHECK(run(*f, {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 4096u, 0u, 0u, BUF}) == kernel::RESULT_OK);
    hle::fs::flush_all(); // the game window closes
    same('b');
    CHECK(run(*f, {(0x0808u << 16)}) == kernel::RESULT_OK);
    f = nullptr;

    // the launcher changed the file: the next open has its bytes
    std::ofstream(dat, std::ios::binary) << std::string(65536, 'c');
    f = open();
    CHECK(run(*f, {(0x0802u << 16) | (3u << 6) | 2u, 65530u, 0u, 4096u, 0u, BUF}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 6 && *mem::ptr(BUF) == 'c');
    CHECK(run(*f, {(0x0808u << 16)}) == kernel::RESULT_OK);
    f = nullptr;
    same('c');

    // The disk refuses the save (here a file stands where its folder was): the game is told, the old save stays whole, and
    // the refused one is written once the disk takes it, though the game closed it long ago.
    constexpr uint32_t WHOLE = GUEST_SCRATCH_BASE + 0x100000u;
    mem::commit(WHOLE, 65536);
    const auto write_all = [&](char byte) {
        std::memset(mem::ptr(WHOLE), byte, 65536);
        f = open();
        const uint32_t result = run(*f, {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 65536u, 0u, 0u, WHOLE});
        run(*f, {(0x0808u << 16)});
        f = nullptr;
        return result;
    };
    const stdfs::path folder = dat.parent_path(), away = folder.parent_path() / "away";
    const auto refuse = [&](bool on) {
        if (on) {
            stdfs::rename(folder, away);
            std::ofstream(folder) << "x";
        } else {
            stdfs::remove(folder);
            stdfs::rename(away, folder);
        }
    };
    static std::atomic<int> told{0};
    hle::fs::set_save_write_callback([](const stdfs::path &, uint64_t bytes) { told += bytes == 65536; });
    // Loading a state with the disk untouched: the save opens as it is, or the load is refused; no file changes.
    {
        const auto disk = [&] {
            std::map<std::string, std::string> all;
            for (const auto &e : stdfs::recursive_directory_iterator(g_test_state_dir))
                all[e.path().string()] = e.is_regular_file() ? file(e.path()) : "";
            return all;
        };
        const auto state_of = [&](hle::Service &s) {
            std::vector<uint8_t> bytes;
            state::Io io(bytes, false);
            s.state(io);
            CHECK(io.ok());
            return bytes;
        };
        const auto load = [&](std::vector<uint8_t> bytes, bool untouched, const char *kind = "fs.file") {
            auto made = g_dynamic.at(kind)();
            state::Io io(bytes, true);
            io.disk_untouched = untouched;
            made->state(io);
            return io.ok() ? made : nullptr;
        };
        const auto refused = [&](const std::vector<uint8_t> &bytes) {
            const auto was = disk();
            const bool no = !load(bytes, true);
            return no && disk() == was;
        };
        f = open();
        const std::vector<uint8_t> whole = state_of(*f);
        run(*f, {(0x0808u << 16)});
        f = nullptr;
        auto was = disk();
        f = load(whole, true);
        CHECK(f && disk() == was);
        CHECK(run(*f, {(0x0802u << 16) | (3u << 6) | 2u, 0u, 0u, 16u, 0u, BUF}, out) == kernel::RESULT_OK);
        CHECK(out[2] == 16 && *mem::ptr(BUF) == 'c');
        // what the game wrote and the disk does not have yet is not put aside for an older state
        std::memset(mem::ptr(BUF), 'c', 16);
        CHECK(run(*f, {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 16u, 0u, 0u, BUF}) == kernel::RESULT_OK);
        CHECK(refused(whole));
        CHECK(run(*f, {(0x0808u << 16)}) == kernel::RESULT_OK);
        f = nullptr;
        same('c');
        // one of the two files gone, cut, or different; a commit under way
        const std::string bytes_dat = file(dat), bytes_ours = file(ours);
        const auto put = [](const stdfs::path &p, const std::string &b) { std::ofstream(p, std::ios::binary) << b; };
        stdfs::remove(dat);
        CHECK(refused(whole));
        put(dat, bytes_dat.substr(0, 100));
        CHECK(refused(whole));
        put(dat, std::string(65536, 'q'));
        CHECK(refused(whole));
        put(dat, bytes_dat);
        stdfs::remove(ours);
        CHECK(refused(whole));
        put(ours, bytes_ours.substr(0, bytes_ours.size() / 2));
        CHECK(refused(whole));
        put(ours, bytes_ours);
        put(stdfs::path(ours) += ".part", "1 2");
        CHECK(refused(whole));
        stdfs::remove(stdfs::path(ours) += ".part");
        CHECK(load(whole, true) != nullptr);

        // a plain file, which no store keeps
        const auto text = [](std::vector<uint8_t> &b, const std::string &s) {
            const uint64_t n = s.size();
            b.insert(b.end(), reinterpret_cast<const uint8_t *>(&n), reinterpret_cast<const uint8_t *>(&n) + 8);
            b.insert(b.end(), s.begin(), s.end());
        };
        const auto plain = [&](const std::string &path) {
            std::vector<uint8_t> b(5 + 8 + 1); // the flags, the bytes written, writable
            b.back() = 1;
            text(b, path);
            return b;
        };
        put(g_test_state_dir / "other.bin", "hello");
        was = disk();
        CHECK(load(plain("@state/other.bin"), true) != nullptr && disk() == was);
        CHECK(refused(plain("@state/missing.bin")) && refused(plain("@state/none/missing.bin")));
        CHECK(refused(plain("@state/../ie3_outside.bin")) && refused(plain("")) && refused(plain("@state/game")));
        const stdfs::path outside = stdfs::temp_directory_path() / "ie3_test_kernel_fs_outside.bin";
        put(outside, "keep");
        CHECK(refused(plain("@state/../" + outside.filename().string())) && refused(plain(outside.string())));
#ifndef _WIN32
        stdfs::create_symlink(outside, g_test_state_dir / "link.bin");
        CHECK(refused(plain("@state/link.bin")));
        stdfs::remove(g_test_state_dir / "link.bin");
#endif
        CHECK(file(outside) == "keep");
        stdfs::remove(outside);
        // the quick slots go on as before
        CHECK(load(plain("@state/missing.bin"), false) != nullptr && stdfs::exists(g_test_state_dir / "missing.bin"));
        stdfs::remove(g_test_state_dir / "missing.bin");
    }

    f = open(); // the game has its save open while the disk goes away
    refuse(true);
    std::memset(mem::ptr(WHOLE), 'd', 65536);
    CHECK(run(*f, {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 65536u, 0u, 0u, WHOLE}) != kernel::RESULT_OK);
    CHECK(run(*f, {(0x0808u << 16)}) == kernel::RESULT_OK);
    f = nullptr;
    CHECK(hle::fs::save_refused() && told == 0);
    hle::fs::retry_refused_saves();
    CHECK(hle::fs::save_refused());
    refuse(false);
    same('c');
    std::ofstream(dat, std::ios::binary) << std::string(65536, 'x'); // the player put another save there meanwhile
    hle::fs::retry_refused_saves();
    CHECK(!hle::fs::save_refused() && told == 1 && hle::fs::refused_saves_written() == 1);
    same('d');
    int kept_x = 0;
    for (const auto &e : stdfs::directory_iterator(dat.parent_path() / "history" / "ina3O_save.dat"))
        kept_x += e.path().filename().string().starts_with("replaced-") && file(e.path())[0] == 'x';
    CHECK(kept_x == 1);
    // refused, then deleted by the game: it does not come back
    const auto drop = [&] {
        f = open();
        refuse(true);
        std::memset(mem::ptr(WHOLE), 'z', 65536);
        CHECK(run(*f, {(0x0803u << 16) | (4u << 6) | 2u, 0u, 0u, 65536u, 0u, 0u, WHOLE}) != kernel::RESULT_OK);
        run(*f, {(0x0808u << 16)});
        f = nullptr;
        refuse(false);
        CHECK(hle::fs::save_refused());
        CHECK(run(*fs_svc, {(0x0804u << 16) | (5u << 6) | 2u, 0u, lo, hi, 3u, uint32_t(name.size() + 1), 0u, PATH}, out) == kernel::RESULT_OK);
        CHECK(!hle::fs::save_refused());
        hle::fs::retry_refused_saves();
        CHECK(!stdfs::exists(dat) && hle::fs::refused_saves_written() == 1);
    };
    drop();
    CHECK(run(*fs_svc, {(0x0808u << 16) | (8u << 6) | 2u, 0u, lo, hi, 3u, uint32_t(name.size() + 1), 0u, 65536u, 0u, 0u,
                        PATH}) == kernel::RESULT_OK);
    CHECK(write_all('e') == kernel::RESULT_OK && told == 3); // at the write, and when it is closed
    same('e');
    hle::fs::set_save_write_callback(nullptr);

    // the game formats its save: a new folder, the last save in the history
    CHECK(run(*fs_svc, format) == kernel::RESULT_OK);
    CHECK(!stdfs::exists(dat) && !stdfs::exists(ours));
    bool kept = false;
    for (const auto &e : stdfs::directory_iterator(dat.parent_path() / "history" / "ina3O_save.dat")) {
        kept = kept || e.path().filename().string().starts_with("removed-");
    }
    CHECK(kept);
    hle::fs::set_save_store(nullptr);
    stdfs::remove_all(g_test_state_dir, ec);
}

// Which loads wait for the game's pictures (GO), and until when.
void test_large_loads_wait_for_the_game() {
    using namespace hle::fs;
    CHECK(load_waits(0x10000, 12) && load_waits(714020, 12));
    CHECK(!load_waits(0xFFFF, 12));   // small files and music streams come at once
    CHECK(!load_waits(714020, 1));    // the main thread waits for its own load
    CHECK(load_held(0, 0) && load_held(1, 199999999)); // the picture under way does not count
    CHECK(!load_held(2, 0));
    CHECK(!load_held(0, 200000000));  // the game shows nothing: it goes on all the same
}

// A library applet (the network agreement of IE3's StreetPass page): the game waits until it is registered, asks it for a
// block to keep the screens in, starts it, and waits for its end. Each wait had no end when the answer never came.
void test_library_applet_answers() {
    constexpr uint32_t ERROR_APPLET = 0x406, SCREENS = GUEST_SCRATCH_BASE + 0x700u, PARAMETER = GUEST_SCRATCH_BASE + 0x1000u;
    hle::register_apt();
    auto apt = hle::get_service("APT:U");
    CHECK(apt != nullptr);
    uint32_t out[64]{};
    const auto call = [&](const std::vector<uint32_t> &words) {
        uint32_t cmd[64]{};
        for (size_t i = 0; i < words.size() && i < 64; i++) cmd[i] = words[i];
        hle::Request req{};
        req.cmd = cmd;
        std::memcpy(req.in, cmd, sizeof cmd);
        apt->handle(req);
        std::memcpy(out, cmd, sizeof cmd);
        return cmd[1];
    };
    const auto registered = [&] { return call({0x00090040u, ERROR_APPLET}) == kernel::RESULT_OK && out[2] == 1; };

    CHECK(!registered());
    CHECK(call({0x00180040u, ERROR_APPLET}) == kernel::RESULT_OK); // PrepareToStartLibraryApplet
    CHECK(registered());

    mem::write32(SCREENS, 0x9C000u);
    CHECK(call({0x000C0104u, 0x300u, ERROR_APPLET, 2u, 0x20u, 0u, 0u, (0x20u << 14) | 2u, SCREENS}) == kernel::RESULT_OK);
    for (uint32_t receive : {0x000E0080u, 0x000D0080u}) { // a glance, whose handle the game closes, then for good
        CHECK(call({receive, 0x300u, 0x20u}) == kernel::RESULT_OK);
        CHECK(out[2] == ERROR_APPLET && out[3] == 3u); // its response
        auto block = kernel::get<kernel::SharedMemory>(out[6]);
        CHECK(block != nullptr && block->size == 0x9C000u);
        kernel::close_handle(out[6]);
    }

    mem::write32(PARAMETER, 2u); // the agreement
    mem::write32(PARAMETER + 0xEE8u, 0u);
    CHECK(call({0x001E0084u, ERROR_APPLET, 0xF80u, 0u, 0u, (0xF80u << 14) | 2u, PARAMETER}) == kernel::RESULT_OK);
    CHECK(!registered());
    CHECK(call({0x000D0080u, 0x300u, 0xF80u}) == kernel::RESULT_OK);
    CHECK(out[2] == ERROR_APPLET && out[3] == 10u && out[4] == 0xF80u); // over, its parameter given back
    CHECK(call({0x000D0080u, 0x300u, 0xF80u}) != kernel::RESULT_OK);    // once
}

} // namespace

// A loaded state where a thread of higher priority was ready but not yet running: the running thread must be asked
// to hand over (IE3 stopped for good in a loop waiting for the V-blank). Last: it empties the kernel.
void test_loaded_state_keeps_the_handover_request() {
    if (kernel::fixed_clock()) return; // its loops always ask
    const auto load = [](int32_t other_priority) {
        auto &k = kernel::k();
        std::unique_lock lk(k.lock);
        kernel::retire_all();
        auto running = kernel::create_thread(0, 0, GUEST_SCRATCH_BASE + 0x4000u, 0x30, /*spawn_host=*/false);
        auto other = kernel::create_thread(0, 0, GUEST_SCRATCH_BASE + 0x8000u, other_priority, /*spawn_host=*/false);
        CHECK(running && other);
        running->state = kernel::ThreadState::Running;
        k.current = running.get();
        kernel::resume_loaded();
        CHECK(k.current == running.get());
        CHECK(other->state == kernel::ThreadState::Ready);
        const uint32_t asked = recomp_load_preempt(recomp_preempt_flag);
        kernel::retire_all(); // before the lock goes: neither thread has guest code to run
        return asked != 0u;
    };
    CHECK(load(0x1a));
    CHECK(!load(0x30));
    CHECK(!load(0x31));
}

int main() {
    test_memory_safety_before_and_after_init();
    test_fs_hardening();
    test_tls_allocator_and_validation_helpers();
    test_kernel_svcs_threads_and_pause();
    test_kernel_speed_scaling();
    test_datetime_computation();
    test_recomp_fpscr_and_exclusive_monitor();
    test_cro_lookup_cache_and_invalidation();
    test_no_state_inside_a_call_hook();
    test_idle_loop_sleeps();
    test_screen_wait_found();
    test_shared_memory_reclaim_new_svcs_and_bounds();
    test_save_archive_nonzero_write_callback();
    test_save_store();
    test_large_loads_wait_for_the_game();
    test_library_applet_answers();
    test_loaded_state_keeps_the_handover_request();
    std::printf("test_kernel_fs: ok\n");
    return 0;
}
