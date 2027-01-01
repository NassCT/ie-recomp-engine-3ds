// Dedicated unit tests for 3DS DSP HLE performance and audio quality:
// - C1: bounded PCM16 streaming decode window (O(1) per frame), mid-stream refills, and loop wrap-around
// - H5: full-range linear interpolation without delta clamp, 4-tap Catmull-Rom smoothness & boundary safety,
//       zero-gain aux-bus early-out & gain ramps, int32 bus summing without premature clipping,
//       in-place voice reset preserving vector capacity, reduced DSP periodic poll rate (FRAME_NS / 2),
//       immediate waiting-frame wakeup on sync IPC, and dsp::DSP 0x0018/0x0019/0x001C commands.

#include "audio/dsp_hle.h"
#include "frontend/frontend.h"
#include "hle/service.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "video/pica.h"

#include <cmath>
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
void register_dsp();
} // namespace hle

// ---- minimal runtime stubs for standalone CLOCKWORK_TESTS_ONLY linking ----

namespace {
std::map<std::string, std::shared_ptr<hle::Service>> g_services;
std::map<kernel::Handle, std::shared_ptr<kernel::Object>> g_handles;
kernel::Handle g_next_handle = 0x400;
uint64_t g_test_ticks = 0;
std::vector<std::pair<uint64_t, std::function<void()>>> g_periodic;

int g_play_audio_calls = 0;
bool g_play_audio_unlocked = false;
int16_t g_last_audio[audio::SAMPLES_PER_FRAME * 2]{};
int g_restart_calls = 0;
int g_fade_out_calls = 0;
} // namespace

namespace pica {
uint8_t *phys(uint32_t paddr, uint32_t size) {
    uint32_t v = 0;
    if (paddr >= 0x20000000u && paddr < 0x28000000u) v = mem::LINEAR_BASE + (paddr - 0x20000000u);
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
void play_audio(const int16_t *samples, int frames) {
    g_play_audio_calls++;
    std::unique_lock lk(kernel::k().lock, std::try_to_lock);
    g_play_audio_unlocked = lk.owns_lock();
    if (samples && frames == audio::SAMPLES_PER_FRAME)
        std::memcpy(g_last_audio, samples, sizeof g_last_audio);
}
void audio_restart() { g_restart_calls++; }
void audio_fade_out() { g_fade_out_calls++; }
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
    r.push((size << 14) | ((id & 0xFu) << 10) | 2u);
    r.push(0);
}
uint32_t Request::static_buffer_size(uint32_t) const { return 0x100; }
[[noreturn]] void unimplemented(const Service &s, const Request &req) {
    std::fprintf(stderr, "unexpected unimplemented IPC %s %#x\n", s.name.c_str(), req.id());
    std::abort();
}
} // namespace hle

namespace {

constexpr uint32_t REGION0 = 0x1FF50000u, REGION1 = 0x1FF70000u;
constexpr uint32_t FRAME_COUNTER = 0x7FFEu;
constexpr uint32_t SOURCE_CONFIG = 0x3D24u, SOURCE_CONFIG_SIZE = 192u;
constexpr uint32_t SOURCE_STATUS = 0x0D00u, SOURCE_STATUS_SIZE = 12u;
constexpr uint32_t DSP_CONFIG = 0x2860u;
constexpr uint32_t INTERMEDIATE = 0x2924u;

constexpr uint32_t D_FORMAT = 1u << 0;
constexpr uint32_t D_MONO_STEREO = 1u << 1;
constexpr uint32_t D_PARTIAL_EMBEDDED = 1u << 3;
constexpr uint32_t D_ENABLE = 1u << 16;
constexpr uint32_t D_INTERP = 1u << 17;
constexpr uint32_t D_RATE = 1u << 18;
constexpr uint32_t D_QUEUE = 1u << 19;
constexpr uint32_t D_GAIN0 = 1u << 25;
constexpr uint32_t D_GAIN1 = 1u << 26;
constexpr uint32_t D_GAIN2 = 1u << 27;
constexpr uint32_t D_RESET = 1u << 29;
constexpr uint32_t D_EMBEDDED = 1u << 30;

void put16(uint32_t addr, uint16_t v) { std::memcpy(mem::ptr(addr), &v, 2); }
void put32(uint32_t addr, uint32_t v) { std::memcpy(mem::ptr(addr), &v, 4); }
void put32dsp(uint32_t addr, uint32_t v) {
    put16(addr, uint16_t(v >> 16));
    put16(addr + 2, uint16_t(v & 0xFFFFu));
}
void putf32(uint32_t addr, float v) { std::memcpy(mem::ptr(addr), &v, 4); }
uint16_t get16(uint32_t addr) {
    uint16_t v = 0;
    std::memcpy(&v, mem::ptr(addr), 2);
    return v;
}
uint32_t get32dsp(uint32_t addr) { return (uint32_t(get16(addr)) << 16) | get16(addr + 2); }

uint16_t g_fc = 0;

void reset_dsp_ram() {
    std::memset(mem::ptr(REGION0), 0, 0x8000u);
    std::memset(mem::ptr(REGION1), 0, 0x8000u);
    g_fc = 0;
    audio::reset();
}

uint32_t begin_next_region() {
    g_fc++;
    uint32_t reg = (g_fc & 1u) ? REGION1 : REGION0;
    put16(reg + FRAME_COUNTER, g_fc);
    return reg;
}

uint32_t write_region() { return (g_fc & 1u) ? REGION0 : REGION1; }

void run_frame(int16_t *out) {
    audio::begin_frame();
    audio::mix_frame(out);
    audio::end_frame(out);
}

void set_mixer(uint32_t reg, float v0, float v1, float v2, uint16_t fmt = 1, bool aux0 = false, bool aux1 = false) {
    uint32_t dirty = (1u << 8) | (1u << 9) | (1u << 16) | (1u << 24) | (1u << 25) | (1u << 26);
    put32(reg + DSP_CONFIG, dirty);
    putf32(reg + DSP_CONFIG + 4, v0);
    putf32(reg + DSP_CONFIG + 8, v1);
    putf32(reg + DSP_CONFIG + 12, v2);
    put16(reg + DSP_CONFIG + 22, fmt);
    put16(reg + DSP_CONFIG + 40, aux0 ? 1u : 0u);
    put16(reg + DSP_CONFIG + 42, aux1 ? 1u : 0u);
}

void set_voice_gain(uint32_t c, int bus, float g0, float g1, float g2 = 0.0f, float g3 = 0.0f) {
    uint32_t off = c + 4u + uint32_t(bus) * 16u;
    putf32(off + 0, g0);
    putf32(off + 4, g1);
    putf32(off + 8, g2);
    putf32(off + 12, g3);
}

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

// ---- Test 1: C1 bounded PCM16 streaming decode, live refill, and loop wrap-around ----

void test_bounded_pcm16_streaming_and_wrap() {
    // Part A: Unmapped tail proof. Commit ONLY 2 pages (8192 B = 2048 stereo samples) at paddr 0x20000000,
    // leave 0x20002000 uncommitted, and declare a 65536-sample looping stereo PCM16 stream.
    // An O(N) full-tail decode would fail pica::phys() immediately and output silence; bounded window succeeds.
    constexpr uint32_t PADDR_BOUNDED = 0x20000000u;
    constexpr uint32_t VADDR_BOUNDED = mem::LINEAR_BASE;
    mem::commit(VADDR_BOUNDED, 2 * mem::PAGE);
    CHECK(!mem::is_committed(VADDR_BOUNDED + 2 * mem::PAGE));
    auto *pcm_small = reinterpret_cast<int16_t *>(mem::ptr(VADDR_BOUNDED));
    for (int i = 0; i < 2048; i++) {
        pcm_small[i * 2] = int16_t(1000 + i);
        pcm_small[i * 2 + 1] = int16_t(-1000 - i);
    }

    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    uint32_t c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR_BOUNDED);
    put32dsp(c0 + 176, 65536u);
    put16(c0 + 180, (1u << 2) | 2u); // PCM16 stereo
    put16(c0 + 188, 2u);             // looping
    put16(c0 + 190, 0x0042u);

    for (int f = 0; f < 5; f++) {
        if (f > 0) begin_next_region();
        run_frame(out);
        auto st = audio::voice_debug_stats(0);
        // Bounded decode window MUST stay tiny (~169 samples), never 65536!
        CHECK(st.samples_size > 0 && st.samples_size <= 200u);
        CHECK(st.samples_capacity <= 200u);
    }
    // Frame 5 (steady gain 1.0): verify exact decoded samples advanced cleanly through the stream.
    // Frame 0: sample_number 0->159; Frame 1: 159->319; Frame 2: 319->479; Frame 3: 479->639; Frame 4: 639->799.
    // On Frame 4, out[0] = sample 638 (L=1638, R=-1638), out[318] = sample 797 (L=1797, R=-1797).
    CHECK(out[0] == 1638 && out[1] == -1638);
    CHECK(out[318] == 1797 && out[319] == -1797);
    CHECK(get32dsp(write_region() + SOURCE_STATUS + 4u) == 799u);

    // Part B: Mid-stream live refill + exact sample_number == cur_length loop wrap-around (stereo).
    constexpr uint32_t PADDR_RING = 0x20020000u;
    constexpr uint32_t VADDR_RING = mem::LINEAR_BASE + 0x20000u;
    mem::commit(VADDR_RING, 4 * mem::PAGE);
    auto *ring = reinterpret_cast<int16_t *>(mem::ptr(VADDR_RING));
    for (int i = 0; i < 200; i++) {
        ring[i * 2] = 1000;
        ring[i * 2 + 1] = -1000;
    }

    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR_RING);
    put32dsp(c0 + 176, 200u);        // 200-sample stereo ring: wraps mid-frame on Frame 2!
    put16(c0 + 180, (1u << 2) | 2u); // PCM16 stereo
    put16(c0 + 188, 2u);             // looping
    put16(c0 + 190, 0x1234u);
    run_frame(out);
    CHECK(get32dsp(write_region() + SOURCE_STATUS + 4u) == 159u);

    // Overwrite tail [159..199] in guest RAM BEFORE Frame 2 (simulating CPU audio ring refill).
    for (int i = 159; i < 200; i++) {
        ring[i * 2] = 7000;
        ring[i * 2 + 1] = -7000;
    }
    begin_next_region();
    run_frame(out);
    // out[0] = sample 158 (1000, -1000); out[1..41] = refreshed tail samples 159..199 (7000, -7000);
    // out[42..159] = wrapped head samples 0..117 (1000, -1000), ZERO silent dropout!
    CHECK(out[0] == 1000 && out[1] == -1000);
    CHECK(out[2] == 7000 && out[3] == -7000);
    CHECK(out[82] == 7000 && out[83] == -7000);
    CHECK(out[84] == 1000 && out[85] == -1000);
    CHECK(out[318] == 1000 && out[319] == -1000);
    CHECK(get32dsp(write_region() + SOURCE_STATUS + 4u) == 119u);
    CHECK(get16(write_region() + SOURCE_STATUS + 8u) == 0x1234u);

    // Part C: High rate (16x) followed by sudden drop to 1x on a large looping mono PCM16 buffer,
    // plus D_PARTIAL_EMBEDDED keeping window bounded, plus 1-sample looping buffer (no infinite loop).
    constexpr uint32_t PADDR_MONO = 0x20040000u;
    constexpr uint32_t VADDR_MONO = mem::LINEAR_BASE + 0x40000u;
    mem::commit(VADDR_MONO, 32 * mem::PAGE); // 131072 bytes = 65536 mono samples
    auto *mono = reinterpret_cast<int16_t *>(mem::ptr(VADDR_MONO));
    for (int i = 0; i < 65536; i++) mono[i] = int16_t((i % 20000) - 10000);

    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 16.0f); // max pitch: ends Frame 1 with fpos_whole == 16
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR_MONO);
    put32dsp(c0 + 176, 65536u);
    put16(c0 + 180, (1u << 2) | 1u); // PCM16 mono
    put16(c0 + 188, 2u);             // looping
    put16(c0 + 190, 0x0001u);
    run_frame(out);
    uint32_t sn1 = get32dsp(write_region() + SOURCE_STATUS + 4u);
    CHECK(sn1 == 159u * 16u);
    CHECK(audio::voice_debug_stats(0).samples_size <= 2600u);

    // Suddenly drop rate from 16.0 to 1.0 while fpos_whole is 16 -> MUST advance cleanly without wrapping early!
    r = begin_next_region();
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RATE);
    putf32(c0 + 52, 1.0f);
    run_frame(out);
    uint32_t sn2 = get32dsp(write_region() + SOURCE_STATUS + 4u);
    CHECK(sn2 == sn1 + 16u + 159u);

    // D_PARTIAL_EMBEDDED on looping PCM16 keeps bounded window
    r = begin_next_region();
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_PARTIAL_EMBEDDED);
    put32dsp(c0 + 176, 65536u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 2u);
    run_frame(out);
    CHECK(audio::voice_debug_stats(0).samples_size <= 200u);

    // 1-sample looping PCM16 buffer (stress loop wrap every sample)
    mono[0] = 4321;
    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR_MONO);
    put32dsp(c0 + 176, 1u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 2u);
    put16(c0 + 190, 0x0009u);
    run_frame(out);
    begin_next_region();
    run_frame(out);
    for (int i = 0; i < audio::SAMPLES_PER_FRAME * 2; i++) CHECK(out[i] == 4321);
}

// ---- Test 2: Steep-delta linear & 4-tap interpolation without delta-clamp distortion ----

// A ring the game stops refilling (a slow frame): its last lap is not heard again and again. A loop that never
// changes goes on, and so does the ring once it is refilled.
void test_stale_ring_is_silent() {
    constexpr uint32_t PADDR = 0x20030000u, VADDR = mem::LINEAR_BASE + 0x30000u;
    constexpr int RING = 1920, LAP = RING / audio::SAMPLES_PER_FRAME;
    mem::commit(VADDR, 4 * mem::PAGE);
    auto *ring = reinterpret_cast<int16_t *>(mem::ptr(VADDR));
    int16_t out[audio::SAMPLES_PER_FRAME * 2];
    const auto fill = [&](int lap) {
        for (int i = 0; i < RING; i++) ring[i] = int16_t(500 + (i * 37 + lap * 911) % 9000);
    };
    const auto loudest = [&] {
        int most = 0;
        for (int16_t v : out) most = std::max(most, std::abs(int(v)));
        return most;
    };
    reset_dsp_ram();
    fill(0);
    const uint32_t r = begin_next_region(), c = r + SOURCE_CONFIG;
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    put32(c, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c, 0, 1.0f, 1.0f);
    putf32(c + 52, 1.0f);
    mem::ptr(c + 160)[0] = 1;
    put32dsp(c + 172, PADDR);
    put32dsp(c + 176, RING);
    put16(c + 180, (1u << 2) | 1u); // PCM16 mono
    put16(c + 188, 2u);             // looping
    put16(c + 190, 1u);
    run_frame(out);
    const auto laps = [&](int frames, bool sound) {
        for (int i = 0; i < frames; i++) {
            begin_next_region();
            run_frame(out);
            CHECK((loudest() > 400) == sound);
        }
    };
    laps(3 * LAP, true); // the same lap from the start: a loop of its own
    fill(1);
    laps(LAP - 1, true);
    begin_next_region(), run_frame(out); // the lap ends within this one
    begin_next_region(), run_frame(out); // it fades here
    laps(2 * LAP, false);
    fill(2);
    laps(LAP - 1, true);
}

void test_steep_delta_no_clamp_distortion() {
    constexpr uint32_t PADDR = 0x20080000u;
    constexpr uint32_t VADDR = mem::LINEAR_BASE + 0x80000u;
    mem::commit(VADDR, 2 * mem::PAGE);
    auto *pcm = reinterpret_cast<int16_t *>(mem::ptr(VADDR));
    for (int i = 0; i < 256; i++) pcm[i] = (i & 1) ? 30000 : -30000;

    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    reset_dsp_ram();
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    uint32_t c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_INTERP | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 0.5f); // hits exact frac = 0.0 and frac = 0.5 alternately
    mem::ptr(c0 + 56)[0] = 1; // Linear
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR);
    put32dsp(c0 + 176, 256u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 2u);
    put16(c0 + 190, 1u);
    run_frame(out); // frame 1: gain ramp 0 -> 1
    begin_next_region();
    run_frame(out); // frame 2: steady gain = 1.0

    for (int i = 0; i < audio::SAMPLES_PER_FRAME; i++) {
        int16_t v = out[i * 2];
        CHECK(out[i * 2 + 1] == v);
        if ((i & 1) == 1) {
            // Exact midpoint between -30000 and +30000 MUST be 0 (not +/-13617)!
            CHECK(v == 0);
        } else {
            CHECK(v == 30000 || v == -30000);
        }
    }

    // Extreme int16 range (-32768 <-> +32767) at rate = 0.5f: no signed overflow or wrap!
    for (int i = 0; i < 256; i++) pcm[i] = (i & 1) ? 32767 : -32768;
    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_INTERP | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 0.5f);
    mem::ptr(c0 + 56)[0] = 1; // Linear
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR);
    put32dsp(c0 + 176, 256u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 2u);
    put16(c0 + 190, 2u);
    run_frame(out);
    begin_next_region();
    run_frame(out);
    for (int i = 0; i < audio::SAMPLES_PER_FRAME; i++) {
        if ((i & 1) == 1) {
            CHECK(out[i * 2] >= -2 && out[i * 2] <= 2);
        } else {
            CHECK(out[i * 2] == 32767 || out[i * 2] == -32768);
        }
    }

    // Symmetric step (-30000, -30000, +30000, +30000) with 4-tap Catmull-Rom (interp == 0) at rate = 0.5f:
    for (int i = 0; i < 256; i++) pcm[i] = ((i / 2) & 1) ? 30000 : -30000;
    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_INTERP | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 0.5f);
    mem::ptr(c0 + 56)[0] = 0; // 4-tap Catmull-Rom
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR);
    put32dsp(c0 + 176, 256u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 2u);
    put16(c0 + 190, 3u);
    run_frame(out);
    begin_next_region();
    run_frame(out);
    int zero_crossings = 0;
    for (int i = 0; i < audio::SAMPLES_PER_FRAME; i++) {
        if (out[i * 2] == 0) zero_crossings++;
    }
    CHECK(zero_crossings == 40); // one exact midpoint crossing every 4 output samples
}

// ---- Test 3: 4-tap Catmull-Rom smoothness vs linear & nearest + boundary safety ----

void test_catmull_rom_4tap_smoothness_and_bounds() {
    constexpr uint32_t PADDR = 0x20090000u;
    constexpr uint32_t VADDR = mem::LINEAR_BASE + 0x90000u;
    mem::commit(VADDR, 4 * mem::PAGE);
    auto *sine = reinterpret_cast<int16_t *>(mem::ptr(VADDR));
    constexpr int N = 4096;
    constexpr double kTwoPi = 6.28318530717958647692;
    constexpr double kFreqCyclesPerSample = 0.06; // ~1.96 kHz at 32.728 kHz
    constexpr double kAmp = 24000.0;
    for (int i = 0; i < N; i++) sine[i] = int16_t(std::lround(kAmp * std::sin(kTwoPi * kFreqCyclesPerSample * i)));

    auto measure_rms = [&](uint8_t interp_mode, float rate) -> double {
        reset_dsp_ram();
        int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
        uint32_t r = begin_next_region();
        set_mixer(r, 1.0f, 0.0f, 0.0f);
        uint32_t c0 = r + SOURCE_CONFIG;
        put32(c0 + 0, D_RESET | D_ENABLE | D_INTERP | D_RATE | D_GAIN0 | D_EMBEDDED);
        set_voice_gain(c0, 0, 1.0f, 1.0f);
        putf32(c0 + 52, rate);
        mem::ptr(c0 + 56)[0] = interp_mode;
        mem::ptr(c0 + 160)[0] = 1;
        put32dsp(c0 + 172, PADDR);
        put32dsp(c0 + 176, N);
        put16(c0 + 180, (1u << 2) | 1u);
        put16(c0 + 188, 0u);
        put16(c0 + 190, 1u);

        constexpr uint64_t ONE = 1ull << 24;
        uint64_t step = uint64_t(double(rate) * double(ONE));
        double sum_sq = 0.0;
        int count = 0;
        for (int f = 0; f < 6; f++) {
            if (f > 0) begin_next_region();
            run_frame(out);
            if (f >= 2) { // skip initial history lead-in and frame 0 gain ramp
                for (int s = 0; s < audio::SAMPLES_PER_FRAME; s++) {
                    int total_idx = f * audio::SAMPLES_PER_FRAME + s;
                    // Resampler starts with 2-sample history (xn2, xn1) before samples[0]
                    double src_pos = double(uint64_t(total_idx) * step) / double(ONE) - 2.0;
                    double expected = kAmp * std::sin(kTwoPi * kFreqCyclesPerSample * src_pos);
                    double err = double(out[s * 2]) - expected;
                    sum_sq += err * err;
                    count++;
                }
            }
        }
        return std::sqrt(sum_sq / double(count));
    };

    for (float rate : {0.73f, 1.37f}) {
        double rms_catmull = measure_rms(0, rate);
        double rms_linear = measure_rms(1, rate);
        double rms_nearest = measure_rms(2, rate);
        // 4-tap Catmull-Rom must dramatically outperform linear interpolation on smooth audio!
        CHECK(rms_catmull < rms_linear * 0.25);
        CHECK(rms_linear < rms_nearest * 0.25);
    }

    // Constant DC signal at fractional rate with Catmull-Rom MUST have zero DC drift
    for (int i = 0; i < 1024; i++) sine[i] = 12345;
    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    uint32_t c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_INTERP | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 0.73f);
    mem::ptr(c0 + 56)[0] = 0;
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR);
    put32dsp(c0 + 176, 1024u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 0u);
    put16(c0 + 190, 1u);
    run_frame(out);
    begin_next_region();
    run_frame(out);
    for (int i = 0; i < audio::SAMPLES_PER_FRAME * 2; i++) CHECK(out[i] == 12345);

    // Tiny buffers (1, 2, 3 samples) at fractional rates and extreme rate=16.0: safe boundary handling
    for (uint32_t len : {1u, 2u, 3u}) {
        for (float rate : {0.1f, 0.73f, 16.0f}) {
            reset_dsp_ram();
            r = begin_next_region();
            set_mixer(r, 1.0f, 0.0f, 0.0f);
            c0 = r + SOURCE_CONFIG;
            put32(c0 + 0, D_RESET | D_ENABLE | D_INTERP | D_RATE | D_GAIN0 | D_EMBEDDED);
            set_voice_gain(c0, 0, 1.0f, 1.0f);
            putf32(c0 + 52, rate);
            mem::ptr(c0 + 56)[0] = 0;
            mem::ptr(c0 + 160)[0] = 1;
            put32dsp(c0 + 172, PADDR);
            put32dsp(c0 + 176, len);
            put16(c0 + 180, (1u << 2) | 1u);
            put16(c0 + 188, 0u);
            put16(c0 + 190, 1u);
            run_frame(out);
        }
    }
}

// ---- Test 4: int32 bus summing without premature clipping ----

void test_bus_summing_no_premature_clipping() {
    constexpr uint32_t PADDR_A = 0x200A0000u;
    constexpr uint32_t PADDR_B = 0x200A1000u;
    constexpr uint32_t PADDR_C = 0x200A2000u;
    mem::commit(mem::LINEAR_BASE + 0xA0000u, 4 * mem::PAGE);
    auto *buf_a = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0xA0000u));
    auto *buf_b = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0xA1000u));
    auto *buf_c = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0xA2000u));
    for (int i = 0; i < 640; i++) {
        buf_a[i * 2] = 30000;
        buf_a[i * 2 + 1] = -30000;
        buf_b[i * 2] = 10000;
        buf_b[i * 2 + 1] = -10000;
        buf_c[i * 2] = -15000;
        buf_c[i * 2 + 1] = 15000;
    }

    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 1.0f, 1.0f, 1, false, false);

    auto setup_voice = [&](int idx, uint32_t paddr, int bus) {
        uint32_t cv = r + SOURCE_CONFIG + uint32_t(idx) * SOURCE_CONFIG_SIZE;
        put32(cv + 0, D_RESET | D_ENABLE | D_RATE | (D_GAIN0 << bus) | D_EMBEDDED);
        set_voice_gain(cv, bus, 1.0f, 1.0f);
        putf32(cv + 52, 1.0f);
        mem::ptr(cv + 160)[0] = 1;
        put32dsp(cv + 172, paddr);
        put32dsp(cv + 176, 640u);
        put16(cv + 180, (1u << 2) | 2u);
        put16(cv + 188, 2u);
        put16(cv + 190, uint16_t(idx + 1));
    };
    setup_voice(0, PADDR_A, 0); // Main: (+30000, -30000)
    setup_voice(1, PADDR_B, 1); // Aux0: (+10000, -10000)
    setup_voice(2, PADDR_C, 2); // Aux1: (-15000, +15000)

    run_frame(out); // frame 1 ramps gains 0 -> 1
    begin_next_region();
    run_frame(out); // frame 2 steady gains
    // True int32 sum before final clamp: L = 30000 + 10000 - 15000 = +25000, R = -30000 - 10000 + 15000 = -25000.
    // Old per-bus clamp16 clipped L at +32767 on bus 1, yielding +17767!
    for (int i = 0; i < audio::SAMPLES_PER_FRAME; i++) {
        CHECK(out[i * 2] == 25000);
        CHECK(out[i * 2 + 1] == -25000);
    }

    // Mono output_format == 0: two +20000 voices on main (+40000) + -15000 on aux0 -> exact +25000
    for (int i = 0; i < 640; i++) {
        buf_a[i * 2] = 20000;
        buf_a[i * 2 + 1] = 20000;
        buf_b[i * 2] = -15000;
        buf_b[i * 2 + 1] = -15000;
    }
    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 1.0f, 0.0f, 0, false, false);
    setup_voice(0, PADDR_A, 0);
    setup_voice(1, PADDR_A, 0);
    setup_voice(2, PADDR_B, 1);
    run_frame(out);
    begin_next_region();
    run_frame(out);
    for (int i = 0; i < audio::SAMPLES_PER_FRAME * 2; i++) CHECK(out[i] == 25000);

    // Genuine overflow still saturates cleanly to +32767 / -32768
    for (int i = 0; i < 640; i++) {
        buf_a[i * 2] = 30000;
        buf_a[i * 2 + 1] = -30000;
        buf_b[i * 2] = 20000;
        buf_b[i * 2 + 1] = -20000;
    }
    reset_dsp_ram();
    r = begin_next_region();
    set_mixer(r, 1.0f, 1.0f, 0.0f, 1, false, false);
    setup_voice(0, PADDR_A, 0);
    setup_voice(1, PADDR_B, 1);
    run_frame(out);
    begin_next_region();
    run_frame(out);
    for (int i = 0; i < audio::SAMPLES_PER_FRAME; i++) {
        CHECK(out[i * 2] == 32767);
        CHECK(out[i * 2 + 1] == -32768);
    }

    // The game's soft clipping (mode 1): the same peak is bent below the limit, a sound that fits is left alone
    int16_t last = 0;
    for (int level : {5000, 12288, 12300, 13000, 16000, 20000, 30000}) { // twice this, from two buses
        for (int i = 0; i < 640; i++) {
            buf_a[i * 2] = buf_b[i * 2] = int16_t(level);
            buf_a[i * 2 + 1] = buf_b[i * 2 + 1] = int16_t(-level);
        }
        reset_dsp_ram();
        r = begin_next_region();
        set_mixer(r, 1.0f, 1.0f, 0.0f, 1, false, false);
        uint32_t dirty;
        std::memcpy(&dirty, mem::ptr(r + DSP_CONFIG), 4);
        put32(r + DSP_CONFIG, dirty | (1u << 27));
        put16(r + DSP_CONFIG + 24, 1);
        setup_voice(0, PADDR_A, 0);
        setup_voice(1, PADDR_B, 1);
        run_frame(out);
        begin_next_region();
        run_frame(out);
        if (level <= 12288) CHECK(out[0] == 2 * level);
        CHECK(out[0] > last && out[0] <= 2 * level && out[0] < 32767); // louder stays louder, never flat
        CHECK(out[1] == -out[0]);
        last = out[0];
    }
}

// ---- Test 5: Zero-gain aux skip & smooth ramp to/from zero ----

void test_zero_gain_aux_skip_and_ramp() {
    constexpr uint32_t PADDR = 0x200B0000u;
    mem::commit(mem::LINEAR_BASE + 0xB0000u, 2 * mem::PAGE);
    auto *pcm = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0xB0000u));
    for (int i = 0; i < 640; i++) pcm[i] = 5000;

    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f, 1, true, true); // aux 0 & 1 exported to INTERMEDIATE
    uint32_t c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_GAIN1 | D_GAIN2 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    set_voice_gain(c0, 1, 0.0f, 0.0f);
    set_voice_gain(c0, 2, 0.0f, 0.0f);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR);
    put32dsp(c0 + 176, 640u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 2u);
    put16(c0 + 190, 1u);

    auto read_aux_sample = [](uint32_t wreg, int aux_idx, int ch, int s) -> int32_t {
        uint32_t base = INTERMEDIATE + uint32_t(aux_idx) * 4u * audio::SAMPLES_PER_FRAME * 4u;
        const uint32_t addr = wreg + base + uint32_t(ch * audio::SAMPLES_PER_FRAME + s) * 4u;
        return int32_t(get16(addr) | (uint32_t(get16(addr + 2)) << 16));
    };

    // Frame 1 & Frame 2: bus 0 active, bus 1 & 2 zero -> aux outputs MUST be strictly 0
    run_frame(out);
    begin_next_region();
    run_frame(out);
    CHECK(out[0] == 5000 && out[318] == 5000);
    for (int s = 0; s < audio::SAMPLES_PER_FRAME; s++) {
        CHECK(read_aux_sample(write_region(), 0, 0, s) == 0);
        CHECK(read_aux_sample(write_region(), 1, 0, s) == 0);
    }

    // Frame 3: ramp aux0 gain from 0.0 -> 1.0 -> ramps smoothly from 0 to 5000
    r = begin_next_region();
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_GAIN1);
    set_voice_gain(c0, 1, 1.0f, 1.0f);
    run_frame(out);
    CHECK(read_aux_sample(write_region(), 0, 0, 0) == 0);
    CHECK(read_aux_sample(write_region(), 0, 0, 80) > 2400 && read_aux_sample(write_region(), 0, 0, 80) < 2600);
    CHECK(read_aux_sample(write_region(), 0, 0, 159) == 5000);

    // Frame 4: ramp aux0 gain from 1.0 -> 0.0 -> ramps smoothly down from 5000 to 0
    r = begin_next_region();
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_GAIN1);
    set_voice_gain(c0, 1, 0.0f, 0.0f);
    run_frame(out);
    CHECK(read_aux_sample(write_region(), 0, 0, 0) == 5000);
    CHECK(read_aux_sample(write_region(), 0, 0, 159) == 0);

    // Frame 5: steady zero aux0 gain -> early-out leaves aux0 strictly 0
    begin_next_region();
    run_frame(out);
    for (int s = 0; s < audio::SAMPLES_PER_FRAME; s++)
        CHECK(read_aux_sample(write_region(), 0, 0, s) == 0);
}

// The auxiliary PCM32 samples are native little-endian, unlike the DSP buffer addresses.
void test_aux_return_little_endian() {
    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    const uint32_t r = begin_next_region();
    set_mixer(r, 0.0f, 1.0f, 1.0f, 1, true, true);
    const int32_t values[2][4] = {{1000, -1000, 250, -250}, {100, -100, 50, -50}};
    for (int bus = 0; bus < 2; bus++) {
        for (int ch = 0; ch < 4; ch++) {
            for (int n = 0; n < audio::SAMPLES_PER_FRAME; n++) {
                const uint32_t addr = r + INTERMEDIATE + ((bus * 4 + ch) * audio::SAMPLES_PER_FRAME + n) * 4u;
                const uint32_t v = uint32_t(values[bus][ch]);
                // Encode the bytes explicitly, independent of host endianness and the runtime helper.
                auto *bytes = mem::ptr(addr);
                for (int i = 0; i < 4; i++) bytes[i] = uint8_t(v >> (8 * i));
            }
        }
    }
    run_frame(out);
    for (int n = 0; n < audio::SAMPLES_PER_FRAME; n++) {
        CHECK(out[n * 2] == 1400);
        CHECK(out[n * 2 + 1] == -1400);
    }
}

// ---- Test 6: In-place voice reset preserves vector capacity (no heap churn on SFX reuse) ----

void test_voice_reset_preserves_capacity() {
    constexpr uint32_t PADDR = 0x200C0000u;
    mem::commit(mem::LINEAR_BASE + 0xC0000u, 4 * mem::PAGE);
    auto *pcm = reinterpret_cast<int16_t *>(mem::ptr(mem::LINEAR_BASE + 0xC0000u));
    for (int i = 0; i < 2048; i++) pcm[i] = 3333;

    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    uint32_t c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_QUEUE | D_FORMAT | D_MONO_STEREO);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put16(c0 + 180, (1u << 2) | 1u); // PCM16 mono
    put16(c0 + 74, 0x3u);            // 2 queued buffers
    for (int i = 0; i < 2; i++) {
        uint32_t b = c0 + 76u + uint32_t(i) * 20u;
        put32dsp(b + 0, PADDR);
        put32dsp(b + 4, 2048u);
        put16(b + 16, uint16_t(i + 1));
    }
    run_frame(out);

    auto before_reset = audio::voice_debug_stats(0);
    CHECK(before_reset.samples_size == 2048u);
    CHECK(before_reset.samples_capacity >= 2048u);
    CHECK(before_reset.queue_size == 1u);
    CHECK(before_reset.queue_capacity >= 2u);

    // Trigger D_RESET on voice 0 without re-enabling
    r = begin_next_region();
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET);
    run_frame(out);

    auto after_reset = audio::voice_debug_stats(0);
    CHECK(after_reset.samples_size == 0u);
    CHECK(after_reset.queue_size == 0u);
    CHECK(after_reset.samples_capacity == before_reset.samples_capacity);
    CHECK(after_reset.queue_capacity == before_reset.queue_capacity);
    // Voice is disabled and silent after reset
    CHECK(mem::ptr(write_region() + SOURCE_STATUS)[0] == 0);
    for (int i = 0; i < audio::SAMPLES_PER_FRAME * 2; i++) CHECK(out[i] == 0);

    // Re-trigger with a smaller 1024-sample SFX -> reuses preserved capacity with zero growth!
    for (int i = 0; i < 1024; i++) pcm[i] = -2222;
    r = begin_next_region();
    c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_EMBEDDED);
    set_voice_gain(c0, 0, 1.0f, 1.0f);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put32dsp(c0 + 172, PADDR);
    put32dsp(c0 + 176, 1024u);
    put16(c0 + 180, (1u << 2) | 1u);
    put16(c0 + 188, 0u);
    put16(c0 + 190, 99u);
    run_frame(out);
    auto reused = audio::voice_debug_stats(0);
    CHECK(reused.samples_size == 1024u);
    CHECK(reused.samples_capacity == before_reset.samples_capacity);
    CHECK(reused.queue_capacity == before_reset.queue_capacity);
    CHECK(out[318] == -2222);
}

// ---- Test 7: dsp::DSP poll period reduction, immediate waiting wakeup, and 0x0018/0x0019/0x001C ----

void test_dsp_service_poll_wakeup_and_commands() {
    g_periodic.clear();
    g_play_audio_calls = 0;
    g_play_audio_unlocked = false;
    g_restart_calls = 0;
    g_fade_out_calls = 0;

    hle::register_dsp();
    auto dsp = hle::get_service("dsp::DSP");
    CHECK(dsp != nullptr);

    auto irq_ev = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "DSP pipe");
    kernel::Handle irq_h = kernel::add_handle(irq_ev);
    g_test_ticks = kernel::ns_to_ticks(1'000'000'000ull);
    uint32_t out[64]{};
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x0015u << 16) | (2u << 6) | 2u, 2u, 2u, 0u, irq_h}, out, &lk) == kernel::RESULT_OK);
    }

    // Periodic poll interval MUST be FRAME_NS / 2 (~2.44 ms / 409 Hz), not FRAME_NS / 8 (1.6 kHz)
    constexpr uint64_t FRAME_NS = uint64_t(audio::SAMPLES_PER_FRAME) * 1000000000ull / audio::SAMPLE_RATE;
    CHECK(g_periodic.size() == 1);
    CHECK(g_periodic[0].first == FRAME_NS / 2);
    auto dsp_pump = g_periodic[0].second;

    // Test 0x0007 SetSemaphore, 0x0018 GetSemaphore, 0x0019 ClearSemaphore
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x0018u << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
        CHECK(run_ipc(*dsp, {(0x0007u << 16) | (1u << 6), 0xA55Au}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x0018u << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0xA55Au);
        CHECK(run_ipc(*dsp, {(0x0019u << 16) | (1u << 6), 0x0550u}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x0018u << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0xA00Au);
        CHECK(run_ipc(*dsp, {(0x0019u << 16) | (1u << 6), 0xFFFFu}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x0018u << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
    }

    // Test 0x001C SetHeadphoneStatus and 0x001F GetHeadphoneStatus
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x001Fu << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
        CHECK(run_ipc(*dsp, {(0x001Cu << 16) | (1u << 6), 1u}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x001Fu << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 1u);
        CHECK(run_ipc(*dsp, {(0x001Cu << 16) | (1u << 6), 0u}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x001Fu << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
    }

    // Initialize audio pipe (state=0)
    constexpr uint32_t SCRATCH = 0x10040000u;
    mem::commit(SCRATCH, mem::PAGE);
    mem::ptr(SCRATCH)[0] = 0; // initialize
    put16(REGION0 + FRAME_COUNTER, 0u);
    put16(REGION1 + FRAME_COUNTER, 0u);
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x000Du << 16) | (2u << 6) | 2u, 2u, 1u, 0u, SCRATCH}, out, &lk) == kernel::RESULT_OK);
    }
    CHECK(g_restart_calls == 1);
    CHECK(irq_ev->signaled);
    irq_ev->clear();

    // Advance clock by 1 full frame WITHOUT answering (FRAME_COUNTER unchanged) -> pump parks in waiting == true
    g_test_ticks += kernel::ns_to_ticks(FRAME_NS + 100'000ull);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(g_play_audio_calls == 0);
    CHECK(!irq_ev->signaled);

    // Game answers by incrementing FRAME_COUNTER and calling 0x0013 FlushDataCache ->
    // MUST wake and pump IMMEDIATELY without waiting for the next periodic poll!
    put16(REGION1 + FRAME_COUNTER, 1u);
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x0013u << 16) | (2u << 6), 0x14000000u, 0x1000u}, out, &lk) == kernel::RESULT_OK);
        CHECK(lk.owns_lock());
    }
    CHECK(g_play_audio_calls == 1);
    CHECK(g_play_audio_unlocked);
    CHECK(irq_ev->signaled);
    irq_ev->clear();

    // WriteProcessPipe(state=2 wakeup) signals immediately and resets stale waiting state cleanly
    mem::ptr(SCRATCH)[0] = 2;
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x000Du << 16) | (2u << 6) | 2u, 2u, 1u, 0u, SCRATCH}, out, &lk) == kernel::RESULT_OK);
    }
    CHECK(g_restart_calls == 2);
    CHECK(irq_ev->signaled);
    irq_ev->clear();

    // During a loading stall (no FRAME_COUNTER increment), MAX_WAIT (6 * FRAME_NS = ~29.3 ms)
    // MUST enter free_running well before AudioPacer's 50-67 ms queue drains and pump all owed
    // frames without losing audio time to MAX_OWED clamping.
    g_play_audio_calls = 0;
    // Frame 1 sets wait_start; frames 2..6 accumulate 5 * FRAME_NS of wait (< MAX_WAIT = 6 * FRAME_NS).
    for (int i = 0; i < 6; i++) {
        g_test_ticks += kernel::ns_to_ticks(FRAME_NS + 10'000ull);
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(g_play_audio_calls == 0);
    // Frame 7 reaches 6 * FRAME_NS elapsed since wait_start (~34.2 ms total, still < 50 ms
    // low-latency queue): free_running fires and catches up all 7 owed frames (< MAX_OWED = 8).
    g_test_ticks += kernel::ns_to_ticks(FRAME_NS + 100'000ull);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(g_play_audio_calls == 7);
    CHECK(irq_ev->signaled);
    irq_ev->clear();

    // Once the game answers again, free_running disengages cleanly and returns to synchronized wait.
    put16(REGION0 + FRAME_COUNTER, 2u);
    g_test_ticks += kernel::ns_to_ticks(FRAME_NS + 100'000ull);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(g_play_audio_calls == 8);
    // Next frame without a new answer parks back in waiting == true (not stuck in free_running).
    g_test_ticks += kernel::ns_to_ticks(FRAME_NS + 100'000ull);
    {
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    CHECK(g_play_audio_calls == 8);

    // Slow-answering sound thread (e.g. answering every 2 * FRAME_NS < MAX_WAIT during boot load):
    // once owed_ns reaches MAX_OWED (8 * FRAME_NS), Dsp::pump() MUST emit safety frames so
    // real-time audio never stalls below 100% rate.
    const int calls_before_slow = g_play_audio_calls;
    uint16_t slow_fc = 2u;
    for (int step = 0; step < 12; step++) {
        g_test_ticks += kernel::ns_to_ticks(2 * FRAME_NS);
        slow_fc++;
        put16((slow_fc & 1u) ? (REGION1 + FRAME_COUNTER) : (REGION0 + FRAME_COUNTER), slow_fc);
        std::unique_lock lk(kernel::k().lock);
        dsp_pump();
    }
    // 12 steps * 2 FRAME_NS = 24 frames elapsed; with MAX_OWED = 8, at least 16 frames must be emitted
    // (previously clamped to only 12 frames = 50% speed!).
    CHECK(g_play_audio_calls - calls_before_slow >= 16);

    // UnloadComponent resets semaphore state cleanly
    {
        std::unique_lock lk(kernel::k().lock);
        CHECK(run_ipc(*dsp, {(0x0007u << 16) | (1u << 6), 0x1234u}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x0012u << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(run_ipc(*dsp, {(0x0018u << 16)}, out, &lk) == kernel::RESULT_OK);
        CHECK(out[2] == 0u);
    }
    CHECK(g_fade_out_calls == 1);
}

// ---- A buffer's start is said until the game has read it: late, it misses a frame's status ----

void test_buffer_update_waits_for_the_game() {
    constexpr uint32_t PADDR = 0x200D0000u;
    mem::commit(mem::LINEAR_BASE + 0xD0000u, 4 * mem::PAGE);
    reset_dsp_ram();
    int16_t out[audio::SAMPLES_PER_FRAME * 2]{};
    uint32_t r = begin_next_region();
    set_mixer(r, 1.0f, 0.0f, 0.0f);
    uint32_t c0 = r + SOURCE_CONFIG;
    put32(c0 + 0, D_RESET | D_ENABLE | D_RATE | D_GAIN0 | D_QUEUE | D_FORMAT | D_MONO_STEREO);
    putf32(c0 + 52, 1.0f);
    mem::ptr(c0 + 160)[0] = 1;
    put16(c0 + 180, (1u << 2) | 1u); // PCM16 mono
    put16(c0 + 74, 0x3u);            // two buffers, of four frames and of many
    for (int i = 0; i < 2; i++) {
        uint32_t b = c0 + 76u + uint32_t(i) * 20u;
        put32dsp(b + 0, PADDR);
        put32dsp(b + 4, i ? 4096u : 640u);
        put16(b + 16, uint16_t(i + 1));
    }
    const auto update = [] { return mem::ptr(write_region() + SOURCE_STATUS)[1]; };
    const auto playing = [] { return get16(write_region() + SOURCE_STATUS + 8u); };

    run_frame(out); // the first buffer starts
    CHECK(update() == 1 && playing() == 1);
    begin_next_region(); // the game answers at once: said once, as on the console
    run_frame(out);
    CHECK(update() == 0);

    for (int f = 0; f < 8 && playing() == 1; f++) run_frame(out); // the game is late while the second one starts
    CHECK(playing() == 2 && update() == 1);
    for (int f = 0; f < 4; f++) {
        run_frame(out);
        CHECK(update() == 1); // still said: nobody has read it
    }
    // answers that may have been under way since before, or come from a signal kept since, are not enough
    for (int f = 0; f < 2; f++) {
        begin_next_region();
        run_frame(out);
        CHECK(update() == 1);
    }
    begin_next_region();
    run_frame(out);
    CHECK(update() == 0 && playing() == 2);
}

} // namespace

int main() {
    mem::init();
    mem::commit(0x1FF00000u, 0x80000u);

    test_bounded_pcm16_streaming_and_wrap();
    test_stale_ring_is_silent();
    test_steep_delta_no_clamp_distortion();
    test_catmull_rom_4tap_smoothness_and_bounds();
    test_bus_summing_no_premature_clipping();
    test_zero_gain_aux_skip_and_ramp();
    test_aux_return_little_endian();
    test_voice_reset_preserves_capacity();
    test_buffer_update_waits_for_the_game();
    test_dsp_service_poll_wakeup_and_commands();

    std::printf("test_dsp_hle: all checks passed\n");
    return 0;
}
