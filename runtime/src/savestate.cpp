// Savestates and rewind (see savestate.h).
//
// Copyright (c) 2026 NassCT. The same behaviour, slots, files and rewind as the savestates of
// IE Recomp's DS engine (ie-recomp-engine, runtime/src/savestate.cpp, MIT).
//
// What a state holds: guest memory, the fibers the guest threads and Level-5's tasks run on
// (their stacks hold the guest call chains: kernel/fiber.cpp), the tasks, every service, the CRO
// modules, the GPU's registers and the kernel (threads, objects, handles, memory map, timers,
// clock). Host threads hold none of it: guest code runs on the fibers, and an SVC goes through a
// gate to its host thread (kernel.cpp).
//
// The safe point. A request from the frontend waits until the running guest thread is about to
// resume its guest code (host_main in kernel.cpp), with the kernel lock held. Then every other
// guest thread is either new, done with its last SVC (it resumes its fiber when scheduled), or
// blocked in a wait whose result the kernel writes when it ends (complete_wait); none is inside a
// service, the GPU or the DSP's mixer (kernel::can_save, else the request waits for the next
// safe point). That is the only moment states are saved and loaded, so they are exact.
//
// Loading retires every guest thread: its host thread ends at its next wake-up (kernel::Retired),
// and the loaded threads get new host threads that resume their fibers where they were. The
// stacks come back at their addresses; pointers into code and data that moved since (another
// run, an executable or game module loaded elsewhere) are moved with them. A state is only
// valid for the same build: the file carries a fingerprint and other builds refuse it.
//
// Rewind keeps states in memory, captured every few frames. Only the newest is stored whole;
// each older one is the XOR against its successor with runs of equal 8-byte words skipped, which
// makes unchanged memory almost free. Stepping back loads the newest, then rebuilds and loads the
// older ones one by one.
//
// File layout (little endian): "CTRSTATE", u32 version, u32 flags (1: compressed), u64 build
// fingerprint, u64 save time (Unix seconds), u64 payload size, u64 FNV-1a of the payload, u64
// stored size, then the payload (compressed with the LZ coder below when flag 1 is set).
#include "savestate.h"

#include "audio/dsp_hle.h"
#include "dump.h"
#include "frontend/achievements.h"
#include "frontend/frontend.h"
#include "frontend/speedrun_game.h"
#include "frontend/ui/ui_lang.h"
#include "game/wide_field.h"
#include "game_code.h"
#include "hle/cro.h"
#include "hle/fs.h"
#include "hle/service.h"
#include "hle/task.h"
#include "kernel/fiber.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "mods.h"
#include "platform.h"
#include "rewind_memory.h"
#include "savestate_codec.h"
#include "pool.h"
#include "resume_file.h"
#include "state_io.h"
#include "state_writes.h"
#include "video/pica.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace hle {
void gsp_hold_picture(); // the window keeps its picture until the game has drawn a whole one (picture_hold.h)
}

namespace savestate {
namespace {
std::atomic<void (*)(Event, int)> g_event_hook{nullptr};
void notify(Event what, int slot) {
    if (auto hook = g_event_hook.load(std::memory_order_acquire)) hook(what, slot);
}

using namespace codec;

using frontend::ui::L;
namespace stdfs = std::filesystem;

constexpr char FILE_MAGIC[8] = {'C', 'T', 'R', 'S', 'T', 'A', 'T', 'E'};
constexpr uint32_t FILE_VERSION = 1;
constexpr size_t HEADER_BYTES = 56;
constexpr size_t HDR_VERSION = 8, HDR_FLAGS = 12, HDR_BUILD = 16, HDR_TIME = 24, HDR_SIZE = 32, HDR_HASH = 40,
                 HDR_STORED = 48;
constexpr uint64_t MAX_PAYLOAD = uint64_t(1) << 30; // 1 GiB

std::string g_stem = "ie3";

// ---- requests ----

enum class Request { None, Save, Load, RewindCapture, RewindStep, ReplayBegin, ReplayStep, ReplayEnd };
std::mutex g_request_lock;
Request g_request = Request::None;
int g_request_slot = 1;
std::string g_message;
std::atomic<bool> g_loaded{false};
std::atomic<uint32_t> g_loads{0};

void post(Request r, int slot = 0) {
    std::lock_guard lk(g_request_lock);
    // a goal replay's request goes first (the frontend asks no save or load meanwhile)
    const bool replay = r == Request::ReplayBegin || r == Request::ReplayStep || r == Request::ReplayEnd;
    const bool replay_pending =
        g_request == Request::ReplayBegin || g_request == Request::ReplayStep || g_request == Request::ReplayEnd;
    if (replay_pending && !replay) return;
    if (replay) {
        if (g_request == Request::ReplayEnd) return; // the end is never replaced
        g_request = r;
        if (slot) g_request_slot = slot;
        kernel::savestate_pending.store(true, std::memory_order_release);
        return;
    }
    // a rewind step replaces a pending capture, never a save or load; a capture waits its turn
    if (r == Request::RewindCapture && g_request != Request::None) return;
    if (r == Request::RewindStep && g_request != Request::None && g_request != Request::RewindCapture) return;
    g_request = r;
    if (slot) g_request_slot = slot;
    kernel::savestate_pending.store(true, std::memory_order_release);
}

void say(const std::string &text) {
    std::lock_guard lk(g_request_lock);
    g_message = text;
}

// A sentence with the slot's number where the language wants it ("Emplacement 2 sauvegardé").
std::string slot_message(const char *words, int slot) {
    char text[200];
    std::snprintf(text, sizeof text, words, slot);
    return text;
}

// ---- little helpers ----

std::FILE *open_file(const stdfs::path &path, const char *mode) {
#ifdef _WIN32
    wchar_t wmode[8] = {};
    for (int i = 0; i < 7 && mode[i]; i++) wmode[i] = wchar_t(mode[i]);
    return _wfopen(path.c_str(), wmode);
#else
    return std::fopen(path.c_str(), mode);
#endif
}

stdfs::path from_utf8(const std::string &s) { return stdfs::path(std::u8string(s.begin(), s.end())); }

// ---- what a state is ----

// The build and the process layout: this file's compile time, the format version, the game, the
// machine code itself (one file compiled again moves the functions the stacks return to, and may
// leave the program's size as it was), the CPU state's size.
uint64_t build_fingerprint() {
    static const char compiled[] = __DATE__ " " __TIME__;
    Fnv1a h;
    h.bytes(compiled, sizeof compiled);
    h.u64(FILE_VERSION);
    h.u64(dump().program_id());
    h.u64(dump().has_update() ? 1 : 0);
    h.u64(sizeof(Ctx));
    h.u64(sizeof(kernel::GuestCpu));
    h.u64(game_code::function_count());
    h.u64(game_code::cro_module_count());
    const std::vector<fiber::Range> images = fiber::images();
    h.u64(images.size());
    for (const fiber::Range &r : images) h.u64(r.size);
    h.u64(fiber::code_hash());
    return h.value();
}

// guest memory: every committed page, in runs
void memory_state(state::Io &io) {
    io.section("MEMR");
    constexpr uint64_t PAGES = (uint64_t(1) << 32) / mem::PAGE;
    if (io.saving()) {
        for (uint64_t page = 0; page < PAGES && io.ok();) {
            if (!mem::is_committed(uint32_t(page * mem::PAGE))) {
                page++;
                continue;
            }
            uint64_t end = page;
            while (end < PAGES && mem::is_committed(uint32_t(end * mem::PAGE))) end++;
            uint32_t addr = uint32_t(page * mem::PAGE), count = uint32_t(end - page);
            io.value(addr);
            io.value(count);
            io.bytes(mem::ptr(addr), size_t(count) * mem::PAGE);
            page = end;
        }
        uint32_t addr = 0, count = 0;
        io.value(addr);
        io.value(count);
        return;
    }
    std::vector<uint8_t> keep(size_t(PAGES / 8), 0); // the pages of the state
    for (;;) {
        uint32_t addr = 0, count = 0;
        io.value(addr);
        io.value(count);
        if (!io.ok() || !count) break;
        if (addr % mem::PAGE || uint64_t(addr) + uint64_t(count) * mem::PAGE > (uint64_t(1) << 32))
            return io.fail("bad memory run");
        // commit what isn't, in runs
        for (uint32_t i = 0; i < count;) {
            uint32_t a = addr + i * mem::PAGE;
            if (mem::is_committed(a)) {
                i++;
                continue;
            }
            uint32_t j = i;
            while (j < count && !mem::is_committed(addr + j * mem::PAGE)) j++;
            mem::commit(a, (j - i) * mem::PAGE);
            i = j;
        }
        io.bytes(mem::ptr(addr), size_t(count) * mem::PAGE);
        for (uint32_t i = 0; i < count; i++) {
            const uint64_t page = (uint64_t(addr) / mem::PAGE) + i;
            keep[size_t(page / 8)] |= uint8_t(1u << (page % 8));
        }
    }
    if (!io.ok()) return;
    // drop the pages the state doesn't have
    for (uint64_t page = 0; page < PAGES;) {
        const bool kept = keep[size_t(page / 8)] >> (page % 8) & 1;
        if (kept || !mem::is_committed(uint32_t(page * mem::PAGE))) {
            page++;
            continue;
        }
        uint64_t end = page;
        while (end < PAGES && !(keep[size_t(end / 8)] >> (end % 8) & 1) && mem::is_committed(uint32_t(end * mem::PAGE)))
            end++;
        mem::decommit(uint32_t(page * mem::PAGE), uint32_t((end - page) * mem::PAGE));
        page = end;
    }
}

// where the stacks may point: the images, guest memory and the stack region of the run that
// saved; loading, the same ranges of this run
std::vector<fiber::Range> pointer_ranges() {
    std::vector<fiber::Range> r = fiber::images();
    r.push_back({reinterpret_cast<uintptr_t>(recomp_mem), uintptr_t(1) << 32});
    r.push_back({fiber::region(), uintptr_t(fiber::POOL_SIZE) * (fiber::STACK_SIZE + (uintptr_t(64) << 10))});
    return r;
}

void ranges_state(state::Io &io, std::vector<fiber::Range> &saved) {
    io.section("RNGS");
    std::vector<fiber::Range> here = pointer_ranges();
    if (io.saving()) saved = here;
    uint32_t n = uint32_t(saved.size());
    io.value(n);
    if (io.loading()) {
        if (n != here.size()) return io.fail("saved by another build of the game");
        saved.assign(n, {});
    }
    for (auto &r : saved) {
        uint64_t base = r.base, size = r.size;
        io.value(base);
        io.value(size);
        r.base = uintptr_t(base), r.size = uintptr_t(size);
    }
    if (io.loading())
        for (size_t i = 0; i < n; i++)
            if (saved[i].size != here[i].size) return io.fail("saved by another build of the game");
}

// The whole state, part by part, in a fixed order. Kernel objects and dynamic services are
// named by number: their contents come at the end (OBJS).
void serialize_all(state::Io &io, bool with_memory = true) {
    static const bool sizes = std::getenv("IE3_STATE_SIZES") != nullptr;
    size_t at = io.size();
    auto note = [&](const char *what) {
        if (sizes && io.saving()) LOG("state size: %s %zu KiB", what, (io.size() - at) >> 10);
        at = io.size();
    };
    std::vector<fiber::Range> saved_ranges;
    ranges_state(io, saved_ranges);
    if (with_memory) memory_state(io);
    note("memory");
    io.part();
    fiber::state(io, saved_ranges, pointer_ranges());
    note("fibers");
    io.part();
    hle::task::state(io);
    note("tasks");
    kernel::objects_begin(io);
    hle::services_begin(io);
    hle::services_state(io);
    note("services");
    io.part();
    cro::state(io);
    note("cro");
    pica::state(io);
    note("pica");
    kernel::state(io);
    kernel::objects_state(io);
    note("kernel");
    audio::state_buffers(io); // last: they change size, which would shift everything after them
    note("audio buffers");
    io.part();
    hle::services_end(io);
    kernel::objects_end(io);
    io.section("END ");
}

std::vector<uint8_t> capture(size_t reserve, std::string &error) {
    std::vector<uint8_t> payload;
    payload.reserve(reserve);
    state::Io io(payload, false);
    serialize_all(io);
    if (!io.ok()) {
        error = io.error();
        payload.clear();
    }
    return payload;
}

// Loads `payload` as the state of the game (kernel lock held, at the safe point). When it fails
// partway, the state from before is loaded back. Returns false (with `error`) when it failed.
// `memory` loads the guest memory first when the payload has none (rewind states).
// `disk_untouched`: see state::Io.
bool apply(const std::vector<uint8_t> &payload, const std::vector<uint8_t> *before, std::string &error,
           void (*memory)() = nullptr, const char *what = "a rewind state", bool disk_untouched = false) {
    kernel::retire_all();
    if (memory) memory();
    std::vector<uint8_t> copy = payload; // Io reads from a vector it may not own
    state::Io io(copy, true);
    io.disk_untouched = disk_untouched;
    serialize_all(io, memory == nullptr);
    if (!io.ok()) {
        error = io.error();
        if (before) {
            kernel::retire_all();
            std::vector<uint8_t> back = *before;
            state::Io undo(back, true);
            undo.disk_untouched = disk_untouched;
            serialize_all(undo);
            if (!undo.ok()) fatal("a savestate could not be loaded, nor the game brought back as it was (%s)",
                                  undo.error().c_str());
        } else {
            fatal("%s could not be loaded (%s)", what, error.c_str());
        }
    }
    kernel::resume_loaded();
    pica::after_load(memory == nullptr); // a rewind step keeps the host's images (see rewind_take)
    game::wide_field::state_loaded();
    g_loaded.store(true, std::memory_order_release);
    g_loads.fetch_add(1, std::memory_order_release);
    return io.ok();
}

// ---- files ----

stdfs::path slot_file(int slot) {
    stdfs::path dir = platform::data_dir() / "savestates";
    return dir / (g_stem + "-slot" + std::to_string(slot) + ".state");
}

std::string utf8(const stdfs::path &p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

SlotWrites &g_writes = *new SlotWrites; // never destroyed: a write may be under way when the game closes

void write_file(const stdfs::path &path, std::vector<uint8_t> payload, int slot, uint64_t order) {
    const uint64_t hash = payload_hash(payload);
    const std::vector<uint8_t> packed = lz_compress(payload);
    uint8_t header[HEADER_BYTES] = {};
    std::memcpy(header, FILE_MAGIC, sizeof FILE_MAGIC);
    put32(header + HDR_VERSION, FILE_VERSION);
    put32(header + HDR_FLAGS, 1);
    put64(header + HDR_BUILD, build_fingerprint());
    put64(header + HDR_TIME, uint64_t(std::time(nullptr)));
    put64(header + HDR_SIZE, payload.size());
    put64(header + HDR_HASH, hash);
    put64(header + HDR_STORED, packed.size());
    g_writes.end(slot, order, [&] {
        std::error_code ec;
        stdfs::create_directories(path.parent_path(), ec);
        stdfs::path partial = path;
        partial += ".tmp";
        bool ok = false;
        if (std::FILE *out = open_file(partial, "wb")) {
            ok = std::fwrite(header, 1, sizeof header, out) == sizeof header &&
                 std::fwrite(packed.data(), 1, packed.size(), out) == packed.size();
            ok = std::fclose(out) == 0 && ok;
        }
        if (ok) stdfs::rename(partial, path, ec);
        if (!ok || ec) {
            stdfs::remove(partial, ec);
            LOG("state: slot %d not saved (the file could not be written)", slot);
            say(L("Error saving slot ") + std::to_string(slot));
            return;
        }
        LOG("state: slot %d saved (%zu KiB, %zu KiB in the file)", slot, payload.size() >> 10, packed.size() >> 10);
        notify(Event::Saved, slot);
    });
}

enum class SlotStatus { Ok, Empty, Damaged, OtherBuild };

SlotStatus read_file(int slot, uint64_t &saved_at, std::vector<uint8_t> *payload) {
    const stdfs::path path = slot_file(slot);
    std::FILE *in = open_file(path, "rb");
    if (!in) return SlotStatus::Empty;
    uint8_t header[HEADER_BYTES] = {};
    SlotStatus status = SlotStatus::Ok;
    if (std::fread(header, 1, sizeof header, in) != sizeof header || std::memcmp(header, FILE_MAGIC, 8) != 0) {
        status = SlotStatus::Damaged;
    } else if (get32(header + HDR_VERSION) != FILE_VERSION || get64(header + HDR_BUILD) != build_fingerprint()) {
        status = SlotStatus::OtherBuild;
    }
    saved_at = get64(header + HDR_TIME);
    if (status == SlotStatus::Ok && payload) {
        const uint64_t size = get64(header + HDR_SIZE), stored = get64(header + HDR_STORED);
        std::error_code ec;
        const uint64_t file_size = stdfs::file_size(path, ec);
        if (ec || size > MAX_PAYLOAD || stored > MAX_PAYLOAD || stored != file_size - HEADER_BYTES) {
            status = SlotStatus::Damaged;
        } else {
            std::vector<uint8_t> packed(static_cast<size_t>(stored));
            const bool complete = std::fread(packed.data(), 1, packed.size(), in) == packed.size();
            const bool compressed = get32(header + HDR_FLAGS) & 1;
            if (!complete) {
                status = SlotStatus::Damaged;
            } else if (compressed) {
                if (!lz_decompress(packed, *payload, size_t(size))) status = SlotStatus::Damaged;
            } else {
                *payload = std::move(packed);
            }
            if (status == SlotStatus::Ok && payload_hash(*payload) != get64(header + HDR_HASH))
                status = SlotStatus::Damaged;
        }
    }
    std::fclose(in);
    return status;
}

// ---- the requests, at the safe point ----

void save_slot(int slot) {
    pica::before_save();
    std::string error;
    std::vector<uint8_t> payload = capture(size_t(96) << 20, error);
    if (payload.empty()) {
        LOG("state: slot %d not saved (%s)", slot, error.c_str());
        say(L("Error saving slot ") + std::to_string(slot));
        return;
    }
    // compressed and written on the side, so the game goes on meanwhile
    const stdfs::path path = slot_file(slot);
    std::error_code ec;
    stdfs::create_directories(path.parent_path(), ec);
    const uint64_t order = g_writes.begin(slot);
    std::thread([path, slot, order, p = std::move(payload)]() mutable {
        write_file(path, std::move(p), slot, order);
    }).detach();
    // its picture and place, for the pause menu's cards
    frontend::save_screen_picture(utf8(path) + ".png");
    if (std::FILE *f = open_file(from_utf8(utf8(path) + ".txt"), "wb")) {
        const std::string place = frontend::current_place();
        std::fwrite(place.data(), 1, place.size(), f);
        std::fclose(f);
    }
    say(slot_message(L("Slot %d saved"), slot));
}

// rewind and goal replays (defined below)
void rewind_take();
bool rewind_back();
void rewind_clear();
bool replay_begin(int from_tag);
bool replay_step();
bool replay_end();
bool replay_under_way();

bool load_slot(int slot) {
    uint64_t saved_at = 0;
    std::vector<uint8_t> payload;
    g_writes.wait(slot); // saved a moment ago: that state, not the one before
    switch (read_file(slot, saved_at, &payload)) {
    case SlotStatus::Empty: say(slot_message(L("Slot %d is empty"), slot)); return false;
    case SlotStatus::Damaged:
        LOG("state: slot %d: damaged file", slot);
        say(slot_message(L("Slot %d: damaged file"), slot));
        return false;
    case SlotStatus::OtherBuild:
        LOG("state: slot %d was saved by another build of the game", slot);
        say(slot_message(L("Slot %d: from another build of the game"), slot));
        return false;
    case SlotStatus::Ok: break;
    }
    pica::before_save();
    std::string error;
    const std::vector<uint8_t> before = capture(payload.size() + (size_t(4) << 20), error);
    if (before.empty()) {
        LOG("state: slot %d not loaded now (%s)", slot, error.c_str());
        say(slot_message(L("Slot %d: damaged file"), slot));
        return false;
    }
    const bool applied = apply(payload, &before, error);
    hle::gsp_hold_picture(); // (the state taken just before comes back in the middle of a picture too)
    if (!applied) {
        LOG("state: slot %d cannot be loaded (%s)", slot, error.c_str());
        say(slot_message(L("Slot %d: damaged file"), slot));
        return true; // the game was brought back as it was: its threads are new all the same
    }
    LOG("state: slot %d loaded", slot);
    notify(Event::Loaded, slot);
    say(slot_message(L("Slot %d loaded"), slot));
    frontend::achievements::manager().notify_rl_casual("save_state");
    frontend::speedrun::assist("save_state"); // a speedrun is assisted from then on, as on DS
    rewind_clear();
    return true;
}

// ---- the application's restart ----
//
// A game can ask the console to start it again (APT DoApplicationJump to its own title, then
// svcExitProcess): Inazuma Eleven 3 does it after a lost story match, to go back to its title
// screen. The console ends the process and starts the title anew. Here the process goes on (the
// launcher watches it) and the game goes back to its boot state instead: the state taken at the
// very first safe point, before any guest code ran. Everything the game had goes (memory, threads,
// services, modules, GPU, sound); the files on disk stay, the player's game saves among them, as
// they are not part of a state.

std::vector<uint8_t> g_boot;      // the boot state (kernel lock)
bool g_boot_wanted = false;       // taken at the next safe point (kernel lock)
std::atomic<bool> g_restart{false}; // the game restarts at the next safe point
std::atomic<uint32_t> g_restarts{0}; // restart_now() so far

// kernel lock held, at a safe point (nothing runs guest code)
void take_boot_state() {
    g_boot_wanted = false;
    hle::get_service("srv:"); // every service now, so the state holds the memory they map (the DSP's)
    std::string error;
    g_boot = capture(size_t(32) << 20, error);
    if (g_boot.empty())
        LOG("state: no boot state (%s): the game cannot restart in place", error.c_str());
    else
        LOG("state: boot state kept (%zu KiB), for the game's restarts", g_boot.size() >> 10);
}

void resume_ask_again(); // below

// kernel lock held, kernel::can_save(): the game starts again from its boot state
void restart_now() {
    g_restart.store(false, std::memory_order_release);
    {
        std::lock_guard lk(g_request_lock);
        g_request = Request::None; // a quick save or load asked for meanwhile no longer applies
        kernel::savestate_pending.store(g_boot_wanted, std::memory_order_release);
    }
    resume_ask_again();
    if (g_boot.empty()) fatal("The game asked to start again, and it cannot restart in place (see the log).");
    std::string error;
    apply(g_boot, nullptr, error, nullptr, "the boot state");
    kernel::write_datetime(); // the console's clock goes on
    rewind_clear();            // going back across the restart would bring the old run back
    g_restarts.fetch_add(1, std::memory_order_release);
    LOG("state: the game restarted from its boot state");
}

// the thread that ended the process (svc.cpp), parked
void restart_application(std::unique_lock<std::mutex> &, kernel::Thread *) {
    g_restart.store(true, std::memory_order_release);
    kernel::savestate_pending.store(true, std::memory_order_release); // or at another thread's safe point
    if (!kernel::can_save()) return;
    restart_now();
    throw kernel::Retired{};
}

// ---- going on after the phone ended the program ----
//
// One state apart from the player's slots (resume_file.h), asked for when the phone puts the game away
// and used up by the next start. Off unless IE3_RESUME=1: no screen offers it yet. Also how the game goes on after the
// graphics card was lost (resume_file::want).


bool resume_on() { return resume_file::wanted(); }

stdfs::path resume_path() { return platform::data_dir() / "savestates" / (g_stem + ".resume"); }

// this program, this game with its update, and the mods as they were applied
resume_file::Print resume_maker() {
    resume_file::Sha256 h;
    h.add(std::to_string(build_fingerprint()));
    h.add(mods::applied_print());
    return h.done();
}

enum class Resume { Idle, Asked, Taking, Dropped, Done };
std::mutex g_resume_lock;
std::condition_variable g_resume_cv;
Resume g_resume = Resume::Idle;
bool g_resume_kept = false;
bool g_resume_look = false; // the start has not looked for a resume file yet (kernel lock)

// The flag that brings the game to a safe point was just cleared: not for a file asked for meanwhile.
void resume_ask_again() {
    std::lock_guard lk(g_resume_lock);
    if (g_resume == Resume::Asked) kernel::savestate_pending.store(true, std::memory_order_release);
}

// Kernel lock held, at a safe point. True when the file is whole and on the disk.
bool resume_take() {
    std::string why;
    const auto no = [&](const std::string &reason) {
        LOG("resume: not kept (%s)", reason.c_str());
        return false;
    };
    if (replay_under_way()) return no("a replay");
    if (frontend::rewind_held()) return no("the rewind");
    if (!hle::fs::saves_settled()) return no("the game is saving");
    resume_file::Print saves{};
    if (!resume_file::print_folders(hle::fs::kept_folders(), saves, why)) return no(why);
    pica::before_save();
    const std::vector<uint8_t> payload = capture(size_t(96) << 20, why);
    if (payload.empty()) return no(why);
    const std::vector<uint8_t> packed = lz_compress(payload);
    std::error_code ec;
    stdfs::create_directories(resume_path().parent_path(), ec);
    if (!resume_file::write(resume_path(), resume_maker(), saves, payload.size(), packed, why)) return no(why);
    LOG("resume: kept (%zu KiB, %zu KiB in the file)", payload.size() >> 10, packed.size() >> 10);
    return true;
}

// Kernel lock held, at the first safe point, with the boot state taken. True when the game goes on from the file.
bool resume_go_on() {
    g_resume_look = false;
    if (!resume_on()) {
        if (!resume_file::discard(resume_path())) LOG("resume: an old file stays");
        return false;
    }
    std::string why;
    resume_file::Print saves{};
    if (g_boot.empty() || !resume_file::print_folders(hle::fs::kept_folders(), saves, why)) {
        resume_file::discard(resume_path());
        LOG("resume: a normal start (%s)", why.empty() ? "no boot state" : why.c_str());
        return false;
    }
    resume_file::Taken file = resume_file::take(resume_path(), resume_maker(), saves);
    if (!file.there) return false;
    std::vector<uint8_t> payload;
    if (file.good && !lz_decompress(file.packed, payload, size_t(file.size))) file.good = false, file.why = "damaged";
    if (!file.good) {
        LOG("resume: a normal start (%s)", file.why.c_str());
        return false;
    }
    std::string error;
    if (!apply(payload, &g_boot, error, nullptr, "the resume file", true)) {
        kernel::write_datetime();
        LOG("resume: a normal start (%s)", error.c_str());
        return true; // from the boot state, with new threads
    }
    kernel::write_datetime(); // the console's clock goes on: days may have gone by
    LOG("resume: the game goes on where it was");
    frontend::achievements::manager().notify_rl_casual("save_state");
    frontend::speedrun::assist("save_state");
    rewind_clear();
    return true;
}

// At the safe point (kernel.cpp): carries out the pending request. After a load, this host thread's
// guest thread is gone: it unwinds (kernel::Retired) and ends.
void safe_point(std::unique_lock<std::mutex> &, kernel::Thread *) {
    if (!kernel::can_save()) return; // a thread is busy: the next safe point
    if (g_boot_wanted) take_boot_state();
    if (g_resume_look && resume_go_on()) throw kernel::Retired{};
    if (g_restart.load(std::memory_order_acquire)) {
        restart_now();
        throw kernel::Retired{};
    }
    if (std::unique_lock ask(g_resume_lock); g_resume == Resume::Asked) {
        g_resume = Resume::Taking;
        ask.unlock();
        const bool kept = resume_take();
        ask.lock();
        if (g_resume == Resume::Dropped) { // nobody waits for it any more: the game may have gone on
            resume_file::discard(resume_path());
            g_resume = Resume::Idle;
        } else {
            g_resume = Resume::Done;
            g_resume_kept = kept;
        }
        g_resume_cv.notify_all();
    }
    Request request;
    int slot;
    {
        std::lock_guard lk(g_request_lock);
        request = g_request;
        slot = g_request_slot;
        g_request = Request::None;
        kernel::savestate_pending.store(false, std::memory_order_release);
    }
    resume_ask_again();
    bool loaded = false;
    switch (request) {
    case Request::Save: save_slot(slot); break;
    case Request::Load: loaded = load_slot(slot); break;
    case Request::RewindCapture: rewind_take(); break;
    case Request::RewindStep: loaded = rewind_back(); break;
    case Request::ReplayBegin: loaded = replay_begin(slot - 1); break;
    case Request::ReplayStep: loaded = replay_step(); break;
    case Request::ReplayEnd: loaded = replay_end(); break;
    case Request::None: break;
    }
    if (loaded) throw kernel::Retired{};
}

// ---- rewind ----
//
// Guest memory is most of a state (80 MB in the field) and little of it changes from one state to
// the next, so rewind keeps it apart: the newest state's memory, page by page (PageStore), and for
// each older state the pages that differ. Capturing compares with the store the pages the game
// wrote since the last capture (write tracking, see store_capture) and keeps only the ones that
// changed. The rest of a state (fibers, services, kernel: a few hundred KiB) is
// kept whole for the newest and as XOR deltas for the older ones.


// the guest memory of the newest rewind state
struct PageStore {
    std::vector<uint32_t> pages; // committed page numbers, ascending
    std::vector<uint8_t> data;   // their bytes, pages.size() * PAGE
};

struct RewindState {
    int tag = -1; // the game frame it was taken at (savestate::rewind_tag_now)
    PageDelta memory;
    std::vector<uint8_t> rest; // XOR deltas of the rest, part by part
    size_t bytes() const { return memory.bytes() + rest.size(); }
};

struct RewindBuffer {
    bool enabled = false;
    bool configured = false;      // the settings have been read
    size_t full = rewind_memory::kFull;   // the most bytes, all deltas together (as the DS engine)
    size_t budget = rewind_memory::kFull; // now: less while the PC is short of memory
    size_t freed = 0;                     // since the C library gave any back to the system
    int every = REWIND_EVERY;
    size_t capacity = 0;          // most older states kept
    PageStore store;              // the newest state's memory
    std::vector<uint8_t> newest;  // the rest of the newest state, whole
    std::vector<size_t> newest_parts; // where its parts start
    int newest_tag = -1;          // the game frame the newest was taken at
    bool newest_applied = false;  // a step already went back to `newest`
    std::deque<RewindState> older; // oldest at the front
    size_t older_bytes = 0;
    std::vector<uint8_t> spare;   // reused capture buffers
    std::vector<size_t> spare_parts;
    uint64_t capture_count = 0, capture_ns = 0;
    uint64_t frame = 0;           // VBlanks counted by rewind_frame
    int since_capture = 0;        // VBlanks since the last capture was asked for
    int last_step_game_frame = -1;
    bool held = false, at_end = false;
};
std::mutex g_rw_lock; // the buffer is used at the safe point and configured from the frontend
RewindBuffer g_rw;
std::atomic<int> g_tag_now{0}; // the game frame now (the frontend's count, rewind_tag_now)

// A goal replay (frontend/goal_replay.cpp): copies of the kept states from a game frame on, the
// newest first rebuilt from the rewind memory without changing it, then played forward: each
// state's memory is the one before it with the step's delta. The state from before the replay
// is kept whole to come back to.
struct ReplayStep {
    int tag = -1;
    std::vector<uint8_t> rest;                         // the rest of the state, whole
    PageDelta delta;                                   // from the state before (changed pages: XOR)
    std::map<uint32_t, std::vector<uint8_t>> added;    // the pages new since the state before
};
struct Replay {
    PageStore store;              // the memory of the state loaded last
    std::vector<ReplayStep> steps; // steps[0]: the first state (no delta)
    size_t at = 0;                // the step loaded last
    std::vector<uint8_t> before;  // the state from before the replay, whole
};
Replay g_replay;                       // at the safe point only
std::atomic<bool> g_replay_on{false};  // from the begin's load to the end's
std::atomic<int> g_replay_tag{-1};     // the tag of the state loaded last
std::atomic<int> g_replay_next{-1};    // the tag of the next kept state, -1 at the last one
std::atomic<uint32_t> g_replay_loads{0};

// the committed pages of guest memory now
std::vector<uint32_t> committed_pages() {
    std::vector<uint32_t> pages;
    mem::committed_pages(pages);
    return pages;
}

// what the last capture cost, for IE3_REWIND_TIMING
struct CaptureStats {
    bool tracked = false;
    size_t looked = 0; // pages compared
    size_t missed = 0; // pages found changed by the check sweep without having been written
    long long take_us = 0;
};
CaptureStats g_capture_stats;
size_t g_verify_at = 0;          // where the check sweep goes on
uint64_t g_missed_total = 0;
constexpr size_t VERIFY_SHARE = 256; // the sweep compares 1/256 of the pages a capture (all in 17 s)

// The store is guest memory now: the written pages are tracked from here (tracking is started
// when it isn't on; after it failed a few times, every capture compares all the pages).
void track_from_here() {
    static int failures = 0;
    static std::vector<uint32_t> discard;
    if (mem::tracking()) mem::take_written(discard);
    else if (failures < 3 && !mem::start_tracking()) failures++;
}

// Brings `store` up to guest memory now; `delta` gets what turns the new store back into the old.
//
// With write tracking (mem::start_tracking), only the pages written since the last capture can
// differ from the store, so only they are compared. A sweep also compares a share of the other
// pages each capture (all of them every VERIFY_SHARE captures): a write tracking didn't see (a
// debugger or a tool writing into the process) is caught there and kept like any change.
// Without it (no fault handler, host pages of another size), every page is compared.
void store_capture(PageStore &store, PageDelta *delta) {
    const std::vector<uint32_t> now = committed_pages();
    CaptureStats &stats = g_capture_stats;
    stats = {};
    if (now == store.pages && mem::tracking()) {
        static std::vector<uint32_t> written;
        auto t0 = std::chrono::steady_clock::now();
        mem::take_written(written);
        stats.take_us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        if (mem::tracking()) { // (still: take_written stops it if the pages can't be protected again)
            stats.tracked = true;
            // store indexes to compare: the written pages, then the sweep's share of the others
            static std::vector<uint32_t> look;
            look.clear();
            for (uint32_t page : written) {
                auto it = std::lower_bound(store.pages.begin(), store.pages.end(), page);
                if (it != store.pages.end() && *it == page) look.push_back(uint32_t(it - store.pages.begin()));
            }
            const size_t from_written = look.size();
            // IE3_REWIND_VERIFY: every page, each capture (a test that tracking misses nothing)
            static const bool verify_all = std::getenv("IE3_REWIND_VERIFY") != nullptr;
            const size_t share = verify_all ? store.pages.size()
                                            : std::min(store.pages.size(), (store.pages.size() + VERIFY_SHARE - 1) / VERIFY_SHARE);
            for (size_t k = 0; k < share; k++) {
                if (g_verify_at >= store.pages.size()) g_verify_at = 0;
                const uint32_t i = uint32_t(g_verify_at++);
                if (!std::binary_search(look.begin(), look.begin() + std::ptrdiff_t(from_written), i)) look.push_back(i);
            }
            stats.looked = look.size();
            std::sort(look.begin(), look.end()); // the delta lists its pages in order
            for (uint32_t i : look) {
                uint8_t *old = store.data.data() + size_t(i) * mem::PAGE;
                const uint8_t *cur = mem::ptr(now[i] * mem::PAGE);
                if (std::memcmp(old, cur, mem::PAGE) == 0) continue;
                if (!std::binary_search(written.begin(), written.end(), now[i])) {
                    stats.missed++;
                    if (g_missed_total++ < 8 || verify_all) LOG("rewind: page %08x changed without a write seen; kept", now[i] * mem::PAGE);
                }
                if (delta) delta->changed(now[i], old, cur);
                std::memcpy(old, cur, mem::PAGE);
            }
            return;
        }
    }
    stats.looked = now.size();
    if (now == store.pages) {
        // every page compared (on every core: reading all of guest memory is what it costs)
        static Pool pool(4);
        std::vector<std::vector<uint32_t>> changed(8);
        pool.run_lanes([&](int lane, int lanes) {
            const size_t per = (now.size() + size_t(lanes) - 1) / size_t(lanes);
            const size_t begin = std::min(now.size(), per * size_t(lane)), end = std::min(now.size(), begin + per);
            for (size_t i = begin; i < end; i++)
                if (std::memcmp(store.data.data() + i * mem::PAGE, mem::ptr(now[i] * mem::PAGE), mem::PAGE) != 0)
                    changed[size_t(lane)].push_back(uint32_t(i));
        });
        for (const auto &list : changed) {
            for (uint32_t i : list) {
                uint8_t *old = store.data.data() + size_t(i) * mem::PAGE;
                const uint8_t *cur = mem::ptr(now[i] * mem::PAGE);
                if (delta) delta->changed(now[i], old, cur);
                std::memcpy(old, cur, mem::PAGE);
            }
        }
        track_from_here();
        return;
    }
    // pages came and went: the store is built again
    PageStore next;
    next.pages = now;
    next.data.resize(now.size() * mem::PAGE);
    size_t j = 0;
    for (size_t i = 0; i < now.size(); i++) {
        uint8_t *dst = next.data.data() + i * mem::PAGE;
        std::memcpy(dst, mem::ptr(now[i] * mem::PAGE), mem::PAGE);
        while (j < store.pages.size() && store.pages[j] < now[i]) {
            if (delta) delta->removed(store.pages[j], store.data.data() + j * mem::PAGE); // gone since
            j++;
        }
        const bool had = j < store.pages.size() && store.pages[j] == now[i];
        if (delta) {
            if (!had) {
                delta->pages.push_back(now[i] | PageDelta::ADDED); // new since: it goes away
            } else if (std::memcmp(store.data.data() + j * mem::PAGE, dst, mem::PAGE) != 0) {
                delta->changed(now[i], store.data.data() + j * mem::PAGE, dst);
            }
        }
        if (had) j++;
    }
    for (; j < store.pages.size() && delta; j++) delta->removed(store.pages[j], store.data.data() + j * mem::PAGE);
    store = std::move(next);
    track_from_here();
}

// turns `store` into the memory of the state before, with `delta`
void store_undo(PageStore &store, const PageDelta &delta) {
    auto find = [&](uint32_t page) -> uint8_t * {
        auto it = std::lower_bound(store.pages.begin(), store.pages.end(), page);
        return it != store.pages.end() && *it == page ? store.data.data() + size_t(it - store.pages.begin()) * mem::PAGE
                                                       : nullptr;
    };
    std::map<uint32_t, const uint8_t *> come_back; // removed pages: their old bytes
    std::vector<uint32_t> go_away;                 // added pages
    size_t at = 0;
    for (uint32_t entry : delta.pages) {
        const uint32_t page = entry & PageDelta::NUMBER;
        if (entry & PageDelta::ADDED) {
            go_away.push_back(page);
        } else if (entry & PageDelta::REMOVED) {
            come_back[page] = delta.data.data() + at;
            at += mem::PAGE;
        } else {
            const uint32_t length = get32(delta.data.data() + at);
            at += 4;
            if (uint8_t *bytes = find(page)) apply_page_runs(bytes, delta.data.data() + at, length);
            at += length;
        }
    }
    if (come_back.empty() && go_away.empty()) return;
    std::map<uint32_t, const uint8_t *> all;
    for (size_t i = 0; i < store.pages.size(); i++) all[store.pages[i]] = store.data.data() + i * mem::PAGE;
    for (uint32_t p : go_away) all.erase(p);
    for (auto &[p, bytes] : come_back) all[p] = bytes;
    PageStore next;
    next.pages.reserve(all.size());
    next.data.resize(all.size() * mem::PAGE);
    size_t i = 0;
    for (auto &[p, bytes] : all) {
        next.pages.push_back(p);
        std::memcpy(next.data.data() + i * mem::PAGE, bytes, mem::PAGE);
        i++;
    }
    store = std::move(next);
}

// writes a store into guest memory: pages committed and dropped to match, changed pages copied
void store_load_from(const PageStore &store) {
    const std::vector<uint32_t> now = committed_pages();
    size_t j = 0;
    for (uint32_t p : now) { // drop what the state doesn't have
        while (j < store.pages.size() && store.pages[j] < p) j++;
        if (j < store.pages.size() && store.pages[j] == p) continue;
        mem::decommit(p * mem::PAGE, mem::PAGE);
    }
    for (size_t i = 0; i < store.pages.size(); i++) {
        const uint32_t addr = store.pages[i] * mem::PAGE;
        if (!mem::is_committed(addr)) mem::commit(addr, mem::PAGE);
        const uint8_t *src = store.data.data() + i * mem::PAGE;
        if (std::memcmp(mem::ptr(addr), src, mem::PAGE) != 0) std::memcpy(mem::ptr(addr), src, mem::PAGE);
    }
}

void store_load() { store_load_from(g_rw.store); }
void replay_store_load() { store_load_from(g_replay.store); }

// drops the oldest states beyond the count or memory limits, `most` of them
void rewind_shrink(size_t most = SIZE_MAX) {
    for (; most > 0 && !g_rw.older.empty() && (g_rw.older.size() > g_rw.capacity || g_rw.older_bytes > g_rw.budget); most--) {
        g_rw.older_bytes -= g_rw.older.front().bytes();
        g_rw.freed += g_rw.older.front().bytes();
        g_rw.older.pop_front();
    }
}

// Every two seconds: what the rewind may keep follows the memory the PC has left. Nothing is said to the player.
void rewind_follow_memory() {
    static auto next = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return;
    next = now + std::chrono::seconds(2);
    const size_t before = g_rw.budget;
    const uint64_t left = rewind_memory::available();
    g_rw.budget = rewind_memory::budget(before, g_rw.older_bytes, left, g_rw.full);
    if (g_rw.budget < before)
        LOG("rewind: %llu MB of memory left on this PC: %zu MB at most for the rewind", (unsigned long long)(left >> 20), g_rw.budget >> 20);
}

void rewind_drop() {
    mem::stop_tracking(); // nothing to compare with: writes go on without faults
    g_rw.store = {};
    g_rw.newest = {};
    g_rw.newest_applied = false;
    g_rw.older = {};
    g_rw.older_bytes = 0;
    g_rw.spare = {};
}

// Up to 256 MB are freed in small pieces, in the heap of whichever guest thread took each state; the
// next states go to other heaps (a load or a rewind step makes new threads). glibc would keep it all, in
// up to 8 heaps per processor: some gigabytes after a few rewinds. Other systems have one heap.
void give_memory_back() {
#ifdef __GLIBC__
    const auto started = std::chrono::steady_clock::now();
    malloc_trim(0);
    LOG("rewind: free memory given back in %.1f ms",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
#endif
}

void rewind_clear() {
    std::lock_guard lk(g_rw_lock);
    rewind_drop();
    give_memory_back();
}

void rewind_take() {
    std::lock_guard lk(g_rw_lock);
    if (!g_rw.enabled) return;
    const auto started = std::chrono::steady_clock::now();
    std::vector<uint8_t> &current = g_rw.spare;
    current.clear();
    current.reserve(g_rw.newest.size() + (size_t(64) << 10));
    // No GPU write-back here: copying the enhanced images back each time would cost more than the
    // rest of the capture. A rewind step keeps them instead, and the game draws its next frame
    // over them; only quick saves hold the images in guest memory.
    state::Io io(current, false);
    g_rw.spare_parts.assign(1, 0);
    io.parts = &g_rw.spare_parts;
    serialize_all(io, false);
    if (!io.ok()) {
        LOG("rewind: state not taken (%s)", io.error().c_str());
        return;
    }
    static const bool timing = std::getenv("IE3_REWIND_TIMING") != nullptr;
    auto ms = [&] { return double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count()) / 1000.0; };
    const double t_rest = ms();
    if (!g_rw.newest.empty()) {
        RewindState back;
        back.tag = g_rw.newest_tag;
        store_capture(g_rw.store, &back.memory);
        const double t_mem = ms();
        back.rest = parts_delta(g_rw.newest, g_rw.newest_parts, current, g_rw.spare_parts);
        static uint64_t faults_before = 0;
        if (timing && g_rw.capture_count % 30 == 0) {
            const uint64_t faults = mem::write_fault_count();
            LOG("rewind timing: rest %.2f ms (%zu KiB, delta %zu KiB), memory %.2f ms (%zu pages changed, delta %zu KiB, "
                "%zu pages compared, %s, take %lld us), xor %.2f ms, %llu write faults in 30 captures",
                t_rest, current.size() >> 10, back.rest.size() >> 10, t_mem - t_rest, back.memory.pages.size(),
                back.memory.bytes() >> 10, g_capture_stats.looked, g_capture_stats.tracked ? "tracked" : "all",
                g_capture_stats.take_us, ms() - t_mem, (unsigned long long)(faults - faults_before));
            faults_before = faults;
        }
        g_rw.older_bytes += back.bytes();
        g_rw.older.push_back(std::move(back));
        rewind_follow_memory();
        rewind_shrink(rewind_memory::kDropsAtOnce);
#ifdef __GLIBC__
        // it keeps what is freed between two blocks in use
        if (g_rw.budget < g_rw.full && g_rw.freed >= rewind_memory::kGiveBack) malloc_trim(0), g_rw.freed = 0;
#endif
    } else {
        store_capture(g_rw.store, nullptr);
    }
    g_rw.newest.swap(current); // the previous newest becomes the spare buffer
    g_rw.newest_parts.swap(g_rw.spare_parts);
    g_rw.newest_tag = g_tag_now.load(std::memory_order_acquire);
    g_rw.newest_applied = false;
    g_rw.capture_count++;
    g_rw.capture_ns += uint64_t(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
}

// one state back; true when a state was loaded
bool rewind_back() {
    std::lock_guard lk(g_rw_lock);
    if (g_rw.newest.empty()) return false;
    // once the newest has been loaded, go one older; at the oldest, load it again
    if (g_rw.newest_applied && !g_rw.older.empty()) {
        RewindState &back = g_rw.older.back();
        store_undo(g_rw.store, back.memory);
        g_rw.newest = undo_parts(back.rest, g_rw.newest, &g_rw.newest_parts);
        g_rw.newest_tag = back.tag;
        g_rw.older_bytes -= back.bytes();
        g_rw.older.pop_back();
    }
    std::string error;
    apply(g_rw.newest, nullptr, error, store_load);
    track_from_here(); // guest memory is the store again
    g_rw.newest_applied = true;
    frontend::achievements::manager().notify_rl_casual("save_state");
    return true;
}

// the store turned into the next state's memory with a replay step (the opposite of store_undo)
void store_redo(PageStore &store, const ReplayStep &step) {
    auto find = [&](uint32_t page) -> uint8_t * {
        auto it = std::lower_bound(store.pages.begin(), store.pages.end(), page);
        return it != store.pages.end() && *it == page ? store.data.data() + size_t(it - store.pages.begin()) * mem::PAGE
                                                       : nullptr;
    };
    std::vector<uint32_t> go_away;
    bool comes = false;
    size_t at = 0;
    for (uint32_t entry : step.delta.pages) {
        const uint32_t page = entry & PageDelta::NUMBER;
        if (entry & PageDelta::ADDED) {
            comes = true; // new in the next state: its bytes are in step.added
        } else if (entry & PageDelta::REMOVED) {
            go_away.push_back(page); // gone in the next state
            at += mem::PAGE;
        } else {
            const uint32_t length = get32(step.delta.data.data() + at);
            at += 4;
            if (uint8_t *bytes = find(page)) apply_page_runs(bytes, step.delta.data.data() + at, length); // XOR: both ways
            at += length;
        }
    }
    if (!comes && go_away.empty()) return;
    std::map<uint32_t, const uint8_t *> all;
    for (size_t i = 0; i < store.pages.size(); i++) all[store.pages[i]] = store.data.data() + i * mem::PAGE;
    for (uint32_t p : go_away) all.erase(p);
    for (auto &[p, bytes] : step.added) all[p] = bytes.data();
    PageStore next;
    next.pages.reserve(all.size());
    next.data.resize(all.size() * mem::PAGE);
    size_t i = 0;
    for (auto &[p, bytes] : all) {
        next.pages.push_back(p);
        std::memcpy(next.data.data() + i * mem::PAGE, bytes, mem::PAGE);
        i++;
    }
    store = std::move(next);
}

void replay_publish() {
    g_replay_tag.store(g_replay.steps[g_replay.at].tag, std::memory_order_release);
    g_replay_next.store(g_replay.at + 1 < g_replay.steps.size() ? g_replay.steps[g_replay.at + 1].tag : -1,
                        std::memory_order_release);
    g_replay_loads.fetch_add(1, std::memory_order_acq_rel);
}

// kernel lock held, at the safe point: the copies from `from_tag` on, the state now kept, the
// first copy loaded. False (nothing changed) when no kept state is at or after `from_tag`.
bool replay_begin(int from_tag) {
    std::unique_lock lk(g_rw_lock);
    g_replay = Replay{};
    const size_t n = g_rw.older.size();
    if (g_rw.newest.empty() || g_rw.newest_tag < from_tag) {
        LOG("[replay] not started: no rewind state from game frame %d", from_tag);
        g_replay_tag.store(-2, std::memory_order_release); // tells the frontend it could not start
        g_replay_loads.fetch_add(1, std::memory_order_acq_rel);
        return false;
    }
    const auto started = std::chrono::steady_clock::now();
    // from the newest back: each step's forward delta, until the first state at or after from_tag
    PageStore store = g_rw.store;
    std::vector<uint8_t> rest = g_rw.newest;
    int tag = g_rw.newest_tag;
    std::vector<ReplayStep> backwards;
    for (size_t k = n; k-- > 0;) {
        const RewindState &d = g_rw.older[k];
        if (d.tag < from_tag) break;
        ReplayStep step;
        step.tag = tag;
        step.rest = rest;
        step.delta = d.memory;
        for (uint32_t entry : d.memory.pages) {
            if (!(entry & PageDelta::ADDED)) continue;
            const uint32_t page = entry & PageDelta::NUMBER;
            auto it = std::lower_bound(store.pages.begin(), store.pages.end(), page);
            if (it != store.pages.end() && *it == page) {
                const uint8_t *bytes = store.data.data() + size_t(it - store.pages.begin()) * mem::PAGE;
                step.added[page] = std::vector<uint8_t>(bytes, bytes + mem::PAGE);
            }
        }
        backwards.push_back(std::move(step));
        store_undo(store, d.memory);
        rest = undo_parts(d.rest, rest);
        tag = d.tag;
    }
    lk.unlock();
    ReplayStep first;
    first.tag = tag;
    first.rest = std::move(rest);
    g_replay.steps.push_back(std::move(first));
    for (size_t i = backwards.size(); i-- > 0;) g_replay.steps.push_back(std::move(backwards[i]));
    g_replay.store = std::move(store);
    // the state now, whole, to come back to (the GPU's images in guest memory, as a quick save)
    pica::before_save();
    std::string error;
    g_replay.before = capture(size_t(96) << 20, error);
    if (g_replay.before.empty()) {
        LOG("[replay] not started: the state now could not be kept (%s)", error.c_str());
        g_replay = Replay{};
        g_replay_tag.store(-2, std::memory_order_release);
        g_replay_loads.fetch_add(1, std::memory_order_acq_rel);
        return false;
    }
    g_replay_on.store(true, std::memory_order_release);
    g_replay.at = 0;
    apply(g_replay.steps[0].rest, nullptr, error, replay_store_load);
    replay_publish();
    LOG("[replay] from game frame %d (%zu kept states, %.1f ms to prepare)", g_replay.steps[0].tag, g_replay.steps.size(),
        double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count()) /
            1000.0);
    return true;
}

// kernel lock held, at the safe point: the next kept state (a drift lasts until it at most)
bool replay_step() {
    if (!g_replay_on.load(std::memory_order_acquire) || g_replay.at + 1 >= g_replay.steps.size()) return false;
    g_replay.at++;
    store_redo(g_replay.store, g_replay.steps[g_replay.at]);
    std::string error;
    apply(g_replay.steps[g_replay.at].rest, nullptr, error, replay_store_load);
    replay_publish();
    return true;
}

// kernel lock held, at the safe point: the state from before the replay, back
bool replay_end() {
    if (!g_replay_on.load(std::memory_order_acquire)) return false;
    std::string error;
    std::vector<uint8_t> before = std::move(g_replay.before);
    g_replay = Replay{};
    apply(before, nullptr, error, nullptr, "the state from before the replay");
    g_replay_on.store(false, std::memory_order_release);
    g_replay_tag.store(-1, std::memory_order_release);
    g_replay_next.store(-1, std::memory_order_release);
    g_replay_loads.fetch_add(1, std::memory_order_acq_rel);
    LOG("[replay] back to the match");
    return true;
}

bool replay_under_way() { return g_replay_on.load(std::memory_order_acquire); }

} // namespace

// ---- the frontend's side ----

// g_rw_lock held
static void configure_locked(bool enabled, int seconds, int every) {
    g_rw.enabled = enabled;
    g_rw.configured = true;
    g_rw.every = std::max(1, every);
    g_rw.capacity = size_t(std::max(1, seconds * 60 / g_rw.every));
    if (!enabled) rewind_drop();
    rewind_shrink();
}

void init(const std::string &stem) {
    if (!stem.empty()) g_stem = stem;
    kernel::savestate_safe_point = safe_point;
    kernel::restart_application = restart_application;
    g_boot_wanted = true; // before the game's first instruction
    g_resume_look = true;
    kernel::savestate_pending.store(true, std::memory_order_release);
    std::lock_guard lk(g_rw_lock);
    if (!g_rw.configured) configure_locked(true, 30, REWIND_EVERY); // until the settings are read
}

void request_save(int slot) {
    if (slot >= 1 && slot <= SLOTS) post(Request::Save, slot);
}

bool resume_keep(int wait_ms) {
    if (!resume_on()) return false;
    std::unique_lock lk(g_resume_lock);
    if (g_resume != Resume::Idle) return false;
    g_resume = Resume::Asked;
    kernel::savestate_pending.store(true, std::memory_order_release);
    // Behind the pause menu the game stands still: it goes on to its next safe point, a few milliseconds away.
    struct Going {
        const bool was = kernel::is_paused();
        Going() { if (was) kernel::set_paused(false); }
        ~Going() { if (was) kernel::set_paused(true); }
    } going;
    const auto done = [] { return g_resume == Resume::Done; };
    if (!g_resume_cv.wait_for(lk, std::chrono::milliseconds(wait_ms), done)) {
        if (g_resume == Resume::Asked) { // no safe point came: nothing is kept
            g_resume = Resume::Idle;
            LOG("resume: not kept (the game was busy)");
            return false;
        }
        if (!g_resume_cv.wait_for(lk, std::chrono::seconds(4), done)) { // under way, but the phone waits no longer
            g_resume = Resume::Dropped;
            LOG("resume: not kept (it took too long)");
            return false;
        }
    }
    g_resume = Resume::Idle;
    return g_resume_kept;
}

bool resume_forget() { return resume_file::discard(resume_path()); }

void set_event_hook(void (*hook)(Event what, int slot)) { g_event_hook.store(hook, std::memory_order_release); }

void request_load(int slot) {
    if (slot >= 1 && slot <= SLOTS) post(Request::Load, slot);
}

bool pending() { return kernel::savestate_pending.load(std::memory_order_acquire); }

uint32_t restarts() { return g_restarts.load(std::memory_order_acquire); }

void finish_writes() {
    if (!g_writes.wait_all(std::chrono::seconds(20))) LOG("state: closed before a slot was written");
}

bool delete_slot(int slot) {
    bool ok = true;
    const std::string file = utf8(slot_file(slot));
    for (const char *suffix : {"", ".png", ".txt"}) {
        std::error_code ec;
        const stdfs::path p = from_utf8(file + suffix);
        if (!stdfs::exists(p, ec)) continue;
        stdfs::remove(p, ec);
        if (ec) {
            LOG("state: slot %d: %s stays (%s)", slot, utf8(p).c_str(), ec.message().c_str());
            ok = false;
        }
    }
    if (ok) LOG("state: slot %d erased", slot);
    return ok;
}

std::string thumbnail_path(int slot) { return utf8(slot_file(slot)) + ".png"; }

SlotInfo describe(int slot) {
    SlotInfo info;
    uint64_t saved_at = 0;
    switch (read_file(slot, saved_at, nullptr)) {
    case SlotStatus::Empty: return info;
    case SlotStatus::Damaged: info.text = L("Damaged file"); break;
    case SlotStatus::OtherBuild: info.text = L("From another build of the game or with other mods"); break;
    case SlotStatus::Ok: {
        const std::time_t when = std::time_t(saved_at);
        std::tm tm{};
#ifdef _WIN32
        const bool local = localtime_s(&tm, &when) == 0;
#else
        const bool local = localtime_r(&when, &tm) != nullptr;
#endif
        char text[64] = "";
        if (!local || std::strftime(text, sizeof text, L("%Y-%m-%d %H:%M:%S"), &tm) == 0) {
            info.text = L("Damaged file");
        } else {
            info.text = text;
            info.loadable = true;
        }
        break;
    }
    }
    std::error_code ec;
    const std::string base = utf8(slot_file(slot));
    const std::string png = base + ".png", txt = base + ".txt";
    if (stdfs::exists(from_utf8(png), ec)) info.thumbnail = png;
    if (std::FILE *f = open_file(from_utf8(txt), "rb")) {
        char buf[256];
        const size_t n = std::fread(buf, 1, sizeof buf, f);
        info.place.assign(buf, n);
        std::fclose(f);
    }
    return info;
}

void rewind_configure(bool enabled, int seconds, int every) {
    std::lock_guard lk(g_rw_lock);
    configure_locked(enabled, seconds, every);
}

void rewind_set_budget(size_t bytes) {
    std::lock_guard lk(g_rw_lock);
    g_rw.full = g_rw.budget = bytes;
    rewind_shrink();
}

bool rewind_enabled() {
    std::lock_guard lk(g_rw_lock);
    return g_rw.enabled;
}

void rewind_tag_now(int tag) { g_tag_now.store(tag, std::memory_order_release); }

int rewind_newest_tag() {
    std::lock_guard lk(g_rw_lock);
    return g_rw.newest.empty() ? -1 : g_rw.newest_tag;
}

std::vector<int> rewind_tags() {
    std::lock_guard lk(g_rw_lock);
    std::vector<int> tags;
    if (g_rw.newest.empty()) return tags;
    for (const RewindState &s : g_rw.older) tags.push_back(s.tag);
    tags.push_back(g_rw.newest_tag);
    return tags;
}

void replay_request_begin(int from_tag) {
    g_replay_tag.store(-1, std::memory_order_release);
    post(Request::ReplayBegin, std::max(0, from_tag) + 1); // the slot field: 0 means none
}
void replay_request_step() { post(Request::ReplayStep); }
void replay_request_end() { post(Request::ReplayEnd); }
bool replay_running() { return g_replay_on.load(std::memory_order_acquire); }
int replay_loaded_tag() { return g_replay_tag.load(std::memory_order_acquire); }
int replay_next_tag() { return g_replay_next.load(std::memory_order_acquire); }
uint32_t replay_loads() { return g_replay_loads.load(std::memory_order_acquire); }

bool rewind_frame(bool held) {
    bool has_more;
    {
        std::lock_guard lk(g_rw_lock);
        if (!g_rw.enabled) return true;
        if (g_replay_on.load(std::memory_order_acquire)) return true; // a replay keeps the rewind as it was
        g_rw.frame++;
        if (!held) {
            if (g_rw.held) {
                LOG("rewind: released");
                give_memory_back(); // every step freed states and made new threads
                notify(Event::RewindReleased, 0);
            }
            g_rw.held = false;
            g_rw.at_end = false;
            // A capture stops the game a few ms (more without write tracking: then it compares all
            // of guest memory), so it goes by real time: with fast forward (the clock at xN) only every N-th one is taken, or
            // the captures alone would fill the time and the game would hardly go faster.
            if (++g_rw.since_capture >= g_rw.every * std::max(1, kernel::speed())) {
                g_rw.since_capture = 0;
                post(Request::RewindCapture);
            }
            return true;
        }
        if (!g_rw.held) {
            g_rw.held = true;
            notify(Event::RewindHeld, 0);
            LOG("rewind: held (%zu states back, %zu KiB of deltas, the newest %zu KiB, %.2f ms a capture)",
                g_rw.older.size() + (g_rw.newest.empty() ? 0 : 1), g_rw.older_bytes >> 10,
                (g_rw.newest.size() + g_rw.store.data.size()) >> 10,
                g_rw.capture_count ? double(g_rw.capture_ns) / 1e6 / double(g_rw.capture_count) : 0.0);
        }
        if (g_rw.newest.empty()) return false;
        has_more = !g_rw.newest_applied || !g_rw.older.empty();
        if (!has_more && !g_rw.at_end) {
            g_rw.at_end = true;
            say(L("Rewind: nothing more to go back"));
        }
        // one step a frame of the game: the state stepped to is shown before the next step
        const int shown = frontend::game_frame_count();
        if (shown == g_rw.last_step_game_frame) return has_more;
        g_rw.last_step_game_frame = shown;
    }
    post(Request::RewindStep);
    return has_more;
}

void rewind_log() {
    std::lock_guard lk(g_rw_lock);
    if (!g_rw.capture_count) return;
    LOG("rewind: %zu states back (%zu KiB of deltas, the newest %zu KiB), %.2f ms per capture",
        g_rw.older.size() + 1, g_rw.older_bytes >> 10, (g_rw.newest.size() + g_rw.store.data.size()) >> 10,
        double(g_rw.capture_ns) / 1e6 / double(g_rw.capture_count));
}

std::string take_message() {
    std::lock_guard lk(g_request_lock);
    std::string m;
    m.swap(g_message);
    return m;
}

uint32_t loads() { return g_loads.load(std::memory_order_acquire); }
bool take_loaded() { return g_loaded.exchange(false, std::memory_order_acq_rel); }

} // namespace savestate
