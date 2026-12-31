// dsp::DSP: the audio DSP service: component loading, interrupt events, pipes, and the audio
// frame clock. Each frame the firmware HLE in audio/ mixes the game's voices and outputs them.
#include "service.h"

#include "audio/dsp_hle.h"
#include "audio/weather_heard.h"
#include "frontend/frontend.h"
#include "log.h"
#include "memory.h"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>

namespace hle {
namespace {

constexpr uint32_t DSP_RAM = 0x1FF00000;
constexpr uint32_t DSP_RAM_SIZE = 0x80000;
constexpr uint64_t FRAME_NS = uint64_t(audio::SAMPLES_PER_FRAME) * 1000000000ull / audio::SAMPLE_RATE;
constexpr uint32_t PIPE_AUDIO = 2;

// DSP word addresses of the shared structures, as the DSP firmware reports them on initialization:
// frame counter, source configurations, source statuses, ADPCM coefficients, DSP configuration,
// DSP status, final samples, intermediate mix, compressor, debug, and five unknown blocks
constexpr uint16_t STRUCT_ADDRESSES[15] = {0xBFFF, 0x9E92, 0x8680, 0xA792, 0x9430, 0x8400, 0x8540, 0x9492,
                                           0x8710, 0x8410, 0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C};

struct Dsp : Service {
    std::shared_ptr<kernel::Event> semaphore_event =
        std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "DSP semaphore");
    std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<kernel::Event>> interrupts; // (type, channel)
    std::map<uint32_t, std::deque<uint8_t>> pipes;                                       // DSP -> app data
    bool running = false, clock_started = false;
    bool pumping = false;
    uint16_t semaphore = 0;
    uint16_t semaphore_mask = 0;
    uint8_t headphone_status = 0;
    std::condition_variable pump_cv;
    std::array<int16_t, audio::SAMPLES_PER_FRAME * 2> mix_out{};

    Dsp() : Service("dsp::DSP") {}

    void state(state::Io &io) override {
        kernel::ref(io, semaphore_event);
        uint32_t n = uint32_t(interrupts.size());
        io.value(n);
        if (io.saving()) {
            for (auto &[key, ev] : interrupts) {
                uint32_t type = key.first, channel = key.second;
                io.value(type);
                io.value(channel);
                auto e = ev;
                kernel::ref(io, e);
            }
        } else {
            interrupts.clear();
            for (uint32_t i = 0; i < n && io.ok(); i++) {
                uint32_t type = 0, channel = 0;
                io.value(type);
                io.value(channel);
                std::shared_ptr<kernel::Event> e;
                kernel::ref(io, e);
                interrupts[{type, channel}] = e;
            }
        }
        n = uint32_t(pipes.size());
        io.value(n);
        if (io.saving()) {
            for (auto &[id, pipe] : pipes) {
                uint32_t i = id;
                io.value(i);
                io.deque(pipe);
            }
        } else {
            pipes.clear();
            for (uint32_t i = 0; i < n && io.ok(); i++) {
                uint32_t id = 0;
                io.value(id);
                io.deque(pipes[id]);
            }
        }
        io.flag(running);
        bool was = clock_started;
        io.flag(clock_started);
        io.value(semaphore);
        io.value(semaphore_mask);
        io.value(headphone_status);
        io.value(last_pump);
        io.value(wait_start);
        io.value(stats_start);
        io.value(owed_ns);
        io.flag(waiting);
        io.flag(free_running);
        if (io.saving() && pumping) io.fail("the DSP is mixing");
        audio::state(io);
        if (io.loading() && io.ok() && clock_started && !was) {
            clock_started = false;
            uint64_t keep_last = last_pump, keep_stats = stats_start;
            start_clock(); // its timer, which the kernel's part of the savestate schedules
            last_pump = keep_last, stats_start = keep_stats;
        }
    }

    void signal(uint32_t type, uint32_t channel) {
        auto it = interrupts.find({type, channel});
        if (it != interrupts.end() && it->second) it->second->signal();
    }

    // The audio frame clock. The game mixes its music, effects and voices on the CPU into a short
    // ring that the DSP plays (Inazuma Eleven 3: 1920 samples, 12 frames). Each frame interrupt
    // wakes its sound thread, which answers by writing the next frame (a new frame counter). On
    // the console it always answers before the next frame; here it is a host thread that may
    // wait for the one running, and when two frames go by unanswered the game loses a whole lap
    // of the ring (1920 samples of music skipped). So a frame waits for the game's answer to the
    // previous one. The periodic clock polls at FRAME_NS / 2 (~409 Hz, 4x fewer kernel-lock
    // wakeups than FRAME_NS / 8), and DSP sync/pipe IPCs wake a waiting frame immediately when
    // the game has answered. After MAX_WAIT (~29.3 ms, well below the 50-67 ms audio queue target
    // and within MAX_OWED so no frame time is dropped) without an answer (loading, or not using the
    // DSP yet) the clock plays free-running frames until the game answers again.
    static constexpr uint64_t MAX_OWED = 8 * FRAME_NS, MAX_WAIT = 6 * FRAME_NS;
    static constexpr uint64_t CLOCK_POLL_NS = FRAME_NS / 2;
    // times in ns of the kernel clock (real time, or the fixed clock of tests)
    uint64_t last_pump = 0, wait_start = 0, stats_start = 0;
    uint64_t owed_ns = 0;
    bool waiting = false, free_running = false;
    struct {
        int frames = 0, waits = 0, unanswered = 0;
    } stats; // for RECOMP_TRACE=dsp
    audio::WeatherHeard weather{audio::SAMPLE_RATE};
    int late_frames = 0; // of the last 2000, those played without the game's answer

    static uint64_t ns_between(uint64_t a, uint64_t b) { return b > a ? b - a : 0; }
    static uint64_t clock_ns() { return kernel::ticks_to_ns(kernel::ticks()); }

    void wait_not_pumping(Request &req) {
        if (pumping && req.lock && req.lock->owns_lock())
            pump_cv.wait(*req.lock, [this] { return !pumping; });
    }

    template <typename Fn> static void run_unlocked(Request &req, Fn &&fn) {
        if (req.lock && req.lock->owns_lock()) {
            req.lock->unlock();
            fn();
            req.lock->lock();
        } else {
            fn();
        }
    }

    void pump() {
        if (pumping) return;
        uint64_t now = clock_ns();
        uint64_t elapsed = ns_between(last_pump, now);
        last_pump = now;
        if (!running) {
            owed_ns = 0;
            return;
        }
        owed_ns = std::min(owed_ns + elapsed, MAX_OWED);
        while (owed_ns >= FRAME_NS) {
            if (!running) {
                owed_ns = 0;
                break;
            }
            const bool answered = audio::game_answered();
            if (answered) {
                free_running = false;
                waiting = false;
            } else if (!free_running) {
                if (!waiting) waiting = true, wait_start = now, stats.waits++;
                if (ns_between(wait_start, now) < MAX_WAIT) {
                    if (owed_ns < MAX_OWED - FRAME_NS) break;
                } else {
                    free_running = true;
                    waiting = false;
                }
            } else {
                waiting = false;
            }
            if (free_running || !answered) stats.unanswered++, late_frames++;

            audio::begin_frame();
            pumping = true;
            kernel::k().host_work.fetch_add(1, std::memory_order_acq_rel); // no savestate meanwhile
            kernel::k().lock.unlock();
            audio::mix_frame(mix_out.data());
            // the added weather goes to the player only: the game gets back its own mix below
            auto heard = mix_out;
            weather.mix(heard.data(), audio::SAMPLES_PER_FRAME, audio::weather_air);
            frontend::play_audio(heard.data(), audio::SAMPLES_PER_FRAME);
            kernel::k().lock.lock();
            kernel::k().host_work.fetch_sub(1, std::memory_order_acq_rel);
            pumping = false;
            pump_cv.notify_all();

            if (!running) {
                owed_ns = 0;
                break;
            }
            audio::end_frame(mix_out.data());
            signal(2, PIPE_AUDIO); // "pipe" interrupt on the audio pipe each frame
            owed_ns -= FRAME_NS;
            if (++stats.frames == 2000) {
                now = clock_ns();
                // the sound went on without the game's next notes: heard as a scrap repeated, with no gap of the
                // device to show for it. A loading does it too, for a moment.
                if (late_frames > 100)
                    LOG("[audio] the game was late with its sound for %d ms of the last 10 s",
                        int(uint64_t(late_frames) * FRAME_NS / 1'000'000));
                late_frames = 0;
                LOG_DSP("2000 audio frames in %.2f s (9.78 s due): waited %d times for the game, played %d frames "
                        "without its answer",
                        double(ns_between(stats_start, now)) / 1e9, stats.waits, stats.unanswered);
                stats = {};
                stats_start = now;
            }
        }
    }

    // When a frame is parked waiting for the game's answer, flush/pipe/semaphore IPCs can wake it
    // right away without waiting for the next periodic poll.
    void pump_if_waiting(Request &req) {
        if (waiting && running && !pumping && req.lock && req.lock->owns_lock() &&
            req.lock->mutex() == &kernel::k().lock && audio::game_answered()) {
            pump();
        }
    }

    void start_clock() {
        if (clock_started) return;
        clock_started = true;
        last_pump = stats_start = clock_ns();
        kernel::schedule_periodic("dsp.clock", CLOCK_POLL_NS, [this] { pump(); });
    }

    void write_audio_pipe(Request &req, uint32_t src, uint32_t size) {
        // the first byte is a state change: 0 initialize, 1 shutdown, 2 wakeup, 3 sleep
        uint8_t state = (size && mem::is_committed(src)) ? mem::ptr(src)[0] : 0xFF;
        if (state == 0 || state == 2) {
            wait_not_pumping(req);
            auto &pipe = pipes[PIPE_AUDIO];
            pipe.clear();
            auto push16 = [&](uint16_t v) {
                pipe.push_back(uint8_t(v));
                pipe.push_back(uint8_t(v >> 8));
            };
            push16(15);
            for (uint16_t a : STRUCT_ADDRESSES) push16(a);
            if (state == 0) audio::reset();
            run_unlocked(req, [] { frontend::audio_restart(); });
            running = true;
            waiting = false;
            free_running = false;
            owed_ns = 0;
            last_pump = clock_ns();
            LOG("dsp: audio %s", state == 0 ? "initialized" : "woken up");
            signal(2, PIPE_AUDIO);
        } else if (state == 1 || state == 3) {
            wait_not_pumping(req);
            bool was_running = running;
            running = false;
            waiting = false;
            owed_ns = 0;
            if (was_running) run_unlocked(req, [] { frontend::audio_fade_out(); });
        }
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: { // RecvData(register) -> value; 1 = DSP ready
            auto r = req.reply(2, 0);
            r.push(1);
            break;
        }
        case 0x0002:   // RecvDataIsReady
        case 0x0004: { // SendDataIsEmpty
            auto r = req.reply(2, 0);
            r.push(1);
            break;
        }
        case 0x0003: // SendData
        case 0x0013: // FlushDataCache
        case 0x0014: // InvalidateDataCache
            req.reply(1, 0);
            pump_if_waiting(req);
            break;
        case 0x0007: // SetSemaphore(value)
            semaphore = uint16_t(req.arg(0));
            req.reply(1, 0);
            pump_if_waiting(req);
            break;
        case 0x0017: // SetSemaphoreMask(mask)
            semaphore_mask = uint16_t(req.arg(0));
            req.reply(1, 0);
            break;
        case 0x0018: { // GetSemaphore -> value
            auto r = req.reply(2, 0);
            r.push(semaphore);
            break;
        }
        case 0x0019: // ClearSemaphore(mask)
            semaphore &= uint16_t(~req.arg(0));
            req.reply(1, 0);
            pump_if_waiting(req);
            break;
        case 0x001C: // SetHeadphoneStatus(status)
            headphone_status = req.arg(0) != 0 ? 1 : 0;
            req.reply(1, 0);
            break;
        case 0x0021: // ForceHeadphoneOut
            req.reply(1, 0);
            break;
        case 0x0012: { // UnloadComponent
            wait_not_pumping(req);
            bool was_running = running;
            running = false;
            waiting = false;
            free_running = false;
            owed_ns = 0;
            semaphore = 0;
            semaphore_mask = 0;
            pipes.clear();
            if (was_running) run_unlocked(req, [] { frontend::audio_fade_out(); });
            req.reply(1, 0);
            break;
        }
        case 0x000C: { // ConvertProcessAddressFromDspDram(dsp address)
            auto r = req.reply(2, 0);
            r.push((req.arg(0) << 1) + DSP_RAM + 0x40000);
            break;
        }
        case 0x000D: // WriteProcessPipe(channel, size, buffer)
            if (req.arg(0) == PIPE_AUDIO) write_audio_pipe(req, req.arg(3), req.arg(1));
            req.reply(1, 0);
            pump_if_waiting(req);
            break;
        case 0x000F: { // GetPipeReadableSize(channel, peer) -> readable byte count
            auto it = pipes.find(req.arg(0));
            uint32_t avail = it == pipes.end() ? 0u : uint32_t(std::min<size_t>(it->second.size(), 0xFFFFu));
            auto r = req.reply(2, 0);
            r.push(avail);
            break;
        }
        case 0x000E:   // ReadPipe(channel, peer, size)
        case 0x0010: { // ReadPipeIfPossible(channel, peer, size) -> bytes read, static buffer
            uint32_t want = std::min<uint32_t>(req.arg(2) & 0xFFFF, 0x100);
            uint8_t buf[0x100];
            uint32_t n = 0;
            if (auto it = pipes.find(req.arg(0)); it != pipes.end()) {
                auto &pipe = it->second;
                n = std::min<uint32_t>(want, uint32_t(pipe.size()));
                for (uint32_t i = 0; i < n; i++) {
                    buf[i] = pipe.front();
                    pipe.pop_front();
                }
            }
            bool if_possible = req.id() == 0x0010;
            auto r = req.reply(if_possible ? 2 : 1, 2);
            if (if_possible) r.push(n);
            req.push_static_buffer(r, 0, buf, n);
            break;
        }
        case 0x0011: { // LoadComponent(size, program mask, data mask, buffer) -> loaded
            uint32_t desc = req.arg(3), addr = req.arg(4);
            auto r = req.reply(2, 2);
            r.push(1);
            r.push(desc);
            r.push(addr);
            break;
        }
        case 0x0015: // RegisterInterruptEvents(interrupt, channel, event)
            interrupts[{req.arg(0), req.arg(1)}] = kernel::get<kernel::Event>(req.arg(3));
            start_clock();
            req.reply(1, 0);
            break;
        case 0x0016: { // GetSemaphoreEventHandle
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(semaphore_event)});
            break;
        }
        case 0x001F: { // GetHeadphoneStatus
            auto r = req.reply(2, 0);
            r.push(headphone_status);
            break;
        }
        default:
            unimplemented(*this, req);
        }
    }
};

} // namespace

void register_dsp() {
    mem::commit(DSP_RAM, DSP_RAM_SIZE);
    register_service({"dsp::DSP"}, std::make_shared<Dsp>());
}

} // namespace hle
