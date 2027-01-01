// gsp::Gpu: the GPU service. Games talk to it through shared memory (interrupt queues,
// framebuffer info, a GX command queue) plus a few IPC commands.
//
// This file is the plumbing: rights, register writes, interrupts, VBlank timing, framebuffer
// swaps, and dispatching GX commands to the PICA200 implementation (video/). Each VBlank the
// framebuffers the LCDs would scan out are handed to the frontend window.
#include "service.h"
#include "picture_hold.h"

#include "frontend/frontend.h"
#include "savestate.h"
#include "log.h"
#include "memory.h"
#include "video/gpu/gpu.h"
#include "video/gx_capture.h"
#include "video/pica.h"
#include "video/target_classify.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace hle {
namespace {

constexpr uint32_t SHARED_SIZE = 0x1000;
constexpr uint32_t RESULT_FIRST_INIT = 0x2A07; // RegisterInterruptRelayQueue: first registration
constexpr uint64_t VBLANK_NS = 16715000;       // ~59.83 Hz
constexpr uint64_t HEAVY_OP_BYTES = 0x4000ull; // 16 KiB threshold for unlocking CPU on fill/DMA

enum Interrupt : uint8_t { PSC0 = 0, PSC1 = 1, PDC0 = 2, PDC1 = 3, PPF = 4, P3D = 5, DMA = 6 };

// GPU I/O registers live at physical 0x10400000; WriteHWRegs addresses are offsets from 0x1EB00000
constexpr uint32_t REG_BASE = 0x1EB00000;

struct Gsp : Service {
    std::shared_ptr<kernel::SharedMemory> shared = std::make_shared<kernel::SharedMemory>();
    std::array<std::shared_ptr<kernel::Event>, 4> events{};
    uint32_t threads = 0;
    std::map<uint32_t, uint32_t> regs; // written GPU registers, for the renderer
    bool vblank_started = false;
    bool force_black = false;
    bool force_black_dirty = false;
    uint32_t command_lists = 0;

    // what each LCD scans out (top, bottom), from SetBufferSwap or the shared-memory info
    struct Lcd {
        uint32_t addr = 0, stride = 0, format = 0;
    } lcd[2];
    std::atomic<bool> lcd_dirty[2] = {false, false};
    PictureHold hold; // after a quick save is loaded
    // diagnostic mode: what each screen shows and how, logged once per change (why a screen is black)
    struct ShownInfo {
        uint32_t addr = 0, format = 0, stride = 0;
        int w = 0, h = 0;
        const char *path = "";
        bool black = false, forced_black = false;
        bool operator==(const ShownInfo &o) const { // the address alone changes every frame (double buffering)
            return format == o.format && stride == o.stride && w == o.w && h == o.h &&
                   path == o.path && black == o.black && forced_black == o.forced_black;
        }
    };
    ShownInfo shown_info[2];
    void note_shown(int screen, const ShownInfo &now) {
        if (!log_cfg::diagnostic || shown_info[screen] == now) return;
        shown_info[screen] = now;
        static const char *const FMT[8] = {"RGBA8", "RGB8", "RGB565", "RGB5A1", "RGBA4", "fmt5", "fmt6", "fmt7"};
        LOG("display: %s screen %s, buffer %08x %s stride %u, %dx%d%s", screen ? "bottom" : "top",
            now.forced_black ? "forced black by the game" : now.path, now.addr, FMT[now.format & 7u], now.stride,
            now.w, now.h, now.black ? ", all black" : "");
    }
    bool last_was_gpu[2] = {false, false};
    int last_scale[2] = {1, 1};
    int pixel_w[2] = {0, 0};
    int pixel_h[2] = {0, 0};
    std::vector<uint8_t> pixels[2] = {
        std::vector<uint8_t>(frontend::TOP_WIDTH * frontend::SCREEN_HEIGHT * 4),
        std::vector<uint8_t>(frontend::BOTTOM_WIDTH * frontend::SCREEN_HEIGHT * 4),
    };

    Gsp() : Service("gsp::Gpu") {
        shared->size = SHARED_SIZE;
        shared->name = "GSP";
    }

    void state(state::Io &io) override {
        kernel::ref(io, shared);
        for (auto &e : events) kernel::ref(io, e);
        io.value(threads);
        io.map(regs);
        io.flag(force_black);
        io.value(command_lists);
        for (auto &l : lcd) {
            io.value(l.addr);
            io.value(l.stride);
            io.value(l.format);
        }
        bool was = vblank_started;
        io.flag(vblank_started);
        if (io.loading() && io.ok()) {
            force_black_dirty = true;
            for (int s = 0; s < 2; s++) {
                lcd_dirty[s].store(true, std::memory_order_release);
                last_was_gpu[s] = false;
            }
            if (vblank_started && !was) {
                vblank_started = false;
                start_vblank(); // its timer, which the kernel's part of the savestate schedules
            }
        }
    }

    bool range_committed(uint32_t addr, uint32_t size) const { return mem::range_committed(addr, size); }

    uint8_t *shm(uint32_t off) { return mem::ptr(shared->address + off); }

    static uint32_t lcd_bpp(uint32_t format) {
        switch (format & 7u) {
        case 0: return 4u; // RGBA8
        case 1: return 3u; // RGB8
        case 2:
        case 3:
        case 4: return 2u; // RGB565 / RGB5A1 / RGBA4
        default: return 3u;
        }
    }

    uint64_t lcd_byte_size(int screen) const {
        static constexpr uint32_t widths[2] = {frontend::TOP_WIDTH, frontend::BOTTOM_WIDTH};
        const uint32_t bpp = lcd_bpp(lcd[screen].format);
        const uint32_t stride = std::max(lcd[screen].stride, 240u * bpp);
        return uint64_t(stride) * widths[screen];
    }

    void mark_lcd_dirty_overlap(uint32_t addr, uint64_t size) {
        if (!size) return;
        const uint64_t ws = vaddr(addr);
        const uint64_t we = ws + size;
        for (int s = 0; s < 2; s++) {
            if (!lcd[s].addr) continue;
            const uint64_t ls = vaddr(lcd[s].addr);
            const uint64_t le = ls + lcd_byte_size(s);
            if (ws < le && ls < we) lcd_dirty[s].store(true, std::memory_order_release);
        }
    }

    static constexpr uint8_t IRQ_QUEUE_CAPACITY = 0x34;
    static constexpr uint8_t IRQ_VBLANK_LIMIT = 0x30; // reserve 4 slots for GX completion IRQs
    static bool is_vblank_irq(Interrupt irq) { return irq == PDC0 || irq == PDC1; }

    // queues an interrupt for every registered thread and signals its event
    void raise(Interrupt irq) {
        if (!shared->mapped || !range_committed(shared->address, SHARED_SIZE)) return;
        const bool vblank = is_vblank_irq(irq);
        uint32_t n = std::min<uint32_t>(threads, 4);
        for (uint32_t t = 0; t < n; t++) {
            uint8_t *q = shm(t * 0x40);
            uint8_t index = q[0], count = q[1];
            const uint8_t head = uint8_t(index % IRQ_QUEUE_CAPACITY);
            const uint8_t queued = std::min<uint8_t>(count, IRQ_QUEUE_CAPACITY);
            if (vblank) {
                // Coalesce duplicate pending VBlanks so heavy GX commands or fast-forward never
                // flood the 52-entry ring buffer and starve P3D/PPF/DMA completion IRQs.
                bool already_pending = false;
                for (uint8_t i = 0; i < queued; i++) {
                    if (q[0xC + (head + i) % IRQ_QUEUE_CAPACITY] == irq) {
                        already_pending = true;
                        break;
                    }
                }
                if (already_pending || queued >= IRQ_VBLANK_LIMIT) {
                    if (events[t]) events[t]->signal();
                    continue;
                }
            }
            if (count >= IRQ_QUEUE_CAPACITY) {
                // Guarantee GX completion IRQ delivery by evicting the newest pending VBlank
                // (preserving FIFO order of all completion IRQs) instead of dropping completions.
                int evict_pos = -1;
                if (!vblank) {
                    for (int i = int(IRQ_QUEUE_CAPACITY) - 1; i >= 0; --i) {
                        const uint8_t entry = q[0xC + (head + uint8_t(i)) % IRQ_QUEUE_CAPACITY];
                        if (entry == PDC0 || entry == PDC1) {
                            evict_pos = i;
                            break;
                        }
                    }
                }
                if (evict_pos >= 0) {
                    for (int i = evict_pos; i + 1 < int(IRQ_QUEUE_CAPACITY); ++i) {
                        q[0xC + (head + uint8_t(i)) % IRQ_QUEUE_CAPACITY] =
                            q[0xC + (head + uint8_t(i + 1)) % IRQ_QUEUE_CAPACITY];
                    }
                    q[0xC + (head + IRQ_QUEUE_CAPACITY - 1) % IRQ_QUEUE_CAPACITY] = irq;
                    if (events[t]) events[t]->signal();
                    continue;
                }
                q[2] = 1; // missed
                continue;
            }
            q[0xC + (head + count) % IRQ_QUEUE_CAPACITY] = irq;
            q[1] = uint8_t(count + 1);
            if (events[t]) events[t]->signal();
        }
    }

    // FrameBufferInfo: active index, left address, right address, stride, format, shown index
    void set_buffer(uint32_t screen, const uint32_t *info) {
        if (screen > 1) return;
        LOG_GPU("screen %u shows %08x (right %08x, stride %u, format %u)", screen, info[1], info[2], info[3], info[4]);
        lcd[screen] = {info[1], info[3], info[4]};
        lcd_dirty[screen].store(true, std::memory_order_release);
        pica::register_lcd_buffers(screen, info[1], info[2]);
    }

    // games queue framebuffer swaps in shared memory (0x200 + thread * 0x80, one 0x40-byte
    // block per screen); GSP applies them at VBlank
    void apply_swaps() {
        if (!shared->mapped || !threads || !range_committed(shared->address, SHARED_SIZE)) return;
        uint32_t n = std::min<uint32_t>(threads, 4);
        bool swapped = false;
        for (uint32_t t = 0; t < n; t++) {
            for (uint32_t screen = 0; screen < 2; screen++) {
                uint8_t *u = shm(0x200 + t * 0x80 + screen * 0x40);
                if (!u[1]) continue;
                uint32_t info[7];
                std::memcpy(info, u + 4 + (u[0] & 1) * 0x1C, sizeof info);
                set_buffer(screen, info);
                swapped = true;
                u[1] = 0;
            }
        }
        // Advance game_frame once per VBlank whenever either screen swapped, so bottom-screen-only
        // FMVs keep advancing game_frames without double-counting dual-screen frames.
        if (swapped) frontend::game_frame();
    }

    uint32_t frames_rendered = 0; // display transfers to the top screen, for YW2_FPS
    // Protects software display_transfer (wide_frames) against concurrent VBlank present() without
    // ever taking k().lock inside transfer_lock; present() only try_locks it.
    std::mutex transfer_lock;

    static bool automated_frame_stepping() {
        static const bool active =
            std::getenv("YW2_CONTROL") != nullptr || std::getenv("YW2_PRESS") != nullptr ||
            std::getenv("YW2_DUMP_FRAMES") != nullptr || std::getenv("YW2_HASH_FRAMES") != nullptr ||
            std::getenv("YW2_TITLE_CAPTURE") != nullptr || std::getenv("YW2_BENCHMARK") != nullptr ||
            std::getenv("NTR_BENCHMARK") != nullptr || std::getenv("YW2_TRACE_FROM") != nullptr;
        return active;
    }

    void present() {
        static const bool fps = std::getenv("YW2_FPS") != nullptr;
        static int vblanks = 0;
        if (fps && ++vblanks % 300 == 0) { // every ~5 s
            pica::SceneInfo si = pica::scene_info();
            int64_t readback_ns = 0;
            const int readbacks = pica::gpu::take_readback_count(&readback_ns);
            LOG("scene: top %d draws (%d 3D), bottom %d draws, %zu bottom textures; %d GPU readbacks in 5 s (%.1f ms)",
                si.top_draws, si.top_3d_draws, si.bottom_draws, si.bottom_textures.size(), readbacks, readback_ns / 1e6);
            int passes, flushes;
            pica::gpu::take_pass_counts(&passes, &flushes);
            LOG("gpu: %.0f render passes and %.0f batches a frame", passes / std::max(1.0, double(frames_rendered)),
                flushes / std::max(1.0, double(frames_rendered)));
            LOG("fps: %.1f  (per second: commands %.0f ms [draw setup %.0f, vertices %.0f for %lld], raster %.0f ms, "
                "transfers %.0f ms)",
                frames_rendered / 5.0, pica::time_commands.exchange(0) / 5e6, pica::time_setup.exchange(0) / 5e6,
                pica::time_vertices.exchange(0) / 5e6, (long long)(pica::vertex_count.exchange(0) / 5),
                pica::time_raster.exchange(0) / 5e6, pica::time_transfer.exchange(0) / 5e6);
            frames_rendered = 0;
        }
        static const int widths[2] = {frontend::TOP_WIDTH, frontend::BOTTOM_WIDTH};
        const bool step_every_vblank = automated_frame_stepping();
        if (force_black) {
            if (force_black_dirty || step_every_vblank) {
                for (int screen = 0; screen < 2; screen++) {
                    size_t n = size_t(widths[screen]) * frontend::SCREEN_HEIGHT;
                    pixels[screen].assign(n * 4, 0);
                    for (size_t i = 0; i < n; i++) pixels[screen][i * 4 + 3] = 255;
                    pixel_w[screen] = widths[screen];
                    pixel_h[screen] = frontend::SCREEN_HEIGHT;
                    lcd_dirty[screen].store(false, std::memory_order_release);
                    last_was_gpu[screen] = false;
                    frontend::present(screen, pixels[screen].data(), widths[screen], frontend::SCREEN_HEIGHT);
                    note_shown(screen, {lcd[screen].addr, lcd[screen].format & 7u, lcd[screen].stride, widths[screen],
                                        frontend::SCREEN_HEIGHT, "", true, true});
                }
                force_black_dirty = false;
            }
            return;
        }
        const int cur_scale = pica::resolution_scale();
        for (int screen = 0; screen < 2; screen++) {
            if (!lcd[screen].addr) continue;
            // (the picture that was in the middle is not to come out of the in-between ones either)
            if (hold.on(screen)) pica::gpu::drop_waiting_pictures(screen);
            if (!hold.shows(screen, vaddr(lcd[screen].addr))) {
                lcd_dirty[screen].store(true, std::memory_order_release);
                continue;
            }
            int gw, gh;
            bool gpu_black = false;
            SDL_GPUTexture *frame = pica::gpu::screen_frame(screen, &gw, &gh, &gpu_black);
            const bool from_queue = frame != nullptr;
            if (!frame) frame = pica::gpu::lcd_frame(lcd[screen].addr, &gw, &gh, &gpu_black);
            if (frame) {
                note_shown(screen, {lcd[screen].addr, lcd[screen].format & 7u, lcd[screen].stride, gw, gh,
                                    from_queue ? "GPU (in-between frames)" : "GPU",
                                    gpu_black, false});
                frontend::present_gpu(screen, frame, gw, gh, gpu_black);
                lcd_dirty[screen].store(false, std::memory_order_release);
                last_was_gpu[screen] = true;
                last_scale[screen] = cur_scale;
                continue;
            }
            const bool dirty = lcd_dirty[screen].load(std::memory_order_acquire) || last_was_gpu[screen] ||
                               last_scale[screen] != cur_scale || pixel_w[screen] == 0;
            if (!dirty) {
                if (step_every_vblank && pixel_w[screen] > 0 && pixel_h[screen] > 0) {
                    frontend::present(screen, pixels[screen].data(), pixel_w[screen], pixel_h[screen]);
                }
                continue;
            }
            std::unique_lock tlk(transfer_lock, std::try_to_lock);
            if (!tlk.owns_lock()) {
                // DisplayTransfer is currently mid-copy; keep lcd_dirty set so next VBlank presents it cleanly.
                if (step_every_vblank && pixel_w[screen] > 0 && pixel_h[screen] > 0) {
                    frontend::present(screen, pixels[screen].data(), pixel_w[screen], pixel_h[screen]);
                }
                continue;
            }
            uint32_t columns, height, stride, format;
            if (const uint8_t *wide = pica::wide_lcd(lcd[screen].addr, &columns, &height, &stride, &format)) {
                pixels[screen].resize(size_t(columns) * height * 4);
                pica::read_lcd_host(wide, stride, format, int(columns), int(height), pixels[screen].data());
                pixel_w[screen] = int(columns);
                pixel_h[screen] = int(height);
            } else {
                pixels[screen].resize(size_t(widths[screen]) * frontend::SCREEN_HEIGHT * 4);
                pica::read_lcd(lcd[screen].addr, lcd[screen].stride, lcd[screen].format, widths[screen],
                               pixels[screen].data());
                pixel_w[screen] = widths[screen];
                pixel_h[screen] = frontend::SCREEN_HEIGHT;
            }
            tlk.unlock();
            lcd_dirty[screen].store(false, std::memory_order_release);
            last_was_gpu[screen] = false;
            last_scale[screen] = cur_scale;
            if (log_cfg::diagnostic) {
                const bool upscaled = pixel_w[screen] != widths[screen] || pixel_h[screen] != frontend::SCREEN_HEIGHT;
                const uint8_t *px = pixels[screen].data();
                bool black = true;
                for (size_t i = 0, n = size_t(pixel_w[screen]) * size_t(pixel_h[screen]); i < n && black; i++)
                    black = (px[i * 4] | px[i * 4 + 1] | px[i * 4 + 2]) == 0;
                note_shown(screen, {lcd[screen].addr, lcd[screen].format & 7u, lcd[screen].stride, pixel_w[screen],
                                    pixel_h[screen], upscaled ? "CPU (upscaled frame)" : "CPU (game buffer)", black,
                                    false});
            }
            frontend::present(screen, pixels[screen].data(), pixel_w[screen], pixel_h[screen]);
        }
    }

    void start_vblank() {
        if (vblank_started) return;
        vblank_started = true;
        kernel::schedule_periodic("gsp.vblank", VBLANK_NS, [this] {
            savestate::rewind_frame(frontend::rewind_held()); // the rewind's clock: 60 Hz
            pica::gpu::vblank(kernel::idle_ns());
            apply_swaps();
            present();
            raise(PDC0);
            raise(PDC1);
        });
    }

    // ---- GX commands from the shared-memory queue ----

    void memory_fill(uint32_t start, uint32_t value, uint32_t end, uint32_t control) {
        if (!start || end <= start) return;
        uint32_t vs = vaddr(start), ve = vaddr(end);
        if (ve <= vs || !range_committed(vs, ve - vs)) return;
        uint32_t width = (control >> 8) & 3; // 0: 16-bit, 1/3: 24-bit, 2: 32-bit
        uint8_t *p = mem::ptr(vs), *e = mem::ptr(ve);
        const size_t bytes = size_t(e - p);
        const uint8_t b0 = uint8_t(value);
        const uint8_t b1 = uint8_t(value >> 8);
        const uint8_t b2 = uint8_t(value >> 16);
        const uint8_t b3 = uint8_t(value >> 24);
        if (width == 2) {
            if (b0 == b1 && b1 == b2 && b2 == b3) {
                std::memset(p, b0, bytes & ~size_t(3));
            } else {
                for (; p + 4 <= e; p += 4) std::memcpy(p, &value, 4);
            }
        } else if (width == 0) {
            if (b0 == b1) {
                std::memset(p, b0, bytes & ~size_t(1));
            } else {
                uint16_t v = uint16_t(value);
                for (; p + 2 <= e; p += 2) std::memcpy(p, &v, 2);
            }
        } else {
            if (b0 == b1 && b1 == b2) {
                std::memset(p, b0, bytes - (bytes % 3u));
            } else {
                for (; p + 3 <= e; p += 3) {
                    p[0] = b0;
                    p[1] = b1;
                    p[2] = b2;
                }
            }
        }
    }

    // GX addresses are physical; map the ones apps use (VRAM, FCRAM linear) back to virtual
    static uint32_t vaddr(uint32_t paddr) {
        if (paddr >= 0x18000000 && paddr < 0x18600000) return paddr - 0x18000000 + mem::VRAM_BASE;
        if (paddr >= 0x20000000 && paddr < 0x28000000) return paddr - 0x20000000 + mem::LINEAR_BASE;
        return paddr; // already virtual
    }

    template <typename Fn> static void run_unlocked(std::unique_lock<std::mutex> *lk, Fn &&fn) {
        if (!lk || !lk->owns_lock()) {
            fn();
            return;
        }
        static const bool hold_env = std::getenv("YW2_GPU_HOLD_CPU") != nullptr;
        if (hold_env || kernel::fixed_clock()) {
            // old behavior: this thread stays current while the GPU works (and with the fixed
            // clock, so that the game's threads run in the same order every time)
            lk->unlock();
            struct Relock {
                std::unique_lock<std::mutex> *lk;
                ~Relock() { lk->lock(); }
            } guard{lk};
            fn();
        } else {
            // the GPU works while other guest threads (e.g. map streaming, audio) run
            kernel::Thread *self = kernel::current_thread();
            if (self) kernel::release_cpu();
            lk->unlock();
            struct Reacquire {
                std::unique_lock<std::mutex> *lk;
                kernel::Thread *self;
                ~Reacquire() {
                    lk->lock();
                    if (self) kernel::reacquire_cpu(*lk, self);
                }
            } guard{lk, self};
            fn();
        }
    }

    // One thread at a time drives the GPU. Waiting for it never holds the kernel lock: the
    // thread rendering (run_unlocked) runs without it and needs it back when done.
    void enter_gpu(std::unique_lock<std::mutex> &gx, std::unique_lock<std::mutex> *lk) {
        if (gx.try_lock()) return;
        if (!lk || !lk->owns_lock()) {
            gx.lock();
            return;
        }
        // At the door. The thread inside may be done and wait for the CPU, still holding the lock
        // (run_unlocked): this one gives the CPU up, or both would wait for each other for good.
        kernel::Thread *self = kernel::fixed_clock() ? nullptr : kernel::current_thread();
        if (self) kernel::release_cpu();
        else kernel::note_stopped(true); // photo mode may hold it for long
        lk->unlock();
        gx.lock();
        lk->lock();
        if (self) kernel::reacquire_cpu(*lk, self);
        else kernel::note_stopped(false);
    }

    // GPU work runs with the kernel lock released, as the real GPU runs alongside the CPU:
    // timers (audio frames, VBlank, input sampling) and other guest threads keep their pace
    // while command lists, display transfers, texture copies, and heavy fills/DMAs execute.
    // The caller holds gx_lock (enter_gpu).
    void run_command(const uint32_t *c, std::unique_lock<std::mutex> *lk) {
        pica::gx_capture::before(c);
        struct Captured {
            const uint32_t *c;
            ~Captured() { pica::gx_capture::after(c); }
        } captured{c};
        switch (c[0] & 0xFF) {
        case 0x00: { // RequestDma(src, dst, size)
            const uint32_t src = c[1], dst = c[2], size = c[3];
            if (size && range_committed(src, size) && range_committed(dst, size)) {
                auto do_dma = [&] {
                    pica::gpu::before_cpu_read(src, size);
                    std::memmove(mem::ptr(dst), mem::ptr(src), size);
                    pica::gpu::invalidate(dst, size);
                    pica::invalidate_texture_cache(dst, size);
                };
                if (size >= HEAVY_OP_BYTES || pica::gpu::active()) run_unlocked(lk, do_dma);
                else do_dma();
                mark_lcd_dirty_overlap(dst, size);
            }
            raise(DMA);
            break;
        }
        case 0x01: { // ProcessCommandList(address, size, flags)
            const uint32_t addr = c[1], size = c[2];
            if (command_lists++ == 0) LOG("gsp: first GPU command list (%08x, %#x bytes)", addr, size);
            run_unlocked(lk, [&] { pica::run_command_list(addr, size); });
            raise(P3D);
            break;
        }
        case 0x02: { // MemoryFill(start0, value0, end0, start1, value1, end1, control)
            const uint32_t s0 = c[1], v0 = c[2], e0 = c[3];
            const uint32_t s1 = c[4], v1 = c[5], e1 = c[6];
            const uint32_t ctrl = c[7];
            LOG_GPU("memory fill %08x-%08x = %08x, %08x-%08x = %08x", s0, e0, v0, s1, e1, v1);
            const uint64_t len0 = (s0 && e0 > s0) ? uint64_t(e0 - s0) : 0ull;
            const uint64_t len1 = (s1 && e1 > s1) ? uint64_t(e1 - s1) : 0ull;
            auto do_fill = [&] {
                memory_fill(s0, v0, e0, ctrl & 0xFFFFu);
                memory_fill(s1, v1, e1, ctrl >> 16);
                if (e0 > s0) pica::invalidate_texture_cache(s0, e0 - s0);
                if (e1 > s1) pica::invalidate_texture_cache(s1, e1 - s1);
                pica::wide_memory_filled(s0, e0);
                pica::wide_memory_filled(s1, e1);
                pica::gpu::memory_fill(s0, e0, v0, ctrl & 0xFFFFu);
                pica::gpu::memory_fill(s1, e1, v1, ctrl >> 16);
            };
            if (len0 + len1 >= HEAVY_OP_BYTES || (pica::gpu::active() && (len0 || len1))) run_unlocked(lk, do_fill);
            else do_fill();
            hold.clears(vaddr(s0)), hold.clears(vaddr(s1));
            if (len0) mark_lcd_dirty_overlap(s0, len0);
            if (len1) mark_lcd_dirty_overlap(s1, len1);
            if (s0) raise(PSC0);
            if (s1) raise(PSC1);
            break;
        }
        case 0x03: { // DisplayTransfer(in, out, in dims, out dims, flags)
            const uint32_t in_addr = c[1], out_addr = c[2], in_dims = c[3], out_dims = c[4], flags = c[5];
            const uint32_t out_w = out_dims & 0xFFFFu, out_h = out_dims >> 16;
            if (pica::classify_display_transfer(out_w, out_h, flags) == pica::ScreenKind::Top &&
                !pica::is_right_eye_lcd(out_addr))
                frames_rendered++;
            run_unlocked(lk, [&] {
                std::lock_guard tlk(transfer_lock);
                pica::display_transfer(in_addr, out_addr, in_dims, out_dims, flags);
            });
            const uint32_t scale = (flags >> 24) & 3u;
            const uint32_t w = out_w >> (scale ? 1u : 0u);
            const uint32_t h = out_h >> (scale == 2u ? 1u : 0u);
            const uint32_t out_fmt = (flags >> 12) & 7u;
            const uint32_t obpp = lcd_bpp(out_fmt);
            const uint64_t out_bytes = uint64_t(w) * uint64_t(h) * obpp;
            hold.transfers(vaddr(in_addr), vaddr(out_addr));
            mark_lcd_dirty_overlap(out_addr, out_bytes ? out_bytes : 1ull);
            raise(PPF);
            break;
        }
        case 0x04: { // TextureCopy(in, out, size, in line/gap, out line/gap, flags)
            const uint32_t in_addr = c[1], out_addr = c[2], size = c[3];
            const uint32_t in_line = c[4], out_line = c[5], flags = c[6];
            run_unlocked(lk, [&] { pica::texture_copy(in_addr, out_addr, size, in_line, out_line, flags); });
            const uint32_t aligned_size = size & ~15u;
            const uint32_t out_width = (out_line & 0xFFFFu) * 16u;
            const uint32_t out_gap = (out_line >> 16) * 16u;
            if (aligned_size && out_width) {
                const uint64_t out_span =
                    uint64_t(aligned_size) + uint64_t((aligned_size - 1u) / out_width) * out_gap;
                mark_lcd_dirty_overlap(out_addr, out_span);
            }
            raise(PPF);
            break;
        }
        case 0x05: // FlushCacheRegions: no caches here
            break;
        default:
            LOG("gsp: unknown GX command %#x", c[0] & 0xFF);
        }
    }

    void process_queue(uint32_t thread, std::unique_lock<std::mutex> *lk) {
        if (thread >= 4 || !shared->mapped) return;
        for (int guard = 0; guard < 256; guard++) {
            if (!shared->mapped || !range_committed(shared->address, SHARED_SIZE)) return;
            if (!shm(0x800 + thread * 0x200)[1]) break;
            // The GPU first, the command after: another thread may empty this queue meanwhile, and a
            // command taken before the wait would run after the ones that follow it.
            std::unique_lock gx(pica::gx_capture::gx_lock, std::defer_lock);
            enter_gpu(gx, lk);
            if (!shared->mapped || !range_committed(shared->address, SHARED_SIZE)) return;
            uint8_t *q = shm(0x800 + thread * 0x200);
            uint8_t count = q[1];
            if (!count) break;
            uint8_t index = q[0] % 15;
            uint32_t c[8];
            std::memcpy(c, q + 0x20 + index * 0x20, sizeof c);
            // pop under kernel lock before run_command() can release lk for heavy GX ops
            q[0] = uint8_t((index + 1) % 15);
            q[1] = uint8_t(count - 1);
            run_command(c, lk);
        }
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: { // WriteHWRegs(reg offset, size, data in a static buffer)
            uint32_t base = req.arg(0), raw_size = req.arg(1), src = req.arg(3);
            if (raw_size == 0) {
                req.reply(1, 0);
                break;
            }
            uint32_t size = std::min<uint32_t>(raw_size, 0x80u);
            LOG_GPU("WriteHWRegs %#x (%u bytes): %08x", base, size,
                    (size >= 4 && range_committed(src, 4)) ? mem::read32(src) : 0u);
            for (uint32_t i = 0; i + 4 <= size; i += 4) {
                if (!range_committed(src + i, 4)) break;
                regs[REG_BASE + base + i] = mem::read32(src + i);
            }
            req.reply(1, 0);
            break;
        }
        case 0x0002: { // WriteHWRegsWithMask(reg offset, size, data, mask)
            uint32_t base = req.arg(0), raw_size = req.arg(1), data = req.arg(3), mask = req.arg(5);
            if (raw_size == 0) {
                req.reply(1, 0);
                break;
            }
            uint32_t size = std::min<uint32_t>(raw_size, 0x80u);
            for (uint32_t i = 0; i + 4 <= size; i += 4) {
                if (!range_committed(data + i, 4) || !range_committed(mask + i, 4)) break;
                uint32_t &r = regs[REG_BASE + base + i], m = mem::read32(mask + i);
                r = (r & ~m) | (mem::read32(data + i) & m);
            }
            req.reply(1, 0);
            break;
        }
        case 0x0004: { // ReadHWRegs(reg offset, size) -> static buffer
            uint32_t base = req.arg(0), size = std::min<uint32_t>(req.arg(1), 0x80u);
            uint32_t data[0x20] = {};
            for (uint32_t i = 0; i + 4 <= size; i += 4) {
                auto it = regs.find(REG_BASE + base + i);
                data[i / 4] = it != regs.end() ? it->second : 0u;
            }
            auto r = req.reply(1, 2);
            req.push_static_buffer(r, 0, data, size);
            break;
        }
        case 0x0005: // SetBufferSwap(screen, framebuffer info)
            set_buffer(req.arg(0), &req.in[2]);
            if (req.arg(0) == 0) frontend::game_frame();
            req.reply(1, 0);
            break;
        case 0x000B: // SetLcdForceBlack(enable)
            force_black = (req.arg(0) & 0xFF) != 0;
            force_black_dirty = true;
            lcd_dirty[0].store(true, std::memory_order_release);
            lcd_dirty[1].store(true, std::memory_order_release);
            req.reply(1, 0);
            break;
        case 0x0008: // FlushDataCache(address, size, process)
        case 0x0009: // InvalidateDataCache
        case 0x000A: // RegisterInterruptEvents
        case 0x0010: // SetAxiConfigQoSMode
        case 0x0014: // UnregisterInterruptRelayQueue
        case 0x0016: // AcquireRight
        case 0x0017: // ReleaseRight
        case 0x0019: // SaveVramSysArea
        case 0x001A: // RestoreVramSysArea
        case 0x001E: // SetLedForceOff
        case 0x001F: // SetInternalPriorities
            req.reply(1, 0);
            break;
        case 0x000C: { // TriggerCmdReqQueue
            uint32_t n = std::min<uint32_t>(threads, 4);
            for (uint32_t t = 0; t < n; t++) process_queue(t, req.lock);
            req.reply(1, 0);
            break;
        }
        case 0x0013: { // RegisterInterruptRelayQueue(flags, event) -> thread index, shared memory
            uint32_t t = threads < 4 ? threads++ : 3;
            events[t] = kernel::get<kernel::Event>(req.arg(2));
            auto r = req.reply(2, 2, RESULT_FIRST_INIT);
            r.push(t);
            r.push_handles({kernel::add_handle(shared)});
            start_vblank();
            break;
        }
        case 0x0018: { // ImportDisplayCaptureInfo -> per screen: left, right, format, stride
            auto r = req.reply(9, 0);
            for (auto &l : lcd) {
                r.push(l.addr);
                r.push(l.addr);
                r.push(l.format);
                r.push(l.stride);
            }
            break;
        }
        default:
            unimplemented(*this, req);
        }
    }
};

std::mutex active_gsp_lock;
std::weak_ptr<Gsp> active_gsp;

} // namespace

void gsp_mark_lcd_dirty(uint32_t addr, uint32_t size) {
    std::shared_ptr<Gsp> g;
    {
        std::lock_guard lk(active_gsp_lock);
        g = active_gsp.lock();
    }
    if (g) g->mark_lcd_dirty_overlap(addr, size);
}

void gsp_hold_picture() {
    std::shared_ptr<Gsp> g;
    {
        std::lock_guard lk(active_gsp_lock);
        g = active_gsp.lock();
    }
    if (!g) return;
    g->hold.start();
    for (int screen = 0; screen < 2; screen++) pica::gpu::drop_waiting_pictures(screen);
}

void register_gsp() {
    auto g = std::make_shared<Gsp>();
    {
        std::lock_guard lk(active_gsp_lock);
        active_gsp = g;
    }
    register_service({"gsp::Gpu"}, std::move(g));
}

} // namespace hle
