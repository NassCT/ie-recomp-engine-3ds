// Two guest threads that send GPU commands at once, on the real kernel and the real gsp::Gpu: neither may
// keep the CPU while it waits for the other's command, or the game stops for good; and the commands of a queue
// run in the order they were sent, whichever thread runs them.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "frontend/frontend.h"
#include "game_code.h"
#include "hle/cro.h"
#include "hle/fs.h"
#include "hle/service.h"
#include "kernel/kernel.h"
#include "memory.h"
#include "video/gpu/gpu.h"
#include "video/pica.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace hle {
void register_gsp();
}

namespace {
using namespace std::chrono_literals;

constexpr uint32_t SHM_VA = 0x10040000u, STACKS = 0x08000000u;
constexpr uint32_t WORKER = 0x00101000u;
constexpr int WORKERS = 2, ROUNDS = 20, EACH = 3; // commands sent at once

std::map<std::string, std::shared_ptr<hle::Service>> g_services;
kernel::Handle g_session = 0;
std::atomic<int> g_sending{0};   // workers between the start of a command and its end
std::atomic<int> g_commands{0};  // command lists run
std::atomic<int> g_inside{0};    // ... at this moment: never two
std::atomic<int> g_finished{0};  // workers done
uint32_t g_sent[WORKERS], g_ran[WORKERS]; // commands of each queue

// r0: the worker's number, which is its queue's
void guest_worker(Ctx *ctx) {
    const uint32_t queue = ctx->r[0];
    for (int i = 0; i < ROUNDS; i++) {
        uint8_t *q = mem::ptr(SHM_VA + 0x800u + queue * 0x200u);
        for (int n = 0; n < EACH; n++) {
            const uint32_t c[8] = {0x01, queue, g_sent[queue]++, 0, 0, 0, 0, 0}; // "address" and "size": who, which
            std::memcpy(q + 0x20u + ((q[0] + q[1]) % 15) * 0x20u, c, sizeof c);
            q[1] = uint8_t(q[1] + 1);
        }
        g_sending++;
        ctx->r[0] = g_session;
        recomp_svc(ctx, 0x32, WORKER + 4); // SendSyncRequest: TriggerCmdReqQueue
        g_sending--;
    }
    g_finished++;
}

const RecompEntry g_functions[] = {{WORKER, guest_worker}};
} // namespace

namespace game_code {
const RecompEntry *functions() { return g_functions; }
size_t function_count() { return 1; }
} // namespace game_code

namespace cro {
RecompFn lookup(uint32_t) { return nullptr; }
uint64_t code_generation() { return 1; }
} // namespace cro

namespace hle {
void register_service(std::initializer_list<const char *> names, std::shared_ptr<Service> service) {
    for (const char *n : names) g_services[n] = service;
}
std::shared_ptr<Service> find_port(const std::string &name) {
    auto it = g_services.find(name);
    return it == g_services.end() ? nullptr : it->second;
}
std::shared_ptr<Service> get_service(const std::string &name) { return find_port(name); }
void handle_request(std::unique_lock<std::mutex> &lk, Ctx *ctx, Service &s) {
    uint32_t cmd[64] = {};
    Request req{};
    req.cmd = cmd, req.ctx = ctx, req.lock = &lk;
    req.in[0] = 0x000Cu << 16;
    s.handle(req);
}
[[noreturn]] void unimplemented(const Service &s, const Request &req) {
    std::fprintf(stderr, "unexpected IPC %s %#x\n", s.name.c_str(), req.id());
    std::abort();
}
void Request::push_static_buffer(Response &, uint32_t, const void *, uint32_t) {}
uint32_t Request::static_buffer_size(uint32_t) const { return 0; }
void service_ref(state::Io &, std::shared_ptr<Service> &) {}
namespace fs {
void flush_all() {}
} // namespace fs
} // namespace hle

namespace frontend {
void flush_audio() {}
void end_session(const char *) {}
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
// a command list: long enough for the other worker to come to the door
void run_command_list(uint32_t queue, uint32_t number) {
    CHECK(g_inside.fetch_add(1) == 0);
    CHECK(g_ran[queue]++ == number);
    for (int i = 0; i < 20 && g_sending.load() < WORKERS; i++) std::this_thread::sleep_for(1ms);
    std::this_thread::sleep_for(2ms);
    g_commands++;
    g_inside--;
}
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
void take_pass_counts(int *passes, int *flushes) { *passes = *flushes = 0; }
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
void register_queue(hle::Service &gsp, uint32_t *shared) {
    uint32_t cmd[64] = {};
    hle::Request req{};
    req.cmd = cmd;
    req.in[0] = 0x0013u << 16;
    req.in[3] = kernel::add_handle(std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "gsp"));
    gsp.handle(req);
    *shared = cmd[4];
}
} // namespace

int main() {
    mem::init();
    mem::commit(SHM_VA, mem::PAGE);
    mem::commit(STACKS, 4 * mem::PAGE);
    hle::register_gsp();
    auto gsp = hle::get_service("gsp::Gpu");
    {
        std::unique_lock lk(kernel::k().lock);
        uint32_t shared = 0;
        for (int i = 0; i < WORKERS; i++) register_queue(*gsp, &shared);
        auto shm = kernel::get<kernel::SharedMemory>(shared);
        CHECK(shm != nullptr);
        shm->address = SHM_VA, shm->mapped = true;
        g_session = kernel::add_handle(std::make_shared<kernel::Session>(gsp));
        for (uint32_t i = 0; i < WORKERS; i++)
            CHECK(kernel::create_thread(WORKER, i, STACKS + (i + 1) * mem::PAGE, 0x30 + int32_t(i)) != nullptr);
        kernel::make_ready(kernel::k().threads.front().get()); // no thread runs yet: the scheduler starts
    }
    const auto until = std::chrono::steady_clock::now() + 60s; // Windows sleeps in steps of 15 ms
    while (g_finished.load() < WORKERS && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(5ms);
    if (g_finished.load() < WORKERS)
        std::fprintf(stderr, "stopped after %d commands of %d\n", g_commands.load(), WORKERS * ROUNDS * EACH);
    CHECK(g_finished.load() == WORKERS);
    CHECK(g_commands.load() == WORKERS * ROUNDS * EACH);
    std::printf("test_gx_threads: ok\n");
    std::fflush(nullptr);
    std::_Exit(0); // the kernel's threads are still there
}
