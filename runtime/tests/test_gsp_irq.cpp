// Standalone Release-active unit tests for GSP interrupt queue VBlank coalescing,
// reserved completion slots, full-queue eviction, and normal VBlank pacing (1.7.c-33).

#include "frontend/frontend.h"
#include "hle/service.h"
#include "kernel/kernel.h"
#include "memory.h"
#include "video/gpu/gpu.h"
#include "video/pica.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace hle {
void register_gsp();
} // namespace hle

namespace {

constexpr uint8_t IRQ_PSC0 = 0;
constexpr uint8_t IRQ_PSC1 = 1;
constexpr uint8_t IRQ_PDC0 = 2;
constexpr uint8_t IRQ_PDC1 = 3;
constexpr uint8_t IRQ_PPF = 4;
constexpr uint8_t IRQ_P3D = 5;
constexpr uint8_t IRQ_DMA = 6;
constexpr uint8_t IRQ_CAP = 0x34;

std::map<std::string, std::shared_ptr<hle::Service>> g_services;
std::map<kernel::Handle, std::shared_ptr<kernel::Object>> g_handles;
kernel::Handle g_next_handle = 0x100;
std::function<void()> g_vblank_cb;

} // namespace

namespace kernel {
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
void object_ref(state::Io &, std::shared_ptr<Object> &) {}
} // namespace kernel

namespace hle {
void register_service(std::initializer_list<const char *> names, std::shared_ptr<Service> service) {
    for (const char *n : names) g_services[n] = service;
}
std::shared_ptr<Service> get_service(const std::string &name) {
    auto it = g_services.find(name);
    return it == g_services.end() ? nullptr : it->second;
}
void Request::push_static_buffer(Response &r, uint32_t id, const void *, uint32_t size) {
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
void game_frame() {}
void present(int, const uint8_t *, int, int) {}
void present_gpu(int, SDL_GPUTexture *, int, int, bool) {}
bool rewind_held() { return false; }
} // namespace frontend

namespace savestate {
bool rewind_frame(bool) { return true; }
} // namespace savestate

namespace pica {
namespace gx_capture {
std::mutex gx_lock;
void before(const uint32_t *) {}
void after(const uint32_t *) {}
} // namespace gx_capture
std::atomic<int64_t> time_commands{0}, time_raster{0}, time_transfer{0}, time_setup{0}, time_vertices{0},
    vertex_count{0};
int resolution_scale() { return 1; }
SceneInfo scene_info() { return {}; }
void register_lcd_buffers(uint32_t, uint32_t, uint32_t) {}
bool is_right_eye_lcd(uint32_t) { return false; }
void run_command_list(uint32_t, uint32_t) {}
void display_transfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
void texture_copy(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
void invalidate_texture_cache(uint32_t, uint32_t) {}
void wide_memory_filled(uint32_t, uint32_t) {}
const uint8_t *wide_lcd(uint32_t, uint32_t *, uint32_t *, uint32_t *, uint32_t *) { return nullptr; }
void read_lcd(uint32_t, uint32_t, uint32_t, int, uint8_t *) {}
void read_lcd_host(const uint8_t *, uint32_t, uint32_t, int, int, uint8_t *) {}

namespace gpu {
bool active() { return false; }
int take_readback_count(int64_t *) { return 0; }
void take_pass_counts(int *passes, int *flushes) {
    *passes = 0;
    *flushes = 0;
}
bool memory_fill(uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void before_cpu_read(uint32_t, uint32_t) {}
void invalidate(uint32_t, uint32_t) {}
void vblank(uint64_t) {}
void drop_waiting_pictures(int) {}
SDL_GPUTexture *screen_frame(int, int *, int *, bool *) { return nullptr; }
SDL_GPUTexture *lcd_frame(uint32_t, int *, int *, bool *) { return nullptr; }
} // namespace gpu
} // namespace pica

namespace {

struct Harness {
    static constexpr uint32_t SHM_VA = 0x10040000u;
    static constexpr uint32_t BUF_VA = 0x14400000u;

    std::shared_ptr<hle::Service> gsp;
    std::shared_ptr<kernel::Event> ev[2];
    std::mutex fake_klock;

    void init(int num_threads = 1) {
        g_services.clear();
        g_handles.clear();
        g_vblank_cb = nullptr;

        mem::commit(SHM_VA, mem::PAGE);
        mem::commit(BUF_VA, 0x4000u);
        std::memset(mem::ptr(SHM_VA), 0, mem::PAGE);
        std::memset(mem::ptr(BUF_VA), 0, 0x4000u);

        hle::register_gsp();
        gsp = hle::get_service("gsp::Gpu");
        CHECK(gsp != nullptr);

        for (int t = 0; t < num_threads; t++) {
            ev[t] = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "gsp_irq");
            uint32_t reply[64] = {};
            call(0x0013, {0, 0, kernel::add_handle(ev[t])}, reply);
            CHECK(reply[2] == uint32_t(t));
            if (t == 0) {
                auto shm_obj = kernel::get<kernel::SharedMemory>(reply[4]);
                CHECK(shm_obj != nullptr);
                shm_obj->address = SHM_VA;
                shm_obj->mapped = true;
            }
        }
        CHECK(g_vblank_cb != nullptr);
    }

    ~Harness() {
        mem::decommit(BUF_VA, 0x4000u);
        mem::decommit(SHM_VA, mem::PAGE);
    }

    uint32_t call(uint16_t id, std::initializer_list<uint32_t> args, uint32_t *out_cmd = nullptr) {
        std::unique_lock<std::mutex> lk(fake_klock);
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
    }

    void push_gx(const uint32_t c[8]) {
        uint8_t *q = mem::ptr(SHM_VA + 0x800u);
        uint8_t idx = uint8_t((q[0] + q[1]) % 15);
        std::memcpy(q + 0x20u + idx * 0x20u, c, 32);
        q[1] = uint8_t(q[1] + 1);
        CHECK(call(0x000C, {}) == kernel::RESULT_OK);
    }

    void trigger_p3d() {
        uint32_t c[8] = {0x01, BUF_VA, 0x100u, 0, 0, 0, 0, 0};
        push_gx(c);
    }

    void trigger_ppf() {
        uint32_t c[8] = {0x03, BUF_VA, BUF_VA + 0x1000u, (8u << 16) | 8u, (8u << 16) | 8u, 0, 0, 0};
        push_gx(c);
    }

    void trigger_dma() {
        uint32_t c[8] = {0x00, BUF_VA, BUF_VA + 0x1000u, 0x100u, 0, 0, 0, 0};
        push_gx(c);
    }

    void trigger_psc01() {
        uint32_t c[8] = {0x02, BUF_VA, 0, BUF_VA + 0x100u, BUF_VA + 0x1000u, 0, BUF_VA + 0x1100u, (2u << 8) | (2u << 24)};
        push_gx(c);
    }

    uint8_t *irq_q(int thread = 0) { return mem::ptr(SHM_VA + uint32_t(thread) * 0x40u); }

    std::vector<uint8_t> drain(int thread = 0) {
        uint8_t *q = irq_q(thread);
        std::vector<uint8_t> out;
        while (q[1] > 0) {
            uint8_t idx = uint8_t(q[0] % IRQ_CAP);
            out.push_back(q[0xC + idx]);
            q[0] = uint8_t((idx + 1) % IRQ_CAP);
            q[1] = uint8_t(q[1] - 1);
        }
        ev[thread]->signaled = false;
        return out;
    }
};

void test_vblank_flood_coalesces_and_delivers_completions() {
    Harness h;
    h.init(1);

    // Fire 200 VBlanks (200 PDC0 + 200 PDC1 = 400 IRQs) without guest consumption,
    // mimicking a long GX command during 4x fast-forward.
    for (int i = 0; i < 200; i++) g_vblank_cb();

    uint8_t *q = h.irq_q(0);
    CHECK(q[1] == 2); // Coalesced to one PDC0 and one PDC1
    CHECK(q[2] == 0); // No overflow flag set
    CHECK(h.ev[0]->signaled);

    // Now finish P3D, PPF, DMA, PSC0/PSC1 completions: every single one must be delivered!
    h.trigger_p3d();
    h.trigger_ppf();
    h.trigger_dma();
    h.trigger_psc01();
    CHECK(q[2] == 0);

    std::vector<uint8_t> got = h.drain(0);
    std::vector<uint8_t> expected = {IRQ_PDC0, IRQ_PDC1, IRQ_P3D, IRQ_PPF, IRQ_DMA, IRQ_PSC0, IRQ_PSC1};
    CHECK(got == expected);
}

void test_wraparound_flood_and_normal_single_vblank_pacing() {
    Harness h;
    h.init(1);

    // Advance head near the end of the 52-entry ring buffer to exercise wrap-around.
    uint8_t *q = h.irq_q(0);
    q[0] = 0x30;
    q[1] = 0;
    q[2] = 0;

    for (int i = 0; i < 200; i++) g_vblank_cb();
    h.trigger_p3d();
    h.trigger_ppf();
    h.trigger_dma();
    CHECK(q[2] == 0);
    CHECK(h.drain(0) == (std::vector<uint8_t>{IRQ_PDC0, IRQ_PDC1, IRQ_P3D, IRQ_PPF, IRQ_DMA}));

    // Normal single-VBlank pacing: each consumed VBlank lets the next PDC0+PDC1 arrive cleanly.
    for (int frame = 0; frame < 100; frame++) {
        CHECK(!h.ev[0]->signaled);
        g_vblank_cb();
        CHECK(h.ev[0]->signaled);
        CHECK(q[1] == 2);
        CHECK(q[2] == 0);
        std::vector<uint8_t> got = h.drain(0);
        CHECK(got == (std::vector<uint8_t>{IRQ_PDC0, IRQ_PDC1}));
    }
}

void test_reserved_slots_and_full_queue_vblank_eviction() {
    Harness h;
    h.init(1);
    uint8_t *q = h.irq_q(0);

    // 1. Pre-fill 48 (0x30) completion IRQs: VBlanks must NOT consume the 4 reserved slots.
    q[0] = 5;
    q[1] = 0x30;
    q[2] = 0;
    for (uint8_t i = 0; i < 0x30; i++) q[0xC + (5 + i) % IRQ_CAP] = IRQ_PSC0;

    g_vblank_cb();
    CHECK(q[1] == 0x30);
    CHECK(q[2] == 0);

    // All 4 reserved slots are still free for P3D, PPF, DMA, PSC0!
    h.trigger_p3d();
    h.trigger_ppf();
    h.trigger_dma();
    CHECK(q[1] == 0x33);
    CHECK(q[2] == 0);
    auto drained = h.drain(0);
    CHECK(drained.size() == 0x33);
    CHECK(drained[0x30] == IRQ_P3D && drained[0x31] == IRQ_PPF && drained[0x32] == IRQ_DMA);

    // 2. Artificially full queue (52 entries) containing 2 VBlanks + 50 completions:
    //    P3D and PPF must evict the VBlanks while preserving exact FIFO order of all completions.
    q[0] = 40; // wrap-around head
    q[1] = IRQ_CAP;
    q[2] = 0;
    for (uint8_t i = 0; i < IRQ_CAP; i++) q[0xC + (40 + i) % IRQ_CAP] = IRQ_PSC0;
    q[0xC + (40 + 2) % IRQ_CAP] = IRQ_PDC0;
    q[0xC + (40 + 10) % IRQ_CAP] = IRQ_PSC1;
    q[0xC + (40 + 20) % IRQ_CAP] = IRQ_PDC1;
    q[0xC + (40 + 51) % IRQ_CAP] = IRQ_DMA;

    h.trigger_p3d();
    h.trigger_ppf();
    CHECK(q[1] == IRQ_CAP);
    CHECK(q[2] == 0);

    drained = h.drain(0);
    CHECK(drained.size() == IRQ_CAP);
    for (uint8_t id : drained) CHECK(id != IRQ_PDC0 && id != IRQ_PDC1);
    CHECK(drained[9] == IRQ_PSC1);  // shifted down by 1 after PDC0 at pos 2 was evicted
    CHECK(drained[49] == IRQ_DMA);  // shifted down by 2 after both VBlanks were evicted
    CHECK(drained[50] == IRQ_P3D);  // appended in order
    CHECK(drained[51] == IRQ_PPF);  // appended in order

    // 3. Queue completely full of 52 non-VBlank completion IRQs: overflow sets q[2] = 1.
    q[0] = 0;
    q[1] = IRQ_CAP;
    q[2] = 0;
    for (uint8_t i = 0; i < IRQ_CAP; i++) q[0xC + i] = IRQ_PSC0;
    h.trigger_p3d();
    CHECK(q[2] == 1);
}

void test_multithread_isolation() {
    Harness h;
    h.init(2);

    // Thread 0 keeps draining while Thread 1 stalls through 50 VBlanks; then GX P3D finishes.
    for (int i = 0; i < 50; i++) {
        g_vblank_cb();
        CHECK(h.drain(0) == (std::vector<uint8_t>{IRQ_PDC0, IRQ_PDC1}));
    }
    h.trigger_p3d();

    CHECK(h.irq_q(0)[2] == 0 && h.irq_q(1)[2] == 0);
    CHECK(h.drain(0) == (std::vector<uint8_t>{IRQ_P3D}));
    CHECK(h.drain(1) == (std::vector<uint8_t>{IRQ_PDC0, IRQ_PDC1, IRQ_P3D}));
}

} // namespace

int main() {
    mem::init();
    test_vblank_flood_coalesces_and_delivers_completions();
    test_wraparound_flood_and_normal_single_vblank_pacing();
    test_reserved_slots_and_full_queue_vblank_eviction();
    test_multithread_isolation();
    std::printf("test_gsp_irq: all checks passed\n");
    return 0;
}
