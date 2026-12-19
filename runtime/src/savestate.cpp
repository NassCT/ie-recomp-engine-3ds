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
#include "frontend/ui/ui_lang.h"
#include "game_code.h"
#include "hle/cro.h"
#include "hle/service.h"
#include "hle/task.h"
#include "kernel/fiber.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "platform.h"
#include "pool.h"
#include "state_io.h"
#include "video/pica.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

namespace savestate {
namespace {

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

enum class Request { None, Save, Load, RewindCapture, RewindStep };
std::mutex g_request_lock;
Request g_request = Request::None;
int g_request_slot = 1;
std::string g_message;
std::atomic<bool> g_loaded{false};

void post(Request r, int slot = 0) {
    std::lock_guard lk(g_request_lock);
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

void put32(uint8_t *at, uint32_t v) { std::memcpy(at, &v, 4); }
void put64(uint8_t *at, uint64_t v) { std::memcpy(at, &v, 8); }
uint32_t get32(const uint8_t *at) {
    uint32_t v;
    std::memcpy(&v, at, 4);
    return v;
}
uint64_t get64(const uint8_t *at) {
    uint64_t v;
    std::memcpy(&v, at, 8);
    return v;
}

class Fnv1a {
public:
    void bytes(const void *data, size_t n) {
        const uint8_t *p = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < n; i++) value_ = (value_ ^ p[i]) * 0x100000001B3ull;
    }
    void u64(uint64_t v) { bytes(&v, sizeof v); }
    uint64_t value() const { return value_; }

private:
    uint64_t value_ = 0xCBF29CE484222325ull;
};

// a faster hash of a whole payload (8 bytes at a time)
uint64_t payload_hash(const std::vector<uint8_t> &data) {
    uint64_t h = 0xCBF29CE484222325ull;
    size_t i = 0;
    for (; i + 8 <= data.size(); i += 8) {
        uint64_t w;
        std::memcpy(&w, data.data() + i, 8);
        h = (h ^ w) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    for (; i < data.size(); i++) h = (h ^ data[i]) * 0x100000001B3ull;
    return h;
}

// ---- the LZ coder of savestate files ----
//
// The LZ4 block format: a token (literal count << 4 | match length - 4), longer counts in extra
// bytes of 255, the literals, then a 2-byte offset back into what was already written.

void lz_count(std::vector<uint8_t> &out, size_t n) {
    for (; n >= 255; n -= 255) out.push_back(255);
    out.push_back(uint8_t(n));
}

std::vector<uint8_t> lz_compress(const std::vector<uint8_t> &in) {
    std::vector<uint8_t> out;
    out.reserve(in.size() / 4 + 64);
    constexpr int HASH_BITS = 16;
    std::vector<uint32_t> table(size_t(1) << HASH_BITS, 0);
    const size_t n = in.size();
    const uint8_t *p = in.data();
    auto hash = [&](size_t i) {
        uint32_t v;
        std::memcpy(&v, p + i, 4);
        return (v * 2654435761u) >> (32 - HASH_BITS);
    };
    size_t anchor = 0, i = 0;
    const size_t limit = n >= 12 ? n - 12 : 0; // the last bytes are always literals
    while (i < limit) {
        const uint32_t h = hash(i);
        const size_t cand = table[h];
        table[h] = uint32_t(i);
        if (cand < i && i - cand <= 0xFFFF && std::memcmp(p + cand, p + i, 4) == 0) {
            size_t len = 4;
            while (i + len < n - 5 && p[cand + len] == p[i + len]) len++;
            const size_t lit = i - anchor;
            const size_t ml = len - 4;
            out.push_back(uint8_t((std::min<size_t>(lit, 15) << 4) | std::min<size_t>(ml, 15)));
            if (lit >= 15) lz_count(out, lit - 15);
            out.insert(out.end(), p + anchor, p + i);
            const uint16_t off = uint16_t(i - cand);
            out.push_back(uint8_t(off));
            out.push_back(uint8_t(off >> 8));
            if (ml >= 15) lz_count(out, ml - 15);
            i += len;
            anchor = i;
            if (i < limit) table[hash(i - 2)] = uint32_t(i - 2);
        } else {
            i++;
        }
    }
    const size_t lit = n - anchor;
    out.push_back(uint8_t(std::min<size_t>(lit, 15) << 4));
    if (lit >= 15) lz_count(out, lit - 15);
    out.insert(out.end(), p + anchor, p + n);
    return out;
}

bool lz_decompress(const std::vector<uint8_t> &in, std::vector<uint8_t> &out, size_t size) {
    out.resize(size);
    size_t ip = 0, op = 0;
    auto count = [&](size_t base, size_t &value) {
        value = base;
        if (base != 15) return true;
        for (;;) {
            if (ip >= in.size()) return false;
            uint8_t b = in[ip++];
            value += b;
            if (b != 255) return true;
        }
    };
    while (ip < in.size()) {
        const uint8_t token = in[ip++];
        size_t lit;
        if (!count(token >> 4, lit) || lit > in.size() - ip || lit > size - op) return false;
        std::memcpy(out.data() + op, in.data() + ip, lit);
        ip += lit, op += lit;
        if (ip == in.size()) break; // the last sequence has no match
        if (in.size() - ip < 2) return false;
        const size_t off = size_t(in[ip]) | (size_t(in[ip + 1]) << 8);
        ip += 2;
        size_t ml;
        if (!count(token & 15, ml)) return false;
        ml += 4;
        if (!off || off > op || ml > size - op) return false;
        for (size_t k = 0; k < ml; k++, op++) out[op] = out[op - off]; // may overlap
    }
    return op == size;
}

// ---- what a state is ----

// The build and the process layout: this file's compile time, the format version, the game, its
// code (the recompiled function table by its place in its image), the CPU state's size.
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
    fiber::state(io, saved_ranges, pointer_ranges());
    note("fibers");
    hle::task::state(io);
    note("tasks");
    kernel::objects_begin(io);
    hle::services_begin(io);
    hle::services_state(io);
    note("services");
    cro::state(io);
    note("cro");
    pica::state(io);
    note("pica");
    kernel::state(io);
    kernel::objects_state(io);
    note("kernel");
    audio::state_buffers(io); // last: they change size, which would shift everything after them
    note("audio buffers");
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
bool apply(const std::vector<uint8_t> &payload, const std::vector<uint8_t> *before, std::string &error,
           void (*memory)() = nullptr) {
    kernel::retire_all();
    if (memory) memory();
    std::vector<uint8_t> copy = payload; // Io reads from a vector it may not own
    state::Io io(copy, true);
    serialize_all(io, memory == nullptr);
    if (!io.ok()) {
        error = io.error();
        if (before) {
            kernel::retire_all();
            std::vector<uint8_t> back = *before;
            state::Io undo(back, true);
            serialize_all(undo);
            if (!undo.ok()) fatal("a savestate could not be loaded, nor the game brought back as it was (%s)",
                                  undo.error().c_str());
        } else {
            fatal("a rewind state could not be loaded (%s)", error.c_str());
        }
    }
    kernel::resume_loaded();
    pica::after_load();
    g_loaded.store(true, std::memory_order_release);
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

void write_file(const stdfs::path &path, std::vector<uint8_t> payload, int slot) {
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
        say(L("Could not save slot ") + std::to_string(slot));
        return;
    }
    LOG("state: slot %d saved (%zu KiB, %zu KiB in the file)", slot, payload.size() >> 10, packed.size() >> 10);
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
        say(L("Could not save slot ") + std::to_string(slot));
        return;
    }
    // compressed and written on the side, so the game goes on meanwhile
    const stdfs::path path = slot_file(slot);
    std::error_code ec;
    stdfs::create_directories(path.parent_path(), ec);
    std::thread([path, slot, p = std::move(payload)]() mutable { write_file(path, std::move(p), slot); }).detach();
    // its picture and place, for the pause menu's cards
    frontend::save_top_screen(utf8(path) + ".png");
    if (std::FILE *f = open_file(from_utf8(utf8(path) + ".txt"), "wb")) {
        const std::string place = frontend::current_place();
        std::fwrite(place.data(), 1, place.size(), f);
        std::fclose(f);
    }
    say(L("Slot ") + std::to_string(slot) + L(" saved"));
}

// rewind (defined below)
void rewind_take();
bool rewind_back();
void rewind_clear();

bool load_slot(int slot) {
    const std::string label = L("Slot ") + std::to_string(slot);
    uint64_t saved_at = 0;
    std::vector<uint8_t> payload;
    switch (read_file(slot, saved_at, &payload)) {
    case SlotStatus::Empty: say(label + L(" empty")); return false;
    case SlotStatus::Damaged:
        LOG("state: slot %d: damaged file", slot);
        say(label + L(": damaged file"));
        return false;
    case SlotStatus::OtherBuild:
        LOG("state: slot %d was saved by another build of the game", slot);
        say(label + L(": from another build of the game"));
        return false;
    case SlotStatus::Ok: break;
    }
    pica::before_save();
    std::string error;
    const std::vector<uint8_t> before = capture(payload.size() + (size_t(4) << 20), error);
    if (before.empty()) {
        LOG("state: slot %d not loaded now (%s)", slot, error.c_str());
        say(label + L(": damaged file"));
        return false;
    }
    if (!apply(payload, &before, error)) {
        LOG("state: slot %d cannot be loaded (%s)", slot, error.c_str());
        say(label + L(": damaged file"));
        return true; // the game was brought back as it was: its threads are new all the same
    }
    LOG("state: slot %d loaded", slot);
    say(label + L(" loaded"));
    frontend::achievements::manager().notify_rl_casual("save_state");
    rewind_clear();
    return true;
}

// At the safe point (kernel.cpp): carries out the pending request. After a load, this host thread's
// guest thread is gone: it unwinds (kernel::Retired) and ends.
void safe_point(std::unique_lock<std::mutex> &, kernel::Thread *) {
    if (!kernel::can_save()) return; // a thread is busy: the next safe point
    Request request;
    int slot;
    {
        std::lock_guard lk(g_request_lock);
        request = g_request;
        slot = g_request_slot;
        g_request = Request::None;
        kernel::savestate_pending.store(false, std::memory_order_release);
    }
    bool loaded = false;
    switch (request) {
    case Request::Save: save_slot(slot); break;
    case Request::Load: loaded = load_slot(slot); break;
    case Request::RewindCapture: rewind_take(); break;
    case Request::RewindStep: loaded = rewind_back(); break;
    case Request::None: break;
    }
    if (loaded) throw kernel::Retired{};
}

// ---- rewind ----
//
// Guest memory is most of a state (80 MB in the field) and little of it changes from one state to
// the next, so rewind keeps it apart: the newest state's memory, page by page (PageStore), and for
// each older state the pages that differ. Capturing compares every page with the store and keeps
// only the ones that changed. The rest of a state (fibers, services, kernel: a few hundred KiB) is
// kept whole for the newest and as XOR deltas for the older ones.

constexpr size_t REWIND_BUDGET = size_t(512) << 20; // bytes, all deltas together

// the guest memory of the newest rewind state
struct PageStore {
    std::vector<uint32_t> pages; // committed page numbers, ascending
    std::vector<uint8_t> data;   // their bytes, pages.size() * PAGE
};

// What turns a state's memory back into the one before. For each page (ascending): its number,
// with ADDED (bit 31) for a page that was not committed before (it goes away), REMOVED (bit 30)
// for one that was (its old bytes follow in `data`), otherwise the old page as runs of the words
// that differ, XOR the new ones (u16 equal words, u16 changed words, the XORed words): a page of
// which the game changed a few bytes takes a few bytes.
struct PageDelta {
    static constexpr uint32_t ADDED = 0x80000000u, REMOVED = 0x40000000u, NUMBER = 0x000FFFFFu;
    std::vector<uint32_t> pages;
    std::vector<uint8_t> data;
    size_t bytes() const { return pages.size() * 4 + data.size(); }

    void removed(uint32_t page, const uint8_t *old) {
        pages.push_back(page | REMOVED);
        data.insert(data.end(), old, old + mem::PAGE);
    }
    void changed(uint32_t page, const uint8_t *old, const uint8_t *now) {
        pages.push_back(page);
        constexpr size_t WORDS = mem::PAGE / 8;
        const size_t length_at = data.size();
        data.resize(length_at + 4);
        for (size_t w = 0; w < WORDS;) {
            const size_t equal_from = w;
            while (w < WORDS && std::memcmp(old + w * 8, now + w * 8, 8) == 0) w++;
            const size_t changed_from = w;
            while (w < WORDS && std::memcmp(old + w * 8, now + w * 8, 8) != 0) w++;
            if (w == changed_from) break; // only equal words left
            const size_t at = data.size();
            data.resize(at + 4 + (w - changed_from) * 8);
            const uint16_t counts[2] = {uint16_t(changed_from - equal_from), uint16_t(w - changed_from)};
            std::memcpy(data.data() + at, counts, 4);
            for (size_t k = changed_from; k < w; k++) {
                uint64_t a, b;
                std::memcpy(&a, old + k * 8, 8);
                std::memcpy(&b, now + k * 8, 8);
                a ^= b;
                std::memcpy(data.data() + at + 4 + (k - changed_from) * 8, &a, 8);
            }
        }
        put32(data.data() + length_at, uint32_t(data.size() - length_at - 4));
    }
};

struct RewindState {
    PageDelta memory;
    std::vector<uint8_t> rest; // XOR delta of the rest
    size_t bytes() const { return memory.bytes() + rest.size(); }
};

struct RewindBuffer {
    bool enabled = false;
    int every = REWIND_EVERY;
    size_t capacity = 0;          // most older states kept
    PageStore store;              // the newest state's memory
    std::vector<uint8_t> newest;  // the rest of the newest state, whole
    bool newest_applied = false;  // a step already went back to `newest`
    std::deque<RewindState> older; // oldest at the front
    size_t older_bytes = 0;
    std::vector<uint8_t> spare;   // reused capture buffer
    uint64_t capture_count = 0, capture_ns = 0;
    uint64_t frame = 0;           // VBlanks counted by rewind_frame
    int last_step_game_frame = -1;
    bool held = false, at_end = false;
};
std::mutex g_rw_lock; // the buffer is used at the safe point and configured from the frontend
RewindBuffer g_rw;

uint64_t load_word(const std::vector<uint8_t> &buf, size_t offset) {
    uint64_t w = 0;
    if (offset < buf.size()) std::memcpy(&w, buf.data() + offset, std::min<size_t>(8, buf.size() - offset));
    return w;
}

// Delta turning `next` back into `prev`: u64 size of prev, then records (u32 equal words, u32
// changed words, the changed words as prev XOR next), covering ceil(prev size / 8) words.
std::vector<uint8_t> xor_delta(const std::vector<uint8_t> &prev, const std::vector<uint8_t> &next) {
    std::vector<uint8_t> out(8);
    put64(out.data(), prev.size());
    const size_t total = (prev.size() + 7) / 8;
    const size_t common = std::min(prev.size(), next.size()) / 8; // whole words in both
    auto differs = [&](size_t w) {
        if (w < common) return std::memcmp(prev.data() + w * 8, next.data() + w * 8, 8) != 0;
        return load_word(prev, w * 8) != load_word(next, w * 8);
    };
    for (size_t w = 0; w < total;) {
        const size_t equal_from = w;
        while (w + 8 <= common && std::memcmp(prev.data() + w * 8, next.data() + w * 8, 64) == 0) w += 8;
        while (w < total && !differs(w)) w++;
        const size_t changed_from = w;
        while (w < total && differs(w)) w++;
        const size_t changed = w - changed_from;
        const size_t record = out.size();
        out.resize(record + 8 + changed * 8);
        put32(out.data() + record, uint32_t(changed_from - equal_from));
        put32(out.data() + record + 4, uint32_t(changed));
        for (size_t k = 0; k < changed; k++) {
            const size_t word = changed_from + k;
            uint64_t a, b;
            if (word < common) {
                std::memcpy(&a, prev.data() + word * 8, 8);
                std::memcpy(&b, next.data() + word * 8, 8);
            } else {
                a = load_word(prev, word * 8), b = load_word(next, word * 8);
            }
            const uint64_t x = a ^ b;
            std::memcpy(out.data() + record + 8 + k * 8, &x, 8);
        }
    }
    out.shrink_to_fit();
    return out;
}

std::vector<uint8_t> undo_delta(const std::vector<uint8_t> &delta, const std::vector<uint8_t> &next) {
    const size_t size = size_t(get64(delta.data()));
    std::vector<uint8_t> prev((size + 7) / 8 * 8, 0);
    std::memcpy(prev.data(), next.data(), std::min(prev.size(), next.size()));
    size_t word = 0, at = 8;
    while (at + 8 <= delta.size()) {
        word += get32(delta.data() + at);
        const uint32_t changed = get32(delta.data() + at + 4);
        at += 8;
        for (uint32_t k = 0; k < changed; k++, word++, at += 8) {
            uint64_t x, w;
            std::memcpy(&x, delta.data() + at, 8);
            std::memcpy(&w, prev.data() + word * 8, 8);
            w ^= x;
            std::memcpy(prev.data() + word * 8, &w, 8);
        }
    }
    prev.resize(size);
    return prev;
}

// the committed pages of guest memory now
std::vector<uint32_t> committed_pages() {
    std::vector<uint32_t> pages;
    constexpr uint64_t PAGES = (uint64_t(1) << 32) / mem::PAGE;
    for (uint64_t page = 0; page < PAGES; page++)
        if (mem::is_committed(uint32_t(page * mem::PAGE))) pages.push_back(uint32_t(page));
    return pages;
}

// Brings `store` up to guest memory now; `delta` gets what turns the new store back into the old.
void store_capture(PageStore &store, PageDelta *delta) {
    const std::vector<uint32_t> now = committed_pages();
    if (now == store.pages) {
        // the usual case: the same pages, compared one by one (on every core: reading all of guest
        // memory is what a capture costs)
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
            uint8_t *bytes = find(page);
            const size_t end = at + length;
            size_t word = 0;
            while (at < end) {
                uint16_t counts[2];
                std::memcpy(counts, delta.data.data() + at, 4);
                at += 4;
                word += counts[0];
                for (uint16_t k = 0; k < counts[1]; k++, word++, at += 8) {
                    if (!bytes) continue;
                    uint64_t x, w;
                    std::memcpy(&x, delta.data.data() + at, 8);
                    std::memcpy(&w, bytes + word * 8, 8);
                    w ^= x;
                    std::memcpy(bytes + word * 8, &w, 8);
                }
            }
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

// writes the store into guest memory: pages committed and dropped to match, changed pages copied
void store_load() {
    PageStore &store = g_rw.store;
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

void rewind_shrink() {
    while (!g_rw.older.empty() && (g_rw.older.size() > g_rw.capacity || g_rw.older_bytes > REWIND_BUDGET)) {
        g_rw.older_bytes -= g_rw.older.front().bytes();
        g_rw.older.pop_front();
    }
}

void rewind_drop() {
    g_rw.store = {};
    g_rw.newest = {};
    g_rw.newest_applied = false;
    g_rw.older = {};
    g_rw.older_bytes = 0;
    g_rw.spare = {};
}

void rewind_clear() {
    std::lock_guard lk(g_rw_lock);
    rewind_drop();
}

void rewind_take() {
    std::lock_guard lk(g_rw_lock);
    if (!g_rw.enabled) return;
    const auto started = std::chrono::steady_clock::now();
    std::vector<uint8_t> &current = g_rw.spare;
    current.clear();
    current.reserve(g_rw.newest.size() + (size_t(64) << 10));
    pica::before_save();
    state::Io io(current, false);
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
        store_capture(g_rw.store, &back.memory);
        const double t_mem = ms();
        back.rest = xor_delta(g_rw.newest, current);
        if (timing && g_rw.capture_count % 30 == 0)
            LOG("rewind timing: rest %.2f ms (%zu KiB), memory %.2f ms (%zu pages changed), xor %.2f ms", t_rest,
                current.size() >> 10, t_mem - t_rest, back.memory.data.size() / mem::PAGE, ms() - t_mem);
        g_rw.older_bytes += back.bytes();
        g_rw.older.push_back(std::move(back));
        rewind_shrink();
    } else {
        store_capture(g_rw.store, nullptr);
    }
    g_rw.newest.swap(current); // the previous newest becomes the spare buffer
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
        g_rw.newest = undo_delta(back.rest, g_rw.newest);
        g_rw.older_bytes -= back.bytes();
        g_rw.older.pop_back();
    }
    std::string error;
    apply(g_rw.newest, nullptr, error, store_load);
    g_rw.newest_applied = true;
    frontend::achievements::manager().notify_rl_casual("save_state");
    return true;
}

} // namespace

// ---- the frontend's side ----

void init(const std::string &stem) {
    if (!stem.empty()) g_stem = stem;
    kernel::savestate_safe_point = safe_point;
    rewind_configure(true, 30, REWIND_EVERY); // until the settings are read
}

void request_save(int slot) {
    if (slot >= 1 && slot <= SLOTS) post(Request::Save, slot);
}

void request_load(int slot) {
    if (slot >= 1 && slot <= SLOTS) post(Request::Load, slot);
}

bool pending() { return kernel::savestate_pending.load(std::memory_order_acquire); }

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
    g_rw.enabled = enabled;
    g_rw.every = std::max(1, every);
    g_rw.capacity = size_t(std::max(1, seconds * 60 / g_rw.every));
    if (!enabled) rewind_drop();
    rewind_shrink();
}

bool rewind_enabled() {
    std::lock_guard lk(g_rw_lock);
    return g_rw.enabled;
}

bool rewind_frame(bool held) {
    bool has_more;
    {
        std::lock_guard lk(g_rw_lock);
        if (!g_rw.enabled) return true;
        g_rw.frame++;
        if (!held) {
            if (g_rw.held) LOG("rewind: released");
            g_rw.held = false;
            g_rw.at_end = false;
            if (g_rw.frame % uint64_t(g_rw.every) == 0) post(Request::RewindCapture);
            return true;
        }
        if (!g_rw.held) {
            g_rw.held = true;
            LOG("rewind: held (%zu states back, %zu KiB of deltas, the newest %zu KiB, %.2f ms a capture)",
                g_rw.older.size() + (g_rw.newest.empty() ? 0 : 1), g_rw.older_bytes >> 10,
                (g_rw.newest.size() + g_rw.store.data.size()) >> 10,
                g_rw.capture_count ? double(g_rw.capture_ns) / 1e6 / double(g_rw.capture_count) : 0.0);
        }
        if (g_rw.newest.empty()) return false;
        has_more = !g_rw.newest_applied || !g_rw.older.empty();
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

bool take_loaded() { return g_loaded.exchange(false, std::memory_order_acq_rel); }

} // namespace savestate
