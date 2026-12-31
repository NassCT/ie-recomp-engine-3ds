// Standalone Release-active unit tests for Wave 4 3DS engine fixes:
// - 3DS-19: APT GetSharedFont region registration and fallback on corrupt disk font
// - 3DS-20: HID TouchLatch bypassed in interactive mode, enforced in headless/scripted mode
// - 3DS-21 / 3DS-23 / AUD-3DS-6/7/11: DSP lock decoupling, persistent buffers, 16-bit modular
//   wraparound, UnloadComponent, and GetPipeReadableSize (0x000F)
// - 3DS-42 / 3DS-46: Dump IVFC shift/bounds validation, file size checks, and Level-5 ARC0 guards

#include "audio/dsp_hle.h"
#include "dump.h"
#include "frontend/frontend.h"
#include "frontend/settings.h"
#include "hle/service.h"
#include "hle/shared_font.h"
#include "kernel/kernel.h"
#include "level5.h"
#include "log.h"
#include "memory.h"
#include "platform.h"
#include "video/pica.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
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
void register_apt();
void register_cfg();
void register_frd();
void register_hid();
void register_dsp();
} // namespace hle

// ---- minimal runtime stubs for standalone CLOCKWORK_TESTS_ONLY linking ----

namespace {
std::map<std::string, std::shared_ptr<hle::Service>> g_services;
std::map<kernel::Handle, std::shared_ptr<kernel::Object>> g_handles;
kernel::Handle g_next_handle = 0x200;
uint64_t g_test_ticks = 0;
std::vector<std::pair<uint64_t, std::function<void()>>> g_periodic;

std::filesystem::path g_test_data_dir;

frontend::Input g_input{};
int g_game_frame = 0;
bool g_headless = false;
bool g_scripted = false;

std::vector<uint8_t> g_last_static_buf;
int g_play_audio_calls = 0;
bool g_play_audio_saw_unlocked_kernel = false;
int16_t g_last_audio_samples[audio::SAMPLES_PER_FRAME * 2] = {};
int g_audio_restart_calls = 0;
bool g_audio_restart_saw_unlocked_kernel = false;
int g_audio_fade_out_calls = 0;
bool g_audio_fade_out_saw_unlocked_kernel = false;
} // namespace

namespace hle::fs {
bool in_data_folder(const std::filesystem::path &) { return false; }
} // namespace hle::fs

namespace platform {
std::filesystem::path data_dir() { return g_test_data_dir; }
std::filesystem::path state_dir() { return g_test_data_dir; }
uint64_t console_id() { return 0x1122334455667788ull; }
} // namespace platform

namespace pica {
uint8_t *phys(uint32_t paddr, uint32_t size) {
    uint32_t v = 0;
    if (paddr >= 0x20000000u && paddr < 0x28000000u) v = mem::LINEAR_BASE + (paddr - 0x20000000u);
    else if (paddr >= 0x18000000u && paddr < 0x18600000u) v = mem::VRAM_BASE + (paddr - 0x18000000u);
    else return nullptr;
    if (!size) return mem::ptr(v);
    uint64_t end = uint64_t(v) + uint64_t(size);
    if (end > (uint64_t(1) << 32)) return nullptr;
    for (uint64_t p = mem::page_down(v); p < end; p += mem::PAGE)
        if (!mem::is_committed(uint32_t(p))) return nullptr;
    return mem::ptr(v);
}
} // namespace pica

namespace frontend {
Input input() { return g_input; }
int game_frame_count() { return g_game_frame; }
bool is_headless() { return g_headless; }
void set_headless(bool on) { g_headless = on; }
bool is_scripted_input() { return g_scripted; }

void play_audio(const int16_t *samples, int frames) {
    g_play_audio_calls++;
    std::unique_lock lk(kernel::k().lock, std::try_to_lock);
    g_play_audio_saw_unlocked_kernel = lk.owns_lock();
    if (samples && frames == audio::SAMPLES_PER_FRAME) {
        std::memcpy(g_last_audio_samples, samples, sizeof g_last_audio_samples);
    }
}

void audio_restart() {
    g_audio_restart_calls++;
    std::unique_lock lk(kernel::k().lock, std::try_to_lock);
    g_audio_restart_saw_unlocked_kernel = lk.owns_lock();
}

void Settings::reset_controls() {}
Settings &settings() {
    static Settings s;
    return s;
}

void audio_fade_out() {
    g_audio_fade_out_calls++;
    std::unique_lock lk(kernel::k().lock, std::try_to_lock);
    g_audio_fade_out_saw_unlocked_kernel = lk.owns_lock();
}
} // namespace frontend

namespace kernel {
Kernel &k() {
    static Kernel inst;
    return inst;
}
uint64_t ticks() { return g_test_ticks; }
void Event::signal() { signaled = true; }
void Mutex::acquire(Thread *t) {
    owner = t;
    lock_count++;
}
Handle add_handle(std::shared_ptr<Object> obj) {
    Handle h = g_next_handle++;
    g_handles[h] = std::move(obj);
    return h;
}
std::shared_ptr<Object> get_handle(Handle h) {
    auto it = g_handles.find(h);
    return it == g_handles.end() ? nullptr : it->second;
}
void schedule_periodic(const char *, uint64_t ns, std::function<void()> fn) { g_periodic.emplace_back(ns, std::move(fn)); }
std::atomic<bool> restart_on_exit{false};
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
void Request::push_static_buffer(Response &r, uint32_t id, const void *data, uint32_t size) {
    if (data && size)
        g_last_static_buf.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + size);
    else
        g_last_static_buf.clear();
    r.push((size << 14) | ((id & 0xF) << 10) | 2u);
    r.push(0);
}
uint32_t Request::static_buffer_size(uint32_t) const { return 0x100; }
[[noreturn]] void unimplemented(const Service &s, const Request &req) {
    std::fprintf(stderr, "unexpected unimplemented IPC %s %#x\n", s.name.c_str(), req.id());
    std::abort();
}
} // namespace hle

// Compile offline, stubs, ptm, and cecd directly into this test binary (without modifying CMakeLists.txt).
#include "hle/offline.cpp"
#include "hle/stubs.cpp"
#include "hle/ptm.cpp"
#include "hle/cecd.cpp"

namespace {

uint32_t run_ipc(hle::Service &svc, const std::vector<uint32_t> &words, uint32_t *out_words = nullptr,
                 std::unique_lock<std::mutex> *lk = nullptr) {
    uint32_t cmd_buf[64]{};
    for (size_t i = 0; i < words.size() && i < 64; i++) cmd_buf[i] = words[i];
    hle::Request req{};
    req.cmd = cmd_buf;
    req.lock = lk;
    std::memcpy(req.in, cmd_buf, sizeof cmd_buf);
    svc.handle(req);
    if (out_words) std::memcpy(out_words, cmd_buf, sizeof cmd_buf);
    return cmd_buf[1];
}

void put16_mem(uint32_t addr, uint16_t v) { std::memcpy(mem::ptr(addr), &v, 2); }
void put32_mem(uint32_t addr, uint32_t v) { std::memcpy(mem::ptr(addr), &v, 4); }
void put32dsp_mem(uint32_t addr, uint32_t v) {
    put16_mem(addr, uint16_t(v >> 16));
    put16_mem(addr + 2, uint16_t(v & 0xFFFFu));
}
void putf32_mem(uint32_t addr, float v) { std::memcpy(mem::ptr(addr), &v, 4); }
uint16_t get16_mem(uint32_t addr) {
    uint16_t v = 0;
    std::memcpy(&v, mem::ptr(addr), 2);
    return v;
}

// ---- 3DS-19: APT shared font region registration & corrupt-file fallback ----

void test_apt_shared_font_region() {
    namespace stdfs = std::filesystem;
    g_test_data_dir = stdfs::temp_directory_path() / "ie3_test_wave4_apt";
    std::error_code ec;
    stdfs::remove_all(g_test_data_dir, ec);
    stdfs::create_directories(g_test_data_dir / "sysdata", ec);
    CHECK(!ec);

    // Put a corrupted shared_font.bin (valid CFNU magic but truncated) to verify clean fallback.
    {
        std::ofstream bad(g_test_data_dir / "sysdata" / "shared_font.bin", std::ios::binary);
        std::vector<uint8_t> junk(0x90, 0);
        std::memcpy(&junk[0x80], "CFNU", 4);
        bad.write(reinterpret_cast<const char *>(junk.data()), std::streamsize(junk.size()));
    }

    hle::register_apt();
    auto apt = hle::get_service("APT:U");
    CHECK(apt != nullptr);

    uint32_t out[64]{};
    uint32_t res = run_ipc(*apt, {(0x0044u << 16)}, out); // GetSharedFont
    CHECK(res == kernel::RESULT_OK);
    CHECK(out[2] == hle::SHARED_FONT_ADDRESS);
    auto shm = kernel::get<kernel::SharedMemory>(out[4]);
    CHECK(shm != nullptr);
    CHECK(shm->mapped && shm->address == hle::SHARED_FONT_ADDRESS && shm->size >= 0x20000u);

    // Verify k().regions has the shared font region registered (R, Shared)
    auto it = kernel::k().regions.find(hle::SHARED_FONT_ADDRESS);
    CHECK(it != kernel::k().regions.end());
    CHECK(it->second.size == shm->size);
    CHECK(it->second.perm == 1u);
    CHECK(it->second.state == 6u);

    // Verify committed guest memory contains status=2 and CFNU header
    CHECK(mem::is_committed(hle::SHARED_FONT_ADDRESS));
    CHECK(mem::read32(hle::SHARED_FONT_ADDRESS) == 2u);
    CHECK(std::memcmp(mem::ptr(hle::SHARED_FONT_ADDRESS + 0x80u), "CFNU", 4) == 0);

    stdfs::remove_all(g_test_data_dir, ec);
}

// ---- 3DS-20: HID TouchLatch interactive vs headless/scripted ----

void test_hid_interactive_vs_headless() {
    g_periodic.clear();
    hle::register_hid();
    auto hid = hle::get_service("hid:USER");
    CHECK(hid != nullptr);

    uint32_t out[64]{};
    CHECK(run_ipc(*hid, {(0x000Au << 16)}, out) == kernel::RESULT_OK); // GetIPCHandles
    // out[2] = handle descriptor, out[3] = shared memory handle
    auto shm = kernel::get<kernel::SharedMemory>(out[3]);
    CHECK(shm != nullptr);
    constexpr uint32_t HID_ADDR = 0x10020000u;
    mem::commit(HID_ADDR, mem::PAGE);
    shm->address = HID_ADDR;
    shm->mapped = true;

    CHECK(g_periodic.size() == 1);
    auto hid_tick = g_periodic[0].second;

    auto latest_touch = [&](uint16_t &x, uint16_t &y) -> bool {
        constexpr uint32_t TOUCH = 0x0A8u;
        uint32_t idx = mem::read32(HID_ADDR + TOUCH + 0x10u);
        uint32_t entry = HID_ADDR + TOUCH + 0x20u + idx * 8u;
        uint32_t xy = mem::read32(entry);
        x = uint16_t(xy & 0xFFFFu);
        y = uint16_t(xy >> 16);
        return mem::read32(entry + 4u) != 0;
    };

    // 1. Interactive mode (neither headless nor scripted): zero artificial latch latency!
    g_headless = false;
    g_scripted = false;
    g_game_frame = 10;
    g_test_ticks = kernel::ns_to_ticks(1'000'000'000ull);
    g_input = {};
    g_input.touching = true;
    g_input.touch_x = 123;
    g_input.touch_y = 77;
    hid_tick();
    uint16_t tx = 0, ty = 0;
    CHECK(latest_touch(tx, ty) && tx == 123 && ty == 77);

    // Immediate lift on the VERY SAME game frame must pass through with 0-frame delay!
    g_input.touching = false;
    hid_tick();
    CHECK(!latest_touch(tx, ty));

    // Immediate tap on next update also passes through immediately!
    g_input.touching = true;
    g_input.touch_x = 200;
    g_input.touch_y = 150;
    hid_tick();
    CHECK(latest_touch(tx, ty) && tx == 200 && ty == 150);
    g_input.touching = false;
    hid_tick();
    CHECK(!latest_touch(tx, ty));

    // 2. Headless mode: TouchLatch MUST hold press for 3 game frames and release for 2 game frames!
    g_headless = true;
    g_scripted = false;
    g_game_frame = 20;
    g_test_ticks = kernel::ns_to_ticks(2'000'000'000ull);
    g_input.touching = true;
    g_input.touch_x = 100;
    g_input.touch_y = 180;
    hid_tick();
    CHECK(latest_touch(tx, ty) && tx == 100 && ty == 180);

    // Drop touch 1 frame later -> still latched as touching!
    g_input.touching = false;
    g_game_frame = 21;
    g_test_ticks += kernel::ns_to_ticks(16'666'667ull);
    hid_tick();
    CHECK(latest_touch(tx, ty) && tx == 100 && ty == 180);

    // 2 frames later -> still latched (< PRESS_FRAMES=3)
    g_game_frame = 22;
    g_test_ticks += kernel::ns_to_ticks(16'666'667ull);
    hid_tick();
    CHECK(latest_touch(tx, ty) && tx == 100 && ty == 180);

    // 3 frames later -> released!
    g_game_frame = 23;
    g_test_ticks += kernel::ns_to_ticks(16'666'667ull);
    hid_tick();
    CHECK(!latest_touch(tx, ty));

    // Re-press 1 frame later (< RELEASE_FRAMES=2) -> stays released!
    g_input.touching = true;
    g_input.touch_x = 55;
    g_input.touch_y = 66;
    g_game_frame = 24;
    g_test_ticks += kernel::ns_to_ticks(16'666'667ull);
    hid_tick();
    CHECK(!latest_touch(tx, ty));

    // 2 frames after release -> press takes effect!
    g_game_frame = 25;
    g_test_ticks += kernel::ns_to_ticks(16'666'667ull);
    hid_tick();
    CHECK(latest_touch(tx, ty) && tx == 55 && ty == 66);

    // 3. Scripted input (non-headless): TouchLatch MUST also stay active!
    g_headless = false;
    g_scripted = true;
    g_input.touching = false;
    g_game_frame = 26;
    g_test_ticks += kernel::ns_to_ticks(16'666'667ull);
    hid_tick();
    CHECK(latest_touch(tx, ty)); // still latched (< 3 frames since press at frame 25)

    g_headless = false;
    g_scripted = false;
}

// ---- 3DS-21 / 3DS-23 / AUD-3DS-6/7/11: DSP IPC, wraparound, and lock decoupling ----

void test_dsp_ipc_wraparound_and_lock_decoupling() {
    // 1. Modular 16-bit wraparound helpers
    CHECK(audio::seq16_less(0xFFFEu, 0xFFFFu));
    CHECK(audio::seq16_less(0xFFFFu, 0x0000u));
    CHECK(audio::seq16_less(0xFFFFu, 0x0001u));
    CHECK(!audio::seq16_less(0x0000u, 0xFFFFu));
    CHECK(audio::seq16_ge(0x0000u, 0xFFFFu));
    CHECK(!audio::seq16_ge(0xFFFFu, 0x0000u));
    CHECK(audio::seq16_ge(0x1234u, 0x1234u));

    g_periodic.clear();
    g_play_audio_calls = 0;
    g_play_audio_saw_unlocked_kernel = false;
    g_audio_restart_calls = 0;
    g_audio_restart_saw_unlocked_kernel = false;
    g_audio_fade_out_calls = 0;
    g_audio_fade_out_saw_unlocked_kernel = false;

    hle::register_dsp();
    auto dsp = hle::get_service("dsp::DSP");
    CHECK(dsp != nullptr);

    // Register interrupt event (0x0015) so start_clock() registers the periodic pump callback.
    auto irq_ev = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "DSP pipe");
    kernel::Handle irq_h = kernel::add_handle(irq_ev);
    g_test_ticks = kernel::ns_to_ticks(1'000'000'000ull);
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x0015u << 16) | (2u << 6) | 2u, 2u, 2u, 0u, irq_h}, nullptr, &lk) == kernel::RESULT_OK);
    }
    CHECK(g_periodic.size() == 1);
    auto dsp_pump = g_periodic[0].second;

    // Empty pipe readable size -> 0
    uint32_t out[64]{};
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x000Fu << 16) | (2u << 6), 2u, 0u}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
    }

    // WriteProcessPipe(channel=2, state=0 init) -> populates 32 bytes & calls audio_restart() unlocked
    constexpr uint32_t SCRATCH = 0x10030000u;
    mem::commit(SCRATCH, mem::PAGE);
    mem::ptr(SCRATCH)[0] = 0; // state = initialize
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x000Du << 16) | (2u << 6) | 2u, 2u, 1u, 0u, SCRATCH}, out, &lk) == kernel::RESULT_OK);
    }
    CHECK(g_audio_restart_calls == 1);
    CHECK(g_audio_restart_saw_unlocked_kernel);

    // GetPipeReadableSize (0x000F) -> 32 bytes on PIPE_AUDIO (2), 0 on unknown channel (9)
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x000Fu << 16) | (2u << 6), 2u, 0u}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 32u);
        CHECK(run_ipc(*dsp, {(0x000Fu << 16) | (2u << 6), 9u, 0u}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);

        // ReadPipeIfPossible (0x0010) reads 12 bytes -> 20 bytes remain
        CHECK(run_ipc(*dsp, {(0x0010u << 16) | (3u << 6), 2u, 0u, 12u}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 12u);
        CHECK(g_last_static_buf.size() == 12u);
        CHECK(run_ipc(*dsp, {(0x000Fu << 16) | (2u << 6), 2u, 0u}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 20u);
    }

    // Prepare a real stereo PCM16 sample buffer in guest linear memory (paddr 0x20000000 -> LINEAR_BASE)
    mem::commit(mem::LINEAR_BASE, 4 * mem::PAGE);
    int16_t *pcm_buf = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE));
    for (int i = 0; i < 640; i++) {
        pcm_buf[i * 2] = 1000;
        pcm_buf[i * 2 + 1] = -1000;
    }

    constexpr uint32_t REGION0 = 0x1FF50000u, REGION1 = 0x1FF70000u;
    constexpr uint32_t FRAME_COUNTER = 0x7FFEu;
    constexpr uint32_t SOURCE_CONFIG = 0x3D24u;
    constexpr uint32_t SOURCE_STATUS = 0x0D00u;
    constexpr uint32_t DSP_CONFIG = 0x2860u;

    // Test 16-bit wraparound: start at REGION0=0xFFFF (consumed), REGION1=0xFFFE, then advance REGION1 to 0x0000
    put16_mem(REGION0 + FRAME_COUNTER, 0xFFFFu);
    put16_mem(REGION1 + FRAME_COUNTER, 0xFFFEu);
    audio::reset();
    CHECK(!audio::game_answered());
    put16_mem(REGION1 + FRAME_COUNTER, 0x0000u);
    CHECK(audio::game_answered());

    // Configure voice 0 on REGION1: enabled, rate=1.0, gain0=(1,1,0,0), PCM16 stereo looping embedded buffer
    uint32_t c0 = REGION1 + SOURCE_CONFIG;
    put32_mem(c0 + 0, (1u << 29) | (1u << 16) | (1u << 18) | (1u << 25) | (1u << 30)); // RESET|ENABLE|RATE|GAIN0|EMBEDDED
    putf32_mem(c0 + 4, 1.0f);
    putf32_mem(c0 + 8, 1.0f);
    putf32_mem(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1; // enable
    put32dsp_mem(c0 + 172, 0x20000000u); // addr
    put32dsp_mem(c0 + 176, 640u);        // length
    put16_mem(c0 + 180, (1u << 2) | 2u); // PCM16 (1<<2) | stereo (2)
    put16_mem(c0 + 188, 2u);             // flags2: looping
    put16_mem(c0 + 190, 0xFFFEu);        // buffer_id = 0xFFFE

    // Mixer master volume = 1.0, stereo output
    put32_mem(REGION1 + DSP_CONFIG, (1u << 16) | (1u << 26));
    putf32_mem(REGION1 + DSP_CONFIG + 4, 1.0f);
    put16_mem(REGION1 + DSP_CONFIG + 22, 1u);

    // Advance kernel clock by 1 audio frame (~5 ms) and pump under k().lock:
    // Buffer dequeues and plays immediately with no silent dead frame.
    constexpr uint64_t ONE_FRAME_NS = 5'000'000ull;
    for (int f = 0; f < 3; f++) {
        if (f == 1) put16_mem(REGION0 + FRAME_COUNTER, 0x0001u); // wraps cleanly to REGION0 (1 > 0)
        if (f == 2) put16_mem(REGION1 + FRAME_COUNTER, 0x0002u); // back to REGION1 (2 > 1)
        g_test_ticks += kernel::ns_to_ticks(ONE_FRAME_NS);
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
        CHECK(lk.owns_lock());
    }
    CHECK(g_play_audio_calls == 3);
    CHECK(g_play_audio_saw_unlocked_kernel); // k().lock MUST be released during play_audio!
    // Verify mixed stereo PCM output reached frontend
    CHECK(g_last_audio_samples[0] == 1000 && g_last_audio_samples[1] == -1000);

    // Prepare two distinct 320-sample (2-frame) mono PCM16 buffers for seamless boundary testing
    int16_t *pcm_b1 = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0x1000u));
    int16_t *pcm_b0 = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0x2000u));
    for (int i = 0; i < 320; i++) {
        pcm_b1[i] = 2000;
        pcm_b0[i] = 4000;
    }

    // Test queued buffer ID 16-bit wraparound AND seamless exact-160-sample boundary transition:
    // enqueue 0x0000 and 0xFFFF in one frame -> 0xFFFF dequeues first, plays 320 samples over 2
    // frames, and transitions to 0x0000 on frame 3 with zero silent dropout samples!
    uint32_t c1 = REGION0 + SOURCE_CONFIG + 192u; // voice 1
    put16_mem(REGION0 + FRAME_COUNTER, 0x0003u);
    put32_mem(c1 + 0, (1u << 29) | (1u << 16) | (1u << 18) | (1u << 19) | (1u << 25) | (1u << 0) | (1u << 1));
    putf32_mem(c1 + 4, 1.0f);
    putf32_mem(c1 + 8, 1.0f);
    putf32_mem(c1 + 52, 1.0f);
    mem::ptr(c1 + 160)[0] = 1;
    put16_mem(c1 + 180, (1u << 2) | 1u); // PCM16 mono
    put16_mem(c1 + 74, 0x3u);            // 2 queued buffers dirty
    // Slot 0: id = 0x0000 (comes AFTER 0xFFFF!)
    uint32_t b0 = c1 + 76u;
    put32dsp_mem(b0 + 0, 0x20002000u);
    put32dsp_mem(b0 + 4, 320u);
    put16_mem(b0 + 16, 0x0000u);
    // Slot 1: id = 0xFFFF (must dequeue FIRST despite numerically > 0x0000!)
    uint32_t b1 = c1 + 76u + 20u;
    put32dsp_mem(b1 + 0, 0x20001000u);
    put32dsp_mem(b1 + 4, 320u);
    put16_mem(b1 + 16, 0xFFFFu);

    g_test_ticks += kernel::ns_to_ticks(ONE_FRAME_NS);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    // REGION1 received voice 1 status (cur_id at offset +8): 0xFFFF dequeued first and played immediately
    CHECK(get16_mem(REGION1 + SOURCE_STATUS + 12u + 8u) == 0xFFFFu);
    // Voice 1 ramps from 0 -> +2000 over frame 1, reaching Voice 0 (+1000 L) + Voice 1 (+2000 L) = +3000
    // immediately on frame 1 (no 160-sample silent lead-in)
    CHECK(g_last_audio_samples[318] == 3000);

    // Frame 2 finishes the remaining 160 samples of 0xFFFF (exact 320-sample boundary)
    put16_mem(REGION1 + FRAME_COUNTER, 0x0004u);
    g_test_ticks += kernel::ns_to_ticks(ONE_FRAME_NS);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(g_last_audio_samples[0] == 3000 && g_last_audio_samples[318] == 3000);

    // Frame 3 MUST dequeue 0x0000 and immediately output +4000 (+1000 from voice 0 = +5000) with ZERO gap!
    // (Samples 0..1 carry the 2-sample resampler history xn2/xn1 from end of 0xFFFF; samples 2..159 are +5000.)
    put16_mem(REGION0 + FRAME_COUNTER, 0x0005u);
    g_test_ticks += kernel::ns_to_ticks(ONE_FRAME_NS);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(get16_mem(REGION1 + SOURCE_STATUS + 12u + 8u) == 0x0000u);
    CHECK(g_last_audio_samples[0] == 3000 && g_last_audio_samples[4] == 5000 && g_last_audio_samples[318] == 5000);

    // UnloadComponent (0x0012): sets running = false, clears pipes, calls audio_fade_out() unlocked!
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x0012u << 16)}, out, &lk) == kernel::RESULT_OK);
    }
    CHECK(g_audio_fade_out_calls == 1);
    CHECK(g_audio_fade_out_saw_unlocked_kernel);

    // Pipes cleared and further pump() ticks must NOT invoke play_audio!
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x000Fu << 16) | (2u << 6), 2u, 0u}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
        int before = g_play_audio_calls;
        g_test_ticks += kernel::ns_to_ticks(ONE_FRAME_NS * 4);
        dsp_pump();
        CHECK(g_play_audio_calls == before);
    }
}

// ---- 3DS-42 / 3DS-46: Dump IVFC bounds, synthetic Dump reads, and Level-5 ARC0 guards ----

void test_dump_and_level5_hardening() {
    // 1. parse_ivfc_level3 edge cases
    uint8_t ivfc[0x60]{};
    uint64_t off = 0, sz = 0;
    CHECK(!parse_ivfc_level3(ivfc, 0x2000, off, sz)); // bad magic

    std::memcpy(ivfc, "IVFC", 4);
    uint32_t master = 0x20u, shift = 12u; // block = 0x1000
    uint64_t declared = 0x1500u;
    std::memcpy(ivfc + 0x08, &master, 4);
    std::memcpy(ivfc + 0x44, &declared, 8);
    std::memcpy(ivfc + 0x4C, &shift, 4);
    CHECK(!parse_ivfc_level3(ivfc, 0x40, off, sz));   // romfs_total < 0x60
    CHECK(!parse_ivfc_level3(ivfc, 0x800, off, sz));  // romfs_total < level3 (0x1000)
    CHECK(parse_ivfc_level3(ivfc, 0x2000, off, sz));  // valid, clamped to 0x1000
    CHECK(off == 0x1000u && sz == 0x1000u);
    CHECK(parse_ivfc_level3(ivfc, 0x4000, off, sz));  // valid, declared fits
    CHECK(off == 0x1000u && sz == 0x1500u);

    // Reject shifts >= 32 (including >= 64 UB shifts)
    for (uint32_t bad_shift : {32u, 63u, 64u, 255u}) {
        std::memcpy(ivfc + 0x4C, &bad_shift, 4);
        CHECK(!parse_ivfc_level3(ivfc, 0x100000, off, sz));
    }

    // 2. Build a synthetic decrypted .cxi dump and exercise Dump + peek_program_id + clear-before-seek
    namespace stdfs = std::filesystem;
    const stdfs::path tmp_dir = stdfs::temp_directory_path() / "ie3_test_wave4_dump";
    std::error_code ec;
    stdfs::remove_all(tmp_dir, ec);
    stdfs::create_directories(tmp_dir, ec);
    CHECK(!ec);
    const stdfs::path cxi_path = tmp_dir / "synthetic.cxi";

    auto push_u32 = [](std::vector<uint8_t> &v, uint32_t x) {
        size_t at = v.size();
        v.resize(at + 4);
        std::memcpy(&v[at], &x, 4);
    };
    auto push_u64 = [](std::vector<uint8_t> &v, uint64_t x) {
        size_t at = v.size();
        v.resize(at + 8);
        std::memcpy(&v[at], &x, 8);
    };

    // Minimal RomFS level 3 with root dir + 1 file "hello.txt" ("WORLD!")
    constexpr uint32_t NONE = 0xFFFFFFFFu;
    std::vector<uint8_t> dm, fm;
    // file entry at 0
    push_u32(fm, 0);    // parent
    push_u32(fm, NONE); // sibling
    push_u64(fm, 0);    // data off
    push_u64(fm, 6);    // size
    push_u32(fm, NONE); // hash
    const char *fname = "hello.txt";
    push_u32(fm, uint32_t(std::strlen(fname) * 2));
    for (const char *p = fname; *p; p++) {
        fm.push_back(uint8_t(*p));
        fm.push_back(0);
    }
    while (fm.size() % 4) fm.push_back(0);
    // root dir entry at 0
    push_u32(dm, 0);
    push_u32(dm, NONE);
    push_u32(dm, NONE);
    push_u32(dm, 0); // first file = 0
    push_u32(dm, NONE);
    push_u32(dm, 0);

    const uint32_t l3_off = 0x1000u;
    const uint32_t dir_off = 0x40u;
    const uint32_t file_off = (dir_off + uint32_t(dm.size()) + 3u) & ~3u;
    const uint32_t data_off = (file_off + uint32_t(fm.size()) + 15u) & ~15u;
    const char payload[] = "WORLD!";
    std::vector<uint8_t> romfs((l3_off + data_off + 6u + 0x1FFu) & ~0x1FFu, 0);
    std::memcpy(&romfs[0], "IVFC", 4);
    uint32_t mh = 0x20u, bs = 12u;
    uint64_t l3_sz = romfs.size() - l3_off;
    std::memcpy(&romfs[0x08], &mh, 4);
    std::memcpy(&romfs[0x44], &l3_sz, 8);
    std::memcpy(&romfs[0x4C], &bs, 4);
    auto put32_v = [](std::vector<uint8_t> &b, size_t at, uint32_t v) { std::memcpy(&b[at], &v, 4); };
    put32_v(romfs, l3_off + 0x0C, dir_off);
    put32_v(romfs, l3_off + 0x10, uint32_t(dm.size()));
    put32_v(romfs, l3_off + 0x1C, file_off);
    put32_v(romfs, l3_off + 0x20, uint32_t(fm.size()));
    put32_v(romfs, l3_off + 0x24, data_off);
    std::memcpy(&romfs[l3_off + dir_off], dm.data(), dm.size());
    std::memcpy(&romfs[l3_off + file_off], fm.data(), fm.size());
    std::memcpy(&romfs[l3_off + data_off], payload, 6);

    const size_t exefs_off = 0x600u, exefs_size = 0x400u, romfs_off = exefs_off + exefs_size;
    std::vector<uint8_t> cxi(romfs_off + romfs.size(), 0);
    std::memcpy(&cxi[0x100], "NCCH", 4);
    const uint64_t prog_id = 0x00040000000F4800ull;
    std::memcpy(&cxi[0x118], &prog_id, 8);
    cxi[0x18D] = 0x2; // Executable
    cxi[0x18F] = 0x4; // NoCrypto
    put32_v(cxi, 0x1A0, uint32_t(exefs_off / 0x200));
    put32_v(cxi, 0x1A4, uint32_t(exefs_size / 0x200));
    put32_v(cxi, 0x1B0, uint32_t(romfs_off / 0x200));
    put32_v(cxi, 0x1B4, uint32_t(romfs.size() / 0x200));
    // ExHeader at 0x200: uncompressed .code (bit 0 = 0)
    cxi[0x20D] = 0;
    // ExeFS .code entry (8 bytes)
    std::memcpy(&cxi[exefs_off], ".code", 5);
    put32_v(cxi, exefs_off + 8, 0u);
    put32_v(cxi, exefs_off + 12, 8u);
    std::memcpy(&cxi[exefs_off + 0x200], "TESTCODE", 8);
    std::memcpy(&cxi[romfs_off], romfs.data(), romfs.size());

    {
        std::ofstream out_f(cxi_path, std::ios::binary);
        out_f.write(reinterpret_cast<const char *>(cxi.data()), std::streamsize(cxi.size()));
    }

    auto peeked = peek_program_id(cxi_path);
    CHECK(peeked.has_value() && *peeked == prog_id);

    Dump d(cxi_path);
    CHECK(d.program_id() == prog_id);
    CHECK(d.code().size() == 8u && std::memcmp(d.code().data(), "TESTCODE", 8) == 0);
    auto rf = d.romfs_file("hello.txt");
    CHECK(rf.has_value() && rf->size == 6u);
    char got[7]{};
    CHECK(d.read_romfs(rf->offset, got, 6) == 6u);
    CHECK(std::strcmp(got, "WORLD!") == 0);
    // Read clamped at EOF followed by another read exercises file_.clear() before seek
    char tail[16]{};
    CHECK(d.read_romfs(d.romfs_size() - 2, tail, sizeof tail) == 2u);
    std::memset(got, 0, sizeof got);
    CHECK(d.read_romfs(rf->offset, got, 6) == 6u);
    CHECK(std::strcmp(got, "WORLD!") == 0);

    stdfs::remove_all(tmp_dir, ec);

    // 3. Level-5 decompression and ARC0 overflow/allocation guards (3DS-46)
    // Reject decompressed size > 64 MiB
    std::vector<uint8_t> huge_l5(8, 0);
    uint32_t huge_hdr = ((65u * 1024u * 1024u) << 3) | 1u; // LZ10, 65 MiB
    std::memcpy(huge_l5.data(), &huge_hdr, 4);
    CHECK(!level5::decompress(huge_l5.data(), huge_l5.size()).has_value());

    // Reject tiny crafted LZ10 claiming 64 MiB without OOM
    uint32_t max_hdr = ((64u * 1024u * 1024u) << 3) | 1u;
    std::memcpy(huge_l5.data(), &max_hdr, 4);
    CHECK(!level5::decompress(huge_l5.data(), huge_l5.size()).has_value());

    // Valid method 0 decompression
    std::vector<uint8_t> raw_l5(8, 0);
    uint32_t ok_hdr = (4u << 3) | 0u;
    std::memcpy(raw_l5.data(), &ok_hdr, 4);
    std::memcpy(raw_l5.data() + 4, "ABCD", 4);
    auto dec = level5::decompress(raw_l5.data(), raw_l5.size());
    CHECK(dec.has_value() && dec->size() == 4u && std::memcmp(dec->data(), "ABCD", 4) == 0);

    // ARC0 with dirs_off < header size (0x48) rejected
    std::vector<uint8_t> bad_arc(0x100, 0);
    std::memcpy(bad_arc.data(), "ARC0", 4);
    put32_v(bad_arc, 0x04, 0x20u); // dirs_off < 0x48
    put32_v(bad_arc, 0x08, 0x30u);
    put32_v(bad_arc, 0x0C, 0x30u);
    put32_v(bad_arc, 0x10, 0x40u);
    put32_v(bad_arc, 0x14, 0x50u);
    auto arc_reader = [&](uint64_t at, void *dst, size_t n) {
        if (at > bad_arc.size() || n > bad_arc.size() - at) return false;
        std::memcpy(dst, bad_arc.data() + at, n);
        return true;
    };
    CHECK(!level5::read_arc0(arc_reader, bad_arc.size()).has_value());

    // ARC0 with huge table size (> 64 MiB) rejected without allocation
    std::vector<uint8_t> huge_arc(0x80, 0);
    std::memcpy(huge_arc.data(), "ARC0", 4);
    put32_v(huge_arc, 0x04, 0x48u);
    put32_v(huge_arc, 0x08, 0x50u);
    put32_v(huge_arc, 0x0C, 0x50u);
    put32_v(huge_arc, 0x10, 0x58u);
    put32_v(huge_arc, 0x14, 0x10000000u); // 256 MiB name table!
    auto huge_reader = [&](uint64_t at, void *dst, size_t n) {
        if (at + n <= huge_arc.size()) {
            std::memcpy(dst, huge_arc.data() + at, n);
            return true;
        }
        return false;
    };
    CHECK(!level5::read_arc0(huge_reader, 0x20000000ull).has_value());
}

// ---- 3DS-45: cfg:u, frd:u, and service.h IPC nominal replies & bounds guards ----

void test_cfg_frd_and_service_stubs() {
    // Open a tiny synthetic IE3 Team Ogre Attacks! (EUR) dump so dump().program_id() is valid.
    const std::filesystem::path tmp_dir = std::filesystem::temp_directory_path() / "ie3_wave5_cfg_test";
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);
    const std::filesystem::path cxi_path = tmp_dir / "ie3_eur_stub.cxi";
    {
        std::vector<uint8_t> romfs(0x1200u, 0);
        std::memcpy(&romfs[0], "IVFC", 4);
        uint32_t mh = 0x20u, bs = 12u;
        uint64_t l3_sz = 0x200u;
        std::memcpy(&romfs[0x08], &mh, 4);
        std::memcpy(&romfs[0x44], &l3_sz, 8);
        std::memcpy(&romfs[0x4C], &bs, 4);
        uint32_t l3_off = 0x1000u, dir_off = 0x40u, dir_sz = 0x18u, file_off = 0x58u, data_off = 0x60u;
        std::memcpy(&romfs[l3_off + 0x0C], &dir_off, 4);
        std::memcpy(&romfs[l3_off + 0x10], &dir_sz, 4);
        std::memcpy(&romfs[l3_off + 0x1C], &file_off, 4);
        std::memcpy(&romfs[l3_off + 0x24], &data_off, 4);
        uint32_t none = 0xFFFFFFFFu;
        std::memcpy(&romfs[l3_off + dir_off + 4], &none, 4);
        std::memcpy(&romfs[l3_off + dir_off + 8], &none, 4);
        std::memcpy(&romfs[l3_off + dir_off + 12], &none, 4);
        std::memcpy(&romfs[l3_off + dir_off + 16], &none, 4);

        const size_t exefs_off = 0x600u, exefs_size = 0x400u, romfs_off = exefs_off + exefs_size;
        std::vector<uint8_t> cxi(romfs_off + romfs.size(), 0);
        std::memcpy(&cxi[0x100], "NCCH", 4);
        const uint64_t ie3_ogre_eur_id = 0x00040000000F7F00ull;
        std::memcpy(&cxi[0x118], &ie3_ogre_eur_id, 8);
        cxi[0x18D] = 0x2; // Executable
        cxi[0x18F] = 0x4; // NoCrypto
        uint32_t exefs_off_u = uint32_t(exefs_off / 0x200), exefs_sz_u = uint32_t(exefs_size / 0x200);
        uint32_t romfs_off_u = uint32_t(romfs_off / 0x200), romfs_sz_u = uint32_t(romfs.size() / 0x200);
        std::memcpy(&cxi[0x1A0], &exefs_off_u, 4);
        std::memcpy(&cxi[0x1A4], &exefs_sz_u, 4);
        std::memcpy(&cxi[0x1B0], &romfs_off_u, 4);
        std::memcpy(&cxi[0x1B4], &romfs_sz_u, 4);
        std::memcpy(&cxi[exefs_off], ".code", 5);
        uint32_t code_sz = 8u;
        std::memcpy(&cxi[exefs_off + 12], &code_sz, 4);
        std::memcpy(&cxi[romfs_off], romfs.data(), romfs.size());
        std::ofstream f(cxi_path, std::ios::binary);
        f.write(reinterpret_cast<const char *>(cxi.data()), std::streamsize(cxi.size()));
    }
    frontend::settings().language = 2; // French (EUR)
    open_dump(cxi_path);

    hle::register_cfg();
    hle::register_frd();
    auto cfg = hle::get_service("cfg:u");
    auto frd = hle::get_service("frd:u");
    CHECK(cfg != nullptr);
    CHECK(frd != nullptr);

    // IE3 EUR console identity: region 2 (EUR), country 77 (France), language 2 (French)
    CHECK(hle::console_identity().region == 2u);
    CHECK(hle::console_identity().country == 77u);
    CHECK(hle::console_identity().language == 2u);

    uint32_t out[64]{};

    // cfg:u nominal system info replies
    CHECK(run_ipc(*cfg, {(0x0002u << 16)}, out) == kernel::RESULT_OK); // SecureInfoGetRegion
    CHECK(out[2] == 2u);

    CHECK(run_ipc(*cfg, {(0x0003u << 16) | (1u << 6), 0x1234u}, out) == kernel::RESULT_OK); // GenHashConsoleUnique
    const uint32_t h_lo1 = out[2], h_hi1 = out[3];
    CHECK((h_hi1 & ~0xFFFFFu) == 0);
    CHECK(run_ipc(*cfg, {(0x0003u << 16) | (1u << 6), 0x1234u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == h_lo1 && out[3] == h_hi1); // deterministic for same salt

    CHECK(run_ipc(*cfg, {(0x0004u << 16)}, out) == kernel::RESULT_OK); // GetRegionCanadaUSA
    CHECK(out[2] == 0u);

    CHECK(run_ipc(*cfg, {(0x0005u << 16)}, out) == kernel::RESULT_OK); // GetSystemModel -> 0 (3DS)
    CHECK(out[2] == 0u);

    CHECK(run_ipc(*cfg, {(0x0006u << 16)}, out) == kernel::RESULT_OK); // GetModelNintendo2DS -> 1 (not 2DS)
    CHECK(out[2] == 1u);

    // cfg:u GetConfigInfoBlk2: live mono toggle + committed buffer validation
    constexpr uint32_t kCfgBuf = 0x08040000u;
    mem::commit(kCfgBuf, mem::PAGE);
    frontend::settings().mono = false;
    CHECK(run_ipc(*cfg, {(0x0001u << 16) | (2u << 6) | 2u, 1u, 0x00070001u, 0x1Cu, kCfgBuf}, out) == kernel::RESULT_OK);
    CHECK(mem::ptr(kCfgBuf)[0] == 1u); // stereo
    frontend::settings().mono = true;
    CHECK(run_ipc(*cfg, {(0x0001u << 16) | (2u << 6) | 2u, 1u, 0x00070001u, 0x1Cu, kCfgBuf}, out) == kernel::RESULT_OK);
    CHECK(mem::ptr(kCfgBuf)[0] == 0u); // mono
    frontend::settings().mono = false;

    // Debug mode block (0x00130000): 4 zero bytes (retail, debug mode disabled)
    std::memset(mem::ptr(kCfgBuf), 0xAA, 4);
    CHECK(run_ipc(*cfg, {(0x0001u << 16) | (2u << 6) | 2u, 4u, 0x00130000u, 0x4Cu, kCfgBuf}, out) == kernel::RESULT_OK);
    CHECK(mem::read32(kCfgBuf) == 0u);

    // Unmapped destination buffer must fail cleanly with RESULT_INVALID_COMBINATION (no crash)
    CHECK(run_ipc(*cfg, {(0x0001u << 16) | (2u << 6) | 2u, 0x20u, 0x000A0000u, 0x20Cu, 0x09900000u}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    // 32-bit wraparound destination buffer must also fail cleanly
    CHECK(run_ipc(*cfg, {(0x0001u << 16) | (2u << 6) | 2u, 0x2000u, 0x000A0000u, 0x20Cu, 0xFFFFF800u}, out) ==
          kernel::RESULT_INVALID_COMBINATION);

    // frd:u nominal replies expected by IE3
    CHECK(run_ipc(*frd, {(0x0032u << 16) | (1u << 6), 0x07000000u}, out) == kernel::RESULT_OK); // SetClientSdkVersion
    CHECK(run_ipc(*frd, {(0x0001u << 16)}, out) == kernel::RESULT_OK); // HasLoggedIn
    CHECK(out[2] == 0u);
    CHECK(run_ipc(*frd, {(0x0002u << 16)}, out) == kernel::RESULT_OK); // IsOnline
    CHECK(out[2] == 0u);
    CHECK(run_ipc(*frd, {(0x0005u << 16)}, out) == kernel::RESULT_OK); // GetMyFriendKey
    CHECK((out[2] & 1u) == 1u && out[3] == 0u && out[4] == 0u && out[5] == 0u);
    CHECK(run_ipc(*frd, {(0x0006u << 16)}, out) == kernel::RESULT_OK); // GetMyProfile
    CHECK((out[2] & 0xFFu) == hle::console_identity().region && out[3] == 1u);

    // GetMyScreenName: UTF-16LE encoding (unsigned byte promotion, zero-terminated)
    frontend::settings().player_name = "Mark";
    CHECK(run_ipc(*frd, {(0x0009u << 16)}, out) == kernel::RESULT_OK);
    CHECK((out[2] & 0xFFFFu) == 'M' && (out[2] >> 16) == 'a');
    CHECK((out[3] & 0xFFFFu) == 'r' && (out[3] >> 16) == 'k');
    CHECK((out[4] & 0xFFFFu) == 0u);
    frontend::settings().player_name.clear();

    // Friend key list, event notification, server types, and extended profile stubs return zeroed words
    CHECK(run_ipc(*frd, {(0x0011u << 16) | (2u << 6), 0u, 100u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u);
    CHECK(run_ipc(*frd, {(0x0022u << 16) | (1u << 6), 8u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u && out[3] == 0u);
    CHECK(run_ipc(*frd, {(0x0023u << 16)}, out) == kernel::RESULT_OK); // GetLastResponseResult
    CHECK(run_ipc(*frd, {(0x0030u << 16)}, out) == kernel::RESULT_OK); // GetServerTypes
    CHECK(out[2] == 0u && out[3] == 1u && out[4] == 1u);

    // Pre-fill request words to confirm new stubs explicitly zero their reply payload words
    CHECK(run_ipc(*frd, {(0x000Bu << 16) | (2u << 6), 0xAAAAAAAAu, 0xBBBBBBBBu}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u && out[3] == 0u);
    CHECK(run_ipc(*frd, {(0x0021u << 16) | (3u << 6), 0x11u, 0x22u, 0x33u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u && out[3] == 0u && out[4] == 0u);

    // Malformed oversized header in FRD Login (normal_count + translates >= 64) must not OOB-read req.in
    CHECK(run_ipc(*frd, {(0x0003u << 16) | (63u << 6) | 63u}, out) == 0xC8A0C4A2u);

    // Offline 3DS friend-code checksum math (0x0024 PrincipalIdToFriendCode / 0x0026 IsValidFriendCode)
    CHECK(run_ipc(*frd, {(0x0024u << 16) | (1u << 6), 0x12345678u}, out) == kernel::RESULT_OK);
    const uint32_t fc_lo = out[2], fc_hi = out[3];
    CHECK(fc_lo == 0x12345678u && (fc_hi >> 7) == 0u);
    CHECK(run_ipc(*frd, {(0x0026u << 16) | (2u << 6), fc_lo, fc_hi}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 1u);
    CHECK(run_ipc(*frd, {(0x0026u << 16) | (2u << 6), fc_lo, fc_hi ^ 1u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u);

    // service.h Request::arg and Response::push bounds guards
    uint32_t raw_cmd[65];
    for (int i = 0; i < 65; i++) raw_cmd[i] = 0xDEADBEEFu;
    hle::Request req{};
    req.cmd = raw_cmd;
    req.in[1] = 0x12345678u;
    CHECK(req.arg(0) == 0x12345678u);
    CHECK(req.arg(-1) == 0u);
    CHECK(req.arg(63) == 0u);
    hle::Request::Response resp = req.reply(1, 0);
    for (int i = 0; i < 80; i++) resp.push(uint32_t(i));
    CHECK(resp.pos == 64);
    CHECK(raw_cmd[64] == 0xDEADBEEFu); // sentinel past 64-word IPC buffer untouched

    std::filesystem::remove_all(tmp_dir, ec);
}

void test_c6_apt_offline_ndm_ptm_cecd_and_bounds() {
    namespace stdfs = std::filesystem;
    g_test_data_dir = stdfs::temp_directory_path() / "ie3_test_wave4_c6";
    std::error_code ec;
    stdfs::remove_all(g_test_data_dir, ec);
    stdfs::create_directories(g_test_data_dir, ec);

    constexpr uint32_t BUF = 0x08050000u;
    constexpr uint32_t UNMAPPED = 0x09950000u;
    mem::commit(BUF, mem::PAGE);
    std::memset(mem::ptr(BUF), 0xCC, mem::PAGE);

    uint32_t out[64]{};

    // 1. APT: all new Library Applet / Sleep / Query commands return cleanly (no fatal())
    auto apt = hle::get_service("APT:U");
    CHECK(apt != nullptr);
    CHECK(run_ipc(*apt, {(0x0004u << 16) | (1u << 6), 0x300u}, out) == kernel::RESULT_OK); // Finalize
    CHECK(run_ipc(*apt, {(0x0005u << 16) | (1u << 6), 0u}, out) == kernel::RESULT_OK);     // GetAppletManInfo
    CHECK(out[2] == 0u && out[3] == 0u && out[4] == 0x101u && out[5] == 0x300u);

    // Enable queues WAKEUP parameter -> CancelParameter(check_sender=1, sender=0x101) cancels it
    CHECK(run_ipc(*apt, {(0x0003u << 16) | (1u << 6), 0u}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*apt, {(0x000Fu << 16) | (4u << 6), 1u, 0x999u, 0u, 0u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u); // wrong sender -> not cancelled
    CHECK(run_ipc(*apt, {(0x000Fu << 16) | (4u << 6), 1u, 0x101u, 0u, 0u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 1u); // matched -> cancelled!

    // Library Applet lifecycle: 0x0015..0x0018 + 0x001E immediately queues SIGNAL_WAKEUP_BY_CANCEL (12)
    for (uint16_t cmd : {uint16_t(0x0015), uint16_t(0x0016), uint16_t(0x0017), uint16_t(0x0018)}) {
        CHECK(run_ipc(*apt, {(uint32_t(cmd) << 16) | (1u << 6), 0x401u}, out) == kernel::RESULT_OK);
    }
    CHECK(run_ipc(*apt, {(0x001Eu << 16) | (2u << 6), 0x401u, 0u}, out) == kernel::RESULT_OK); // StartLibraryApplet
    CHECK(run_ipc(*apt, {(0x000Du << 16) | (2u << 6), 0x300u, 0u}, out) == kernel::RESULT_OK); // ReceiveParameter
    CHECK(out[2] == 0x401u && out[3] == 12u); // sender=SWKBD, signal=WakeupByCancel(12)

    // Sleep & query commands: 0x003D, 0x0045, 0x0049, 0x0052
    CHECK(run_ipc(*apt, {(0x003Du << 16) | (1u << 6), 0x300u}, out) == kernel::RESULT_OK);
    g_last_static_buf.clear();
    CHECK(run_ipc(*apt, {(0x0045u << 16) | (1u << 6), 0x20u}, out) == kernel::RESULT_OK);
    CHECK(g_last_static_buf.size() == 0x20u);
    CHECK(run_ipc(*apt, {(0x0049u << 16) | (4u << 6), 0u, 0u, 0u, 0u}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*apt, {(0x0052u << 16) | (1u << 6), 0u}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 0u);

    // 2. offline.cpp: all 9 new offline services + ps:ps (0x000D GenerateRandomBytes)
    hle::register_offline();
    for (const char *name : {"mic:u", "news:u", "act:u", "ir:rst", "qtm:u", "dlp:CLNT", "dlp:SRVR", "nim:s", "nwm::EXT"}) {
        auto svc = hle::get_service(name);
        CHECK(svc != nullptr);
        CHECK(run_ipc(*svc, {(0x0001u << 16)}, out) == kernel::RESULT_OK); // Initialize
        CHECK(run_ipc(*svc, {(0x0002u << 16)}, out) == 0xC8A12402u);       // ERR_UNAVAILABLE (no fatal)
    }

    auto ps = hle::get_service("ps:ps");
    CHECK(ps != nullptr);
    CHECK(run_ipc(*ps, {(0x000Au << 16)}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*ps, {(0x000Bu << 16)}, out) == kernel::RESULT_OK && out[2] == 1u);
    std::memset(mem::ptr(BUF), 0, 64);
    CHECK(run_ipc(*ps, {(0x000Du << 16) | (1u << 6) | 2u, 64u, (64u << 4) | 0xCu, BUF}, out) == kernel::RESULT_OK);
    bool any_nonzero = false;
    for (int i = 0; i < 64; i++) any_nonzero |= (mem::ptr(BUF)[i] != 0);
    CHECK(any_nonzero);
    // Uncommitted guest buffer rejected cleanly
    CHECK(run_ipc(*ps, {(0x000Du << 16) | (1u << 6) | 2u, 64u, (64u << 4) | 0xCu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);

    // 3. stubs.cpp: ssl:C bounds check + ndm:u (0x0003, 0x000A, 0x0011)
    hle::register_stubs();
    auto ssl = hle::get_service("ssl:C");
    auto ndm = hle::get_service("ndm:u");
    CHECK(ssl != nullptr && ndm != nullptr);
    CHECK(run_ipc(*ssl, {(0x0011u << 16) | (1u << 6) | 2u, 32u, (32u << 4) | 0xCu, BUF}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*ssl, {(0x0011u << 16) | (1u << 6) | 2u, 32u, (32u << 4) | 0xCu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_ipc(*ndm, {(0x0003u << 16)}, out) == kernel::RESULT_OK && out[2] == 0u);
    CHECK(run_ipc(*ndm, {(0x000Au << 16)}, out) == kernel::RESULT_OK && out[2] == 0u);
    CHECK(run_ipc(*ndm, {(0x0011u << 16)}, out) == kernel::RESULT_OK);

    // 4. ptm.cpp: 0x000A, 0x000B (bounds + overflow check), 0x0807
    hle::register_ptm();
    auto ptm = hle::get_service("ptm:play");
    CHECK(ptm != nullptr);
    std::memset(mem::ptr(BUF), 0xFF, 32);
    CHECK(run_ipc(*ptm, {(0x000Au << 16) | (3u << 6) | 2u, 16u, 0u, 0u, (32u << 4) | 0xCu, BUF}, out) ==
          kernel::RESULT_OK);
    for (int i = 0; i < 32; i++) CHECK(mem::ptr(BUF)[i] == 0u);
    // Uncommitted buffer and uint32 overflow count (0x80000001 * 2) rejected safely
    CHECK(run_ipc(*ptm, {(0x000Au << 16) | (3u << 6) | 2u, 16u, 0u, 0u, (32u << 4) | 0xCu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_ipc(*ptm, {(0x000Bu << 16) | (3u << 6) | 2u, 0x80000001u, 0u, 0u, 0xCu, BUF}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    // 0x0807 GetPlayHistory -> 0 entries + echoed mapped buffer
    CHECK(run_ipc(*ptm, {(0x0807u << 16) | (3u << 6) | 2u, 8u, 0u, 0u, (64u << 4) | 0xCu, BUF}, out) ==
          kernel::RESULT_OK);
    CHECK(out[2] == 0u && out[3] == ((64u << 4) | 0xCu) && out[4] == BUF);

    // 5. cecd.cpp: 0x0001..0x0008, 0x000A, 0x000B, 0x0011, 0x0012, 0x0013 + error_code + bounds checks
    hle::register_cecd();
    auto cecd = hle::get_service("cecd:u");
    CHECK(cecd != nullptr);
    // OpenRawFile read-only on absent box -> ERR_NOT_FOUND
    CHECK(run_ipc(*cecd, {(0x0001u << 16) | (3u << 6), 0x000D4900u, 1u, 2u}, out) == 0xC880BBFAu);
    // OpenRawFile with write/create flag (0x0C) -> OK, size 0; WriteRawFile + ReadRawFile round-trip!
    CHECK(run_ipc(*cecd, {(0x0001u << 16) | (3u << 6), 0x000D4900u, 1u, 0x0Cu}, out) == kernel::RESULT_OK && out[2] == 0u);
    std::memcpy(mem::ptr(BUF), "IE3OGRE!", 8);
    CHECK(run_ipc(*cecd, {(0x0005u << 16) | (1u << 6) | 2u, 8u, (8u << 4) | 0xAu, BUF}, out) == kernel::RESULT_OK);
    // Reopen existing raw file -> reports exact size 8
    CHECK(run_ipc(*cecd, {(0x0001u << 16) | (3u << 6), 0x000D4900u, 1u, 2u}, out) == kernel::RESULT_OK && out[2] == 8u);
    std::memset(mem::ptr(BUF + 64), 0, 16);
    CHECK(run_ipc(*cecd, {(0x0002u << 16) | (1u << 6) | 2u, 8u, (8u << 4) | 0xCu, BUF + 64}, out) == kernel::RESULT_OK);
    CHECK(out[2] == 8u && std::memcmp(mem::ptr(BUF + 64), "IE3OGRE!", 8) == 0);
    // Uncommitted buffers on 0x0002, 0x0005, 0x000A, 0x0011, 0x0012 rejected cleanly
    CHECK(run_ipc(*cecd, {(0x0002u << 16) | (1u << 6) | 2u, 8u, 0xCu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_ipc(*cecd, {(0x0005u << 16) | (1u << 6) | 2u, 8u, 0xAu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_ipc(*cecd, {(0x000Au << 16) | (3u << 6) | 4u, 16u, 1u, 0u, 0xAu, BUF, 0xCu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_ipc(*cecd, {(0x0011u << 16) | (4u << 6) | 4u, 8u, 0x000D4900u, 1u, 0u, 0x20u, 0u, 0xAu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    CHECK(run_ipc(*cecd, {(0x0012u << 16) | (4u << 6) | 4u, 8u, 0x000D4900u, 1u, 0u, 0x20u, 0u, 0xCu, UNMAPPED}, out) ==
          kernel::RESULT_INVALID_COMBINATION);
    // Remaining CECD commands: 0x0003/0x0004 (ERR_NOT_FOUND), 0x0006/0x0007/0x0008/0x000A/0x000B/0x0013 (OK)
    CHECK(run_ipc(*cecd, {(0x0003u << 16) | (4u << 6), 0x000D4900u, 0u, 8u, 64u}, out) == 0xC880BBFAu);
    CHECK(run_ipc(*cecd, {(0x0004u << 16) | (4u << 6), 0x000D4900u, 0u, 8u, 64u}, out) == 0xC880BBFAu);
    CHECK(run_ipc(*cecd, {(0x0006u << 16) | (2u << 6), 0x000D4900u, 0u}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*cecd, {(0x0007u << 16) | (2u << 6), 0x000D4900u, 0u}, out) == kernel::RESULT_OK);
    std::memset(mem::ptr(BUF + 128), 0xAA, 16);
    CHECK(run_ipc(*cecd, {(0x000Au << 16) | (3u << 6) | 4u, 16u, 1u, 0u, 0xAu, BUF, 0xCu, BUF + 128}, out) ==
          kernel::RESULT_OK);
    for (int i = 0; i < 16; i++) CHECK(mem::ptr(BUF + 128)[i] == 0u);
    CHECK(run_ipc(*cecd, {(0x000Bu << 16) | (1u << 6), 0u}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*cecd, {(0x0013u << 16) | (1u << 6), 0u}, out) == kernel::RESULT_OK && out[2] == 0u);
    CHECK(run_ipc(*cecd, {(0x0008u << 16) | (2u << 6), 0x000D4900u, 1u}, out) == kernel::RESULT_OK);

    mem::decommit(BUF, mem::PAGE);
    stdfs::remove_all(g_test_data_dir, ec);
}

// ---- APT application jump: a jump to the game itself restarts it at svcExitProcess ----
void test_apt_application_jump() {
    uint32_t out[64]{};
    auto apt = hle::get_service("APT:U");
    CHECK(apt != nullptr);
    const uint64_t self = dump().program_id();
    kernel::restart_on_exit = false;

    // before any jump: the current title, as the target too
    CHECK(run_ipc(*apt, {(0x0033u << 16)}, out) == kernel::RESULT_OK);
    CHECK(out[0] == ((0x0033u << 16) | (7u << 6)));
    CHECK(out[2] == uint32_t(self) && out[3] == uint32_t(self >> 32) && out[4] == 2u);
    CHECK(out[5] == uint32_t(self) && out[6] == uint32_t(self >> 32) && out[7] == 2u);

    // DoApplicationJump with nothing prepared: no restart
    CHECK(run_ipc(*apt, {(0x0032u << 16) | (2u << 6) | 4u, 0u, 0x20u, 0u, 0u, 0u, 0u}, out) == kernel::RESULT_OK);
    CHECK(!kernel::restart_on_exit);

    // what IE3 sends after a lost story match: flags 2 (the current application), title -1
    CHECK(run_ipc(*apt, {0x00310100u, 2u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u}, out) == kernel::RESULT_OK);
    CHECK(out[0] == ((0x0031u << 16) | (1u << 6)));
    CHECK(!kernel::restart_on_exit); // only once the jump is done
    CHECK(run_ipc(*apt, {(0x0033u << 16)}, out) == kernel::RESULT_OK);
    CHECK(out[5] == uint32_t(self) && out[6] == uint32_t(self >> 32));
    CHECK(run_ipc(*apt, {(0x0032u << 16) | (2u << 6) | 4u, 0u, 0x20u, 0u, 0u, 0u, 0u}, out) == kernel::RESULT_OK);
    CHECK(out[0] == ((0x0032u << 16) | (1u << 6)));
    CHECK(kernel::restart_on_exit);
    kernel::restart_on_exit = false;

    // a jump to another title: the game ends as before when it exits
    const uint64_t other = self ^ 0x0000000000123400ull;
    CHECK(run_ipc(*apt, {0x00310100u, 0u, uint32_t(other), uint32_t(other >> 32), 1u}, out) == kernel::RESULT_OK);
    CHECK(run_ipc(*apt, {(0x0033u << 16)}, out) == kernel::RESULT_OK);
    CHECK(out[5] == uint32_t(other) && out[6] == uint32_t(other >> 32) && out[7] == 1u);
    CHECK(run_ipc(*apt, {(0x0032u << 16) | (2u << 6) | 4u, 0u, 0x20u, 0u, 0u, 0u, 0u}, out) == kernel::RESULT_OK);
    CHECK(!kernel::restart_on_exit);
}

} // namespace

int main() {
    mem::init();
    test_apt_shared_font_region();
    test_hid_interactive_vs_headless();
    test_dsp_ipc_wraparound_and_lock_decoupling();
    test_dump_and_level5_hardening();
    test_cfg_frd_and_service_stubs();
    test_c6_apt_offline_ndm_ptm_cecd_and_bounds();
    test_apt_application_jump();
    std::printf("test_wave4_hle: ok\n");
    return 0;
}
