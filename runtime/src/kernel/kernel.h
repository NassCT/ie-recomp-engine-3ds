#pragma once
// HLE of the 3DS kernel for one application process.
//
// Threads: each guest thread runs on its own host thread, but only the thread the scheduler
// picked ("current") executes guest code. Switches happen at SVCs, like the 3DS application
// core: a blocking SVC hands the CPU to the highest-priority ready thread, and a thread woken
// by a higher-priority event takes over at the running thread's next SVC.
//
// Kernel state is protected by one mutex (`lock`), held only while handling an SVC or a
// host-side event (timers, service interrupts), never while guest code runs.

#include "fiber.h"
#include "linear_alloc.h"
#include "loader.h"
#include "memory.h"
#include "recomp.h"

namespace mem {
inline bool range_committed(uint32_t addr, uint64_t size) {
    if (!size) return true;
    if (size > (uint64_t(1) << 32)) return false;
    const uint64_t end = uint64_t(addr) + size;
    if (end > (uint64_t(1) << 32)) return false;
    for (uint64_t page = page_down(addr); page < end; page += PAGE)
        if (!is_committed(uint32_t(page))) return false;
    return true;
}
} // namespace mem

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace hle {
struct Service;
}
namespace state {
class Io;
}

namespace kernel {

using Handle = uint32_t;
constexpr Handle CURRENT_THREAD = 0xFFFF8000;
constexpr Handle CURRENT_PROCESS = 0xFFFF8001;

// result codes
constexpr uint32_t RESULT_OK = 0;
constexpr uint32_t RESULT_TIMEOUT = 0x09401BFE;
constexpr uint32_t RESULT_INVALID_HANDLE = 0xD8E007F7;
constexpr uint32_t RESULT_INVALID_COMBINATION = 0xE0E01BEE;
constexpr uint32_t RESULT_OUT_OF_MEMORY = 0xD86007F3;
constexpr uint32_t RESULT_NOT_FOUND = 0xD88007FA;
constexpr uint32_t RESULT_NOT_AUTHORIZED = 0xD9001BEA;

constexpr uint32_t MAX_WAIT_HANDLES = 64;
constexpr uint32_t TLS_SLOT_SIZE = 0x200;
constexpr uint32_t MAX_TLS_SLOTS = (0x20000000u - mem::TLS_BASE) / TLS_SLOT_SIZE;
constexpr uint32_t RESOURCE_LIMIT_MAX_THREADS = 32;

inline uint32_t validate_wait_sync_n(uint32_t list, uint32_t count) {
    if (int32_t(count) < 0 || count > MAX_WAIT_HANDLES) return RESULT_INVALID_COMBINATION;
    if (count && uint64_t(list) + uint64_t(count) * 4ull > (uint64_t(1) << 32)) return RESULT_INVALID_COMBINATION;
    return RESULT_OK;
}

inline uint32_t validate_semaphore_init(int32_t initial, int32_t max) {
    if (initial < 0 || max < 0 || initial > max) return RESULT_INVALID_COMBINATION;
    return RESULT_OK;
}

class TlsSlotAllocator {
public:
    struct AllocResult {
        uint32_t slot;
        uint32_t address;
        bool needs_commit;
    };
    struct FreeResult {
        uint32_t page_addr;
        bool can_decommit;
    };

    TlsSlotAllocator()
        : in_use_(MAX_TLS_SLOTS, false), page_refs_((MAX_TLS_SLOTS + SLOTS_PER_PAGE - 1) / SLOTS_PER_PAGE, 0) {}

    std::optional<AllocResult> alloc() {
        for (uint32_t i = 0; i < MAX_TLS_SLOTS; i++) {
            if (!in_use_[i]) {
                in_use_[i] = true;
                active_++;
                uint32_t page_idx = i / SLOTS_PER_PAGE;
                bool needs_commit = (++page_refs_[page_idx] == 1);
                return AllocResult{i, mem::TLS_BASE + i * TLS_SLOT_SIZE, needs_commit};
            }
        }
        return std::nullopt;
    }

    FreeResult release(uint32_t slot) {
        if (slot >= MAX_TLS_SLOTS || !in_use_[slot]) return {0, false};
        in_use_[slot] = false;
        active_--;
        uint32_t page_idx = slot / SLOTS_PER_PAGE;
        uint32_t refs = --page_refs_[page_idx];
        // Keep TLS page 0 committed (committed alongside CONFIG_PAGE/SHARED_PAGE in kernel::init).
        bool can_decommit = (page_idx > 0 && refs == 0);
        return {mem::TLS_BASE + page_idx * mem::PAGE, can_decommit};
    }

    uint32_t active_count() const { return active_; }

    // for savestates: written back as they were
    std::vector<bool> &in_use() { return in_use_; }
    std::vector<uint32_t> &page_refs() { return page_refs_; }
    uint32_t &active() { return active_; }

private:
    static constexpr uint32_t SLOTS_PER_PAGE = mem::PAGE / TLS_SLOT_SIZE;
    std::vector<bool> in_use_;
    std::vector<uint32_t> page_refs_;
    uint32_t active_ = 0;
};

constexpr uint64_t TICKS_PER_SECOND = 268111856; // ARM11 clock

// conversions split into whole seconds so they don't overflow 64 bits (a plain
// ns * TICKS_PER_SECOND would after 68.8 seconds); results saturate near UINT64_MAX
constexpr uint64_t ns_to_ticks(uint64_t ns) {
    uint64_t s = ns / 1000000000ull;
    if (s > UINT64_MAX / TICKS_PER_SECOND / 2) return UINT64_MAX / 2;
    return s * TICKS_PER_SECOND + (ns % 1000000000ull) * TICKS_PER_SECOND / 1000000000ull;
}
constexpr uint64_t ticks_to_ns(uint64_t t) {
    uint64_t s = t / TICKS_PER_SECOND;
    if (s > UINT64_MAX / 1000000000ull / 2) return UINT64_MAX / 2;
    return s * 1000000000ull + (t % TICKS_PER_SECOND) * 1000000000ull / TICKS_PER_SECOND;
}
constexpr uint64_t scale_wait_ns(uint64_t wait_ns, int scale) {
    if (wait_ns == 0) return 0;
    int s = scale < 1 ? 1 : (scale > 10 ? 10 : scale);
    return (wait_ns + uint64_t(s) - 1) / uint64_t(s);
}
// Local 3DS shared-page DATETIME value: milliseconds since 1900-01-01 00:00:00 local time.
constexpr uint64_t compute_datetime_ms(int64_t unix_ms, int64_t utc_offset_sec) {
    constexpr int64_t kEpoch1900To1970Sec = 2208988800ll;
    const int64_t total_ms = unix_ms + (utc_offset_sec + kEpoch1900To1970Sec) * 1000ll;
    return total_ms > 0 ? uint64_t(total_ms) : 0ull;
}
uint64_t ticks();

// YW2_FIXED_CLOCK=1 (tests): the system clock is the game's own. It moves on by SVC_COST at each
// SVC and LOOP_COST at each loop turn of guest code, and jumps to the next timer once every thread
// waits. A run then no longer depends on the speed or the load of the machine: the game sees a
// console that never falls behind, and the same inputs give the same frames.
bool fixed_clock();
// fires the timers that are due (kernel lock held); with the fixed clock, the running thread calls
// it at its SVCs and loop turns
void run_due_timers();
constexpr uint64_t SVC_COST = TICKS_PER_SECOND / 1000000; // 1 us
constexpr uint64_t LOOP_COST = 40;                          // a turn of a loop in guest code, in CPU ticks

struct Thread;

struct Object : std::enable_shared_from_this<Object> {
    virtual ~Object() = default;
    virtual const char *type_name() const = 0;
};

// An object threads can wait on with WaitSynchronization.
struct WaitObject : Object {
    std::vector<Thread *> waiters;
    virtual bool should_wait(const Thread *t) const = 0;
    virtual void acquire(Thread *t) = 0;
    // wakes whichever waiters can now proceed (call with the kernel lock held)
    void wake_waiters();
};

enum class ResetType : uint32_t { OneShot = 0, Sticky = 1, Pulse = 2 };

struct Event : WaitObject {
    ResetType reset;
    bool signaled = false;
    std::string name;
    Event(ResetType r, std::string n) : reset(r), name(std::move(n)) {}
    const char *type_name() const override { return "Event"; }
    bool should_wait(const Thread *) const override { return !signaled; }
    void acquire(Thread *) override {
        if (reset == ResetType::OneShot) signaled = false;
    }
    void signal();
    void clear() { signaled = false; }
};

struct Mutex : WaitObject {
    Thread *owner = nullptr;
    uint32_t lock_count = 0;
    const char *type_name() const override { return "Mutex"; }
    bool should_wait(const Thread *t) const override { return owner && owner != t; }
    void acquire(Thread *t) override; // kernel.cpp: the owner remembers it, to release it on exit
};

struct Semaphore : WaitObject {
    int32_t count, max;
    Semaphore(int32_t c, int32_t m) : count(c), max(m) {}
    const char *type_name() const override { return "Semaphore"; }
    bool should_wait(const Thread *) const override { return count <= 0; }
    void acquire(Thread *) override { count--; }
    uint32_t release(int32_t release_count, int32_t *prev_count = nullptr) {
        if (release_count < 0) return RESULT_INVALID_COMBINATION;
        if (prev_count) *prev_count = count;
        int64_t next = int64_t(count) + int64_t(release_count);
        if (next > int64_t(max)) next = int64_t(max);
        if (next < 0) next = 0;
        count = int32_t(next);
        return RESULT_OK;
    }
};

struct Timer : WaitObject {
    ResetType reset;
    bool signaled = false;
    uint64_t interval_ns = 0;
    uint64_t generation = 0; // bumps on Set/Cancel so stale timer-queue entries are ignored
    explicit Timer(ResetType r) : reset(r) {}
    const char *type_name() const override { return "Timer"; }
    bool should_wait(const Thread *) const override { return !signaled; }
    void acquire(Thread *) override {
        if (reset == ResetType::OneShot) signaled = false;
    }
    void fire();
};

struct AddressArbiter : Object {
    const char *type_name() const override { return "AddressArbiter"; }
};

struct ResourceLimit : Object {
    const char *type_name() const override { return "ResourceLimit"; }
};

// A memory block shared between the game and a service (or created by the game itself).
// Service-owned blocks get their guest address when the game maps them, since the game
// picks the address; the service writes to `address` once `mapped` is set.
struct SharedMemory : Object {
    uint32_t address = 0;
    uint32_t size = 0;
    bool mapped = false;
    bool owns_memory = false;
    std::string name;
    const char *type_name() const override { return "SharedMemory"; }
};

// A client session to an HLE service; SendSyncRequest on it calls the service.
struct Session : Object {
    std::shared_ptr<hle::Service> service;
    explicit Session(std::shared_ptr<hle::Service> s) : service(std::move(s)) {}
    const char *type_name() const override { return "Session"; }
};

enum class ThreadState { Ready, Running, Waiting, Dead };

constexpr int MAX_GUEST_CPUS = 64;

// Where a guest thread's recompiled code runs: its registers, its fibers (fiber.h) and the
// request it hands to its host thread. Guest code runs on the fibers; a host thread only drives
// them: an SVC switches back to the host thread's own stack (the "gate"), the kernel handles it
// there, and the fiber resumes once the thread is scheduled again. So the fibers hold nothing
// but guest frames, which a savestate can keep (savestate.cpp).
struct GuestCpu {
    Ctx ctx{};
    uint32_t entry = 0;
    fiber::Fiber *main = nullptr;    // the thread's own fiber
    fiber::Fiber *running = nullptr; // the fiber running its code now: main, or one of its tasks'
    fiber::Fiber host;               // the host thread's own stack while the guest code runs
    enum Request : uint32_t { None, Svc, Preempt, Idle, Return } request = None;
    uint32_t svc = 0, svc_addr = 0;
    bool on_fiber = false; // its host thread runs it on its fiber (tests call SVCs directly)
    bool used = false;
    // Call hooks under way on its fibers (add_call_hook). Their frames hold what a savestate can't bring
    // back: pointers to host memory, the compiler's stack guard. No state is saved or loaded, and none
    // is kept for the rewind, until they return (busy_threads).
    int host_frames = 0;
    uint32_t idle_loop = 0;    // the loop expect_idle_loop told of, 0 once the thread is past it
    uint32_t idle_sp = 0;      // r13 when it was told, at the entry of the function that holds the loop
    bool idle_reached = false; // the thread has turned in it
};
GuestCpu *cpu_of(const Ctx *ctx);
int cpu_index(const GuestCpu *cpu);
GuestCpu *cpu_at(int index);

// Where a thread's host side stands, for savestates: only Fresh, Gate and Wait (and dead
// threads) can be saved and brought back (see savestate.cpp).
enum class Phase : uint8_t {
    Fresh, // its fiber has not run yet
    Guest, // running guest code
    Busy,  // inside the kernel or a service
    Gate,  // an SVC or a preemption is done: the fiber resumes when the thread is scheduled
    Wait,  // blocked in a wait (wait_kind) whose result is written when it ends (complete_wait)
};
enum class WaitKind : uint8_t { None, Sync1, SyncN, Arbiter, Sleep, SleepEmpty };

struct Thread : WaitObject {
    GuestCpu *cpu;
    Ctx &ctx;
    explicit Thread(GuestCpu *c) : cpu(c), ctx(c->ctx) {}
    Phase phase = Phase::Fresh;
    WaitKind wait_kind = WaitKind::None;
    bool retired = false; // replaced by a loaded savestate: its host thread ends
    uint32_t id = 0;
    int32_t priority = 0;
    uint32_t entry = 0;
    uint32_t tls_slot = UINT32_MAX;
    uint8_t affinity_mask = 0x01;
    ThreadState state = ThreadState::Ready;
    std::condition_variable cv;

    // current wait
    std::vector<std::shared_ptr<WaitObject>> wait_objects;
    bool wait_all = false;
    uint64_t wait_id = 0; // distinguishes waits for timeout bookkeeping
    uint32_t wait_result = RESULT_OK;
    int32_t wait_index = -1;
    uint32_t arbiter_addr = 0; // non-zero while waiting on an address arbiter
    AddressArbiter *arbiter = nullptr;
    uint32_t last_svc = 0, last_svc_addr = 0, last_svc_lr = 0; // for thread dumps
    // mutexes it has locked: released when it exits, as the 3DS kernel does (a thread that ends
    // holding one would otherwise leave its waiters stuck for good)
    std::vector<std::weak_ptr<Mutex>> held;

    const char *type_name() const override { return "Thread"; }
    bool should_wait(const Thread *) const override { return state != ThreadState::Dead; }
    void acquire(Thread *) override {}
};

// ---- process-wide kernel state ----

struct Kernel {
    std::mutex lock;
    Thread *current = nullptr;
    std::vector<std::shared_ptr<Thread>> threads;
    std::map<Handle, std::shared_ptr<Object>> handles;
    Handle next_handle = 0x00010000;
    uint32_t next_thread_id = 1;
    uint64_t next_wait_id = 1;

    // heap bookkeeping for ControlMemory / QueryMemory
    uint32_t heap_size = 0;
    // bounded shared-memory arena strictly below mem::LINEAR_BASE [0x10000000, 0x14000000)
    LinearAllocator shared_alloc{0x10000000u, mem::LINEAR_BASE - 0x10000000u, mem::PAGE};
    LinearAllocator linear_alloc{mem::LINEAR_BASE, mem::LINEAR_SIZE, mem::PAGE};
    struct Region {
        uint32_t size;
        uint32_t perm;
        uint32_t state;
    };
    std::map<uint32_t, Region> regions; // by base address
    std::map<uint32_t, uint32_t> mirrors; // ControlMemory MAP: mirror address -> its source

    // timer queue: deadline (ticks) -> action
    struct TimerEntry {
        enum Kind : uint8_t { Function, WaitTimeout, TimerObject, Periodic } kind = Function;
        std::function<void()> fn;      // Function (can't be saved: a savestate waits until it ran)
        std::weak_ptr<Thread> thread;  // WaitTimeout: wakes it unless its wait `id` ended
        std::weak_ptr<Timer> timer;    // TimerObject: fires it unless set again (`id` = its generation)
        uint64_t id = 0;
        int periodic = -1;             // Periodic: index in `periodics`
    };
    std::multimap<uint64_t, TimerEntry> timers;
    struct PeriodicTimer {
        std::string name;
        uint64_t period = 0; // ticks
        std::function<void()> fn;
        bool armed = false;
    };
    std::vector<PeriodicTimer> periodics; // by name, so a savestate brings back their schedule
    std::condition_variable timer_cv;
    std::thread timer_thread;
    TlsSlotAllocator tls_alloc;
    std::condition_variable all_threads_cv;
    int released = 0;                       // threads that gave up the CPU for host work (release_cpu)
    std::atomic<uint64_t> virtual_ticks{0}; // the fixed clock
    std::atomic<uint64_t> next_due{UINT64_MAX}; // the earliest timer (fixed clock)
    // Pause and clock speed state use a dedicated mutex + seqlock so set_paused()/set_speed() on the UI
    // thread never block on k().lock and ticks() reads a consistent monotonic snapshot without taking a lock.
    std::mutex pause_lock;
    std::condition_variable pause_cv;
    bool current_stopped = false;    // the running thread waits for the end of the pause (kernel lock held)
    std::atomic<bool> paused{false}; // suspended while the in-game pause menu is open
    std::atomic<int> host_work{0}; // host work outside guest threads that left the lock (the DSP's mixing)
    std::atomic<int> speed_scale{1}; // physical clock speed multiplier [1, 10] (ignored in fixed_clock mode)
    std::atomic<int> slow_div{1};    // slow motion: the clock at 1/slow_div (goal replays; 1, 2 or 4)
    std::atomic<uint64_t> clock_seq{0};
    std::atomic<uint64_t> base_virtual_ns{0};
    std::atomic<uint64_t> base_raw_ns{0};
};

Kernel &k();

// Resolves a guest code address (static .code or loaded CRO) using a per-thread cache.
RecompFn lookup(uint32_t addr);

// A function of the runtime run in place of one of the game's, when the game calls it through a pointer (a C++
// virtual function, or a call from one module to another): it gets the address called and the recompiled code there,
// which it may run itself. False: it did not, and the game's function runs once the hook has returned (better, as no
// state can be saved while a hook is under way). Several hooks may take the same address: the first added goes first,
// and one that returns true ends the call. Added before the game starts, never while it runs.
using CallHook = bool (*)(Ctx *ctx, uint32_t target, RecompFn fn);
void add_call_hook(std::initializer_list<uint32_t> addresses, CallHook hook);

// The running thread is about to turn round a loop that does nothing until a thread of higher priority has run (the game
// waits for the screen so). `lr`: r14 at its branch back, which goes round while r0 is r1. The host sleeps then, where
// the console's processor turned: the thread keeps the CPU, and those of lower priority don't run, as on the console.
// Nothing with the fixed clock, which counts the turns.
void expect_idle_loop(Ctx *ctx, uint32_t lr);

void set_paused(bool paused);
bool is_paused();
// Paused, and the game's running thread has come to a stop: nothing of the game writes to its memory (a thread waiting
// for the GPU stays at the door while the caller holds gx_lock). False when not known at once: ask again.
bool is_stopped();
void note_stopped(bool stopped); // the running thread waits, outside of the kernel's own waits (kernel lock held)
// Real time during which every thread of the game waited, and none for the renderer or the disk, since
// the start: a game that has none left does not keep its speed
uint64_t idle_ns();
void set_speed(int scale);
int speed();
// slow motion (goal replays): the game's clock runs at 1/divisor of real time (1 to 8); not
// with the fixed clock
void set_slow(int divisor);
int slow();

void init(const GameImage &game);
// runs the main thread from the entry point on the calling host thread; doesn't return
[[noreturn]] void run(const GameImage &game);

// ---- for SVCs and services (call with k().lock held) ----

Handle add_handle(std::shared_ptr<Object> obj);
std::shared_ptr<Object> get_handle(Handle h);
template <typename T> std::shared_ptr<T> get(Handle h) { return std::dynamic_pointer_cast<T>(get_handle(h)); }
bool close_handle(Handle h);

Thread *current_thread();
// marks a waiting thread ready (e.g. its wait finished); higher priority ones run at the next SVC
void make_ready(Thread *t);
// blocks the current thread until something makes it ready again; releases and retakes the lock.
// `kind` says how its result is written when the wait ends (complete_wait), so that a savestate
// taken meanwhile can finish it.
void block_current(std::unique_lock<std::mutex> &lk, WaitKind kind);
// writes the result of the current thread's finished wait into its registers; returns r0
uint32_t complete_wait(Thread *t);
// thrown on a host thread whose guest thread a loaded savestate replaced: it unwinds to the
// host thread's loop, which ends
struct Retired {};
// if a higher-priority thread is ready, let it run (end of every SVC); returns true if switched
bool maybe_preempt(std::unique_lock<std::mutex> &lk);
// Lets other guest threads run while the current thread does long host-side work (like a
// real 3DS running other threads while the GPU draws). Call with the kernel lock held, then
// unlock for the work; reacquire_cpu (lock held) waits until the thread is scheduled again.
void release_cpu();
void reacquire_cpu(std::unique_lock<std::mutex> &lk, Thread *t);
// gives up the CPU to another ready thread of the same or higher priority
void yield(std::unique_lock<std::mutex> &lk);
// wakes the current thread after `ns` with RESULT_TIMEOUT unless its wait ends first
void arm_wait_timeout(Thread *t, int64_t ns);
// runs `fn` under the kernel lock after `ns` nanoseconds
void schedule_timer(uint64_t ns, std::function<void()> fn);
// runs `fn` every `ns` on a fixed schedule (late runs catch up rather than drift; after a
// stall of more than 8 periods the schedule restarts from now); kernel lock held. `name` is how a
// savestate finds it again: one periodic timer per name.
void schedule_periodic(const char *name, uint64_t ns, std::function<void()> fn);
// arms a Timer object (SetTimer): fires after `initial_ns`, then every interval_ns if non-zero
void arm_timer(const std::shared_ptr<Timer> &t, uint64_t initial_ns);

// prints every guest thread and what it's waiting on (debugging hangs)
void dump_threads(std::FILE *to = stderr);
// for the fault handler: the guest thread the calling host thread runs (its id, entry, phase,
// registers, last SVC), or that it runs none; writes one line, returns its length (snprintf)
int describe_fault_thread(char *buf, size_t size);

uint32_t active_thread_count();
std::shared_ptr<Thread> create_thread(uint32_t entry, uint32_t arg, uint32_t stack_top, int32_t priority,
                                      bool spawn_host = true);
// starts the host thread that drives `t` (create_thread does it; savestate.cpp for loaded threads)
void start_host_thread(std::shared_ptr<Thread> t);
// Marks the current thread exited, releases held mutexes/TLS/live-table slot, and schedules the next
// thread. Returns true if the current thread runs on its host thread's fiber (the caller then ends
// the host thread); false for direct calls (tests).
bool exit_current_thread_prepare(std::unique_lock<std::mutex> &lk);
// the SVC handler (svc.cpp); returns r0
uint32_t dispatch(std::unique_lock<std::mutex> &lk, Ctx *c, uint32_t svc, uint32_t addr);

// ---- savestates (savestate.cpp drives these, with the kernel lock held) ----
// A reference to a kernel object in a savestate: the object's number, given the first time it is
// saved; loading, an empty object of its type is made the first time its number is seen, and
// every object's content comes at the end (objects_state).
void object_ref(state::Io &io, std::shared_ptr<Object> &obj);
template <typename T> void ref(state::Io &io, std::shared_ptr<T> &p) {
    std::shared_ptr<Object> o = p;
    object_ref(io, o);
    p = std::dynamic_pointer_cast<T>(o);
}
void thread_ref(state::Io &io, Thread *&t);
// begins and ends the object table of a savestate (savestate.cpp)
void objects_begin(state::Io &io);
void objects_state(state::Io &io);
void objects_end(state::Io &io);
// after a load: marks every guest thread retired (its host thread ends at its next wake-up) and
// empties the kernel, before the loaded state goes in
void retire_all();
// after a load: starts the host threads of the loaded guest threads and gives the CPU back
void resume_loaded();
// called first by each guest thread's host thread (the crash report's stack, fault_report.h)
extern void (*host_thread_started)();
// a save or load is waiting for a safe point (set from any thread)
extern std::atomic<bool> savestate_pending;
// called by the current thread's host thread right before it resumes guest code
extern void (*savestate_safe_point)(std::unique_lock<std::mutex> &lk, Thread *self);
// the guest threads whose host side can't be saved right now (inside a service, GPU work...)
int busy_threads();
// nothing in the kernel stops a savestate now: no thread busy, no host work, no unnamed timer
bool can_save();
// the kernel's part of a savestate: threads, objects, handles, memory map, timers, clock
void state(state::Io &io);

// ---- the application jumping to itself (APT DoApplicationJump) ----
// Set by APT when the application asks to be started again (a jump to its own title): the next
// svcExitProcess then restarts it in this process instead of ending the process.
extern std::atomic<bool> restart_on_exit;
// Called by the thread that ended the process (kernel lock held, the thread parked): loads the
// application's boot state and throws Retired when nothing stops it now; returns otherwise, and
// the next safe point of any guest thread does it (savestate.cpp sets it).
extern void (*restart_application)(std::unique_lock<std::mutex> &lk, Thread *self);
// writes the console's date and time (DATETIME_0/1 of the shared page) for the clock now
void write_datetime();

} // namespace kernel
