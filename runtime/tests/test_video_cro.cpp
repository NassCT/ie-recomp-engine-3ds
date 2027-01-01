// Standalone Release-active unit tests for 3DS log, Pool, CRO/ldr:ro, task fibers,
// Y2R, GSP, and PICA/lighting hardening (3DS-13, 3DS-14, 3DS-15, 3DS-17, 3DS-18, 3DS-24, 3DS-25, 3DS-53).

#include "frontend/frontend.h"
#include "game_code.h"
#include "hle/cro.h"
#include "hle/service.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "pool.h"
#include "recomp.h"
#include "video/gpu/gpu.h"
#include "video/internal.h"
#include "video/pica.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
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

namespace cro {
void reset_for_test();
} // namespace cro

namespace hle {
void register_ldr_ro();
void register_y2r();
void register_gsp();

namespace y2r {
enum InputFormat : uint8_t { YUV422_8 = 0, YUV420_8 = 1, YUV422_16 = 2, YUV420_16 = 3, YUYV422 = 4 };
enum OutputFormat : uint8_t { RGBA8 = 0, RGB8 = 1, RGB5A1 = 2, RGB565 = 3 };
struct ClampedDims {
    uint32_t w = 0, h = 0;
    uint32_t cw = 0, ch = 0;
    uint32_t dst_w = 0, dst_h = 0;
    bool valid = false;
};
ClampedDims clamp_dimensions(uint32_t width, uint32_t height, uint8_t input_format, uint8_t block_alignment);
std::vector<uint8_t> convert_buffers(const std::vector<uint8_t> &yb, const std::vector<uint8_t> &ub,
                                     const std::vector<uint8_t> &vb, uint32_t width, uint32_t height,
                                     uint8_t input_format, uint8_t output_format, uint8_t block_alignment,
                                     uint16_t alpha, const int16_t c[8], uint8_t rotation = 0);
} // namespace y2r
} // namespace hle

// ---- minimal runtime stubs for standalone CLOCKWORK_TESTS_ONLY linking ----

namespace {
std::map<std::string, std::shared_ptr<hle::Service>> g_services;
std::map<kernel::Handle, std::shared_ptr<kernel::Object>> g_handles;
kernel::Handle g_next_handle = 0x100;
std::function<void()> g_vblank_cb;

std::vector<uint8_t> g_last_static_buf;
int g_game_frames = 0;
struct PresentedFrame {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};
PresentedFrame g_presented[2];
int g_present_calls[2] = {0, 0};
std::atomic<int> g_gpu_invalidations{0};

std::atomic<int> g_task_runs{0};
uint32_t g_task_current_addr = 0;
uint32_t g_task_table_addr = 0;

const RecompModule *g_test_cro_mods = nullptr;
size_t g_test_cro_mod_count = 0;
} // namespace

namespace game_code {
const RecompModule *cro_modules() { return g_test_cro_mods; }
size_t cro_module_count() { return g_test_cro_mod_count; }
} // namespace game_code

extern "C" void recomp_call_indirect(Ctx *ctx, uint32_t entry) {
    if (entry == 0x00123450u) {
        g_task_runs.fetch_add(1, std::memory_order_relaxed);
        recomp_task(ctx, 2, g_task_current_addr, g_task_table_addr); // Task_Yield
        g_task_runs.fetch_add(1, std::memory_order_relaxed);
        recomp_task(ctx, 3, g_task_current_addr, g_task_table_addr); // Task_Exit
    }
}

extern "C" void recomp_unhandled(Ctx *, uint32_t, const char *what) {
    std::fprintf(stderr, "unexpected recomp_unhandled: %s\n", what ? what : "(null)");
    std::abort();
}

namespace kernel {
uint64_t ticks() { return 0; }
void note_stopped(bool) {}
void Event::signal() { signaled = true; }
Handle add_handle(std::shared_ptr<Object> obj) {
    Handle h = g_next_handle++;
    g_handles[h] = std::move(obj);
    return h;
}
std::shared_ptr<Object> get_handle(Handle h) {
    auto it = g_handles.find(h);
    return it == g_handles.end() ? nullptr : it->second;
}
bool fixed_clock() { return true; }
Thread *current_thread() { return nullptr; }
void release_cpu() {}
void reacquire_cpu(std::unique_lock<std::mutex> &, Thread *) {}
void schedule_periodic(const char *, uint64_t, std::function<void()> fn) { g_vblank_cb = std::move(fn); }
uint64_t idle_ns() { return 0; }
GuestCpu *cpu_of(const Ctx *) { return nullptr; }
int cpu_index(const GuestCpu *) { return -1; }
GuestCpu *cpu_at(int) { return nullptr; }
void object_ref(state::Io &, std::shared_ptr<Object> &) {}
} // namespace kernel

namespace savestate {
bool rewind_frame(bool) { return true; }
} // namespace savestate

namespace hle {
void register_service(std::initializer_list<const char *> names, std::shared_ptr<Service> service) {
    for (const char *n : names) g_services[n] = service;
}
std::shared_ptr<Service> get_service(const std::string &name) {
    auto it = g_services.find(name);
    return it == g_services.end() ? nullptr : it->second;
}
void Request::push_static_buffer(Response &r, uint32_t id, const void *data, uint32_t size) {
    g_last_static_buf.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + size);
    r.push((size << 14) | ((id & 0xF) << 10) | 2u);
    r.push(0);
}
uint32_t Request::static_buffer_size(uint32_t) const { return 0x80; }
[[noreturn]] void unimplemented(const Service &s, const Request &req) {
    std::fprintf(stderr, "unexpected unimplemented IPC %s %#x\n", s.name.c_str(), req.id());
    std::abort();
}
} // namespace hle

namespace frontend {
void game_frame() { g_game_frames++; }
void present(int screen, const uint8_t *rgba, int width, int height) {
    if (screen < 0 || screen > 1) return;
    g_present_calls[screen]++;
    g_presented[screen].width = width;
    g_presented[screen].height = height;
    g_presented[screen].rgba.assign(rgba, rgba + size_t(width) * size_t(height) * 4);
}
void present_gpu(int, SDL_GPUTexture *, int, int, bool) {}
bool rewind_held() { return false; }
} // namespace frontend

namespace pica {
int resolution_scale() { return 1; }
bool console_look() { return false; }
void requested_enhancement(int *margin, int *scale) {
    *margin = 0;
    *scale = 1;
}
float camera_zoom() { return 1.0f; }
bool wide_target(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, ShadowTarget *) { return false; }
void wide_before_texture(uint32_t) {}
void wide_sync_all() {}
void wide_drop_all() {}
void wide_memory_filled(uint32_t, uint32_t) {}
void wide_display_transfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
const uint8_t *wide_lcd(uint32_t, uint32_t *, uint32_t *, uint32_t *, uint32_t *) { return nullptr; }

namespace gpu {
Costs costs{};
bool active() { return false; }
int take_readback_count(int64_t *) { return 0; }
void take_pass_counts(int *passes, int *flushes) {
    *passes = 0;
    *flushes = 0;
}
void begin_list() {}
void begin_draw() {}
void triangle(const Vertex &, const Vertex &, const Vertex &) {}
void drifting(uint32_t) {}
void end_draw() {}
void flush() {}
bool memory_fill(uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool display_transfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void before_cpu_read(uint32_t, uint32_t) {}
void invalidate(uint32_t, uint32_t) { g_gpu_invalidations.fetch_add(1, std::memory_order_relaxed); }
void vblank(uint64_t) {}
void drop_waiting_pictures(int) {}
SDL_GPUTexture *screen_frame(int, int *, int *, bool *) { return nullptr; }
SDL_GPUTexture *lcd_frame(uint32_t, int *, int *, bool *) { return nullptr; }
} // namespace gpu
} // namespace pica

// ---- 3DS-13: log bounded formatting, capped buffer size, and thread-safety ----

static void test_log_bounds_and_concurrency() {
    const size_t total_bytes = log_cfg::recent_capacity() * log_cfg::recent_line_size();
    CHECK(total_bytes >= (256u << 10) && total_bytes <= (1u << 20)); // capped to [256 KiB, 1 MiB]

    // Tiny buffer capacities must never overrun canary bytes or return out-of-range lengths.
    CHECK(log_cfg::format_recent_line(nullptr, 16, 1.25, "hello") == 0);
    {
        char buf[16];
        std::memset(buf, 0x5A, sizeof buf);
        CHECK(log_cfg::format_recent_line(buf, 0, 1.25, "hello") == 0);
        CHECK(buf[0] == 0x5A);

        CHECK(log_cfg::format_recent_line(buf, 1, 1.25, "hello") == 0);
        CHECK(buf[0] == '\0');
        CHECK(buf[1] == 0x5A);

        // Timestamp alone ("%9.3f ") is 10 chars, so cap = 6 truncates inside timestamp cleanly.
        size_t n = log_cfg::format_recent_line(buf, 6, 123456.789, "overflow payload %d", 42);
        CHECK(n == 5);
        CHECK(buf[5] == '\0');
        CHECK(buf[6] == 0x5A);
    }

    // Long payload into 128-byte buffer must truncate cleanly with canary intact.
    {
        std::string big(512, 'X');
        char buf[140];
        std::memset(buf, 0x3C, sizeof buf);
        size_t n = log_cfg::format_recent_line(buf, 128, 0.5, "[svc] %s", big.c_str());
        CHECK(n == 127);
        CHECK(buf[127] == '\0');
        CHECK(buf[128] == 0x3C);
    }

    // Concurrent remember() + save_recent() across 4 threads exceeding the ring buffer capacity.
    log_cfg::reset_recent_for_test(true);
    const std::filesystem::path tmp_log =
        std::filesystem::temp_directory_path() / "ie3_test_video_cro_recent.txt";
    std::error_code ec;
    std::filesystem::remove(tmp_log, ec);

    std::atomic<bool> writers_done{false};
    std::vector<std::thread> writers;
    for (int t = 0; t < 4; t++) {
        writers.emplace_back([t] {
            for (int i = 0; i < 1500; i++) {
                log_cfg::remember("[ipc] thread=%d seq=%d payload=%064d", t, i, i);
            }
        });
    }
    std::thread saver([&] {
        while (!writers_done.load(std::memory_order_acquire)) {
            log_cfg::save_recent(tmp_log.string().c_str());
        }
    });
    for (auto &w : writers) w.join();
    writers_done.store(true, std::memory_order_release);
    saver.join();

    log_cfg::save_recent(tmp_log.string().c_str());
    std::ifstream in(tmp_log);
    CHECK(in.is_open());
    size_t line_count = 0;
    std::string line;
    while (std::getline(in, line)) {
        CHECK(line.size() < log_cfg::recent_line_size());
        CHECK(line.find("[ipc]") != std::string::npos);
        line_count++;
    }
    in.close();
    CHECK(line_count == log_cfg::recent_capacity());
    std::filesystem::remove(tmp_log, ec);
    log_cfg::reset_recent_for_test(false);
}

// ---- 3DS-53: Pool early shutdown, parallel execution, and concurrent teardown ----

static void test_pool_lifecycle_and_early_shutdown() {
    // Immediate construction + destruction (early shutdown with zero jobs dispatched).
    for (int iter = 0; iter < 20; iter++) {
        Pool p(4);
        CHECK(p.lane_count() >= 1);
    }

    // Parallel slice execution sums every index exactly once.
    {
        Pool p(4);
        constexpr size_t N = 10000;
        std::vector<uint32_t> vals(N, 0);
        p.run_slices(N, 64, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; i++) vals[i] = uint32_t(i + 1);
        });
        uint64_t sum = 0;
        for (uint32_t v : vals) sum += v;
        CHECK(sum == uint64_t(N) * uint64_t(N + 1) / 2);

        // Explicit shutdown twice must be idempotent, and post-shutdown work runs synchronously.
        p.shutdown();
        p.shutdown();
        CHECK(p.stopped());
        int ran = 0;
        p.run_lanes([&](int lane, int total) {
            CHECK(lane == 0 && total == 1);
            ran++;
        });
        CHECK(ran == 1);
    }

    // Each lane is run once, whoever takes it, and a job ends only when all its lanes have.
    {
        Pool p(8);
        bool once = true;
        for (int iter = 0; iter < 5000; iter++) {
            std::atomic<int> ran[8] = {};
            p.run_lanes([&](int lane, int total) {
                if (total == p.lane_count() && lane >= 0 && lane < 8) ran[lane].fetch_add(1, std::memory_order_relaxed);
            });
            for (int lane = 0; lane < p.lane_count(); lane++) once &= ran[lane].load(std::memory_order_relaxed) == 1;
        }
        CHECK(once);
    }

    // An exception on the calling thread goes up once the lanes begun are over, and the pool still works.
    {
        Pool p(4);
        const auto caller = std::this_thread::get_id();
        for (int iter = 0; iter < 200; iter++) {
            std::atomic<bool> caller_has_one{false};
            try {
                p.run_lanes([&](int, int) {
                    if (std::this_thread::get_id() == caller) {
                        caller_has_one.store(true, std::memory_order_release);
                        throw 1;
                    }
                });
                CHECK(!caller_has_one.load(std::memory_order_acquire));
            } catch (int) {
                CHECK(caller_has_one.load(std::memory_order_acquire));
            }
            std::atomic<int> ran{0};
            p.run_lanes([&](int, int) { ran.fetch_add(1, std::memory_order_relaxed); });
            CHECK(ran.load() == p.lane_count());
        }
    }

    // Concurrent shutdown while a batch is actively running must finish the batch without deadlock.
    for (int iter = 0; iter < 10; iter++) {
        Pool p(4);
        std::atomic<int> completed{0};
        std::atomic<bool> started{false};
        std::thread runner([&] {
            p.run_lanes([&](int, int) {
                started.store(true, std::memory_order_release);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                completed.fetch_add(1, std::memory_order_relaxed);
            });
        });
        while (!started.load(std::memory_order_acquire)) std::this_thread::yield();
        p.shutdown();
        runner.join();
        CHECK(completed.load() == p.lane_count());
    }
}

// ---- 3DS-17: Y2R odd-dimension clamping & unlocked conversion ----

static void test_y2r_odd_dimensions_and_unlocked_conversion() {
    using namespace hle::y2r;
    // Odd/zero/oversized dimension clamping
    CHECK(!clamp_dimensions(0, 16, YUV422_8, 0).valid);
    CHECK(!clamp_dimensions(1, 16, YUV422_8, 0).valid);
    CHECK(!clamp_dimensions(16, 1, YUV420_8, 0).valid);
    CHECK(!clamp_dimensions(16, 16, 99, 0).valid);

    {
        auto d = clamp_dimensions(5, 3, YUV422_8, 0);
        CHECK(d.valid && d.w == 4 && d.h == 3 && d.cw == 2 && d.ch == 3 && d.dst_w == 4 && d.dst_h == 3);
    }
    {
        auto d = clamp_dimensions(5, 3, YUV420_8, 0);
        CHECK(d.valid && d.w == 4 && d.h == 2 && d.cw == 2 && d.ch == 1 && d.dst_w == 4 && d.dst_h == 2);
    }
    {
        auto d = clamp_dimensions(15, 9, YUV420_8, 1);
        CHECK(d.valid && d.w == 14 && d.h == 8 && d.dst_w == 16 && d.dst_h == 8);
    }
    {
        auto d = clamp_dimensions(4096, 2048, YUV422_8, 0);
        CHECK(d.valid && d.w == 1024 && d.h == 1024);
    }

    static constexpr int16_t BT601[8] = {0x100, 0x166, 0xB6, 0x58, 0x1C5, -0x166F, 0x10EE, -0x1C5B};
    // Odd 5x3 across YUV422_8, YUV420_8, YUYV422, and tiled block_alignment=1 must stay in bounds.
    std::vector<uint8_t> y5x3(5 * 3, 200), u5x3(5 * 3, 128), v5x3(5 * 3, 128);
    auto out_422 = convert_buffers(y5x3, u5x3, v5x3, 5, 3, YUV422_8, RGBA8, 0, 0xFF, BT601);
    CHECK(out_422.size() == 4 * 3 * 4);
    auto out_420 = convert_buffers(y5x3, u5x3, v5x3, 5, 3, YUV420_8, RGBA8, 0, 0xFF, BT601);
    CHECK(out_420.size() == 4 * 2 * 4);
    auto out_tiled = convert_buffers(y5x3, u5x3, v5x3, 5, 3, YUV420_8, RGBA8, 1, 0xFF, BT601);
    CHECK(out_tiled.size() == 8 * 8 * 4);
    std::vector<uint8_t> yuyv5x3(5 * 3 * 2, 128);
    auto out_yuyv = convert_buffers(yuyv5x3, {}, {}, 5, 3, YUYV422, RGBA8, 0, 0xFF, BT601);
    CHECK(out_yuyv.size() == 4 * 3 * 4);
    auto out_1x1 = convert_buffers({200}, {128}, {128}, 1, 1, YUV420_8, RGBA8, 0, 0xFF, BT601);
    CHECK(out_1x1.empty());

    // End-to-end y2r:u IPC StartConversion with odd dimensions releases lock and invalidates GPU.
    hle::register_y2r();
    auto svc = hle::get_service("y2r:u");
    CHECK(svc != nullptr);

    constexpr uint32_t Y_ADDR = 0x08100000u;
    constexpr uint32_t U_ADDR = 0x08101000u;
    constexpr uint32_t V_ADDR = 0x08102000u;
    constexpr uint32_t OUT_ADDR = 0x08103000u;
    mem::commit(Y_ADDR, 4 * mem::PAGE);
    std::memset(mem::ptr(Y_ADDR), 220, mem::PAGE);
    std::memset(mem::ptr(U_ADDR), 128, mem::PAGE);
    std::memset(mem::ptr(V_ADDR), 128, mem::PAGE);
    std::memset(mem::ptr(OUT_ADDR), 0, mem::PAGE);

    std::mutex fake_klock;
    std::unique_lock<std::mutex> lk(fake_klock);
    auto send = [&](uint16_t id, std::initializer_list<uint32_t> args) {
        uint32_t cmd[64] = {};
        hle::Request req{};
        req.cmd = cmd;
        req.lock = &lk;
        req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
        int idx = 1;
        for (uint32_t a : args) req.in[idx++] = a;
        svc->handle(req);
        CHECK(cmd[1] == kernel::RESULT_OK);
        CHECK(lk.owns_lock());
    };
    send(0x0001, {YUV420_8});
    send(0x0003, {RGBA8});
    send(0x0007, {0});
    send(0x001A, {5}); // odd width -> clamped to 4
    send(0x001C, {3}); // odd height -> clamped to 2
    send(0x0022, {0xFF});
    send(0x0010, {Y_ADDR, 64, 0, 0});
    send(0x0011, {U_ADDR, 64, 0, 0});
    send(0x0012, {V_ADDR, 64, 0, 0});
    send(0x0018, {OUT_ADDR, 64, 0, 0});

    int inv_before = g_gpu_invalidations.load();
    send(0x0026, {}); // StartConversion
    CHECK(g_gpu_invalidations.load() > inv_before);
    // Pixel 0 in RGBA8 is stored A, B, G, R; alpha must be 0xFF and luma near 220.
    const uint8_t *px0 = mem::ptr(OUT_ADDR);
    CHECK(px0[0] == 0xFF);
    CHECK(px0[1] > 180 && px0[2] > 180 && px0[3] > 180);
    mem::decommit(Y_ADDR, 4 * mem::PAGE);
}

// ---- 3DS-24 & 3DS-25: PICA 64-bit page loops, texture_copy span, immediate_count, lighting NaN LUT guards ----

static void test_pica_and_lighting_guards() {
    // 64-bit page loop wraparound must safely return nullptr instead of looping forever.
    CHECK(pica::phys(0x27FFF000u, 0x2000u) == nullptr);
    CHECK(pica::phys(0x20000000u, 0xF0000000u) == nullptr);

    // texture_copy exact in_span: copying 1 page with in_width == 1 page and a huge in_gap
    // crosses 0 gaps before the final byte and must succeed without falsely failing mapping check.
    constexpr uint32_t SRC_VA = 0x08200000u;
    constexpr uint32_t DST_VA = 0x08210000u;
    mem::commit(SRC_VA, mem::PAGE);
    mem::commit(DST_VA, mem::PAGE);
    for (uint32_t i = 0; i < mem::PAGE; i++) mem::ptr(SRC_VA)[i] = uint8_t((i * 13u) & 0xFFu);
    std::memset(mem::ptr(DST_VA), 0, mem::PAGE);
    // in_line / out_line encode 16-byte units: width = 0x100 * 16 = 0x1000, gap = 0x1000 * 16 = 0x10000 (unmapped!)
    const uint32_t line_with_huge_gap = (0x1000u << 16) | 0x0100u;
    pica::texture_copy(SRC_VA, DST_VA, mem::PAGE, line_with_huge_gap, line_with_huge_gap, 0);
    CHECK(std::memcmp(mem::ptr(SRC_VA), mem::ptr(DST_VA), mem::PAGE) == 0);
    mem::decommit(SRC_VA, mem::PAGE);
    mem::decommit(DST_VA, mem::PAGE);

    // Lighting NaN / Inf / huge-float LUT guards.
    std::memset(pica::regs, 0, sizeof pica::regs);
    for (int t = 0; t < 24; t++)
        for (int i = 0; i < 256; i++) pica::lighting_lut[t][i] = 0x00000800u; // value ~= 0.5, diff = 0
    pica::lighting_lut_version++;
    pica::regs[pica::LIGHTING_NUM_LIGHTS] = 0;      // 1 light
    pica::regs[pica::LIGHTING_CONFIG0] = (8u << 4) | (1u << 2) | (1u << 3); // config 8 supports all LUTs
    pica::regs[pica::LIGHTING_CONFIG1] = 0;         // enable all LUTs + dist + spot
    pica::regs[pica::LIGHTING_LUT_ABS] = 0x00000002u; // mix abs=false (d0) and abs=true (d1..rr)
    pica::regs[pica::LIGHTING_LUT_INPUT] = 0x00543210u; // cover NH, VH, NV, LN, SP, CP
    pica::regs[pica::LIGHTING_LUT_SCALE] = 0;       // scale = 1.0
    pica::regs[pica::LIGHT0 + 0] = 0x0FF3FCFFu;     // specular0
    pica::regs[pica::LIGHT0 + 1] = 0x0FF3FCFFu;     // specular1
    pica::regs[pica::LIGHT0 + 2] = 0x0FF3FCFFu;     // diffuse
    pica::regs[pica::LIGHT0 + 3] = 0x03F0FC3Fu;     // ambient
    pica::regs[pica::LIGHT0 + 9] = 0xFu;            // directional | two_sided | geo0 | geo1
    pica::regs[pica::LIGHT0 + 11] = 0x3F000u;       // dist_scale

    auto ls = pica::latch_lighting();
    CHECK(ls != nullptr);

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const pica::Rgba tex[4] = {{128, 128, 255, 255}, {}, {}, {}};
    pica::Rgba prim{}, sec{};

    const float bad_quats[][4] = {
        {qnan, qnan, qnan, qnan},
        {inf, -inf, 0.0f, 1.0f},
        {1e30f, 1e30f, 1e30f, 1e30f},
        {0.0f, 0.0f, 0.0f, 0.0f},
    };
    const float bad_views[][3] = {
        {qnan, 0.0f, 1.0f},
        {inf, inf, -inf},
        {1e30f, -1e30f, 1e30f},
        {0.0f, 0.0f, 1.0f},
    };
    for (int i = 0; i < 4; i++) {
        pica::fragment_lighting(*ls, bad_quats[i], bad_views[i], tex, prim, sec);
        CHECK(prim.a <= 255 && sec.a <= 255);
    }

    // Immediate-mode vertex attribute writes (>16 writes) must stay bounded without overflowing immediate[16].
    constexpr uint32_t CMD_VA = 0x08220000u;
    mem::commit(CMD_VA, mem::PAGE);
    std::vector<uint32_t> cmdbuf;
    auto push_reg = [&](uint32_t reg, uint32_t val) {
        cmdbuf.push_back(val);
        cmdbuf.push_back((reg & 0xFFFFu) | (0xFu << 16));
    };
    push_reg(pica::VS_INPUT_LAST, 0xFu);
    push_reg(pica::FIXED_ATTR_INDEX, 0xFu);
    for (int i = 0; i < 20; i++) {
        push_reg(pica::FIXED_ATTR_DATA, 0);
        push_reg(pica::FIXED_ATTR_DATA + 1, 0);
        push_reg(pica::FIXED_ATTR_DATA + 2, 0);
    }
    std::memcpy(mem::ptr(CMD_VA), cmdbuf.data(), cmdbuf.size() * 4);
    pica::run_command_list(CMD_VA, uint32_t(cmdbuf.size() * 4));
    mem::decommit(CMD_VA, mem::PAGE);
}

// ---- 3DS-18: GSP WriteHWRegs(0), oversized bounds, SetLcdForceBlack, and multi-thread apply_swaps ----

static void test_gsp_hw_regs_force_black_and_multithread_swaps() {
    hle::register_gsp();
    auto svc = hle::get_service("gsp::Gpu");
    CHECK(svc != nullptr);

    std::mutex fake_klock;
    std::unique_lock<std::mutex> lk(fake_klock);
    auto call = [&](uint16_t id, std::initializer_list<uint32_t> args, uint32_t *out_cmd = nullptr) {
        uint32_t cmd[64] = {};
        hle::Request req{};
        req.cmd = cmd;
        req.lock = &lk;
        req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
        int idx = 1;
        for (uint32_t a : args) req.in[idx++] = a;
        svc->handle(req);
        if (out_cmd) std::memcpy(out_cmd, cmd, sizeof cmd);
        return cmd[1];
    };

    // WriteHWRegs(size = 0) with unmapped src pointer must NOT crash or read src.
    CHECK(call(0x0001, {0x400, 0, 0, 0xDEAD0000u}) == kernel::RESULT_OK);
    CHECK(call(0x0002, {0x400, 0, 0, 0xDEAD0000u, 0, 0xDEAD0000u}) == kernel::RESULT_OK);

    // WriteHWRegs with valid 8-byte payload and ReadHWRegs round-trip; oversized size is safely clamped.
    constexpr uint32_t REG_BUF = 0x08300000u;
    mem::commit(REG_BUF, mem::PAGE);
    mem::write32(REG_BUF + 0, 0x11223344u);
    mem::write32(REG_BUF + 4, 0x55667788u);
    CHECK(call(0x0001, {0x100, 8, 0, REG_BUF}) == kernel::RESULT_OK);
    g_last_static_buf.clear();
    CHECK(call(0x0004, {0x100, 8}) == kernel::RESULT_OK);
    CHECK(g_last_static_buf.size() == 8);
    uint32_t r0 = 0, r1 = 0;
    std::memcpy(&r0, g_last_static_buf.data() + 0, 4);
    std::memcpy(&r1, g_last_static_buf.data() + 4, 4);
    CHECK(r0 == 0x11223344u && r1 == 0x55667788u);

    // Huge size (0xFFFFFFFF) must be clamped to 0x80 and stop cleanly without looping or faulting.
    CHECK(call(0x0001, {0x200, 0xFFFFFFFFu, 0, REG_BUF}) == kernel::RESULT_OK);

    // Register 2 threads (thread 0 and thread 1) and map GSP shared memory.
    auto ev0 = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "gsp0");
    auto ev1 = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "gsp1");
    uint32_t reply0[64] = {}, reply1[64] = {};
    call(0x0013, {0, 0, kernel::add_handle(ev0)}, reply0);
    call(0x0013, {0, 0, kernel::add_handle(ev1)}, reply1);
    CHECK(reply0[2] == 0 && reply1[2] == 1);
    auto shm_obj = kernel::get<kernel::SharedMemory>(reply0[4]);
    CHECK(shm_obj != nullptr);
    constexpr uint32_t SHM_VA = 0x10000000u;
    mem::commit(SHM_VA, mem::PAGE);
    std::memset(mem::ptr(SHM_VA), 0, mem::PAGE);
    shm_obj->address = SHM_VA;
    shm_obj->mapped = true;

    // Queue a top-screen framebuffer swap on thread 1 (NOT thread 0) and trigger VBlank.
    uint8_t *fb_upd = mem::ptr(SHM_VA + 0x200u + 1u * 0x80u);
    fb_upd[0] = 0; // active index 0
    fb_upd[1] = 1; // dirty flag
    uint32_t info[7] = {0, 0x08300000u, 0x08300000u, 240 * 3, 1, 0, 0};
    std::memcpy(fb_upd + 4, info, sizeof info);

    int frames_before = g_game_frames;
    CHECK(g_vblank_cb != nullptr);
    g_vblank_cb();
    CHECK(fb_upd[1] == 0); // thread 1's swap was consumed
    CHECK(g_game_frames == frames_before + 1);
    CHECK(ev0->signaled && ev1->signaled);

    // Bottom-screen-only swap (e.g. FMVs) must advance game_frame once per VBlank.
    uint8_t *bot_upd = mem::ptr(SHM_VA + 0x200u + 0u * 0x80u + 1u * 0x40u);
    bot_upd[0] = 0;
    bot_upd[1] = 1;
    std::memcpy(bot_upd + 4, info, sizeof info);
    frames_before = g_game_frames;
    g_vblank_cb();
    CHECK(bot_upd[1] == 0);
    CHECK(g_game_frames == frames_before + 1);

    // Simultaneous top + bottom swaps in the same VBlank must advance game_frame only once.
    uint8_t *top_upd = mem::ptr(SHM_VA + 0x200u + 0u * 0x80u + 0u * 0x40u);
    top_upd[0] = 0;
    top_upd[1] = 1;
    std::memcpy(top_upd + 4, info, sizeof info);
    bot_upd[0] = 0;
    bot_upd[1] = 1;
    std::memcpy(bot_upd + 4, info, sizeof info);
    frames_before = g_game_frames;
    g_vblank_cb();
    CHECK(top_upd[1] == 0 && bot_upd[1] == 0);
    CHECK(g_game_frames == frames_before + 1);

    // SetLcdForceBlack(1) must present solid opaque black frames on both screens.
    g_presented[0] = {};
    g_presented[1] = {};
    CHECK(call(0x000B, {1}) == kernel::RESULT_OK);
    g_vblank_cb();
    CHECK(g_presented[0].width == frontend::TOP_WIDTH && g_presented[0].height == frontend::SCREEN_HEIGHT);
    CHECK(g_presented[1].width == frontend::BOTTOM_WIDTH && g_presented[1].height == frontend::SCREEN_HEIGHT);
    CHECK(g_presented[0].rgba[0] == 0 && g_presented[0].rgba[1] == 0 && g_presented[0].rgba[2] == 0 &&
          g_presented[0].rgba[3] == 255);
    CHECK(g_presented[1].rgba[0] == 0 && g_presented[1].rgba[1] == 0 && g_presented[1].rgba[2] == 0 &&
          g_presented[1].rgba[3] == 255);
    CHECK(call(0x000B, {0}) == kernel::RESULT_OK);

    mem::decommit(SHM_VA, mem::PAGE);
    mem::decommit(REG_BUF, mem::PAGE);
}

// ---- 3DS-14: CRO rebase failure cleanup, external .data relocations, LinkCRO/UnlinkCRO ----

static void test_cro_rebase_failure_data_reloc_and_link_unlink() {
    cro::reset_for_test();

    constexpr uint32_t CRS_BUF = 0x08400000u;
    constexpr uint32_t CRO_BUF = 0x08410000u;
    constexpr uint32_t CRO_RUN = 0x08420000u;
    constexpr uint32_t CRO_DATA = 0x08430000u;
    constexpr uint32_t CRO_SIZE = 0x1000u;

    mem::commit(CRS_BUF, mem::PAGE);
    mem::commit(CRO_BUF, mem::PAGE);
    mem::commit(CRO_DATA, mem::PAGE);
    std::memset(mem::ptr(CRS_BUF), 0, mem::PAGE);
    std::memset(mem::ptr(CRO_BUF), 0, mem::PAGE);
    std::memset(mem::ptr(CRO_DATA), 0, mem::PAGE);

    auto w32 = [](uint32_t a, uint32_t v) { mem::write32(a, v); };
    auto w8 = [](uint32_t a, uint8_t v) { *mem::ptr(a) = v; };
    auto wstr = [](uint32_t a, const char *s) { std::memcpy(mem::ptr(a), s, std::strlen(s) + 1); };

    // Build a minimal CRS0 static module exporting "sym_foo" at code offset 0x200 -> final address CRS_BUF + 0x200.
    std::memcpy(mem::ptr(CRS_BUF + 0x080), "CRS0", 4);
    w32(CRS_BUF + 0x0B0, 0x200); // CODE_OFFSET
    w32(CRS_BUF + 0x0B4, 0x100); // CODE_SIZE
    w32(CRS_BUF + 0x0C0, 0x300); // MODULE_NAME
    wstr(CRS_BUF + 0x300, "static");
    w32(CRS_BUF + 0x0C8, 0x320); // SEGMENT_TABLE
    w32(CRS_BUF + 0x0CC, 1);     // SEGMENT_NUM
    w32(CRS_BUF + 0x320, 0x200); // seg0 offset
    w32(CRS_BUF + 0x324, 0x100); // seg0 size
    w32(CRS_BUF + 0x328, 0);     // CODE
    w32(CRS_BUF + 0x0D0, 0x340); // EXPORT_NAMED
    w32(CRS_BUF + 0x0D4, 1);     // EXPORT_NAMED_NUM
    w32(CRS_BUF + 0x340, 0x360); // name offset
    w32(CRS_BUF + 0x344, (0x40u << 4) | 0u); // seg 0 + 0x40
    wstr(CRS_BUF + 0x360, "sym_foo");
    CHECK(cro::initialize(CRS_BUF, CRO_SIZE, CRS_BUF) == 0);
    // Note: in static module, segments are not rebased with +base; tag_address returns seg0.offset + 0x40 = 0x240.
    const uint32_t expected_sym = 0x240u;

    // Build a CRO0 module with a CODE segment (seg 0), a DATA segment (seg 1 at offset 0x400, size 0x100),
    // ON_UNRESOLVED at seg 0 + 0x10, and one external ABS32 relocation targeting DATA+0x00 importing "sym_foo".
    auto build_cro = [&](uint32_t buf) {
        std::memset(mem::ptr(buf), 0, CRO_SIZE);
        std::memcpy(mem::ptr(buf + 0x080), "CRO0", 4);
        w32(buf + 0x0AC, (0x10u << 4) | 0u); // ON_UNRESOLVED -> code + 0x10
        w32(buf + 0x0B0, 0x200);             // CODE_OFFSET
        w32(buf + 0x0B4, 0x100);             // CODE_SIZE
        w32(buf + 0x0C0, 0x300);             // MODULE_NAME
        wstr(buf + 0x300, "test_mod");
        w32(buf + 0x0C8, 0x320); // SEGMENT_TABLE (2 segments)
        w32(buf + 0x0CC, 2);
        // seg 0: CODE
        w32(buf + 0x320, 0x200);
        w32(buf + 0x324, 0x100);
        w32(buf + 0x328, 0);
        // seg 1: DATA at file offset 0x400, size 0x100
        w32(buf + 0x32C, 0x400);
        w32(buf + 0x330, 0x100);
        w32(buf + 0x334, 2);
        // EXTERNAL_RELOCATION at 0x360 (1 entry)
        w32(buf + 0x0F8, 0x360);
        w32(buf + 0x0FC, 1);
        w32(buf + 0x360, (0x00u << 4) | 1u); // target: seg 1 (DATA) + 0x00
        w8(buf + 0x364, 2);                  // type: ABS32
        w8(buf + 0x365, 1);                  // is_end = 1
        w8(buf + 0x366, 0);                  // resolved = 0
        w32(buf + 0x368, 0);                 // addend = 0
        // IMPORT_NAMED at 0x380 (1 entry)
        w32(buf + 0x100, 0x380);
        w32(buf + 0x104, 1);
        w32(buf + 0x380, 0x3A0); // "sym_foo"
        w32(buf + 0x384, 0x360); // batch offset
        wstr(buf + 0x3A0, "sym_foo");
    };

    // 1) Rebase failure (data_size too small: 0x10 < 0x100) must fail, leave CRO_BUF intact, and decommit CRO_RUN.
    build_cro(CRO_BUF);
    std::vector<uint8_t> orig_buf(mem::ptr(CRO_BUF), mem::ptr(CRO_BUF) + CRO_SIZE);
    uint32_t fixed = 0;
    CHECK(cro::load(CRO_BUF, CRO_RUN, CRO_SIZE, CRO_DATA, 0x10, 0, 0, true, 0, &fixed) != 0);
    CHECK(!mem::is_committed(CRO_RUN));
    CHECK(std::memcmp(mem::ptr(CRO_BUF), orig_buf.data(), CRO_SIZE) == 0);

    // 1b) Unaligned target address, invalid fix_level, and already-committed target must fail safely
    // without triggering fatal(), clobbering existing pages, or mutating CRO_BUF.
    CHECK(cro::load(CRO_BUF, CRO_RUN + 0x100u, CRO_SIZE, CRO_DATA, 0x100, 0, 0, true, 0, &fixed) != 0);
    CHECK(cro::load(CRO_BUF, CRO_RUN, CRO_SIZE, CRO_DATA, 0x100, 0, 0, true, 4, &fixed) != 0);
    CHECK(!mem::is_committed(CRO_RUN));
    {
        constexpr uint32_t BUSY_ADDR = 0x08440000u;
        mem::commit(BUSY_ADDR, mem::PAGE);
        w32(BUSY_ADDR, 0xCAFEBABEu);
        CHECK(cro::load(CRO_BUF, BUSY_ADDR, CRO_SIZE, CRO_DATA, 0x100, 0, 0, true, 0, &fixed) != 0);
        CHECK(mem::is_committed(BUSY_ADDR));
        CHECK(mem::read32(BUSY_ADDR) == 0xCAFEBABEu);
        mem::decommit(BUSY_ADDR, mem::PAGE);
    }

    // 1c) Out-of-bounds pointer table entry in an in-place load (address == buffer) must fail BEFORE
    // mutating a single byte of the CRO buffer.
    {
        build_cro(CRO_BUF);
        w32(CRO_BUF + 0x380, 0x2000u); // IMPORT_NAMED[0].name_off > CRO_SIZE (0x1000)
        std::vector<uint8_t> bad_snap(mem::ptr(CRO_BUF), mem::ptr(CRO_BUF) + CRO_SIZE);
        CHECK(cro::load(CRO_BUF, CRO_BUF, CRO_SIZE, CRO_DATA, 0x100, 0, 0, true, 0, &fixed) != 0);
        CHECK(std::memcmp(mem::ptr(CRO_BUF), bad_snap.data(), CRO_SIZE) == 0);
    }

    // 1d) Internal .data relocation + out-of-bounds 4-byte external relocation (off = s.size - 2) guard.
    build_cro(CRO_BUF);
    // Add 1 internal ABS32 relocation targeting DATA+0x04 -> seg 0 (CODE) + 0x20
    w32(CRO_BUF + 0x128, 0x3C0); // INTERNAL_RELOCATION
    w32(CRO_BUF + 0x12C, 1);     // INTERNAL_RELOCATION_NUM
    w32(CRO_BUF + 0x3C0, (0x04u << 4) | 1u); // target: seg 1 (DATA) + 0x04
    w8(CRO_BUF + 0x3C4, 2);                  // ABS32
    w8(CRO_BUF + 0x3C5, 0);                  // symbol seg 0 (CODE)
    w32(CRO_BUF + 0x3C8, 0x20u);             // addend 0x20
    // Add a second external relocation entry in the same batch at DATA + 0xFE (only 2 bytes left in 0x100!).
    w32(CRO_BUF + 0x0FC, 2);
    w8(CRO_BUF + 0x365, 0); // first entry is_end = 0
    w32(CRO_BUF + 0x36C, (0xFEu << 4) | 1u); // OOB 4-byte target in DATA!
    w8(CRO_BUF + 0x370, 2);
    w8(CRO_BUF + 0x371, 1); // is_end = 1
    w32(CRO_BUF + 0x374, 0);
    w32(CRO_BUF + 0x500, 0xA5A5A5A5u); // sentinel right after DATA (0x400 + 0x100)
    w32(CRO_DATA + 0x100, 0x5A5A5A5Au);

    // 2) Successful LoadCRO must patch BOTH external and internal .data relocations in CRO_BUF and CRO_DATA,
    // skip the OOB 4-byte relocation without corrupting sentinels, and link into CRS.NEXT_CRO.
    CHECK(cro::load(CRO_BUF, CRO_RUN, CRO_SIZE, CRO_DATA, 0x100, 0, 0, true, 0, &fixed) == 0);
    CHECK(mem::read32(CRO_BUF + 0x400) == expected_sym);
    CHECK(mem::read32(CRO_DATA + 0x00) == expected_sym);
    CHECK(mem::read32(CRO_BUF + 0x404) == CRO_RUN + 0x220u);
    CHECK(mem::read32(CRO_DATA + 0x04) == CRO_RUN + 0x220u);
    CHECK(mem::read32(CRO_BUF + 0x500) == 0xA5A5A5A5u);
    CHECK(mem::read32(CRO_DATA + 0x100) == 0x5A5A5A5Au);
    CHECK(mem::read32(CRS_BUF + 0x088) == CRO_RUN); // CRS.NEXT_CRO head == CRO_RUN

    // Duplicate load at same address must fail cleanly without touching the loaded module.
    CHECK(cro::load(CRO_BUF, CRO_RUN, CRO_SIZE, CRO_DATA, 0x100, 0, 0, true, 0, &fixed) != 0);

    // 3) Exercise ldr:ro IPC commands 0x0007 (UnlinkCRO) and 0x0006 (LinkCRO):
    // UnlinkCRO removes from CRS list and resets .data external reloc to ON_UNRESOLVED;
    // LinkCRO re-inserts into CRS list and re-resolves .data external reloc to expected_sym.
    hle::register_ldr_ro();
    auto ldr = hle::get_service("ldr:ro");
    CHECK(ldr != nullptr);
    std::mutex fake_klock;
    std::unique_lock<std::mutex> lk(fake_klock);
    auto call_ldr = [&](uint16_t id, std::initializer_list<uint32_t> args) {
        uint32_t cmd[64] = {};
        hle::Request req{};
        req.cmd = cmd;
        req.lock = &lk;
        req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
        int idx = 1;
        for (uint32_t a : args) req.in[idx++] = a;
        ldr->handle(req);
        return cmd[1];
    };

    CHECK(call_ldr(0x0007, {CRO_RUN}) == 0); // UnlinkCRO
    CHECK(mem::read32(CRO_DATA + 0x00) == CRO_RUN + 0x210u);
    CHECK(mem::read32(CRS_BUF + 0x088) == 0u); // removed from CRS.NEXT_CRO
    CHECK(call_ldr(0x0007, {CRO_RUN}) == 0);   // idempotent second UnlinkCRO
    CHECK(call_ldr(0x0007, {0x09990000u}) != 0); // unknown address rejected
    CHECK(call_ldr(0x0007, {CRS_BUF}) != 0);     // cannot unlink static CRS
    CHECK(call_ldr(0x0006, {CRO_RUN}) == 0);     // LinkCRO
    CHECK(mem::read32(CRO_DATA + 0x00) == expected_sym);
    CHECK(mem::read32(CRS_BUF + 0x088) == CRO_RUN); // re-linked into CRS.NEXT_CRO
    CHECK(call_ldr(0x0006, {0x09990000u}) != 0);    // unknown address rejected

    // 4) Multi-module shadowed export + UnlinkCRO fallback test:
    // Load module A (exporting "sym_foo" at A_code+0x50 and "sym_a" at A_code+0x60) and module B
    // (importing both "sym_foo" and "sym_a" into B's .data). When A is unlinked, B's "sym_a"
    // resets to B's ON_UNRESOLVED while B's "sym_foo" falls back cleanly to CRS's expected_sym!
    constexpr uint32_t MODA_BUF = 0x08450000u;
    constexpr uint32_t MODA_RUN = 0x08460000u;
    constexpr uint32_t MODB_BUF = 0x08470000u;
    constexpr uint32_t MODB_RUN = 0x08480000u;
    constexpr uint32_t MODB_DATA = 0x08490000u;
    mem::commit(MODA_BUF, mem::PAGE);
    mem::commit(MODB_BUF, mem::PAGE);
    mem::commit(MODB_DATA, mem::PAGE);
    std::memset(mem::ptr(MODA_BUF), 0, mem::PAGE);
    std::memset(mem::ptr(MODB_BUF), 0, mem::PAGE);
    std::memset(mem::ptr(MODB_DATA), 0, mem::PAGE);

    // Module A: CODE seg0 at 0x200 (size 0x100), exports "sym_foo" (code+0x50) and "sym_a" (code+0x60).
    std::memcpy(mem::ptr(MODA_BUF + 0x080), "CRO0", 4);
    w32(MODA_BUF + 0x0AC, (0x10u << 4) | 0u);
    w32(MODA_BUF + 0x0B0, 0x200);
    w32(MODA_BUF + 0x0B4, 0x100);
    w32(MODA_BUF + 0x0C0, 0x300);
    wstr(MODA_BUF + 0x300, "mod_a");
    w32(MODA_BUF + 0x0C8, 0x320);
    w32(MODA_BUF + 0x0CC, 1);
    w32(MODA_BUF + 0x320, 0x200);
    w32(MODA_BUF + 0x324, 0x100);
    w32(MODA_BUF + 0x328, 0);
    w32(MODA_BUF + 0x0D0, 0x340);
    w32(MODA_BUF + 0x0D4, 2);
    w32(MODA_BUF + 0x340, 0x360);
    w32(MODA_BUF + 0x344, (0x50u << 4) | 0u);
    w32(MODA_BUF + 0x348, 0x370);
    w32(MODA_BUF + 0x34C, (0x60u << 4) | 0u);
    wstr(MODA_BUF + 0x360, "sym_foo");
    wstr(MODA_BUF + 0x370, "sym_a");

    // Module B: CODE seg0 + DATA seg1 (0x400, size 0x100), imports "sym_foo" -> DATA+0 and "sym_a" -> DATA+4.
    std::memcpy(mem::ptr(MODB_BUF + 0x080), "CRO0", 4);
    w32(MODB_BUF + 0x0AC, (0x10u << 4) | 0u);
    w32(MODB_BUF + 0x0B0, 0x200);
    w32(MODB_BUF + 0x0B4, 0x100);
    w32(MODB_BUF + 0x0C0, 0x300);
    wstr(MODB_BUF + 0x300, "mod_b");
    w32(MODB_BUF + 0x0C8, 0x320);
    w32(MODB_BUF + 0x0CC, 2);
    w32(MODB_BUF + 0x320, 0x200);
    w32(MODB_BUF + 0x324, 0x100);
    w32(MODB_BUF + 0x328, 0);
    w32(MODB_BUF + 0x32C, 0x400);
    w32(MODB_BUF + 0x330, 0x100);
    w32(MODB_BUF + 0x334, 2);
    w32(MODB_BUF + 0x0F8, 0x350);
    w32(MODB_BUF + 0x0FC, 2);
    // Batch 0: DATA+0x00
    w32(MODB_BUF + 0x350, (0x00u << 4) | 1u);
    w8(MODB_BUF + 0x354, 2);
    w8(MODB_BUF + 0x355, 1);
    w32(MODB_BUF + 0x358, 0);
    // Batch 1: DATA+0x04
    w32(MODB_BUF + 0x35C, (0x04u << 4) | 1u);
    w8(MODB_BUF + 0x360, 2);
    w8(MODB_BUF + 0x361, 1);
    w32(MODB_BUF + 0x364, 0);
    // IMPORT_NAMED (2 entries)
    w32(MODB_BUF + 0x100, 0x380);
    w32(MODB_BUF + 0x104, 2);
    w32(MODB_BUF + 0x380, 0x3A0);
    w32(MODB_BUF + 0x384, 0x350);
    w32(MODB_BUF + 0x388, 0x3B0);
    w32(MODB_BUF + 0x38C, 0x35C);
    wstr(MODB_BUF + 0x3A0, "sym_foo");
    wstr(MODB_BUF + 0x3B0, "sym_a");

    CHECK(cro::load(MODA_BUF, MODA_RUN, CRO_SIZE, 0, 0, 0, 0, true, 0, &fixed) == 0);
    CHECK(cro::load(MODB_BUF, MODB_RUN, CRO_SIZE, MODB_DATA, 0x100, 0, 0, true, 0, &fixed) == 0);
    CHECK(mem::read32(MODB_DATA + 0x00) == expected_sym);       // resolved from CRS first
    CHECK(mem::read32(MODB_DATA + 0x04) == MODA_RUN + 0x260u);  // resolved from mod_a

    // Unlinking mod_a must reset mod_b's sym_a to ON_UNRESOLVED while keeping sym_foo resolved via CRS!
    CHECK(call_ldr(0x0007, {MODA_RUN}) == 0);
    CHECK(mem::read32(MODB_DATA + 0x00) == expected_sym);
    CHECK(mem::read32(MODB_DATA + 0x04) == MODB_RUN + 0x210u);

    // Re-linking mod_a restores sym_a in mod_b.
    CHECK(call_ldr(0x0006, {MODA_RUN}) == 0);
    CHECK(mem::read32(MODB_DATA + 0x04) == MODA_RUN + 0x260u);

    CHECK(cro::unload(MODB_RUN) == 0);
    CHECK(cro::unload(MODA_RUN) == 0);
    CHECK(!mem::is_committed(MODA_RUN) && !mem::is_committed(MODB_RUN));
    mem::decommit(MODA_BUF, mem::PAGE);
    mem::decommit(MODB_BUF, mem::PAGE);
    mem::decommit(MODB_DATA, mem::PAGE);

    // 5) UnloadCRO must restore orig_data_offset (0x400) in the returned buffer and decommit CRO_RUN.
    CHECK(cro::unload(CRO_RUN) == 0);
    CHECK(!mem::is_committed(CRO_RUN));
    CHECK(mem::read32(CRO_BUF + 0x32C) == 0x400u);

    cro::reset_for_test();
    mem::decommit(CRS_BUF, mem::PAGE);
    mem::decommit(CRO_BUF, mem::PAGE);
    mem::decommit(CRO_DATA, mem::PAGE);
}

// Non-regression test for the exact IE3 3DS module lifecycle:
// CRS imports named symbols from CROs; IE3 loads ina_menu with auto_link=false and fix_level=1,
// then explicitly calls ldr:ro LinkCRO (0x0006), later unloads ina_menu and loads ina_main with
// auto_link=false + LinkCRO. Also checks PREL31 bit-31 preservation when mirroring .data, stale
// PREVIOUS_CRO header fields, find_symbol visibility after LinkCRO, and unloading an unlinked
// auto_link=false module without disturbing resolved exports.
static void test_cro_ie3_manual_link_sequence() {
    cro::reset_for_test();

    constexpr uint32_t CRS_BUF = 0x08600000u;
    constexpr uint32_t CRS_DATA = 0x08601000u;
    constexpr uint32_t MENU_BUF = 0x08610000u;
    constexpr uint32_t MENU_RUN = 0x08620000u;
    constexpr uint32_t MENU_DATA = 0x08630000u;
    constexpr uint32_t HELPER_BUF = 0x08640000u;
    constexpr uint32_t HELPER_RUN = 0x08650000u;
    constexpr uint32_t HELPER_DATA = 0x08660000u;
    constexpr uint32_t MAIN_BUF = 0x08670000u;
    constexpr uint32_t MAIN_RUN = 0x08680000u;
    constexpr uint32_t MAIN_DATA = 0x08690000u;
    constexpr uint32_t SHADOW_BUF = 0x086A0000u;
    constexpr uint32_t SHADOW_RUN = 0x086B0000u;
    constexpr uint32_t CRO_SIZE = 0x1000u;

    for (uint32_t p : {CRS_BUF, CRS_DATA, MENU_BUF, MENU_DATA, HELPER_BUF, HELPER_DATA, MAIN_BUF, MAIN_DATA, SHADOW_BUF}) {
        mem::commit(p, mem::PAGE);
        std::memset(mem::ptr(p), 0, mem::PAGE);
    }

    auto w32 = [](uint32_t a, uint32_t v) { mem::write32(a, v); };
    auto w8 = [](uint32_t a, uint8_t v) { *mem::ptr(a) = v; };
    auto wstr = [](uint32_t a, const char *s) { std::memcpy(mem::ptr(a), s, std::strlen(s) + 1); };

    // Static CRS: seg0 CODE at 0x00100000 (size 0x1000), seg1 DATA at CRS_DATA (size 0x100).
    // ON_UNRESOLVED -> seg0 + 0x10 = 0x00100010; exports "crs_api" -> seg0 + 0x40 = 0x00100040;
    // imports "menu_entry" into CRS_DATA + 0x00.
    constexpr uint32_t CRS_CODE = 0x00100000u;
    constexpr uint32_t CRS_UNRESOLVED = CRS_CODE + 0x10u;
    constexpr uint32_t CRS_API = CRS_CODE + 0x40u;

    std::memcpy(mem::ptr(CRS_BUF + 0x080), "CRS0", 4);
    w32(CRS_BUF + 0x0AC, (0x10u << 4) | 0u); // ON_UNRESOLVED
    w32(CRS_BUF + 0x0B0, 0x200);
    w32(CRS_BUF + 0x0B4, 0x100);
    w32(CRS_BUF + 0x0C0, 0x300);
    wstr(CRS_BUF + 0x300, "static");
    w32(CRS_BUF + 0x0C8, 0x320); // SEGMENT_TABLE (2 segments)
    w32(CRS_BUF + 0x0CC, 2);
    w32(CRS_BUF + 0x320, CRS_CODE);
    w32(CRS_BUF + 0x324, 0x1000);
    w32(CRS_BUF + 0x328, 0); // CODE
    w32(CRS_BUF + 0x32C, CRS_DATA);
    w32(CRS_BUF + 0x330, 0x100);
    w32(CRS_BUF + 0x334, 2); // DATA
    // EXPORT_NAMED: "crs_api"
    w32(CRS_BUF + 0x0D0, 0x340);
    w32(CRS_BUF + 0x0D4, 1);
    w32(CRS_BUF + 0x340, 0x350);
    w32(CRS_BUF + 0x344, (0x40u << 4) | 0u);
    wstr(CRS_BUF + 0x350, "crs_api");
    // EXTERNAL_RELOCATION: CRS_DATA + 0x00 (ABS32)
    w32(CRS_BUF + 0x0F8, 0x360);
    w32(CRS_BUF + 0x0FC, 1);
    w32(CRS_BUF + 0x360, (0x00u << 4) | 1u);
    w8(CRS_BUF + 0x364, 2); // ABS32
    w8(CRS_BUF + 0x365, 1); // is_end
    w32(CRS_BUF + 0x368, 0);
    // IMPORT_NAMED: "menu_entry"
    w32(CRS_BUF + 0x100, 0x380);
    w32(CRS_BUF + 0x104, 1);
    w32(CRS_BUF + 0x380, 0x390);
    w32(CRS_BUF + 0x384, 0x360);
    wstr(CRS_BUF + 0x390, "menu_entry");

    CHECK(cro::initialize(CRS_BUF, CRO_SIZE, CRS_BUF) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == CRS_UNRESOLVED);

    // Helper to build a CRO exporting "menu_entry" at seg0 + export_off and importing "crs_api" at DATA + 0x00.
    auto build_ie3_cro = [&](uint32_t buf, const char *mod_name, uint32_t export_off, bool add_prel31) {
        std::memset(mem::ptr(buf), 0, CRO_SIZE);
        std::memcpy(mem::ptr(buf + 0x080), "CRO0", 4);
        w32(buf + 0x08C, 0xDEAD0000u); // stale PREVIOUS_CRO must be cleared before link_in
        w32(buf + 0x0AC, (0x10u << 4) | 0u); // ON_UNRESOLVED -> code + 0x10
        w32(buf + 0x0B0, 0x200);             // CODE_OFFSET
        w32(buf + 0x0B4, 0x100);             // CODE_SIZE
        w32(buf + 0x0C0, 0x300);             // MODULE_NAME
        wstr(buf + 0x300, mod_name);
        w32(buf + 0x0C8, 0x320); // SEGMENT_TABLE
        w32(buf + 0x0CC, 2);
        // seg 0: CODE
        w32(buf + 0x320, 0x200);
        w32(buf + 0x324, 0x100);
        w32(buf + 0x328, 0);
        // seg 1: DATA at file offset 0x400, size 0x100
        w32(buf + 0x32C, 0x400);
        w32(buf + 0x330, 0x100);
        w32(buf + 0x334, 2);
        // EXPORT_NAMED: "menu_entry"
        w32(buf + 0x0D0, 0x340);
        w32(buf + 0x0D4, 1);
        w32(buf + 0x340, 0x350);
        w32(buf + 0x344, (export_off << 4) | 0u);
        wstr(buf + 0x350, "menu_entry");
        // EXTERNAL_RELOCATION: DATA + 0x00 (ABS32)
        w32(buf + 0x0F8, 0x360);
        w32(buf + 0x0FC, 1);
        w32(buf + 0x360, (0x00u << 4) | 1u);
        w8(buf + 0x364, 2);
        w8(buf + 0x365, 1);
        w32(buf + 0x368, 0);
        // IMPORT_NAMED: "crs_api"
        w32(buf + 0x100, 0x380);
        w32(buf + 0x104, 1);
        w32(buf + 0x380, 0x390);
        w32(buf + 0x384, 0x360);
        wstr(buf + 0x390, "crs_api");
        if (add_prel31) {
            // Internal PREL31 relocation at DATA + 0x08 with bit 31 set in the in-buffer image.
            w32(buf + 0x408, 0x80000000u);
            w32(buf + 0x128, 0x3B0);
            w32(buf + 0x12C, 1);
            w32(buf + 0x3B0, (0x08u << 4) | 1u); // target: seg 1 (DATA) + 0x08
            w8(buf + 0x3B4, 42);                 // PREL31
            w8(buf + 0x3B5, 0);                  // symbol: seg 0 (CODE)
            w32(buf + 0x3B8, 0x20u);             // addend: +0x20
        }
    };

    hle::register_ldr_ro();
    auto ldr = hle::get_service("ldr:ro");
    CHECK(ldr != nullptr);
    std::mutex fake_klock;
    std::unique_lock<std::mutex> lk(fake_klock);
    auto call_ldr = [&](uint16_t id, std::initializer_list<uint32_t> args) {
        uint32_t cmd[64] = {};
        hle::Request req{};
        req.cmd = cmd;
        req.lock = &lk;
        req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
        int idx = 1;
        for (uint32_t a : args) req.in[idx++] = a;
        ldr->handle(req);
        return cmd[1];
    };

    // 1) Load ina_menu with auto_link=false and fix_level=1 (exact IE3 LoadCRO arguments).
    build_ie3_cro(MENU_BUF, "ina_menu", 0x50u, true);
    uint32_t fixed = 0;
    CHECK(cro::load(MENU_BUF, MENU_RUN, CRO_SIZE, MENU_DATA, 0x100, 0, 0, false, 1, &fixed) == 0);
    // Placed in CRS.PREVIOUS_CRO (manual-link list), not CRS.NEXT_CRO.
    CHECK(mem::read32(CRS_BUF + 0x088) == 0u);
    CHECK(mem::read32(CRS_BUF + 0x08C) == MENU_RUN);
    // ina_menu's own import from CRS is resolved, while CRS's import of "menu_entry" stays unresolved
    // until explicit LinkCRO is invoked.
    CHECK(mem::read32(MENU_DATA + 0x00) == CRS_API);
    CHECK(mem::read32(CRS_DATA + 0x00) == CRS_UNRESOLVED);
    // PREL31 internal .data relocation must preserve bit 31 from the in-buffer .data image in both copies.
    const uint32_t expected_prel31 =
        0x80000000u | (((MENU_RUN + 0x200u + 0x20u) - (MENU_DATA + 0x08u)) & 0x7FFFFFFFu);
    CHECK(mem::read32(MENU_BUF + 0x408) == expected_prel31);
    CHECK(mem::read32(MENU_DATA + 0x08) == expected_prel31);

    // 2) Explicit LinkCRO (0x0006) MUST publish named exports of an auto_link=false module to CRS!
    CHECK(call_ldr(0x0006, {MENU_RUN}) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == MENU_RUN + 0x250u);
    CHECK(mem::read32(CRS_BUF + 0x08C) == MENU_RUN);

    // 3) Subsequent module importing "menu_entry" must resolve it via find_symbol() after LinkCRO.
    std::memset(mem::ptr(HELPER_BUF), 0, CRO_SIZE);
    std::memcpy(mem::ptr(HELPER_BUF + 0x080), "CRO0", 4);
    w32(HELPER_BUF + 0x0AC, (0x10u << 4) | 0u);
    w32(HELPER_BUF + 0x0B0, 0x200);
    w32(HELPER_BUF + 0x0B4, 0x100);
    w32(HELPER_BUF + 0x0C0, 0x300);
    wstr(HELPER_BUF + 0x300, "helper");
    w32(HELPER_BUF + 0x0C8, 0x320);
    w32(HELPER_BUF + 0x0CC, 2);
    w32(HELPER_BUF + 0x320, 0x200);
    w32(HELPER_BUF + 0x324, 0x100);
    w32(HELPER_BUF + 0x328, 0);
    w32(HELPER_BUF + 0x32C, 0x400);
    w32(HELPER_BUF + 0x330, 0x100);
    w32(HELPER_BUF + 0x334, 2);
    w32(HELPER_BUF + 0x0F8, 0x360);
    w32(HELPER_BUF + 0x0FC, 1);
    w32(HELPER_BUF + 0x360, (0x00u << 4) | 1u);
    w8(HELPER_BUF + 0x364, 2);
    w8(HELPER_BUF + 0x365, 1);
    w32(HELPER_BUF + 0x368, 0);
    w32(HELPER_BUF + 0x100, 0x380);
    w32(HELPER_BUF + 0x104, 1);
    w32(HELPER_BUF + 0x380, 0x390);
    w32(HELPER_BUF + 0x384, 0x360);
    wstr(HELPER_BUF + 0x390, "menu_entry");
    CHECK(cro::load(HELPER_BUF, HELPER_RUN, CRO_SIZE, HELPER_DATA, 0x100, 0, 0, false, 0, &fixed) == 0);
    CHECK(mem::read32(HELPER_DATA + 0x00) == MENU_RUN + 0x250u);
    CHECK(cro::unload(HELPER_RUN) == 0);

    // 4) UnlinkCRO + LinkCRO round-trip on an auto_link=false module.
    CHECK(call_ldr(0x0007, {MENU_RUN}) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == CRS_UNRESOLVED);
    CHECK(mem::read32(MENU_DATA + 0x00) == MENU_RUN + 0x210u);
    CHECK(mem::read32(CRS_BUF + 0x08C) == 0u);
    CHECK(call_ldr(0x0006, {MENU_RUN}) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == MENU_RUN + 0x250u);
    CHECK(mem::read32(MENU_DATA + 0x00) == CRS_API);
    CHECK(mem::read32(CRS_BUF + 0x08C) == MENU_RUN);

    // 5) Unload ina_menu, then load ina_main with auto_link=false + LinkCRO (exact IE3 transition).
    CHECK(cro::unload(MENU_RUN) == 0);
    CHECK(!mem::is_committed(MENU_RUN));
    CHECK(mem::read32(CRS_DATA + 0x00) == CRS_UNRESOLVED);
    CHECK(mem::read32(CRS_BUF + 0x08C) == 0u);

    build_ie3_cro(MAIN_BUF, "ina_main3ogre", 0x60u, false);
    CHECK(cro::load(MAIN_BUF, MAIN_RUN, CRO_SIZE, MAIN_DATA, 0x100, 0, 0, false, 1, &fixed) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == CRS_UNRESOLVED);
    CHECK(call_ldr(0x0006, {MAIN_RUN}) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == MAIN_RUN + 0x260u);

    // 6) Loading and unloading an auto_link=false module that never had LinkCRO called must not
    // disturb CRS's active "menu_entry" binding from ina_main3ogre.
    std::memset(mem::ptr(SHADOW_BUF), 0, CRO_SIZE);
    std::memcpy(mem::ptr(SHADOW_BUF + 0x080), "CRO0", 4);
    w32(SHADOW_BUF + 0x0B0, 0x200);
    w32(SHADOW_BUF + 0x0B4, 0x100);
    w32(SHADOW_BUF + 0x0C0, 0x300);
    wstr(SHADOW_BUF + 0x300, "shadow_unlinked");
    w32(SHADOW_BUF + 0x0C8, 0x320);
    w32(SHADOW_BUF + 0x0CC, 1);
    w32(SHADOW_BUF + 0x320, 0x200);
    w32(SHADOW_BUF + 0x324, 0x100);
    w32(SHADOW_BUF + 0x328, 0);
    w32(SHADOW_BUF + 0x0D0, 0x340);
    w32(SHADOW_BUF + 0x0D4, 1);
    w32(SHADOW_BUF + 0x340, 0x350);
    w32(SHADOW_BUF + 0x344, (0x70u << 4) | 0u);
    wstr(SHADOW_BUF + 0x350, "menu_entry");
    CHECK(cro::load(SHADOW_BUF, SHADOW_RUN, CRO_SIZE, 0, 0, 0, 0, false, 0, &fixed) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == MAIN_RUN + 0x260u);
    CHECK(cro::unload(SHADOW_RUN) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == MAIN_RUN + 0x260u);

    CHECK(cro::unload(MAIN_RUN) == 0);
    CHECK(mem::read32(CRS_DATA + 0x00) == CRS_UNRESOLVED);

    cro::reset_for_test();
    for (uint32_t p : {CRS_BUF, CRS_DATA, MENU_BUF, MENU_DATA, HELPER_BUF, HELPER_DATA, MAIN_BUF, MAIN_DATA, SHADOW_BUF})
        mem::decommit(p, mem::PAGE);
}

// ---- 3DS-15: Task fiber cancellation frees stack and thread exit cleans up remaining fibers ----

static void test_task_cancellation_and_thread_teardown() {
    constexpr uint32_t TASK_MEM = 0x08500000u;
    mem::commit(TASK_MEM, 2 * mem::PAGE);
    std::memset(mem::ptr(TASK_MEM), 0, 2 * mem::PAGE);
    g_task_current_addr = TASK_MEM + 0x00;
    g_task_table_addr = TASK_MEM + 0x10;
    const uint32_t frame0 = TASK_MEM + 0x1000u;

    auto setup_slot0 = [&] {
        // Frame layout: [resume addr][r0..r11][entry]
        mem::write32(frame0 + 0, 0);
        for (int r = 0; r < 12; r++) mem::write32(frame0 + 4 + uint32_t(r) * 4, uint32_t(r));
        mem::write32(frame0 + 4 + 12 * 4, 0x00123450u);
        mem::write32(g_task_table_addr + 0, frame0);
    };

    // Run inside a dedicated std::thread so ~Tasks() thread_local teardown is also exercised.
    g_task_runs.store(0);
    std::thread worker([&] {
        Ctx ctx{};
        // Turn 1: task starts and yields once.
        setup_slot0();
        recomp_task(&ctx, 1, g_task_current_addr, g_task_table_addr);
        CHECK(g_task_runs.load() == 1);
        CHECK(mem::read32(g_task_table_addr + 0) != 0);

        // External cancellation: zero table[0] without calling Task_Exit -> Task_RunAll frees the fiber.
        mem::write32(g_task_table_addr + 0, 0);
        recomp_task(&ctx, 1, g_task_current_addr, g_task_table_addr);
        CHECK(g_task_runs.load() == 1);

        // Start a new task, yield once, and let the thread exit while the fiber is still alive (~Tasks() frees it).
        setup_slot0();
        recomp_task(&ctx, 1, g_task_current_addr, g_task_table_addr);
        CHECK(g_task_runs.load() == 2);
    });
    worker.join();
    mem::decommit(TASK_MEM, 2 * mem::PAGE);
}

static void test_shader_temp_register_homogeneous_default() {
    // Reproduces IE3's 2D portrait/sprite vertex shader: writes r14.xyz and r15.xyz via DP4
    // without explicitly setting r14.w or r15.w, then applies DP4 with 4x4 view/projection
    // matrices. Temporary registers must default to (0, 0, 0, 1) so clip w stays 1.0.
    pica::ShaderSetup s{};
    // Swizzle descriptors: src1=.xyzw, src2=.xyzw, dest mask = .x / .y / .z / .w / .xyzw
    s.swizzle[0] = 0x0006C368u; // mask .x
    s.swizzle[1] = 0x0006C364u; // mask .y
    s.swizzle[2] = 0x0006C362u; // mask .z
    s.swizzle[3] = 0x0006C361u; // mask .w
    s.swizzle[4] = 0x0000036Fu; // mask .xyzw (MOV)

    // World (c8..c10), view (c4..c6), projection (c0..c3)
    s.f[0] = {{0.0f, 1.0f / 120.0f, 0.0f, 1.0f}};
    s.f[1] = {{-1.0f / 200.0f, 0.0f, 0.0f, 1.0f}};
    s.f[2] = {{0.0f, 0.0f, 1.0f / 4096.0f, 1.0f / 4096.0f}};
    s.f[3] = {{0.0f, 0.0f, 0.0f, 1.0f}};
    s.f[4] = {{1.0f, 0.0f, 0.0f, 0.0f}};
    s.f[5] = {{0.0f, 1.0f, 0.0f, 0.0f}};
    s.f[6] = {{0.0f, 0.0f, 1.0f, -1.0f}};
    s.f[8] = {{64.0f, 0.0f, 0.0f, 20.0f}};
    s.f[9] = {{0.0f, 64.0f, 0.0f, -14.0f}};
    s.f[10] = {{0.0f, 0.0f, 1.0f, 0.0f}};

    // Encode DP4 (op=0x02), MOV (op=0x13), END (op=0x22)
    auto dp4 = [](uint32_t dst, uint32_t s1, uint32_t s2, uint32_t desc) {
        return (0x02u << 26) | (dst << 21) | (s1 << 12) | (s2 << 7) | desc;
    };
    auto mov = [](uint32_t dst, uint32_t s1, uint32_t desc) {
        return (0x13u << 26) | (dst << 21) | (s1 << 12) | desc;
    };
    s.code[0] = dp4(0x1E, 0x28, 0x00, 0); // DP4 r14.x, c8, v0
    s.code[1] = dp4(0x1E, 0x29, 0x00, 1); // DP4 r14.y, c9, v0
    s.code[2] = dp4(0x1E, 0x2A, 0x00, 2); // DP4 r14.z, c10, v0
    s.code[3] = dp4(0x1F, 0x24, 0x1E, 0); // DP4 r15.x, c4, r14
    s.code[4] = dp4(0x1F, 0x25, 0x1E, 1); // DP4 r15.y, c5, r14
    s.code[5] = dp4(0x1F, 0x26, 0x1E, 2); // DP4 r15.z, c6, r14 (uses r14.w == 1)
    s.code[6] = dp4(0x00, 0x20, 0x1F, 0); // DP4 o0.x, c0, r15 (uses r15.w == 1)
    s.code[7] = dp4(0x00, 0x21, 0x1F, 1); // DP4 o0.y, c1, r15 (uses r15.w == 1)
    s.code[8] = dp4(0x00, 0x22, 0x1F, 2); // DP4 o0.z, c2, r15
    s.code[9] = dp4(0x00, 0x23, 0x1F, 3); // DP4 o0.w, c3, r15 (must be 1.0)
    s.code[10] = mov(0x01, 0x10, 4);      // MOV o1.xyzw, r0 (unwritten -> 0,0,0,1)
    s.code[11] = 0x22u << 26;             // END

    pica::Vec4 in[16] = {}, out[16] = {};
    in[0] = {{0.0f, 0.0f, 0.0f, 1.0f}};
    pica::run_shader(s, 0, in, out);

    CHECK(std::fabs(out[0][0] - (1.0f - 14.0f / 120.0f)) < 1e-4f);
    CHECK(std::fabs(out[0][1] - (1.0f - 20.0f / 200.0f)) < 1e-4f);
    CHECK(std::fabs(out[0][2] - 0.0f) < 1e-4f);
    CHECK(std::fabs(out[0][3] - 1.0f) < 1e-4f);
    CHECK(out[1][0] == 0.0f && out[1][1] == 0.0f && out[1][2] == 0.0f && out[1][3] == 1.0f);
}

static void dummy_cro_export_fn(Ctx *) {}

static void test_y2r_rotation_and_batched_invalidation() {
    using namespace hle::y2r;
    static constexpr int16_t BT601[8] = {0x100, 0x166, 0xB6, 0x58, 0x1C5, -0x166F, 0x10EE, -0x1C5B};

    // 4x2 YUV422_8 input with distinct luma per pixel so every corner maps unambiguously:
    // Row 0: [20, 80, 140, 200]
    // Row 1: [50, 110, 170, 230]
    const std::vector<uint8_t> y4x2 = {20, 80, 140, 200, 50, 110, 170, 230};
    const std::vector<uint8_t> u4x2(4, 128), v4x2(4, 128);

    auto luma_at = [](const std::vector<uint8_t> &buf, uint32_t w, uint32_t x, uint32_t y) -> uint8_t {
        // RGBA8 is stored A, B, G, R; neutral chroma U=V=128 gives R ~= G ~= B ~= Y.
        return buf[(size_t(y) * w + x) * 4u + 3u];
    };

    auto r0 = convert_buffers(y4x2, u4x2, v4x2, 4, 2, YUV422_8, RGBA8, 0, 0xFF, BT601, 0);
    auto r90 = convert_buffers(y4x2, u4x2, v4x2, 4, 2, YUV422_8, RGBA8, 0, 0xFF, BT601, 1);
    auto r180 = convert_buffers(y4x2, u4x2, v4x2, 4, 2, YUV422_8, RGBA8, 0, 0xFF, BT601, 2);
    auto r270 = convert_buffers(y4x2, u4x2, v4x2, 4, 2, YUV422_8, RGBA8, 0, 0xFF, BT601, 3);
    CHECK(r0.size() == 4 * 2 * 4);
    CHECK(r90.size() == 2 * 4 * 4);
    CHECK(r180.size() == 4 * 2 * 4);
    CHECK(r270.size() == 2 * 4 * 4);

    // 90 deg CW: output is 2x4; (x, y) -> (H-1-y, x)
    for (uint32_t y = 0; y < 2; y++) {
        for (uint32_t x = 0; x < 4; x++) {
            const uint8_t orig = luma_at(r0, 4, x, y);
            CHECK(luma_at(r90, 2, 1u - y, x) == orig);
            CHECK(luma_at(r180, 4, 3u - x, 1u - y) == orig);
            CHECK(luma_at(r270, 2, y, 3u - x) == orig);
        }
    }

    // Tiled (block_alignment=1) with 90 deg CW on 4x2 -> 8x8 tiled buffer, verify exact tiled indices
    auto r90_tiled = convert_buffers(y4x2, u4x2, v4x2, 4, 2, YUV422_8, RGBA8, 1, 0xFF, BT601, 1);
    CHECK(r90_tiled.size() == 8 * 8 * 4);
    for (uint32_t y = 0; y < 2; y++) {
        for (uint32_t x = 0; x < 4; x++) {
            const uint32_t dx = 1u - y, dy = x;
            const uint32_t tidx = pica::tiled_index(dx, dy, 8);
            CHECK(r90_tiled[tidx * 4u + 3u] == luma_at(r0, 4, x, y));
        }
    }

    // End-to-end y2r:u IPC with SetRotation(180) and multi-run strided output (4 runs):
    // must rotate pixels AND batch GPU invalidations into a SINGLE call (not 4)!
    auto svc = hle::get_service("y2r:u");
    CHECK(svc != nullptr);
    constexpr uint32_t BASE = 0x08700000u;
    mem::commit(BASE, 4 * mem::PAGE);
    const uint32_t Y_ADDR = BASE, U_ADDR = BASE + mem::PAGE, V_ADDR = BASE + 2 * mem::PAGE, OUT_ADDR = BASE + 3 * mem::PAGE;
    std::memcpy(mem::ptr(Y_ADDR), y4x2.data(), y4x2.size());
    std::memcpy(mem::ptr(U_ADDR), u4x2.data(), u4x2.size());
    std::memcpy(mem::ptr(V_ADDR), v4x2.data(), v4x2.size());
    std::memset(mem::ptr(OUT_ADDR), 0, mem::PAGE);

    std::mutex fake_klock;
    std::unique_lock<std::mutex> lk(fake_klock);
    auto send = [&](uint16_t id, std::initializer_list<uint32_t> args) {
        uint32_t cmd[64] = {};
        hle::Request req{};
        req.cmd = cmd;
        req.lock = &lk;
        req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
        int idx = 1;
        for (uint32_t a : args) req.in[idx++] = a;
        svc->handle(req);
        CHECK(cmd[1] == kernel::RESULT_OK);
        CHECK(lk.owns_lock());
    };
    send(0x0001, {YUV422_8});
    send(0x0003, {RGBA8});
    send(0x0005, {2}); // 180 degrees
    send(0x0007, {0});
    send(0x001A, {4});
    send(0x001C, {2});
    send(0x0022, {0xFF});
    send(0x0010, {Y_ADDR, 8, 0, 0});
    send(0x0011, {U_ADDR, 4, 0, 0});
    send(0x0012, {V_ADDR, 4, 0, 0});
    // 32 total bytes written in 4 strided runs of 8 bytes with 8-byte gap between runs
    send(0x0018, {OUT_ADDR, 32, 8, 8});

    int inv_before = g_gpu_invalidations.load();
    send(0x0026, {}); // StartConversion
    CHECK(g_gpu_invalidations.load() == inv_before + 1); // strictly batched into 1 call!
    // First pixel of 180-deg output is original (3, 1) -> Y=230; last pixel of run 0 is (2, 1) -> Y=170
    CHECK(mem::ptr(OUT_ADDR)[3] == luma_at(r0, 4, 3, 1));
    CHECK(mem::ptr(OUT_ADDR)[7] == luma_at(r0, 4, 2, 1));
    // Run 1 starts at OUT_ADDR + 16 (8 unit + 8 gap) and holds original (1, 1) -> Y=110
    CHECK(mem::ptr(OUT_ADDR + 16)[3] == luma_at(r0, 4, 1, 1));

    // Reset rotation back to 0
    send(0x0005, {0});
    mem::decommit(BASE, 4 * mem::PAGE);
}

static void test_gsp_dirty_tracking_fast_fill_and_unlocked_gx() {
    auto gsp = hle::get_service("gsp::Gpu");
    auto y2r = hle::get_service("y2r:u");
    CHECK(gsp != nullptr && y2r != nullptr);

    constexpr uint32_t SHM_VA = 0x10020000u;
    constexpr uint32_t TOP_LCD = 0x14200000u; // 400*240*3 = 288000 -> 0x47000 bytes
    constexpr uint32_t SRC_BUF = 0x14280000u;
    constexpr uint32_t FILL_BUF = 0x142D0000u;
    constexpr uint32_t LCD_ALLOC = 0x50000u;

    mem::commit(SHM_VA, mem::PAGE);
    mem::commit(TOP_LCD, LCD_ALLOC);
    mem::commit(SRC_BUF, LCD_ALLOC);
    mem::commit(FILL_BUF, 0x10000u);
    std::memset(mem::ptr(SHM_VA), 0, mem::PAGE);
    std::memset(mem::ptr(TOP_LCD), 0, LCD_ALLOC);
    std::memset(mem::ptr(SRC_BUF), 0x42, LCD_ALLOC);
    std::memset(mem::ptr(FILL_BUF), 0xEE, 0x10000u);

    std::mutex fake_klock;
    std::unique_lock<std::mutex> lk(fake_klock);
    auto call_gsp = [&](uint16_t id, std::initializer_list<uint32_t> args, uint32_t *out_cmd = nullptr) {
        uint32_t cmd[64] = {};
        hle::Request req{};
        req.cmd = cmd;
        req.lock = &lk;
        req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
        int idx = 1;
        for (uint32_t a : args) req.in[idx++] = a;
        gsp->handle(req);
        if (out_cmd) std::memcpy(out_cmd, cmd, sizeof cmd);
        CHECK(lk.owns_lock());
        return cmd[1];
    };

    // Re-register fresh GSP so shared memory is bound to SHM_VA cleanly.
    hle::register_gsp();
    gsp = hle::get_service("gsp::Gpu");
    auto ev = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "gsp_c3");
    uint32_t reply[64] = {};
    call_gsp(0x0013, {0, 0, kernel::add_handle(ev)}, reply);
    auto shm_obj = kernel::get<kernel::SharedMemory>(reply[4]);
    CHECK(shm_obj != nullptr);
    shm_obj->address = SHM_VA;
    shm_obj->mapped = true;

    // Helper to enqueue a single GX command on thread 0 and trigger queue processing.
    auto push_gx = [&](const uint32_t c[8]) {
        uint8_t *q = mem::ptr(SHM_VA + 0x800u);
        uint8_t idx = (q[0] + q[1]) % 15;
        std::memcpy(q + 0x20u + idx * 0x20u, c, 32);
        q[1] = uint8_t(q[1] + 1);
        CHECK(call_gsp(0x000C, {}) == kernel::RESULT_OK);
    };

    // 1. SetBufferSwap marks top LCD dirty -> first VBlank presents, second VBlank SKIPS unchanged frame!
    g_present_calls[0] = 0;
    CHECK(call_gsp(0x0005, {0, 0, TOP_LCD, TOP_LCD, 240 * 3, 1, 0, 0}) == kernel::RESULT_OK);
    CHECK(g_vblank_cb != nullptr);
    g_vblank_cb();
    CHECK(g_present_calls[0] == 1);
    g_vblank_cb(); // unchanged -> skipped!
    CHECK(g_present_calls[0] == 1);
    g_vblank_cb(); // still unchanged -> skipped!
    CHECK(g_present_calls[0] == 1);

    // 2. Heavy MemoryFill (zero + uniform byte fast-path and non-uniform) overlapping TOP_LCD marks dirty!
    {
        // Uniform zero 32-bit fill over 0x8000 bytes (>= 16 KiB heavy unlocked path)
        uint32_t c[8] = {0x02, FILL_BUF, 0x00000000u, FILL_BUF + 0x8000u, 0, 0, 0, (2u << 8)};
        push_gx(c);
        for (uint32_t i = 0; i < 0x8000u; i++) CHECK(mem::ptr(FILL_BUF)[i] == 0x00u);

        // Uniform 0x5A 24-bit fill (length 11 -> fills 9 bytes, leaves trailing 2 bytes untouched)
        mem::ptr(FILL_BUF)[9] = 0xCC;
        mem::ptr(FILL_BUF)[10] = 0xDD;
        uint32_t c24[8] = {0x02, FILL_BUF, 0x005A5A5Au, FILL_BUF + 11u, 0, 0, 0, (1u << 8)};
        push_gx(c24);
        for (uint32_t i = 0; i < 9u; i++) CHECK(mem::ptr(FILL_BUF)[i] == 0x5Au);
        CHECK(mem::ptr(FILL_BUF)[9] == 0xCC && mem::ptr(FILL_BUF)[10] == 0xDD);

        // Non-uniform 16-bit fill
        uint32_t c16[8] = {0x02, FILL_BUF, 0x00001234u, FILL_BUF + 8u, 0, 0, 0, 0u};
        push_gx(c16);
        CHECK(mem::ptr(FILL_BUF)[0] == 0x34 && mem::ptr(FILL_BUF)[1] == 0x12);

        // Fill overlapping TOP_LCD marks top screen dirty -> next VBlank presents once, then skips!
        uint32_t clcd[8] = {0x02, TOP_LCD, 0x77777777u, TOP_LCD + 0x4000u, 0, 0, 0, (2u << 8)};
        push_gx(clcd);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 2);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 2);
    }

    // 3. Heavy RequestDma overlapping TOP_LCD runs unlocked and marks dirty!
    {
        uint32_t cdma[8] = {0x00, SRC_BUF, TOP_LCD, 0x5000u, 0, 0, 0, 0};
        push_gx(cdma);
        CHECK(mem::ptr(TOP_LCD)[0] == 0x42u && mem::ptr(TOP_LCD)[0x4FFFu] == 0x42u);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 3);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 3);
    }

    // 4. DisplayTransfer into TOP_LCD runs unlocked and marks dirty!
    {
        // 8x8 linear->linear RGB8 display transfer into TOP_LCD
        uint32_t flags = (1u << 8) | (1u << 12) | 2u;
        uint32_t cdt[8] = {0x03, SRC_BUF, TOP_LCD, (8u << 16) | 8u, (8u << 16) | 8u, flags, 0, 0};
        push_gx(cdt);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 4);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 4);
    }

    // 5. TextureCopy into TOP_LCD runs unlocked and marks dirty!
    {
        uint32_t ctc[8] = {0x04, SRC_BUF, TOP_LCD, 0x100u, 0x00000010u, 0x00000010u, 0, 0};
        push_gx(ctc);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 5);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 5);
    }

    // 6. Y2R output overlapping TOP_LCD marks GSP dirty via hle::gsp_mark_lcd_dirty!
    {
        auto send_y2r = [&](uint16_t id, std::initializer_list<uint32_t> args) {
            uint32_t cmd[64] = {};
            hle::Request req{};
            req.cmd = cmd;
            req.lock = &lk;
            req.in[0] = (uint32_t(id) << 16) | (uint32_t(args.size()) << 6);
            int idx = 1;
            for (uint32_t a : args) req.in[idx++] = a;
            y2r->handle(req);
            CHECK(cmd[1] == kernel::RESULT_OK);
        };
        send_y2r(0x0001, {hle::y2r::YUV422_8});
        send_y2r(0x0003, {hle::y2r::RGB8});
        send_y2r(0x0005, {0});
        send_y2r(0x0007, {0});
        send_y2r(0x001A, {4});
        send_y2r(0x001C, {2});
        send_y2r(0x0010, {SRC_BUF, 8, 0, 0});
        send_y2r(0x0011, {SRC_BUF, 4, 0, 0});
        send_y2r(0x0012, {SRC_BUF, 4, 0, 0});
        send_y2r(0x0018, {TOP_LCD, 24, 0, 0});
        send_y2r(0x0026, {});
        g_vblank_cb();
        CHECK(g_present_calls[0] == 6);
        g_vblank_cb();
        CHECK(g_present_calls[0] == 6);
    }

    // 7. SetLcdForceBlack(1) presents black once and skips duplicates; SetLcdForceBlack(0) restores LCD!
    CHECK(call_gsp(0x000B, {1}) == kernel::RESULT_OK);
    g_vblank_cb();
    CHECK(g_present_calls[0] == 7);
    g_vblank_cb();
    CHECK(g_present_calls[0] == 7);
    CHECK(call_gsp(0x000B, {0}) == kernel::RESULT_OK);
    g_vblank_cb();
    CHECK(g_present_calls[0] == 8);

    // 8. Real CRO code_generation() increments on place_code (load), remove_code (unload), and reset_for_test.
    cro::reset_for_test();
    static uint32_t test_mod_base = 0;
    static const RecompEntry test_mod_fns[] = {{0x200u, dummy_cro_export_fn}};
    static const RecompModule test_mod = {"gen_test_mod", &test_mod_base, test_mod_fns, 1, 0x200u, 0x300u};
    g_test_cro_mods = &test_mod;
    g_test_cro_mod_count = 1;

    constexpr uint32_t MOD_BUF = 0x08750000u;
    constexpr uint32_t MOD_RUN = 0x08760000u;
    mem::commit(MOD_BUF, mem::PAGE);
    std::memset(mem::ptr(MOD_BUF), 0, mem::PAGE);
    std::memcpy(mem::ptr(MOD_BUF + 0x080), "CRO0", 4);
    mem::write32(MOD_BUF + 0x0B0, 0x200);
    mem::write32(MOD_BUF + 0x0B4, 0x100);
    mem::write32(MOD_BUF + 0x0C0, 0x300);
    std::memcpy(mem::ptr(MOD_BUF + 0x300), "gen_test_mod", 13);
    mem::write32(MOD_BUF + 0x0C8, 0x320);
    mem::write32(MOD_BUF + 0x0CC, 1);
    mem::write32(MOD_BUF + 0x320, 0x200);
    mem::write32(MOD_BUF + 0x324, 0x100);
    mem::write32(MOD_BUF + 0x328, 0);

    const uint64_t gen0 = cro::code_generation();
    uint32_t fixed = 0;
    CHECK(cro::load(MOD_BUF, MOD_RUN, mem::PAGE, 0, 0, 0, 0, true, 0, &fixed) == 0);
    const uint64_t gen1 = cro::code_generation();
    CHECK(gen1 > gen0);
    CHECK(cro::lookup(MOD_RUN + 0x200u) == dummy_cro_export_fn);

    CHECK(cro::unload(MOD_RUN) == 0);
    const uint64_t gen2 = cro::code_generation();
    CHECK(gen2 > gen1);
    CHECK(cro::lookup(MOD_RUN + 0x200u) == nullptr);

    cro::reset_for_test();
    CHECK(cro::code_generation() > gen2);
    g_test_cro_mods = nullptr;
    g_test_cro_mod_count = 0;

    mem::decommit(MOD_BUF, mem::PAGE);
    mem::decommit(FILL_BUF, 0x10000u);
    mem::decommit(SRC_BUF, LCD_ALLOC);
    mem::decommit(TOP_LCD, LCD_ALLOC);
    mem::decommit(SHM_VA, mem::PAGE);
}

int main() {
    mem::init();
    test_log_bounds_and_concurrency();
    test_pool_lifecycle_and_early_shutdown();
    test_y2r_odd_dimensions_and_unlocked_conversion();
    test_pica_and_lighting_guards();
    test_shader_temp_register_homogeneous_default();
    test_gsp_hw_regs_force_black_and_multithread_swaps();
    test_cro_rebase_failure_data_reloc_and_link_unlink();
    test_cro_ie3_manual_link_sequence();
    test_task_cancellation_and_thread_teardown();
    test_y2r_rotation_and_batched_invalidation();
    test_gsp_dirty_tracking_fast_fill_and_unlocked_gx();
    std::printf("test_video_cro: all checks passed\n");
    return 0;
}
