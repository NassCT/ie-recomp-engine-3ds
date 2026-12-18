#include "kernel.h"

#include "frontend/frontend.h"
#include "hle/cro.h"
#include "hle/fs.h"

#include "game_code.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <chrono>
#include <csetjmp>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>

namespace kernel {

namespace {
struct Process : Object {
    const char *type_name() const override { return "Process"; }
};

const auto start_time = std::chrono::steady_clock::now();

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

struct ThreadExitJump {
    std::jmp_buf env{};
    bool active = false;
};
thread_local ThreadExitJump tls_exit_jmp;

// Runs guest entry `fn(ctx)` with a setjmp trap so svcExitThread can unwind pure C guest frames
// cleanly and let the host OS thread return without leaking its stack or skipping C++ destructors.
bool run_guest_with_exit_trap(RecompFn fn, Ctx *ctx) {
    tls_exit_jmp.active = true;
    if (setjmp(tls_exit_jmp.env) == 0) {
        fn(ctx);
        tls_exit_jmp.active = false;
        return false;
    }
    tls_exit_jmp.active = false;
    return true;
}

uint64_t raw_ns() {
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start_time);
    return ns.count() > 0 ? uint64_t(ns.count()) : 0;
}

uint64_t scaled_virtual_ns(uint64_t base_v, uint64_t base_r, uint64_t raw, int scale) {
    uint64_t s = uint64_t(std::clamp(scale, 1, 10));
    uint64_t delta = raw > base_r ? raw - base_r : 0;
    if (delta > (UINT64_MAX - base_v) / s) return UINT64_MAX;
    return base_v + delta * s;
}

// Releases k().lock while paused so set_paused() on the UI thread never contends with k().lock.
void wait_if_paused(std::unique_lock<std::mutex> &lk) {
    if (!k().paused.load(std::memory_order_acquire)) return;
    lk.unlock();
    {
        std::unique_lock plk(k().pause_lock);
        k().pause_cv.wait(plk, [] { return !k().paused.load(std::memory_order_acquire); });
    }
    lk.lock();
}

void switch_to(Thread *next) {
    if (k().current && k().current != next) k().current->ctx.excl_valid = 0;
    if (next) next->ctx.excl_valid = 0;
    k().current = next;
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
        t->cv.wait(lk, [t] { return k().current == t; });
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

void timer_loop() {
    std::unique_lock lk(k().lock);
    for (;;) {
        if (k().paused.load(std::memory_order_acquire)) {
            wait_if_paused(lk);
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
            uint64_t real_wait_ns = scale_wait_ns(ticks_to_ns(due - now), k().speed_scale.load(std::memory_order_acquire));
            auto wait = std::chrono::nanoseconds(std::min<uint64_t>(real_wait_ns, 1000000000ull));
            k().timer_cv.wait_for(lk, wait);
            continue;
        }
        auto fn = std::move(timers.begin()->second);
        timers.erase(timers.begin());
        fn();
    }
}

void thread_main(std::shared_ptr<Thread> t) {
    RecompFn fn = nullptr;
    Ctx *ctx = &t->ctx;
    {
        std::unique_lock lk(k().lock);
        wait_until_current(t.get(), lk);
        fn = lookup(t->entry);
        if (!fn) fatal("thread entry %08x was not recompiled", t->entry);
    }
    bool exited_via_svc = run_guest_with_exit_trap(fn, ctx);
    if (!exited_via_svc) {
        // returning from the entry function ends the thread
        std::unique_lock lk(k().lock);
        exit_current_thread_prepare(lk);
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

void run_due_timers() {
    auto &timers = k().timers;
    while (!timers.empty() && timers.begin()->first <= ticks()) {
        auto fn = std::move(timers.begin()->second);
        timers.erase(timers.begin());
        note_next_due();
        fn();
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
    if (h == CURRENT_PROCESS) {
        static auto process = std::make_shared<Process>();
        return process;
    }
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
    else if (t->priority < k().current->priority) store_preempt(1u);
}

void block_current(std::unique_lock<std::mutex> &lk) {
    Thread *cur = k().current;
    cur->state = ThreadState::Waiting;
    switch_to(pick_next());
    wait_until_current(cur, lk);
}

void release_cpu() {
    Thread *cur = k().current;
    if (!cur) return;
    cur->state = ThreadState::Waiting; // on no wait object: only reacquire_cpu makes it ready
    cur->wait_id = k().next_wait_id++; // so the timeout of an earlier wait that ended early can't wake it
    k().released++;
    switch_to(pick_next());
}

void reacquire_cpu(std::unique_lock<std::mutex> &lk, Thread *t) {
    k().released--;
    t->state = ThreadState::Ready;
    if (!k().current) switch_to(pick_next());
    else if (t->priority < k().current->priority) store_preempt(1u);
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
    uint64_t due = ticks() + ns_to_ticks(ns);
    k().timers.emplace(due, std::move(fn));
    note_next_due();
    k().timer_cv.notify_one();
}

void schedule_periodic(uint64_t ns, std::function<void()> fn) {
    struct Periodic {
        uint64_t period, due;
        std::function<void()> fn;
    };
    uint64_t period = ns_to_ticks(ns);
    auto p = std::make_shared<Periodic>(Periodic{period, ticks() + period, std::move(fn)});
    auto tick = std::make_shared<std::function<void()>>();
    *tick = [p, tick] {
        p->fn();
        p->due += p->period;
        uint64_t now = ticks();
        if (now > p->due + 8 * p->period) p->due = now + p->period;
        k().timers.emplace(p->due, *tick);
        note_next_due();
    };
    k().timers.emplace(p->due, *tick);
    note_next_due();
    k().timer_cv.notify_one();
}

void arm_wait_timeout(Thread *t, int64_t ns) {
    if (ns < 0) return; // wait forever
    uint64_t id = t->wait_id;
    std::weak_ptr<Thread> weak = std::static_pointer_cast<Thread>(t->shared_from_this());
    schedule_timer(uint64_t(ns), [weak, id] {
        auto th = weak.lock();
        if (!th || th->state != ThreadState::Waiting || th->wait_id != id) return;
        for (auto &o : th->wait_objects) std::erase(o->waiters, th.get());
        th->wait_objects.clear();
        th->wait_result = RESULT_TIMEOUT;
        make_ready(th.get());
    });
}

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
        std::fputc('\n', to);
    }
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

    auto t = std::make_shared<Thread>();
    t->id = k().next_thread_id++;
    t->priority = priority;
    t->entry = entry;
    t->tls_slot = slot->slot;
    t->ctx.r[0] = arg;
    t->ctx.r[13] = stack_top;
    t->ctx.r[15] = entry;
    t->ctx.tls = slot->address;
    t->state = ThreadState::Ready;
    k().threads.push_back(t);
    if (spawn_host && entry) {
        std::thread(thread_main, t).detach();
    }
    return t;
}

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
    return tls_exit_jmp.active;
}

[[noreturn]] void exit_current_thread_finish() {
    if (tls_exit_jmp.active) std::longjmp(tls_exit_jmp.env, 1);
    std::abort();
}

// ---- process ----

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
    // DATETIME_0 / DATETIME_1: the console clock, local time in ms since 1900, and the tick it was
    // read at; games add the ticks since (without it, the date reads as 1 Jan 1900).
    {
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
    k().timer_thread = std::thread(timer_loop);
    k().timer_thread.detach();
}

void run(const GameImage &game) {
    std::shared_ptr<Thread> main;
    RecompFn fn = nullptr;
    {
        std::unique_lock lk(k().lock);
        main = create_thread(0, 0, mem::STACK_TOP, game.main_priority, false);
        if (!main) fatal("could not create main thread");
        add_handle(main);
        switch_to(main.get());
        fn = lookup(game.entry);
        if (!fn) fatal("entry point %08x was not recompiled", game.entry);
        LOG("starting main thread at %08x", game.entry);
    }
    bool exited_via_svc = run_guest_with_exit_trap(fn, &main->ctx);
    if (exited_via_svc) {
        std::unique_lock lk(k().lock);
        k().all_threads_cv.wait(lk, [] { return k().threads.empty(); });
        LOG("all guest threads exited");
    } else {
        LOG("main thread returned from its entry point");
    }
    hle::fs::flush_all();
    frontend::flush_audio();
    std::fflush(nullptr);
    std::_Exit(0);
}

} // namespace kernel

extern "C" {

void recomp_call_indirect(Ctx *ctx, uint32_t target) {
    RecompFn fn = kernel::lookup(target);
    if (!fn)
        fatal("jump to %08x, which was not recompiled (lr=%08x). Add it as a manual entry point.", target,
              ctx->r[14]);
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
            !k.paused.load(std::memory_order_relaxed))
            return;
        std::unique_lock lk(k.lock);
        kernel::run_due_timers();
        if (kernel::maybe_preempt(lk) && ctx) ctx->excl_valid = 0;
        return;
    }
    std::unique_lock lk(kernel::k().lock);
    if (kernel::maybe_preempt(lk) && ctx) ctx->excl_valid = 0;
}

void recomp_unhandled(Ctx *ctx, uint32_t addr, const char *what) {
    fatal("unhandled instruction at %08x: %s (lr=%08x)", addr, what, ctx->r[14]);
}

void recomp_coproc(Ctx *ctx, uint32_t addr, uint32_t raw) {
    fatal("unhandled coprocessor access at %08x: %08x (lr=%08x)", addr, raw, ctx->r[14]);
}

} // extern "C"
