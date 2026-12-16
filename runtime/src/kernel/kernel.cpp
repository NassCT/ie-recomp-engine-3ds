#include "kernel.h"

#include "hle/cro.h"
#include "hle/fs.h"

#include "game_code.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdlib>
#include <random>

namespace kernel {

namespace {
struct Process : Object {
    const char *type_name() const override { return "Process"; }
};

const auto start_time = std::chrono::steady_clock::now();

RecompFn lookup(uint32_t addr) {
    addr &= ~1u;
    const RecompEntry *begin = game_code::functions(), *end = begin + game_code::function_count();
    auto it = std::lower_bound(begin, end, addr,
                               [](const RecompEntry &e, uint32_t a) { return e.addr < a; });
    if (it != end && it->addr == addr) return it->fn;
    return cro::lookup(addr); // in a CRO module
}

Thread *pick_next() {
    Thread *best = nullptr;
    for (auto &t : k().threads)
        if (t->state == ThreadState::Ready && (!best || t->priority < best->priority)) best = t.get();
    return best;
}

// set while a ready thread outranks the running one (see recomp_preempt)
volatile uint32_t preempt_pending = 0;

uint64_t raw_ns() {
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start_time);
    return ns.count() > 0 ? uint64_t(ns.count()) : 0;
}

void wait_if_paused(std::unique_lock<std::mutex> &lk) {
    if (!k().paused.load(std::memory_order_acquire)) return;
    k().pause_cv.wait(lk, [] { return !k().paused.load(std::memory_order_acquire); });
}

void switch_to(Thread *next) {
    k().current = next;
    preempt_pending = k().paused.load(std::memory_order_relaxed) ? 1 : 0; // the best ready thread runs now
    if (next) {
        next->state = ThreadState::Running;
        next->cv.notify_one();
    } else if (fixed_clock()) {
        k().timer_cv.notify_one(); // every thread waits: the clock may move on
    }
}

void wait_until_current(Thread *t, std::unique_lock<std::mutex> &lk) {
    t->cv.wait(lk, [t] { return k().current == t; });
    wait_if_paused(lk);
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
            k().pause_cv.wait(lk, [] { return !k().paused.load(std::memory_order_acquire); });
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
            if (due > now) k().virtual_ticks = due;
            run_due_timers();
            continue;
        }
        if (due > now) {
            auto wait = std::chrono::nanoseconds(std::min<uint64_t>(ticks_to_ns(due - now), 1000000000ull));
            k().timer_cv.wait_for(lk, wait);
            continue;
        }
        auto fn = std::move(timers.begin()->second);
        timers.erase(timers.begin());
        fn();
    }
}

void thread_main(std::shared_ptr<Thread> t) {
    std::unique_lock lk(k().lock);
    wait_until_current(t.get(), lk);
    RecompFn fn = lookup(t->entry);
    if (!fn) fatal("thread entry %08x was not recompiled", t->entry);
    lk.unlock();
    fn(&t->ctx);
    // returning from the entry function ends the thread
    lk.lock();
    exit_current_thread(lk);
}
} // namespace

Kernel &k() {
    static Kernel kernel;
    return kernel;
}

void set_paused(bool paused) {
    std::lock_guard lk(k().lock);
    bool was = k().paused.load(std::memory_order_relaxed);
    if (paused == was) return;
    if (paused) {
        uint64_t raw = raw_ns();
        uint64_t off = k().paused_offset_ns.load(std::memory_order_relaxed);
        k().pause_started_ns = raw;
        k().frozen_ns.store(raw > off ? raw - off : 0, std::memory_order_release);
        k().paused.store(true, std::memory_order_release);
        preempt_pending = 1;
        k().timer_cv.notify_all();
    } else {
        uint64_t raw = raw_ns();
        if (raw > k().pause_started_ns)
            k().paused_offset_ns.fetch_add(raw - k().pause_started_ns, std::memory_order_release);
        k().paused.store(false, std::memory_order_release);
        k().pause_cv.notify_all();
        k().timer_cv.notify_all();
    }
}

bool is_paused() { return k().paused.load(std::memory_order_acquire); }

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
    if (fixed_clock()) return k().virtual_ticks.load();
    if (k().paused.load(std::memory_order_acquire))
        return ns_to_ticks(k().frozen_ns.load(std::memory_order_acquire));
    uint64_t raw = raw_ns();
    uint64_t off = k().paused_offset_ns.load(std::memory_order_acquire);
    return ns_to_ticks(raw > off ? raw - off : 0);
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
    else if (t->priority < k().current->priority) preempt_pending = 1;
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
    else if (t->priority < k().current->priority) preempt_pending = 1;
    // otherwise the running thread hands over at its next SVC if `t` has priority
    wait_until_current(t, lk);
}

void maybe_preempt(std::unique_lock<std::mutex> &lk) {
    wait_if_paused(lk);
    Thread *cur = k().current;
    Thread *best = pick_next();
    if (!cur || !best || best->priority >= cur->priority) {
        if (!k().paused.load(std::memory_order_relaxed)) preempt_pending = 0;
        return;
    }
    cur->state = ThreadState::Ready;
    switch_to(best);
    wait_until_current(cur, lk);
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
    schedule_timer(uint64_t(ns), [t, id] {
        if (t->state != ThreadState::Waiting || t->wait_id != id) return;
        for (auto &o : t->wait_objects) std::erase(o->waiters, t);
        t->wait_objects.clear();
        t->wait_result = RESULT_TIMEOUT;
        make_ready(t);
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

std::shared_ptr<Thread> create_thread(uint32_t entry, uint32_t arg, uint32_t stack_top, int32_t priority) {
    auto t = std::make_shared<Thread>();
    t->id = k().next_thread_id++;
    t->priority = priority;
    t->entry = entry;
    t->ctx.r[0] = arg;
    t->ctx.r[13] = stack_top;
    t->ctx.r[15] = entry;
    t->ctx.tls = mem::TLS_BASE + (t->id - 1) * 0x200;
    if (!mem::is_committed(t->ctx.tls)) mem::commit(mem::page_down(t->ctx.tls), mem::PAGE);
    t->state = ThreadState::Ready;
    k().threads.push_back(t);
    if (entry) {
        t->host = std::thread(thread_main, t);
        t->host.detach();
    }
    return t;
}

void exit_current_thread(std::unique_lock<std::mutex> &lk) {
    Thread *cur = k().current;
    cur->state = ThreadState::Dead;
    LOG_SVC("thread %u exited", cur->id);
    for (auto &w : cur->held)
        if (auto m = w.lock(); m && m->owner == cur) {
            LOG_SVC("thread %u exited holding a mutex: released", cur->id);
            m->owner = nullptr, m->lock_count = 0;
            m->wake_waiters();
        }
    cur->held.clear();
    cur->wake_waiters();
    switch_to(pick_next());
    // the host thread parks forever; the guest stack frames above it are abandoned
    for (;;) cur->cv.wait(lk);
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
    // DATETIME_0: the console clock, local time in ms since 1900, and the tick it was read at;
    // games add the ticks since (without it, the date reads as 1 Jan 1900)
    {
        auto now = std::chrono::system_clock::now();
        std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &t);
#else
        gmtime_r(&t, &utc);
#endif
        utc.tm_isdst = -1;
        int64_t offset = int64_t(t) - int64_t(std::mktime(&utc)); // local time minus UTC
        int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        uint64_t date_time = uint64_t(ms + (offset + 2208988800ll) * 1000); // 1900 to 1970: 2208988800 s
        uint64_t tick = ticks();
        uint32_t words[8] = {uint32_t(date_time), uint32_t(date_time >> 32), uint32_t(tick), uint32_t(tick >> 32),
                             uint32_t(TICKS_PER_SECOND), 0, 0, 0}; // then the tick rate and a tick offset
        for (int i = 0; i < 8; i++) mem::write32(mem::SHARED_PAGE + 0x20 + 4 * i, words[i]);
    }
    k().timer_thread = std::thread(timer_loop);
    k().timer_thread.detach();
}

void run(const GameImage &game) {
    std::unique_lock lk(k().lock);
    auto main = create_thread(0, 0, mem::STACK_TOP, game.main_priority);
    add_handle(main);
    switch_to(main.get());
    RecompFn fn = lookup(game.entry);
    if (!fn) fatal("entry point %08x was not recompiled", game.entry);
    LOG("starting main thread at %08x", game.entry);
    lk.unlock();
    fn(&main->ctx);
    LOG("main thread returned from its entry point");
    hle::fs::flush_all();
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
static volatile uint32_t always = 1;
volatile uint32_t *recomp_preempt_flag = kernel::fixed_clock() ? &always : &kernel::preempt_pending;

// a loop in guest code saw a higher-priority thread ready: hand it the CPU, as an SVC would
void recomp_preempt(Ctx *) {
    if (kernel::fixed_clock()) {
        auto &k = kernel::k();
        uint64_t now = k.virtual_ticks.fetch_add(kernel::LOOP_COST, std::memory_order_relaxed) + kernel::LOOP_COST;
        if (now < k.next_due.load(std::memory_order_relaxed) && !kernel::preempt_pending &&
            !k.paused.load(std::memory_order_relaxed))
            return;
        std::unique_lock lk(k.lock);
        kernel::run_due_timers();
        kernel::maybe_preempt(lk);
        return;
    }
    std::unique_lock lk(kernel::k().lock);
    kernel::maybe_preempt(lk);
}

void recomp_unhandled(Ctx *ctx, uint32_t addr, const char *what) {
    fatal("unhandled instruction at %08x: %s (lr=%08x)", addr, what, ctx->r[14]);
}

void recomp_coproc(Ctx *ctx, uint32_t addr, uint32_t raw) {
    fatal("unhandled coprocessor access at %08x: %08x (lr=%08x)", addr, raw, ctx->r[14]);
}

} // extern "C"
