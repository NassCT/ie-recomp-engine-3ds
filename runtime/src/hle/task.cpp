// Level-5's cooperative task system (Inazuma Eleven's engine), run on host fibers.
//
// Copyright (c) 2026 NassCT. The same design as the task system of IE Recomp's DS engine
// (ie-recomp-engine, runtime/src/task.cpp, MIT).
//
// Up to 16 tasks, each with its own guest stack. Task_RunAll gives every live task one turn; a
// task hands control back with Task_Yield and ends with Task_Exit. The guest code switches by
// storing sp in a table and popping a return address off the other task's stack, which
// recompiled code (where a guest call is a C call) can't follow. The recompiler finds these
// functions (tools/recomp/src/tasks.rs) and makes them call recomp_task: each task gets a host
// fiber here, and switching fibers replaces switching guest stacks.
//
// Task_Create lays out the first frame of a new task's stack as
//   [resume address][r0..r11 given to the task][entry point]
// and the resume path pops r0-r11 and jumps to the entry.
#if defined(__APPLE__)
// macOS requires _XOPEN_SOURCE + _DARWIN_C_SOURCE before system headers to expose ucontext
// alongside MAP_ANON. On Apple Silicon (macOS ARM64), POSIX ucontext is deprecated; keep the
// build portable with explicit feature macros and a dedicated guard until an AAPCS64 fiber
// switcher is ported.
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#endif

#include "log.h"
#include "memory.h"
#include "recomp.h"

#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#ifdef MAP_NORESERVE
constexpr int FIBER_MAP_FLAGS = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#else
constexpr int FIBER_MAP_FLAGS = MAP_PRIVATE | MAP_ANONYMOUS;
#endif
#endif

namespace {

constexpr int SLOTS = 16;
constexpr size_t FIBER_STACK = size_t(8) << 20; // reserved; only the pages used are real

// ---- fibers ----

#ifdef _WIN32
struct Fiber {
    void *handle = nullptr;
    bool converted = false; // the thread itself, made a fiber
};

Fiber *fiber_self() {
    thread_local Fiber self;
    if (!self.handle) {
        self.handle = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiber(nullptr);
        self.converted = true;
    }
    return &self;
}

struct Start {
    void (*entry)(void *);
    void *arg;
};

void WINAPI fiber_start(void *p) {
    Start s = *static_cast<Start *>(p);
    delete static_cast<Start *>(p);
    s.entry(s.arg);
}

Fiber *fiber_create(void (*entry)(void *), void *arg) {
    fiber_self();
    auto *f = new Fiber;
    f->handle = CreateFiberEx(64 << 10, FIBER_STACK, 0, fiber_start, new Start{entry, arg});
    if (!f->handle) {
        delete f;
        fatal("tasks: could not create a fiber");
    }
    return f;
}

void fiber_switch(Fiber *, Fiber *to) { SwitchToFiber(to->handle); }

void fiber_destroy(Fiber *f) {
    if (!f) return;
    if (f->handle && !f->converted) DeleteFiber(f->handle);
    delete f;
}
#else
struct Fiber {
    ucontext_t context{};
    void *stack = nullptr;
    size_t stack_size = 0;
};

size_t host_page_size() {
    long page = sysconf(_SC_PAGESIZE);
    return page > 0 ? size_t(page) : size_t(0x1000);
}

Fiber *fiber_self() {
    thread_local Fiber self;
    return &self;
}

struct Start {
    void (*entry)(void *);
    void *arg;
};
thread_local Start starting;

void fiber_start() { starting.entry(starting.arg); }

#if defined(__APPLE__) && defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif

Fiber *fiber_create(void (*entry)(void *), void *arg) {
#if defined(__APPLE__) && defined(__aarch64__)
    // POSIX makecontext/swapcontext are deprecated and unsupported at runtime on macOS ARM64.
    (void)entry;
    (void)arg;
    fatal("tasks: cooperative task fibers require a native AAPCS64 switcher on macOS ARM64");
#else
    const size_t guard = host_page_size();
    const size_t usable = (FIBER_STACK + guard - 1) & ~(guard - 1);
    const size_t total = usable + guard;
    auto *f = new Fiber;
    f->stack = mmap(nullptr, total, PROT_READ | PROT_WRITE, FIBER_MAP_FLAGS, -1, 0);
    if (f->stack == MAP_FAILED) {
        delete f;
        fatal("tasks: could not reserve a fiber's stack");
    }
    f->stack_size = total;
    mprotect(f->stack, guard, PROT_NONE); // dynamic host-sized guard page at the stack floor
    if (getcontext(&f->context) != 0) {
        munmap(f->stack, f->stack_size);
        delete f;
        fatal("tasks: could not initialize a fiber's context");
    }
    f->context.uc_stack.ss_sp = static_cast<char *>(f->stack) + guard;
    f->context.uc_stack.ss_size = usable;
    f->context.uc_link = nullptr;
    starting = {entry, arg}; // read by fiber_start when the fiber first runs (same OS thread)
    makecontext(&f->context, fiber_start, 0);
    return f;
#endif
}

void fiber_switch(Fiber *from, Fiber *to) {
#if defined(__APPLE__) && defined(__aarch64__)
    (void)from;
    (void)to;
    fatal("tasks: cooperative task fibers require a native AAPCS64 switcher on macOS ARM64");
#else
    if (swapcontext(&from->context, &to->context) != 0) fatal("tasks: could not switch fiber context");
#endif
}

#if defined(__APPLE__) && defined(__clang__)
#pragma clang diagnostic pop
#endif

void fiber_destroy(Fiber *f) {
    if (!f) return;
    if (f->stack && f->stack_size) munmap(f->stack, f->stack_size);
    delete f;
}
#endif

// ---- the tasks ----

struct Slot {
    Fiber *fiber = nullptr;
    uint32_t sp = 0; // the value last stored in the guest's table; another one means a new task
    Ctx regs{};
};

// per guest thread (the task system runs on the thread that calls Task_RunAll)
struct Tasks {
    Slot slots[SLOTS];
    Fiber *runner = nullptr;
    Fiber *running = nullptr; // the fiber running now: the runner's or a task's
    Ctx runner_regs{};
    Fiber *exited = nullptr; // a task that ended (a fiber can't free itself)
    Ctx *ctx = nullptr;
    uint32_t current = 0, table = 0; // guest addresses

    ~Tasks() {
        for (Slot &slot : slots) {
            if (slot.fiber && slot.fiber != running) {
                fiber_destroy(slot.fiber);
                slot = Slot{};
            }
        }
        if (exited && exited != running) {
            fiber_destroy(exited);
            exited = nullptr;
        }
    }
};
thread_local Tasks tasks;

uint32_t slot_addr(int index) { return tasks.table + uint32_t(index) * 4; }

// the first thing a task's fiber runs: unpacks the frame Task_Create built
void task_main(void *arg) {
    const int index = int(reinterpret_cast<intptr_t>(arg));
    Ctx &c = *tasks.ctx;
    uint32_t frame = mem::read32(slot_addr(index)) + 4; // past the resume address
    for (int r = 0; r < 12; r++, frame += 4) c.r[r] = mem::read32(frame);
    const uint32_t entry = mem::read32(frame);
    c.r[2] = entry;
    c.r[13] = frame + 4;
    c.r[14] = 0;
    recomp_call_indirect(&c, entry);
    fatal("tasks: task %d's entry %08x returned instead of calling Task_Exit", index, entry);
}

void switch_to(Fiber *to) {
    Fiber *from = tasks.running;
    tasks.running = to;
    fiber_switch(from, to);
}

void give_turn(Ctx *ctx, int index) {
    Slot &slot = tasks.slots[index];
    const uint32_t table_sp = mem::read32(slot_addr(index));
    if (slot.fiber && table_sp != slot.sp) { // another task in this slot now
        fiber_destroy(slot.fiber);
        slot.fiber = nullptr;
    }
    tasks.runner_regs = *ctx;
    if (!slot.fiber) {
        slot.fiber = fiber_create(task_main, reinterpret_cast<void *>(intptr_t(index)));
        slot.sp = table_sp;
    }
    switch_to(slot.fiber);
    *ctx = tasks.runner_regs;
    if (tasks.exited) {
        fiber_destroy(tasks.exited);
        tasks.exited = nullptr;
    }
}

int current_index(Ctx *ctx, const char *what) {
    const uint32_t index = mem::read32(tasks.current);
    if (index >= uint32_t(SLOTS) || !tasks.runner || tasks.slots[index].fiber != tasks.running)
        recomp_unhandled(ctx, ctx->r[14], what);
    return int(index);
}

} // namespace

extern "C" void recomp_task(Ctx *ctx, uint32_t kind, uint32_t current, uint32_t table) {
    if (ctx) ctx->excl_valid = 0;
    tasks.current = current, tasks.table = table;
    switch (kind) {
    case 1: { // Task_RunAll
        if (!tasks.runner) tasks.runner = tasks.running = fiber_self();
        Fiber *was = tasks.running;
        tasks.ctx = ctx;
        for (int index = 0; index < SLOTS; index++) {
            mem::write32(current, uint32_t(index));
            if (mem::read32(slot_addr(index)) == 0) {
                // Free the fiber stack immediately when a task slot was cancelled externally.
                Slot &slot = tasks.slots[index];
                if (slot.fiber) {
                    fiber_destroy(slot.fiber);
                    slot = Slot{};
                }
                continue;
            }
            give_turn(ctx, index);
        }
        tasks.running = was;
        return;
    }
    case 2:   // Task_Yield
    case 4: { // the same, keeping r0-r11 (they come back with the rest of the registers)
        const int index = current_index(ctx, "Task_Yield outside a task");
        Slot &slot = tasks.slots[index];
        // the sp the guest would store: the return address pushed (and r0-r11 for the other one)
        slot.sp = ctx->r[13] - (kind == 4 ? 14 : 1) * 4;
        mem::write32(slot_addr(index), slot.sp);
        slot.regs = *ctx;
        switch_to(tasks.runner);
        *ctx = slot.regs;
        tasks.ctx = ctx;
        return;
    }
    case 3: { // Task_Exit
        const int index = current_index(ctx, "Task_Exit outside a task");
        mem::write32(slot_addr(index), 0);
        if (tasks.exited && tasks.exited != tasks.slots[index].fiber) fiber_destroy(tasks.exited);
        tasks.exited = tasks.slots[index].fiber;
        tasks.slots[index] = Slot{};
        switch_to(tasks.runner);
        std::abort(); // an ended task is never switched back to
    }
    default: recomp_unhandled(ctx, ctx->r[15], "unknown task system call");
    }
}
