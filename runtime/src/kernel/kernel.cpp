#include "kernel.h"

#include "frontend/frontend.h"
#include "hle/cro.h"
#include "hle/fs.h"
#include "hle/service.h"
#include "hle/task.h"

#include "game_code.h"
#include "log.h"
#include "memory.h"
#include "state_io.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>

namespace kernel {

namespace {
// the guest thread this host thread runs (null on other host threads), for fault reports
thread_local Thread *tls_host_thread = nullptr;
struct Process : Object {
    const char *type_name() const override { return "Process"; }
};

std::shared_ptr<Object> process_object() {
    static auto process = std::make_shared<Process>();
    return process;
}

const auto start_time = std::chrono::steady_clock::now();
std::atomic<uint64_t> idle_total{0};

struct LookupCacheEntry {
    uint32_t addr = 0;
    RecompFn fn = nullptr;
    uint64_t gen = 0;
};
constexpr size_t LOOKUP_CACHE_SIZE = 4096;
constexpr uint32_t LOOKUP_CACHE_MASK = uint32_t(LOOKUP_CACHE_SIZE - 1);
thread_local LookupCacheEntry tls_lookup_cache[LOOKUP_CACHE_SIZE];

Thread *pick_next() {
    Thread *best = nullptr;
    for (auto &t : k().threads)
        if (t->state == ThreadState::Ready && (!best || t->priority < best->priority)) best = t.get();
    return best;
}

// set while a ready thread outranks the running one (see recomp_preempt); kept as aligned uint32_t
// storage so recomp_preempt_flag preserves the volatile uint32_t* module ABI while all C++ accesses
// are atomic.
alignas(alignof(std::atomic<uint32_t>)) uint32_t preempt_pending_storage = 0;

inline uint32_t load_preempt() {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    return std::atomic_ref<uint32_t>(preempt_pending_storage).load(std::memory_order_acquire);
#elif defined(__clang__) || defined(__GNUC__)
    return __atomic_load_n(&preempt_pending_storage, __ATOMIC_ACQUIRE);
#else
    return reinterpret_cast<const std::atomic<uint32_t> &>(preempt_pending_storage).load(std::memory_order_acquire);
#endif
}

inline void store_preempt(uint32_t v) {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    std::atomic_ref<uint32_t>(preempt_pending_storage).store(v, std::memory_order_release);
#elif defined(__clang__) || defined(__GNUC__)
    __atomic_store_n(&preempt_pending_storage, v, __ATOMIC_RELEASE);
#else
    reinterpret_cast<std::atomic<uint32_t> &>(preempt_pending_storage).store(v, std::memory_order_release);
#endif
}

GuestCpu cpus[MAX_GUEST_CPUS];

GuestCpu *alloc_cpu() {
    for (GuestCpu &c : cpus) {
        if (c.used) continue;
        c = GuestCpu{};
        c.used = true;
        return &c;
    }
    return nullptr;
}

// frees a dead thread's CPU and fibers (from its host thread's own stack, never from a fiber)
void free_cpu(GuestCpu *c) {
    if (!c || !c->used) return;
    hle::task::release(c); // Level-5's tasks it ran
    fiber::destroy(c->main);
    c->main = c->running = nullptr;
    c->on_fiber = false;
    c->used = false;
}

// The first code of a guest thread's fiber: the thread's entry point.
void guest_main(void *arg) {
    GuestCpu *cpu = static_cast<GuestCpu *>(arg);
    RecompFn fn = lookup(cpu->entry);
    if (!fn) fatal("thread entry %08x was not recompiled", cpu->entry);
    fn(&cpu->ctx);
    // returning from the entry function ends the thread
    cpu->request = GuestCpu::Return;
    fiber::switch_to(cpu->running, &cpu->host);
    fatal("a guest thread ran on after it ended");
}

uint64_t raw_ns() {
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start_time);
    return ns.count() > 0 ? uint64_t(ns.count()) : 0;
}

uint64_t scaled_virtual_ns(uint64_t base_v, uint64_t base_r, uint64_t raw, int scale) {
    uint64_t s = uint64_t(std::clamp(scale, 1, 10));
    uint64_t delta = raw > base_r ? raw - base_r : 0;
    delta /= uint64_t(std::clamp(k().slow_div.load(std::memory_order_relaxed), 1, 8)); // slow motion (set_slow)
    if (delta > (UINT64_MAX - base_v) / s) return UINT64_MAX;
    return base_v + delta * s;
}

// Releases k().lock while paused so set_paused() on the UI thread never contends with k().lock.
// `runs`: from the game's running thread, not from the clock's.
void wait_if_paused(std::unique_lock<std::mutex> &lk, bool runs = true) {
    if (!k().paused.load(std::memory_order_acquire)) return;
    if (runs) k().current_stopped = true;
    lk.unlock();
    {
        std::unique_lock plk(k().pause_lock);
        k().pause_cv.wait(plk, [] { return !k().paused.load(std::memory_order_acquire); });
    }
    lk.lock();
    if (runs) k().current_stopped = false;
}

// Counts the time every thread of the game waits, for idle_ns. Under k().lock, after each change of
// `current` or `released`.
void note_idle() {
    static uint64_t since = 0; // 0: not idle
    const bool idle = !k().current && k().released == 0;
    if (idle == (since != 0)) return;
    const uint64_t now = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - start_time).count()) + 1;
    if (!idle) idle_total.fetch_add(now - since, std::memory_order_relaxed);
    since = idle ? now : 0;
}

static bool idle_sleeping = false; // the running thread sleeps in its idle loop (expect_idle_loop). Under k().lock.

// A thread of higher priority than the running one is ready. Under k().lock.
static void ask_preempt() {
    store_preempt(1u);
    if (idle_sleeping && k().current) k().current->cv.notify_one();
}

// The running thread turns in the loop: sleeps until something may end it. Under k().lock. Whoever asks for a pause or a
// savestate does not wake it: it looks by itself every few milliseconds.
static void sleep_in_idle_loop(Thread *t, std::unique_lock<std::mutex> &lk) {
    constexpr auto kLook = std::chrono::milliseconds(2);
    idle_sleeping = true;
    while (!load_preempt() && !savestate_pending.load(std::memory_order_acquire) && !t->retired)
        if (t->cv.wait_for(lk, kLook) == std::cv_status::timeout) break;
    idle_sleeping = false;
    if (t->retired) throw Retired{};
}

void switch_to(Thread *next) {
    if (k().current && k().current != next) k().current->ctx.excl_valid = 0;
    if (next) next->ctx.excl_valid = 0;
    k().current = next;
    note_idle();
    store_preempt(k().paused.load(std::memory_order_acquire) ? 1u : 0u); // the best ready thread runs now
    if (next) {
        next->state = ThreadState::Running;
        next->cv.notify_one();
    } else if (fixed_clock()) {
        k().timer_cv.notify_one(); // every thread waits: the clock may move on
    }
}

void wait_until_current(Thread *t, std::unique_lock<std::mutex> &lk) {
    for (;;) {
        t->cv.wait(lk, [t] { return k().current == t || t->retired; });
        if (t->retired) throw Retired{};
        if (!k().paused.load(std::memory_order_acquire)) return;
        wait_if_paused(lk);
    }
}

// moves t to the back of the thread list so equal-priority threads take turns
void rotate_to_back(Thread *t) {
    auto &ts = k().threads;
    auto it = std::find_if(ts.begin(), ts.end(), [t](auto &p) { return p.get() == t; });
    if (it != ts.end()) std::rotate(it, it + 1, ts.end());
}

// the earliest timer, for recomp_preempt to check without the lock (fixed clock)
void note_next_due() {
    k().next_due.store(k().timers.empty() ? UINT64_MAX : k().timers.begin()->first, std::memory_order_relaxed);
}

void schedule_entry(uint64_t due, Kernel::TimerEntry entry) {
    k().timers.emplace(due, std::move(entry));
    note_next_due();
    k().timer_cv.notify_one();
}

// runs a timer that came due at `when` (kernel lock held)
void fire_timer(uint64_t when, Kernel::TimerEntry &e) {
    switch (e.kind) {
    case Kernel::TimerEntry::Function:
        e.fn();
        break;
    case Kernel::TimerEntry::WaitTimeout: {
        auto th = e.thread.lock();
        if (!th || th->state != ThreadState::Waiting || th->wait_id != e.id) return;
        for (auto &o : th->wait_objects) std::erase(o->waiters, th.get());
        th->wait_objects.clear();
        th->wait_result = RESULT_TIMEOUT;
        make_ready(th.get());
        break;
    }
    case Kernel::TimerEntry::TimerObject: {
        auto tm = e.timer.lock();
        if (!tm || tm->generation != e.id) return;
        tm->fire();
        if (tm->interval_ns) {
            Kernel::TimerEntry next;
            next.kind = Kernel::TimerEntry::TimerObject;
            next.timer = tm;
            next.id = e.id;
            schedule_entry(ticks() + ns_to_ticks(tm->interval_ns), std::move(next));
        }
        break;
    }
    case Kernel::TimerEntry::Periodic: {
        auto &p = k().periodics[size_t(e.periodic)];
        p.fn();
        uint64_t due = when + p.period;
        uint64_t now = ticks();
        if (now > due + 8 * p.period) due = now + p.period;
        Kernel::TimerEntry next;
        next.kind = Kernel::TimerEntry::Periodic;
        next.periodic = e.periodic;
        k().timers.emplace(due, std::move(next));
        note_next_due();
        break;
    }
    }
}

void timer_loop() {
    std::unique_lock lk(k().lock);
    for (;;) {
        if (k().paused.load(std::memory_order_acquire)) {
            wait_if_paused(lk, false);
            continue;
        }
        auto &timers = k().timers;
        if (timers.empty()) {
            k().timer_cv.wait(lk);
            continue;
        }
        uint64_t now = ticks(), due = timers.begin()->first;
        if (fixed_clock()) {
            // The clock jumps to the next timer when every thread waits. While a thread runs, the
            // timers fire where it is (run_due_timers, from its SVCs and loops), so they come at
            // the same point of the game's code every time; host work (the renderer) takes no time.
            if (k().current || k().released) {
                k().timer_cv.wait(lk);
                continue;
            }
            if (due > now) k().virtual_ticks.store(due, std::memory_order_release);
            run_due_timers();
            continue;
        }
        if (due > now) {
            uint64_t real_wait_ns = scale_wait_ns(ticks_to_ns(due - now), k().speed_scale.load(std::memory_order_acquire)) *
                                    uint64_t(std::clamp(k().slow_div.load(std::memory_order_acquire), 1, 8));
            auto wait = std::chrono::nanoseconds(std::min<uint64_t>(real_wait_ns, 1000000000ull));
            k().timer_cv.wait_for(lk, wait);
            continue;
        }
        auto entry = std::move(timers.begin()->second);
        uint64_t when = timers.begin()->first;
        timers.erase(timers.begin());
        fire_timer(when, entry);
    }
}

// What a guest thread's host thread does: whenever the thread is scheduled, it runs the guest
// code on the thread's fiber until the code makes an SVC (or must hand the CPU over in a loop),
// then handles that here, on its own stack, and starts over.
void host_main(std::shared_ptr<Thread> t) {
    GuestCpu *cpu = t->cpu;
    tls_host_thread = t.get();
    if (host_thread_started) host_thread_started();
    try {
        std::unique_lock lk(k().lock);
        wait_until_current(t.get(), lk);
        if (t->phase == Phase::Wait) {
            // a loaded thread whose wait ended: finish its SVC as the wait would have
            t->phase = Phase::Busy;
            cpu->ctx.r[0] = complete_wait(t.get());
            if (fixed_clock()) run_due_timers();
            t->phase = Phase::Gate;
            maybe_preempt(lk);
        }
        cpu->on_fiber = true;
        for (;;) {
            if (savestate_pending.load(std::memory_order_acquire) && savestate_safe_point)
                savestate_safe_point(lk, t.get());
            t->phase = Phase::Guest;
            lk.unlock();
            fiber::switch_to(&cpu->host, cpu->running);
            lk.lock();
            t->phase = Phase::Busy;
            const GuestCpu::Request request = cpu->request;
            cpu->request = GuestCpu::None;
            if (request == GuestCpu::Preempt || request == GuestCpu::Idle) {
                if (fixed_clock()) run_due_timers();
                t->phase = Phase::Gate;
                bool switched = maybe_preempt(lk);
                if (request == GuestCpu::Idle) {
                    if (!switched) {
                        sleep_in_idle_loop(t.get(), lk);
                        switched = maybe_preempt(lk);
                    }
                    store_preempt(1u); // the loop's next turn comes here too
                }
                if (switched) cpu->ctx.excl_valid = 0;
                continue;
            }
            if (request == GuestCpu::Return) {
                const bool main_thread = t->id == 1;
                exit_current_thread_prepare(lk);
                if (main_thread) {
                    LOG("main thread returned from its entry point");
                    lk.unlock();
                    hle::fs::flush_all();
                    frontend::flush_audio();
                    frontend::end_session("the game ended");
                    std::fflush(nullptr);
                    std::_Exit(0);
                }
                free_cpu(cpu);
                return;
            }
            // an SVC
            const uint32_t imm = cpu->svc, addr = cpu->svc_addr;
            t->last_svc = imm;
            t->last_svc_addr = addr;
            t->last_svc_lr = cpu->ctx.r[14];
            if (fixed_clock()) k().virtual_ticks.fetch_add(SVC_COST, std::memory_order_acq_rel);
            if (imm == 0x09) {
                exit_current_thread_prepare(lk);
                free_cpu(cpu);
                return;
            }
            uint32_t r = dispatch(lk, &cpu->ctx, imm, addr);
            cpu->ctx.r[0] = r;
            LOG_SVC("svc %02x at %08x -> %08x", imm, addr, r);
            if (fixed_clock()) run_due_timers();
            t->phase = Phase::Gate;
            maybe_preempt(lk);
        }
    } catch (const Retired &) {
        // a savestate was loaded: this host thread's guest thread no longer exists
    }
}
} // namespace

Kernel &k() {
    static Kernel kernel;
    return kernel;
}

RecompFn lookup(uint32_t addr) {
    addr &= ~1u;
    const uint64_t gen = cro::code_generation();
    LookupCacheEntry &slot = tls_lookup_cache[(addr >> 2) & LOOKUP_CACHE_MASK];
    if (slot.fn && slot.addr == addr && slot.gen == gen) return slot.fn;

    RecompFn fn = nullptr;
    const RecompEntry *begin = game_code::functions(), *end = begin + game_code::function_count();
    auto it = std::lower_bound(begin, end, addr,
                               [](const RecompEntry &e, uint32_t a) { return e.addr < a; });
    if (it != end && it->addr == addr) {
        fn = it->fn;
    } else {
        fn = cro::lookup(addr); // in a CRO module
    }
    if (fn) {
        slot.addr = addr;
        slot.fn = fn;
        slot.gen = gen;
    }
    return fn;
}

void expect_idle_loop(Ctx *ctx, uint32_t lr) {
    GuestCpu *cpu = cpu_of(ctx);
    if (fixed_clock() || !cpu) return;
    std::lock_guard lk(k().lock);
    cpu->idle_loop = lr;
    store_preempt(1u); // the branches back call recomp_preempt
}

void set_paused(bool paused) {
    {
        std::lock_guard plk(k().pause_lock);
        bool was = k().paused.load(std::memory_order_relaxed);
        if (paused == was) return;
        k().clock_seq.fetch_add(1, std::memory_order_acq_rel); // odd: clock update in progress
        uint64_t raw = raw_ns();
        if (paused) {
            uint64_t base_v = k().base_virtual_ns.load(std::memory_order_relaxed);
            uint64_t base_r = k().base_raw_ns.load(std::memory_order_relaxed);
            int s = k().speed_scale.load(std::memory_order_relaxed);
            k().base_virtual_ns.store(scaled_virtual_ns(base_v, base_r, raw, s), std::memory_order_relaxed);
            k().base_raw_ns.store(raw, std::memory_order_relaxed);
            k().paused.store(true, std::memory_order_relaxed);
            store_preempt(1u);
        } else {
            k().base_raw_ns.store(raw, std::memory_order_relaxed);
            k().paused.store(false, std::memory_order_relaxed);
        }
        k().clock_seq.fetch_add(1, std::memory_order_release); // even: snapshot consistent
        if (!paused) k().pause_cv.notify_all();
    }
    k().timer_cv.notify_all();
}

bool is_paused() { return k().paused.load(std::memory_order_acquire); }

void note_stopped(bool stopped) { k().current_stopped = stopped; }

bool is_stopped() {
    if (!is_paused()) return false;
    std::unique_lock lk(k().lock, std::try_to_lock);
    return lk.owns_lock() && (!k().current || k().current_stopped);
}

void set_speed(int scale) {
    scale = std::clamp(scale, 1, 10);
    {
        std::lock_guard plk(k().pause_lock);
        int prev = k().speed_scale.load(std::memory_order_relaxed);
        if (scale == prev) return;
        k().clock_seq.fetch_add(1, std::memory_order_acq_rel); // odd: clock update in progress
        if (!k().paused.load(std::memory_order_relaxed)) {
            uint64_t raw = raw_ns();
            uint64_t base_v = k().base_virtual_ns.load(std::memory_order_relaxed);
            uint64_t base_r = k().base_raw_ns.load(std::memory_order_relaxed);
            k().base_virtual_ns.store(scaled_virtual_ns(base_v, base_r, raw, prev), std::memory_order_relaxed);
            k().base_raw_ns.store(raw, std::memory_order_relaxed);
        }
        k().speed_scale.store(scale, std::memory_order_relaxed);
        k().clock_seq.fetch_add(1, std::memory_order_release); // even: snapshot consistent
    }
    k().timer_cv.notify_all();
}

int speed() { return k().speed_scale.load(std::memory_order_acquire); }

void set_slow(int divisor) {
    divisor = std::clamp(divisor, 1, 8);
    {
        std::lock_guard plk(k().pause_lock);
        if (divisor == k().slow_div.load(std::memory_order_relaxed)) return;
        k().clock_seq.fetch_add(1, std::memory_order_acq_rel); // odd: clock update in progress
        if (!k().paused.load(std::memory_order_relaxed)) {
            uint64_t raw = raw_ns();
            uint64_t base_v = k().base_virtual_ns.load(std::memory_order_relaxed);
            uint64_t base_r = k().base_raw_ns.load(std::memory_order_relaxed);
            int s = k().speed_scale.load(std::memory_order_relaxed);
            k().base_virtual_ns.store(scaled_virtual_ns(base_v, base_r, raw, s), std::memory_order_relaxed);
            k().base_raw_ns.store(raw, std::memory_order_relaxed);
        }
        k().slow_div.store(divisor, std::memory_order_relaxed);
        k().clock_seq.fetch_add(1, std::memory_order_release); // even: snapshot consistent
    }
    k().timer_cv.notify_all();
}

int slow() { return k().slow_div.load(std::memory_order_acquire); }

void run_due_timers() {
    auto &timers = k().timers;
    while (!timers.empty() && timers.begin()->first <= ticks()) {
        auto entry = std::move(timers.begin()->second);
        uint64_t when = timers.begin()->first;
        timers.erase(timers.begin());
        note_next_due();
        fire_timer(when, entry);
    }
    note_next_due();
}

bool fixed_clock() {
    static const bool fixed = [] {
        const char *env = std::getenv("YW2_FIXED_CLOCK");
        return env && *env && *env != '0';
    }();
    return fixed;
}

uint64_t idle_ns() { return idle_total.load(std::memory_order_relaxed); }

uint64_t ticks() {
    if (fixed_clock()) return k().virtual_ticks.load(std::memory_order_acquire);
    for (;;) {
        uint64_t s1 = k().clock_seq.load(std::memory_order_acquire);
        if (s1 & 1u) continue; // pause or speed transition in progress
        bool p = k().paused.load(std::memory_order_relaxed);
        uint64_t base_v = k().base_virtual_ns.load(std::memory_order_relaxed);
        uint64_t ns = base_v;
        if (!p) {
            uint64_t raw = raw_ns();
            uint64_t base_r = k().base_raw_ns.load(std::memory_order_relaxed);
            int s = k().speed_scale.load(std::memory_order_relaxed);
            ns = scaled_virtual_ns(base_v, base_r, raw, s);
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        uint64_t s2 = k().clock_seq.load(std::memory_order_relaxed);
        if (s1 == s2) return ns_to_ticks(ns);
    }
}

// ---- wait objects ----

void WaitObject::wake_waiters() {
    // highest priority first; copy since waking edits the lists
    std::vector<Thread *> ws = waiters;
    std::stable_sort(ws.begin(), ws.end(), [](Thread *a, Thread *b) { return a->priority < b->priority; });
    for (Thread *t : ws) {
        if (t->state != ThreadState::Waiting) continue;
        auto &objs = t->wait_objects;
        if (t->wait_all) {
            if (std::any_of(objs.begin(), objs.end(), [t](auto &o) { return o->should_wait(t); })) continue;
            for (auto &o : objs) o->acquire(t);
            t->wait_index = 0;
        } else {
            auto it = std::find_if(objs.begin(), objs.end(), [t](auto &o) { return !o->should_wait(t); });
            if (it == objs.end()) continue;
            (*it)->acquire(t);
            t->wait_index = int32_t(it - objs.begin());
        }
        for (auto &o : objs) std::erase(o->waiters, t);
        objs.clear();
        t->wait_result = RESULT_OK;
        make_ready(t);
    }
}

void Mutex::acquire(Thread *t) {
    if (owner != t) {
        std::erase_if(t->held, [t](const std::weak_ptr<Mutex> &w) {
            auto m = w.lock();
            return !m || m->owner != t; // released (or gone) since
        });
        t->held.push_back(std::static_pointer_cast<Mutex>(shared_from_this()));
    }
    owner = t;
    lock_count++;
}

void Event::signal() {
    signaled = true;
    wake_waiters();
    if (reset == ResetType::Pulse) signaled = false;
}

void Timer::fire() {
    signaled = true;
    wake_waiters();
    if (reset == ResetType::Pulse) signaled = false;
}

// ---- handles ----

Handle add_handle(std::shared_ptr<Object> obj) {
    Handle h = k().next_handle++;
    k().handles[h] = std::move(obj);
    return h;
}

std::shared_ptr<Object> get_handle(Handle h) {
    if (h == CURRENT_THREAD) {
        for (auto &t : k().threads)
            if (t.get() == k().current) return t;
        return nullptr;
    }
    if (h == CURRENT_PROCESS) return process_object();
    auto it = k().handles.find(h);
    return it == k().handles.end() ? nullptr : it->second;
}

bool close_handle(Handle h) { return k().handles.erase(h) > 0; }

// ---- scheduling ----

Thread *current_thread() { return k().current; }

void make_ready(Thread *t) {
    t->state = ThreadState::Ready;
    t->arbiter = nullptr;
    t->arbiter_addr = 0;
    if (!k().current) switch_to(pick_next());
    else if (t->priority < k().current->priority) ask_preempt();
}

void block_current(std::unique_lock<std::mutex> &lk, WaitKind kind) {
    Thread *cur = k().current;
    cur->state = ThreadState::Waiting;
    cur->phase = Phase::Wait;
    cur->wait_kind = kind;
    switch_to(pick_next());
    wait_until_current(cur, lk);
    cur->phase = Phase::Busy;
}

uint32_t complete_wait(Thread *t) {
    const WaitKind kind = t->wait_kind;
    t->wait_kind = WaitKind::None;
    switch (kind) {
    case WaitKind::SyncN: t->ctx.r[1] = uint32_t(t->wait_index); return t->wait_result;
    case WaitKind::Sync1:
    case WaitKind::Arbiter: return t->wait_result;
    case WaitKind::Sleep: return RESULT_OK;
    case WaitKind::SleepEmpty: return RESULT_TIMEOUT;
    case WaitKind::None: break;
    }
    return t->wait_result;
}

void release_cpu() {
    Thread *cur = k().current;
    if (!cur) return;
    cur->state = ThreadState::Waiting; // on no wait object: only reacquire_cpu makes it ready
    cur->wait_id = k().next_wait_id++; // so the timeout of an earlier wait that ended early can't wake it
    k().released++;
    note_idle();
    switch_to(pick_next());
}

void reacquire_cpu(std::unique_lock<std::mutex> &lk, Thread *t) {
    k().released--;
    note_idle();
    t->state = ThreadState::Ready;
    if (!k().current) switch_to(pick_next());
    else if (t->priority < k().current->priority) ask_preempt();
    // otherwise the running thread hands over at its next SVC if `t` has priority
    wait_until_current(t, lk);
}

bool maybe_preempt(std::unique_lock<std::mutex> &lk) {
    wait_if_paused(lk);
    Thread *cur = k().current;
    Thread *best = pick_next();
    if (!cur || !best || best->priority >= cur->priority) {
        if (!k().paused.load(std::memory_order_acquire)) store_preempt(0u);
        return false;
    }
    cur->state = ThreadState::Ready;
    switch_to(best);
    wait_until_current(cur, lk);
    return true;
}

void yield(std::unique_lock<std::mutex> &lk) {
    wait_if_paused(lk);
    Thread *cur = k().current;
    cur->state = ThreadState::Ready;
    rotate_to_back(cur);
    Thread *next = pick_next();
    if (next == cur) {
        cur->state = ThreadState::Running;
        return;
    }
    switch_to(next);
    wait_until_current(cur, lk);
}

void schedule_timer(uint64_t ns, std::function<void()> fn) {
    Kernel::TimerEntry e;
    e.kind = Kernel::TimerEntry::Function;
    e.fn = std::move(fn);
    schedule_entry(ticks() + ns_to_ticks(ns), std::move(e));
}

void schedule_periodic(const char *name, uint64_t ns, std::function<void()> fn) {
    auto &ps = k().periodics;
    auto it = std::find_if(ps.begin(), ps.end(), [name](const Kernel::PeriodicTimer &p) { return p.name == name; });
    if (it == ps.end()) {
        ps.push_back({name, 0, nullptr, false});
        it = ps.end() - 1;
    }
    it->period = ns_to_ticks(ns);
    it->fn = std::move(fn);
    if (it->armed) return; // already running: its schedule goes on
    it->armed = true;
    Kernel::TimerEntry e;
    e.kind = Kernel::TimerEntry::Periodic;
    e.periodic = int(it - ps.begin());
    schedule_entry(ticks() + it->period, std::move(e));
}

void arm_timer(const std::shared_ptr<Timer> &t, uint64_t initial_ns) {
    Kernel::TimerEntry e;
    e.kind = Kernel::TimerEntry::TimerObject;
    e.timer = t;
    e.id = t->generation;
    schedule_entry(ticks() + ns_to_ticks(initial_ns), std::move(e));
}

void arm_wait_timeout(Thread *t, int64_t ns) {
    if (ns < 0) return; // wait forever
    Kernel::TimerEntry e;
    e.kind = Kernel::TimerEntry::WaitTimeout;
    e.thread = std::static_pointer_cast<Thread>(t->shared_from_this());
    e.id = t->wait_id;
    schedule_entry(ticks() + ns_to_ticks(uint64_t(ns)), std::move(e));
}

int describe_fault_thread(char *buf, size_t size) {
    const Thread *t = tls_host_thread;
    if (!t) return std::snprintf(buf, size, "  on a host thread (no guest thread)\n");
    static const char *phases[] = {"fresh", "guest code", "kernel or service", "gate", "wait"};
    const Ctx &c = t->ctx;
    return std::snprintf(buf, size,
                         "  guest thread %u (entry %08x) in %s: lr %08x sp %08x r0 %08x r1 %08x r2 %08x r3 %08x; "
                         "last svc %#x at %08x (lr %08x)\n",
                         t->id, t->entry, phases[std::min<int>(int(t->phase), 4)], c.r[14], c.r[13], c.r[0], c.r[1],
                         c.r[2], c.r[3], t->last_svc, t->last_svc_addr, t->last_svc_lr);
}

namespace {
// Where a thread is called from, innermost first: the words of its stack that follow a call instruction. Some may
// be leftovers of calls that are over.
void dump_calls(std::FILE *to, const Thread &t) {
    const uint32_t sp = t.ctx.r[13] & ~3u;
    int shown = 0;
    for (uint32_t at = sp; at < sp + 0x400 && shown < 12 && mem::is_committed(at); at += 4) {
        const uint32_t to_here = mem::read32(at);
        if (to_here < mem::CODE_BASE + 4 || to_here >= 0x01000000 || (to_here & 3) || !mem::is_committed(to_here - 4)) continue;
        const uint32_t call = mem::read32(to_here - 4);
        if ((call & 0x0F000000) != 0x0B000000 && (call & 0x0FFFFFF0) != 0x012FFF30) continue; // BL, BLX register
        std::fprintf(to, "%s%08x", shown++ ? " " : " | calls ", to_here);
    }
}
} // namespace

void dump_threads(std::FILE *to) {
    // best effort: a hung thread may hold the lock
    std::unique_lock lk(k().lock, std::try_to_lock);
    std::fprintf(to, "--- guest threads%s ---\n", lk.owns_lock() ? "" : " (kernel lock busy; may be inconsistent)");
    static const char *states[] = {"ready", "running", "waiting", "dead"};
    for (auto &t : k().threads) {
        std::fprintf(to, "thread %u prio %#x %s%s: last svc %#x at %08x (lr %08x)", t->id, t->priority,
                     states[int(t->state)], t.get() == k().current ? " [current]" : "", t->last_svc,
                     t->last_svc_addr, t->last_svc_lr);
        for (auto &o : t->wait_objects) {
            auto *e = dynamic_cast<Event *>(o.get());
            std::fprintf(to, " | waits on %s%s%s", o->type_name(), e ? " " : "", e ? e->name.c_str() : "");
            if (auto *m = dynamic_cast<Mutex *>(o.get()); m && m->owner)
                std::fprintf(to, " held by thread %u%s", m->owner->id, m->owner->state == ThreadState::Dead ? " (dead)" : "");
        }
        if (t->arbiter) std::fprintf(to, " | arbiter address %08x", t->arbiter_addr);
        if (t->state != ThreadState::Dead) dump_calls(to, *t);
        std::fputc('\n', to);
    }
    // what else can keep every thread waiting
    if (!lk.owns_lock()) return;
    const uint64_t now = ticks();
    std::fprintf(to, "scheduler: %s, %d in host work, DSP mixing %d, state asked %d, %zu timers", k().paused.load() ? "paused" : "running",
                 k().released, k().host_work.load(), int(savestate_pending.load()), k().timers.size());
    if (!k().timers.empty()) {
        const uint64_t due = k().timers.begin()->first;
        std::fprintf(to, ", the next %s %.1f ms", due < now ? "late by" : "in",
                     double(ticks_to_ns(due < now ? now - due : due - now)) / 1e6);
    }
    std::fputc('\n', to);
}

// ---- threads ----

uint32_t active_thread_count() {
    uint32_t n = 0;
    for (const auto &t : k().threads)
        if (t && t->state != ThreadState::Dead) n++;
    return n;
}

std::shared_ptr<Thread> create_thread(uint32_t entry, uint32_t arg, uint32_t stack_top, int32_t priority,
                                      bool spawn_host) {
    auto slot = k().tls_alloc.alloc();
    if (!slot) {
        LOG("kernel: TLS slot pool exhausted (%u active threads)", active_thread_count());
        return nullptr;
    }
    if (!mem::is_committed(slot->address)) mem::commit(mem::page_down(slot->address), mem::PAGE);
    std::memset(mem::ptr(slot->address), 0, TLS_SLOT_SIZE);

    GuestCpu *cpu = alloc_cpu();
    if (!cpu) {
        k().tls_alloc.release(slot->slot);
        LOG("kernel: all %d guest CPUs in use", MAX_GUEST_CPUS);
        return nullptr;
    }
    auto t = std::make_shared<Thread>(cpu);
    t->id = k().next_thread_id++;
    t->priority = priority;
    t->entry = entry;
    t->tls_slot = slot->slot;
    t->ctx.r[0] = arg;
    t->ctx.r[13] = stack_top;
    t->ctx.r[15] = entry;
    t->ctx.tls = slot->address;
    t->state = ThreadState::Ready;
    cpu->entry = entry;
    k().threads.push_back(t);
    if (spawn_host && entry) {
        cpu->main = cpu->running = fiber::create(guest_main, cpu);
        start_host_thread(t);
    }
    return t;
}

void start_host_thread(std::shared_ptr<Thread> t) { std::thread(host_main, std::move(t)).detach(); }

GuestCpu *cpu_of(const Ctx *ctx) {
    auto p = reinterpret_cast<uintptr_t>(ctx);
    auto lo = reinterpret_cast<uintptr_t>(&cpus[0]), hi = reinterpret_cast<uintptr_t>(&cpus[MAX_GUEST_CPUS]);
    if (p < lo || p >= hi) return nullptr;
    size_t i = (p - lo) / sizeof(GuestCpu);
    return &cpus[i].ctx == ctx ? &cpus[i] : nullptr;
}

int cpu_index(const GuestCpu *cpu) {
    if (!cpu || cpu < cpus || cpu >= cpus + MAX_GUEST_CPUS) return -1;
    return int(cpu - cpus);
}

GuestCpu *cpu_at(int index) { return index >= 0 && index < MAX_GUEST_CPUS ? &cpus[index] : nullptr; }

int busy_threads() {
    int n = 0;
    for (auto &t : k().threads)
        if (t->state != ThreadState::Dead &&
            (t->phase == Phase::Busy || t->phase == Phase::Guest || t->cpu->host_frames > 0))
            n++;
    return n;
}

void (*host_thread_started)() = nullptr;
std::atomic<bool> savestate_pending{false};
void (*savestate_safe_point)(std::unique_lock<std::mutex> &lk, Thread *self) = nullptr;
std::atomic<bool> restart_on_exit{false};
void (*restart_application)(std::unique_lock<std::mutex> &lk, Thread *self) = nullptr;

bool exit_current_thread_prepare(std::unique_lock<std::mutex> &) {
    Thread *cur = k().current;
    if (!cur) return false;
    cur->state = ThreadState::Dead;
    LOG_SVC("thread %u exited", cur->id);
    for (auto &w : cur->held)
        if (auto m = w.lock(); m && m->owner == cur) {
            LOG_SVC("thread %u exited holding a mutex: released", cur->id);
            m->owner = nullptr;
            m->lock_count = 0;
            m->wake_waiters();
        }
    cur->held.clear();
    for (auto &o : cur->wait_objects) std::erase(o->waiters, cur);
    cur->wait_objects.clear();
    if (cur->tls_slot != UINT32_MAX) {
        if (mem::is_committed(cur->ctx.tls)) std::memset(mem::ptr(cur->ctx.tls), 0, TLS_SLOT_SIZE);
        auto freed = k().tls_alloc.release(cur->tls_slot);
        cur->tls_slot = UINT32_MAX;
        if (freed.can_decommit && mem::is_committed(freed.page_addr)) mem::decommit(freed.page_addr, mem::PAGE);
    }
    cur->wake_waiters();
    // Drop from live scheduler table so ResourceLimit and pick_next never accumulate exited threads;
    // any open Thread handle keeps the object alive via shared_ptr until CloseHandle.
    std::erase_if(k().threads, [cur](const std::shared_ptr<Thread> &p) { return p.get() == cur; });
    if (k().threads.empty()) k().all_threads_cv.notify_all();
    switch_to(pick_next());
    return cur->cpu && cur->cpu->on_fiber;
}

// ---- process ----

// DATETIME_0 / DATETIME_1: the console clock, local time in ms since 1900, and the tick it was read
// at; games add the ticks since (without it, the date reads as 1 Jan 1900).
void write_datetime() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    int64_t offset = 0;
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &t) == 0) {
        std::time_t as_utc = _mkgmtime(&local);
        if (as_utc != std::time_t(-1)) offset = int64_t(as_utc) - int64_t(t);
    }
#else
    if (localtime_r(&t, &local) != nullptr) {
        offset = int64_t(local.tm_gmtoff);
    }
#endif
    int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    uint64_t date_time = compute_datetime_ms(ms, offset);
    uint64_t tick = ticks();
    uint32_t words[8] = {uint32_t(date_time), uint32_t(date_time >> 32), uint32_t(tick), uint32_t(tick >> 32),
                         uint32_t(TICKS_PER_SECOND), uint32_t(TICKS_PER_SECOND >> 32), 0, 0};
    mem::write32(mem::SHARED_PAGE + 0x00, 0); // date_time_counter (even -> DATETIME_0)
    for (int i = 0; i < 8; i++) {
        mem::write32(mem::SHARED_PAGE + 0x20 + 4 * i, words[i]); // DATETIME_0
        mem::write32(mem::SHARED_PAGE + 0x40 + 4 * i, words[i]); // DATETIME_1
    }
}

void init(const GameImage &game) {
    uint32_t stack = uint32_t(mem::page_up(game.stack_size));
    mem::commit(mem::STACK_TOP - stack, stack);
    k().regions[mem::STACK_TOP - stack] = {stack, 3, 0x0B}; // RW, Locked (stack)
    k().regions[mem::CODE_BASE] = {uint32_t(mem::page_up(game.data_end + game.bss_size)) - mem::CODE_BASE, 7, 0x09};
    // VRAM, which apps with GPU rights access directly
    mem::commit(mem::VRAM_BASE, mem::VRAM_SIZE);
    k().regions[mem::VRAM_BASE] = {mem::VRAM_SIZE, 3, 0x03};
    // config page, shared page and the first TLS page
    mem::commit(mem::CONFIG_PAGE, 3 * mem::PAGE);
    mem::write32(mem::CONFIG_PAGE + 0x40, 0x04000000); // APPMEMALLOC: 64 MiB application region
    mem::write32(mem::SHARED_PAGE + 0x04, 1);          // RUNNING_HW: product
    // WIFI_MACADDR: local wireless (Pia) won't create a network without one. Locally administered,
    // and random per run, so players sharing a room don't collide
    {
        std::random_device rd;
        uint8_t *mac = mem::ptr(mem::SHARED_PAGE + 0x60);
        for (int i = 0; i < 6; i++) mac[i] = uint8_t(rd());
        mac[0] = uint8_t((mac[0] & 0xFC) | 0x02); // unicast, locally administered
    }
    write_datetime();
    k().timer_thread = std::thread(timer_loop);
    k().timer_thread.detach();
}

void run(const GameImage &game) {
    std::shared_ptr<Thread> main;
    {
        std::unique_lock lk(k().lock);
        if (!lookup(game.entry)) fatal("entry point %08x was not recompiled", game.entry);
        main = create_thread(game.entry, 0, mem::STACK_TOP, game.main_priority);
        if (!main) fatal("could not create main thread");
        add_handle(main);
        switch_to(main.get());
        LOG("starting main thread at %08x", game.entry);
        main.reset();
        // the guest threads run on their own host threads; this one waits for them all to end
        k().all_threads_cv.wait(lk, [] { return k().threads.empty(); });
        LOG("all guest threads exited");
    }
    hle::fs::flush_all();
    frontend::flush_audio();
    frontend::end_session("the game ended");
    std::fflush(nullptr);
    std::_Exit(0);
}


// ---- savestates ----

namespace {

enum class ObjType : uint8_t { Null, Event, Mutex, Semaphore, Timer, Arbiter, ResourceLimit, SharedMemory, Session,
                               Thread, Process };

ObjType type_of(const Object *o) {
    if (!o) return ObjType::Null;
    if (dynamic_cast<const Event *>(o)) return ObjType::Event;
    if (dynamic_cast<const Mutex *>(o)) return ObjType::Mutex;
    if (dynamic_cast<const Semaphore *>(o)) return ObjType::Semaphore;
    if (dynamic_cast<const Timer *>(o)) return ObjType::Timer;
    if (dynamic_cast<const AddressArbiter *>(o)) return ObjType::Arbiter;
    if (dynamic_cast<const ResourceLimit *>(o)) return ObjType::ResourceLimit;
    if (dynamic_cast<const SharedMemory *>(o)) return ObjType::SharedMemory;
    if (dynamic_cast<const Session *>(o)) return ObjType::Session;
    if (dynamic_cast<const Thread *>(o)) return ObjType::Thread;
    if (dynamic_cast<const Process *>(o)) return ObjType::Process;
    return ObjType::Null;
}

// the objects of the savestate being saved or loaded, by number
struct ObjectTable {
    std::vector<std::shared_ptr<Object>> list;
    std::map<const Object *, int32_t> ids;
    size_t done = 0; // contents written or read so far
};

ObjectTable &table(state::Io &io) {
    if (!io.kernel) {
        io.fail("no object table");
        static ObjectTable none;
        return none;
    }
    return *static_cast<ObjectTable *>(io.kernel);
}

std::shared_ptr<Object> make_object(ObjType type, int32_t cpu, state::Io &io) {
    switch (type) {
    case ObjType::Event: return std::make_shared<Event>(ResetType::OneShot, "");
    case ObjType::Mutex: return std::make_shared<Mutex>();
    case ObjType::Semaphore: return std::make_shared<Semaphore>(0, 0);
    case ObjType::Timer: return std::make_shared<Timer>(ResetType::OneShot);
    case ObjType::Arbiter: return std::make_shared<AddressArbiter>();
    case ObjType::ResourceLimit: return std::make_shared<ResourceLimit>();
    case ObjType::SharedMemory: return std::make_shared<SharedMemory>();
    case ObjType::Session: return std::make_shared<Session>(nullptr);
    case ObjType::Process: return process_object();
    case ObjType::Thread: {
        GuestCpu *c = cpu_at(cpu);
        if (!c) {
            io.fail("a thread without its CPU");
            return nullptr;
        }
        *c = GuestCpu{};
        c->used = true;
        return std::make_shared<Thread>(c);
    }
    case ObjType::Null: break;
    }
    io.fail("unknown kind of kernel object");
    return nullptr;
}

template <typename T> void waiters_state(state::Io &io, std::vector<T *> &ws) {
    uint32_t n = uint32_t(ws.size());
    io.value(n);
    if (io.loading()) ws.assign(n, nullptr);
    for (auto &w : ws) thread_ref(io, w);
}

void timer_entry_state(state::Io &io, Kernel::TimerEntry &e) {
    uint8_t kind = e.kind;
    io.value(kind);
    if (io.loading()) e.kind = Kernel::TimerEntry::Kind(kind);
    io.value(e.id);
    switch (e.kind) {
    case Kernel::TimerEntry::WaitTimeout: {
        std::shared_ptr<Object> o = e.thread.lock();
        object_ref(io, o);
        if (io.loading()) e.thread = std::dynamic_pointer_cast<Thread>(o);
        break;
    }
    case Kernel::TimerEntry::TimerObject: {
        std::shared_ptr<Object> o = e.timer.lock();
        object_ref(io, o);
        if (io.loading()) e.timer = std::dynamic_pointer_cast<Timer>(o);
        break;
    }
    case Kernel::TimerEntry::Periodic: {
        std::string name = io.saving() ? k().periodics[size_t(e.periodic)].name : std::string();
        io.string(name);
        if (io.loading()) {
            auto &ps = k().periodics;
            auto it = std::find_if(ps.begin(), ps.end(), [&](const Kernel::PeriodicTimer &p) { return p.name == name; });
            if (it == ps.end() || !it->fn) return io.fail("periodic timer " + name + " is unknown to this run");
            e.periodic = int(it - ps.begin());
            it->armed = true;
        }
        break;
    }
    case Kernel::TimerEntry::Function: io.fail("a timer that can't be saved"); break;
    }
}

void thread_content(state::Io &io, Thread &t) {
    GuestCpu &c = *t.cpu;
    uint8_t phase = uint8_t(t.phase), kind = uint8_t(t.wait_kind), st = uint8_t(t.state);
    io.value(phase);
    io.value(kind);
    io.value(st);
    if (io.loading()) {
        t.phase = Phase(phase);
        t.wait_kind = WaitKind(kind);
        t.state = ThreadState(st);
    }
    io.value(t.id);
    io.value(t.priority);
    io.value(t.entry);
    io.value(t.tls_slot);
    io.value(t.affinity_mask);
    uint32_t n = uint32_t(t.wait_objects.size());
    io.value(n);
    if (io.loading()) t.wait_objects.assign(n, nullptr);
    for (auto &o : t.wait_objects) ref(io, o);
    io.flag(t.wait_all);
    io.value(t.wait_id);
    io.value(t.wait_result);
    io.value(t.wait_index);
    io.value(t.arbiter_addr);
    {
        std::shared_ptr<Object> arb = t.arbiter ? t.arbiter->shared_from_this() : nullptr;
        object_ref(io, arb);
        if (io.loading()) t.arbiter = dynamic_cast<AddressArbiter *>(arb.get());
    }
    io.value(t.last_svc);
    io.value(t.last_svc_addr);
    io.value(t.last_svc_lr);
    n = uint32_t(t.held.size());
    io.value(n);
    if (io.loading()) t.held.assign(n, {});
    for (auto &w : t.held) {
        std::shared_ptr<Mutex> m = w.lock();
        ref(io, m);
        if (io.loading()) w = m;
    }
    waiters_state(io, t.waiters);
    // where its code runs
    io.value(c.ctx);
    io.value(c.entry);
    int32_t main = fiber::index_of(c.main), running = fiber::index_of(c.running);
    io.value(main);
    io.value(running);
    uint32_t request = c.request;
    io.value(request);
    io.value(c.svc);
    io.value(c.svc_addr);
    if (io.loading()) {
        c.main = fiber::at(main);
        c.running = fiber::at(running);
        c.request = GuestCpu::Request(request);
        if (t.state != ThreadState::Dead && (!c.main || !c.running)) io.fail("a thread's fiber is not in the savestate");
        if (t.phase != Phase::Fresh && t.phase != Phase::Gate && t.phase != Phase::Wait && t.state != ThreadState::Dead)
            io.fail("a thread in the middle of the kernel");
    }
}

void object_content(state::Io &io, Object &o) {
    ObjType type = type_of(&o);
    if (auto *e = dynamic_cast<Event *>(&o)) {
        uint32_t r = uint32_t(e->reset);
        io.value(r);
        if (io.loading()) e->reset = ResetType(r);
        io.flag(e->signaled);
        io.string(e->name);
    } else if (auto *m = dynamic_cast<Mutex *>(&o)) {
        thread_ref(io, m->owner);
        io.value(m->lock_count);
    } else if (auto *sem = dynamic_cast<Semaphore *>(&o)) {
        io.value(sem->count);
        io.value(sem->max);
    } else if (auto *tm = dynamic_cast<Timer *>(&o)) {
        uint32_t r = uint32_t(tm->reset);
        io.value(r);
        if (io.loading()) tm->reset = ResetType(r);
        io.flag(tm->signaled);
        io.value(tm->interval_ns);
        io.value(tm->generation);
    } else if (auto *sm = dynamic_cast<SharedMemory *>(&o)) {
        io.value(sm->address);
        io.value(sm->size);
        io.flag(sm->mapped);
        io.flag(sm->owns_memory);
        io.string(sm->name);
    } else if (auto *ss = dynamic_cast<Session *>(&o)) {
        hle::service_ref(io, ss->service);
    } else if (auto *t = dynamic_cast<Thread *>(&o)) {
        thread_content(io, *t);
        return; // its waiters are in thread_content
    }
    (void)type;
    if (auto *w = dynamic_cast<WaitObject *>(&o)) waiters_state(io, w->waiters);
}

} // namespace

void object_ref(state::Io &io, std::shared_ptr<Object> &obj) {
    ObjectTable &tab = table(io);
    int32_t id = -1;
    uint8_t type = uint8_t(ObjType::Null);
    int32_t cpu = -1;
    if (io.saving() && obj) {
        type = uint8_t(type_of(obj.get()));
        if (type == uint8_t(ObjType::Null)) return io.fail(std::string("a kernel object of kind ") + obj->type_name());
        auto it = tab.ids.find(obj.get());
        if (it == tab.ids.end()) {
            id = int32_t(tab.list.size());
            tab.ids[obj.get()] = id;
            tab.list.push_back(obj);
        } else {
            id = it->second;
        }
        if (auto *t = dynamic_cast<Thread *>(obj.get())) cpu = cpu_index(t->cpu);
    }
    io.value(id);
    io.value(type);
    io.value(cpu);
    if (!io.loading() || !io.ok()) return;
    if (id < 0) {
        obj = nullptr;
        return;
    }
    if (size_t(id) < tab.list.size()) {
        obj = tab.list[size_t(id)];
        if (uint8_t(type_of(obj.get())) != type) io.fail("a kernel object changed kind");
        return;
    }
    if (size_t(id) != tab.list.size()) return io.fail("kernel objects out of order");
    obj = make_object(ObjType(type), cpu, io);
    tab.list.push_back(obj);
}

void thread_ref(state::Io &io, Thread *&t) {
    std::shared_ptr<Object> o = t ? t->shared_from_this() : nullptr;
    object_ref(io, o);
    if (io.loading()) t = dynamic_cast<Thread *>(o.get());
}

void objects_begin(state::Io &io) { io.kernel = new ObjectTable; }

void objects_state(state::Io &io) {
    io.section("OBJS");
    ObjectTable &tab = table(io);
    // contents may name more objects: rounds go on until every object has its content
    for (;;) {
        uint32_t count = uint32_t(tab.list.size());
        io.value(count);
        if (!io.ok()) return;
        if (io.loading() && count != tab.list.size()) return io.fail("kernel objects out of step");
        if (count == tab.done) break;
        while (tab.done < count && io.ok()) {
            object_content(io, *tab.list[tab.done]);
            tab.done++;
        }
        if (!io.ok()) return;
    }
}

void objects_end(state::Io &io) {
    delete static_cast<ObjectTable *>(io.kernel);
    io.kernel = nullptr;
}

void state(state::Io &io) {
    io.section("KERN");
    auto &kk = k();
    if (io.saving() && !can_save()) return io.fail("a guest thread is busy");
    // the clock: ticks go on from the saved value
    uint64_t now = ticks();
    io.value(now);
    if (io.loading() && io.ok()) {
        if (fixed_clock()) {
            kk.virtual_ticks.store(now, std::memory_order_release);
        } else {
            std::lock_guard plk(kk.pause_lock);
            kk.clock_seq.fetch_add(1, std::memory_order_acq_rel);
            kk.base_virtual_ns.store(ticks_to_ns(now), std::memory_order_relaxed);
            kk.base_raw_ns.store(raw_ns(), std::memory_order_relaxed);
            kk.clock_seq.fetch_add(1, std::memory_order_release);
        }
    }
    // threads, in scheduling order
    uint32_t n = uint32_t(kk.threads.size());
    io.value(n);
    if (io.loading()) kk.threads.assign(n, nullptr);
    for (auto &t : kk.threads) ref(io, t);
    thread_ref(io, kk.current);
    // handles
    n = uint32_t(kk.handles.size());
    io.value(n);
    if (io.saving()) {
        for (auto &[h, o] : kk.handles) {
            Handle hh = h;
            io.value(hh);
            std::shared_ptr<Object> oo = o;
            object_ref(io, oo);
        }
    } else {
        kk.handles.clear();
        for (uint32_t i = 0; i < n && io.ok(); i++) {
            Handle h = 0;
            io.value(h);
            std::shared_ptr<Object> o;
            object_ref(io, o);
            kk.handles[h] = o;
        }
    }
    io.value(kk.next_handle);
    io.value(kk.next_thread_id);
    io.value(kk.next_wait_id);
    // memory map
    io.value(kk.heap_size);
    io.map(kk.shared_alloc.free_blocks());
    io.value(kk.shared_alloc.used_bytes());
    io.map(kk.linear_alloc.free_blocks());
    io.value(kk.linear_alloc.used_bytes());
    io.map(kk.regions);
    io.map(kk.mirrors);
    {
        std::vector<uint8_t> in_use(kk.tls_alloc.in_use().begin(), kk.tls_alloc.in_use().end());
        io.vector(in_use);
        io.vector(kk.tls_alloc.page_refs());
        io.value(kk.tls_alloc.active());
        if (io.loading()) kk.tls_alloc.in_use().assign(in_use.begin(), in_use.end());
    }
    // timers
    if (io.loading()) {
        for (auto &p : kk.periodics) p.armed = false;
        kk.timers.clear();
    }
    n = uint32_t(kk.timers.size());
    io.value(n);
    if (io.saving()) {
        for (auto &[due, e] : kk.timers) {
            uint64_t d = due;
            io.value(d);
            timer_entry_state(io, const_cast<Kernel::TimerEntry &>(e));
        }
    } else {
        for (uint32_t i = 0; i < n && io.ok(); i++) {
            uint64_t due = 0;
            io.value(due);
            Kernel::TimerEntry e;
            timer_entry_state(io, e);
            kk.timers.emplace(due, std::move(e));
        }
        note_next_due();
    }
}

bool can_save() {
    auto &kk = k();
    if (kk.released || busy_threads() || kk.host_work.load(std::memory_order_acquire)) return false;
    for (auto &[due, e] : kk.timers)
        if (e.kind == Kernel::TimerEntry::Function) return false;
    return true;
}

void retire_all() {
    auto &kk = k();
    for (auto &t : kk.threads) {
        t->retired = true;
        t->cv.notify_all();
    }
    kk.threads.clear();
    kk.handles.clear();
    kk.timers.clear();
    kk.current = nullptr;
    kk.released = 0;
    for (int i = 0; i < MAX_GUEST_CPUS; i++) cpus[i] = GuestCpu{};
}

void resume_loaded() {
    auto &kk = k();
    for (auto &t : kk.threads)
        if (t->state != ThreadState::Dead) {
            t->cpu->on_fiber = true;
            start_host_thread(t);
        }
    Thread *cur = kk.current;
    kk.current = nullptr;
    if (cur && cur->state != ThreadState::Dead) cur->state = ThreadState::Ready;
    switch_to(cur && cur->state != ThreadState::Dead ? cur : pick_next());
    // The state may come from between a timer that made a thread of higher priority ready and the running thread
    // handing over: that request is part of it. Without it, a loop that waits for that thread (the main thread
    // spinning until the next V-blank) would never end, as an event can't make ready a thread that already is.
    Thread *best = pick_next();
    if (kk.current && best && best->priority < kk.current->priority) store_preempt(1u);
    kk.timer_cv.notify_all();
}

struct HookedCall {
    uint32_t address;
    CallHook hook;
    int next; // the next hook of the same address, -1: none
};
static std::vector<HookedCall> hooked_calls;
// Every call through a pointer asks whether its address is hooked, tens of thousands of times a picture: a table, at
// most half full, which answers at the first place it looks nearly every time.
struct HookSlot {
    uint32_t address; // 0: free (no code there)
    int first;
};
static constexpr int kHookSlotBits = 10;
static HookSlot hook_slots[1 << kHookSlotBits] = {};

static HookSlot &hook_slot(uint32_t address) {
    uint32_t i = (address * 0x9E3779B1u) >> (32 - kHookSlotBits);
    while (hook_slots[i].address && hook_slots[i].address != address) i = (i + 1) & ((1u << kHookSlotBits) - 1);
    return hook_slots[i];
}

void add_call_hook(std::initializer_list<uint32_t> addresses, CallHook hook) {
    for (uint32_t address : addresses) {
        const int at = int(hooked_calls.size());
        if (at == 1 << (kHookSlotBits - 1)) fatal("too many calls hooked");
        hooked_calls.push_back({address, hook, -1});
        HookSlot &slot = hook_slot(address);
        if (!slot.address) {
            slot = {address, at};
            continue;
        }
        int last = slot.first;
        while (hooked_calls[last].next >= 0) last = hooked_calls[last].next;
        hooked_calls[last].next = at;
    }
}

static bool run_call_hooks(Ctx *ctx, uint32_t target, RecompFn fn, int first) {
    bool ran = false;
    for (int i = first; i >= 0 && !ran; i = hooked_calls[i].next) {
        GuestCpu *cpu = cpu_of(ctx);
        if (cpu) cpu->host_frames++;
        ran = hooked_calls[i].hook(ctx, target, fn);
        if (cpu) cpu->host_frames--;
    }
    return ran;
}
} // namespace kernel

extern "C" {

void recomp_call_indirect(Ctx *ctx, uint32_t target) {
    RecompFn fn = kernel::lookup(target);
    if (!fn)
        fatal("jump to %08x, which was not recompiled (lr=%08x). Add it as a manual entry point.", target,
              ctx->r[14]);
    if (const kernel::HookSlot &slot = kernel::hook_slot(target); slot.address && kernel::run_call_hooks(ctx, target, fn, slot.first)) return;
    fn(ctx);
}

// With the fixed clock, every backward branch of guest code calls recomp_preempt: guest code that
// runs on moves the clock by LOOP_COST per loop turn, and fires the timers that come due
static uint32_t always_preempt_storage = 1;
volatile uint32_t *recomp_preempt_flag =
    kernel::fixed_clock() ? &always_preempt_storage : &kernel::preempt_pending_storage;

// a loop in guest code saw a higher-priority thread ready: hand it the CPU, as an SVC would
void recomp_preempt(Ctx *ctx) {
    if (kernel::fixed_clock()) {
        auto &k = kernel::k();
        uint64_t now = k.virtual_ticks.fetch_add(kernel::LOOP_COST, std::memory_order_relaxed) + kernel::LOOP_COST;
        if (now < k.next_due.load(std::memory_order_relaxed) && !kernel::load_preempt() &&
            !k.paused.load(std::memory_order_relaxed) && !kernel::savestate_pending.load(std::memory_order_relaxed))
            return;
    }
    if (kernel::GuestCpu *cpu = kernel::cpu_of(ctx); cpu && cpu->on_fiber) {
        // through the gate: the host thread hands the CPU over (and fires the timers that are due)
        const bool idle = cpu->idle_loop && ctx->r[14] == cpu->idle_loop && ctx->r[0] == ctx->r[1];
        if (!idle) cpu->idle_loop = 0; // past it
        cpu->request = idle ? kernel::GuestCpu::Idle : kernel::GuestCpu::Preempt;
        fiber::switch_to(cpu->running, &cpu->host);
        return;
    }
    std::unique_lock lk(kernel::k().lock);
    if (kernel::fixed_clock()) kernel::run_due_timers();
    if (kernel::maybe_preempt(lk) && ctx) ctx->excl_valid = 0;
}

// An SVC: on a guest thread's fiber, through the gate to its host thread (host_main); called
// directly (tests), handled right here.
void recomp_svc(Ctx *ctx, uint32_t imm, uint32_t addr) {
    // ARM exception entry clears the local exclusive monitor.
    if (ctx) ctx->excl_valid = 0;
    if (kernel::GuestCpu *cpu = kernel::cpu_of(ctx); cpu && cpu->on_fiber) {
        cpu->request = kernel::GuestCpu::Svc;
        cpu->svc = imm;
        cpu->svc_addr = addr;
        fiber::switch_to(cpu->running, &cpu->host);
        return;
    }
    std::unique_lock lk(kernel::k().lock);
    if (auto *t = kernel::current_thread()) {
        t->last_svc = imm;
        t->last_svc_addr = addr;
        t->last_svc_lr = ctx->r[14];
    }
    if (kernel::fixed_clock()) kernel::k().virtual_ticks.fetch_add(kernel::SVC_COST, std::memory_order_acq_rel);
    if (imm == 0x09) {
        kernel::exit_current_thread_prepare(lk);
        return;
    }
    uint32_t r = kernel::dispatch(lk, ctx, imm, addr);
    ctx->r[0] = r;
    LOG_SVC("svc %02x at %08x -> %08x", imm, addr, r);
    if (kernel::fixed_clock()) kernel::run_due_timers();
    kernel::maybe_preempt(lk);
}

void recomp_unhandled(Ctx *ctx, uint32_t addr, const char *what) {
    fatal("unhandled instruction at %08x: %s (lr=%08x)", addr, what, ctx->r[14]);
}

void recomp_coproc(Ctx *ctx, uint32_t addr, uint32_t raw) {
    fatal("unhandled coprocessor access at %08x: %08x (lr=%08x)", addr, raw, ctx->r[14]);
}

} // extern "C"
