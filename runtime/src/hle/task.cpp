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
#if defined(__APPLE__) && !defined(__aarch64__)
// Intel macOS requires _XOPEN_SOURCE + _DARWIN_C_SOURCE before system headers to expose ucontext
// alongside MAP_ANON. Apple Silicon (macOS ARM64) uses the native AAPCS64 switcher below and does
// not include <ucontext.h>.
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#endif

#include "task.h"

#include "log.h"
#include "memory.h"
#include "recomp.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#if !defined(__aarch64__)
#include <ucontext.h>
#endif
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

#if !defined(_WIN32) && defined(__aarch64__)
extern "C" {
// Saves callee-saved registers on the current stack, stores sp in *save_sp, then restores load_sp.
void clockwork_fiber_swap(void **save_sp, void *load_sp);
// Trampoline entered on a new fiber's first switch: forwards x19 (Fiber*) to clockwork_fiber_main.
void clockwork_fiber_start();
void clockwork_fiber_main(void *fiber);
}

#ifdef __APPLE__
#define CW_FIBER_ASM_NAME(sym) "_" #sym
#define CW_FIBER_ASM_ELF_ONLY(directive) ""
#else
#define CW_FIBER_ASM_NAME(sym) #sym
#define CW_FIBER_ASM_ELF_ONLY(directive) directive
#endif

// AAPCS64 (macOS Apple Silicon, Linux ARM64). Saved frame of 176 bytes, keeping sp 16-byte aligned:
//   0 x19/x20  16 x21/x22  32 x23/x24  48 x25/x26  64 x27/x28  80 x29/x30
//   96 d8/d9  112 d10/d11  128 d12/d13  144 d14/d15  160 FPCR
// Returning jumps through x30, so a new fiber seeds x30 with clockwork_fiber_start and x19 with
// its Fiber pointer. Same design as ie-recomp-engine/runtime/src/fiber.cpp (MIT).
asm(R"(
    .text
    .globl )" CW_FIBER_ASM_NAME(clockwork_fiber_swap) R"(
)" CW_FIBER_ASM_ELF_ONLY(".type clockwork_fiber_swap, %function") R"(
    .p2align 4
)" CW_FIBER_ASM_NAME(clockwork_fiber_swap) R"(:
    sub sp, sp, #176
    stp x29, x30, [sp, #80]
    stp x27, x28, [sp, #64]
    stp x25, x26, [sp, #48]
    stp x23, x24, [sp, #32]
    stp x21, x22, [sp, #16]
    stp x19, x20, [sp, #0]
    stp d14, d15, [sp, #144]
    stp d12, d13, [sp, #128]
    stp d10, d11, [sp, #112]
    stp d8, d9, [sp, #96]
    mrs x10, fpcr
    str x10, [sp, #160]
    mov x10, sp
    str x10, [x0]

    mov sp, x1
    ldr x10, [sp, #160]
    msr fpcr, x10
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #176
    ret
)" CW_FIBER_ASM_ELF_ONLY(".size clockwork_fiber_swap, .-clockwork_fiber_swap") R"(

    .globl )" CW_FIBER_ASM_NAME(clockwork_fiber_start) R"(
)" CW_FIBER_ASM_ELF_ONLY(".type clockwork_fiber_start, %function") R"(
    .p2align 4
)" CW_FIBER_ASM_NAME(clockwork_fiber_start) R"(:
    mov x0, x19
    bl )" CW_FIBER_ASM_NAME(clockwork_fiber_main) R"(
    brk #0
)" CW_FIBER_ASM_ELF_ONLY(".size clockwork_fiber_start, .-clockwork_fiber_start") R"(
)");
#endif

namespace {

constexpr int SLOTS = 16;
constexpr size_t FIBER_STACK = size_t(8) << 20; // reserved; only the pages used are real

std::atomic<size_t> g_live_fibers{0};

size_t host_page_size() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize ? size_t(info.dwPageSize) : size_t(0x1000);
#else
    long page = sysconf(_SC_PAGESIZE);
    return page > 0 ? size_t(page) : size_t(0x1000);
#endif
}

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
    auto *start = new Start{entry, arg};
    f->handle = CreateFiberEx(64 << 10, FIBER_STACK, 0, fiber_start, start);
    if (!f->handle) {
        delete start;
        delete f;
        fatal("tasks: could not create a fiber");
    }
    g_live_fibers.fetch_add(1, std::memory_order_relaxed);
    return f;
}

void fiber_switch(Fiber *from, Fiber *to) {
    if (from == to) return;
    SwitchToFiber(to->handle);
}

void fiber_destroy(Fiber *f) {
    if (!f) return;
    if (f->handle && !f->converted) {
        DeleteFiber(f->handle);
        g_live_fibers.fetch_sub(1, std::memory_order_relaxed);
    }
    delete f;
}
#else
// Allocates a demand-paged fiber stack with a single host-page PROT_NONE guard floor
// (4 KiB on Linux x86_64, 16 KiB on Apple Silicon, 4/64 KiB on Linux ARM64).
void alloc_guarded_stack(void **out_base, size_t *out_total, size_t *out_guard, size_t *out_usable) {
    const size_t guard = host_page_size();
    const size_t usable = ((FIBER_STACK + guard - 1) / guard) * guard;
    const size_t total = usable + guard;
    void *base = mmap(nullptr, total, PROT_READ | PROT_WRITE, FIBER_MAP_FLAGS, -1, 0);
    if (base == MAP_FAILED) fatal("tasks: could not reserve a fiber's stack");
    if (mprotect(base, guard, PROT_NONE) != 0) {
        munmap(base, total);
        fatal("tasks: could not protect a fiber's guard page");
    }
    *out_base = base;
    *out_total = total;
    *out_guard = guard;
    *out_usable = usable;
}

#if defined(__aarch64__)
constexpr size_t kArm64FrameSize = 176;
constexpr size_t kArm64FiberSlot = 0;  // x19
constexpr size_t kArm64LinkSlot = 88;  // x30

struct Fiber {
    void *sp = nullptr;
    void *stack = nullptr;
    size_t stack_size = 0;
    void (*entry)(void *) = nullptr;
    void *arg = nullptr;
};

Fiber *fiber_self() {
    thread_local Fiber self;
    return &self;
}

Fiber *fiber_create(void (*entry)(void *), void *arg) {
    auto *f = new Fiber;
    size_t guard = 0, usable = 0;
    alloc_guarded_stack(&f->stack, &f->stack_size, &guard, &usable);
    f->entry = entry;
    f->arg = arg;

    uint8_t *stack_top = static_cast<uint8_t *>(f->stack) + f->stack_size;
    stack_top = reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(stack_top) & ~uintptr_t(15));
    uint8_t *frame = stack_top - kArm64FrameSize;
    std::memset(frame, 0, kArm64FrameSize); // FPCR = 0 (round-to-nearest, no traps), x29 = 0
    Fiber *const self = f;
    void (*const start)() = clockwork_fiber_start;
    std::memcpy(frame + kArm64FiberSlot, &self, sizeof self);
    std::memcpy(frame + kArm64LinkSlot, &start, sizeof start);
    f->sp = frame;
    g_live_fibers.fetch_add(1, std::memory_order_relaxed);
    return f;
}

void fiber_switch(Fiber *from, Fiber *to) {
    if (from == to) return;
    clockwork_fiber_swap(&from->sp, to->sp);
}

void fiber_destroy(Fiber *f) {
    if (!f) return;
    if (f->stack && f->stack_size) {
        munmap(f->stack, f->stack_size);
        g_live_fibers.fetch_sub(1, std::memory_order_relaxed);
    }
    delete f;
}
#else
struct Fiber {
    ucontext_t context{};
    void *stack = nullptr;
    size_t stack_size = 0;
};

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
    auto *f = new Fiber;
    size_t guard = 0, usable = 0;
    alloc_guarded_stack(&f->stack, &f->stack_size, &guard, &usable);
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
    g_live_fibers.fetch_add(1, std::memory_order_relaxed);
    return f;
}

void fiber_switch(Fiber *from, Fiber *to) {
    if (from == to) return;
    if (swapcontext(&from->context, &to->context) != 0) fatal("tasks: could not switch fiber context");
}

#if defined(__APPLE__) && defined(__clang__)
#pragma clang diagnostic pop
#endif

void fiber_destroy(Fiber *f) {
    if (!f) return;
    if (f->stack && f->stack_size) {
        munmap(f->stack, f->stack_size);
        g_live_fibers.fetch_sub(1, std::memory_order_relaxed);
    }
    delete f;
}
#endif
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

    void clear_inactive() {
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

    void reset() {
        clear_inactive();
        if (!running || running == runner) {
            ctx = nullptr;
            current = 0;
            table = 0;
        }
    }

    ~Tasks() {
        // Thread teardown always executes on the OS thread's own stack, never on a task fiber stack.
        for (Slot &slot : slots) {
            if (slot.fiber) {
                fiber_destroy(slot.fiber);
                slot = Slot{};
            }
        }
        if (exited) {
            fiber_destroy(exited);
            exited = nullptr;
        }
        runner = nullptr;
        running = nullptr;
        ctx = nullptr;
        current = 0;
        table = 0;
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
        slot = Slot{};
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

#if !defined(_WIN32) && defined(__aarch64__)
extern "C" void clockwork_fiber_main(void *p) {
    auto *f = static_cast<Fiber *>(p);
    f->entry(f->arg);
    std::abort();
}
#endif

namespace hle::task {

void reset() { tasks.reset(); }

size_t live_fiber_count() { return g_live_fibers.load(std::memory_order_relaxed); }

size_t guard_page_size() { return host_page_size(); }

const char *fiber_backend_name() {
#ifdef _WIN32
    return "win32";
#elif defined(__aarch64__)
    return "aapcs64";
#else
    return "ucontext";
#endif
}

} // namespace hle::task

extern "C" void recomp_task(Ctx *ctx, uint32_t kind, uint32_t current, uint32_t table) {
    if (ctx) ctx->excl_valid = 0;
    if (kind == 1) { // Task_RunAll
        if (!tasks.runner) tasks.runner = tasks.running = fiber_self();
        if (tasks.table != 0 && tasks.table != table && tasks.running == tasks.runner) {
            tasks.clear_inactive();
        }
        tasks.current = current;
        tasks.table = table;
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
    tasks.current = current;
    tasks.table = table;
    switch (kind) {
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
