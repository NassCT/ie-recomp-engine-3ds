// Level-5's cooperative task system (Inazuma Eleven's engine), run on fibers.
//
// Copyright (c) 2026 NassCT. The same design as the task system of IE Recomp's DS engine
// (ie-recomp-engine, runtime/src/task.cpp, MIT).
//
// Up to 16 tasks, each with its own guest stack. Task_RunAll gives every live task one turn; a
// task hands control back with Task_Yield and ends with Task_Exit. The guest code switches by
// storing sp in a table and popping a return address off the other task's stack, which
// recompiled code (where a guest call is a C call) can't follow. The recompiler finds these
// functions (tools/recomp/src/tasks.rs) and makes them call recomp_task: each task gets a fiber
// of the pool (kernel/fiber.h) here, and switching fibers replaces switching guest stacks.
// The tasks of a guest thread live with it (by its GuestCpu), so a savestate keeps them; called
// from a host thread that runs no guest thread (tests), they belong to that host thread.
//
// Task_Create lays out the first frame of a new task's stack as
//   [resume address][r0..r11 given to the task][entry point]
// and the resume path pops r0-r11 and jumps to the entry.
#include "task.h"

#include "kernel/fiber.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "recomp.h"
#include "state_io.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace hle::task {
namespace {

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

// ---- the tasks ----

Tasks g_tasks[kernel::MAX_GUEST_CPUS]; // by guest thread (its GuestCpu's index)

// tasks run by a host thread that runs no guest thread (tests): its own stack is the runner
struct HostTasks {
    Tasks tasks;
    fiber::Fiber self;
    ~HostTasks();
};
thread_local HostTasks host_tasks;

void free_inactive(Tasks &ts) {
    for (Slot &slot : ts.slots) {
        if (slot.fiber && slot.fiber != ts.running) {
            fiber::destroy(slot.fiber);
            slot = Slot{};
        }
    }
    if (ts.exited && ts.exited != ts.running) {
        fiber::destroy(ts.exited);
        ts.exited = nullptr;
    }
}

void free_all(Tasks &ts) {
    for (Slot &slot : ts.slots) {
        if (slot.fiber) fiber::destroy(slot.fiber);
        slot = Slot{};
    }
    if (ts.exited) fiber::destroy(ts.exited);
    ts = Tasks{};
}

HostTasks::~HostTasks() { free_all(tasks); } // host thread teardown, on its own stack

struct Where {
    Tasks *tasks;
    kernel::GuestCpu *cpu; // null for a host thread's own tasks
};

Where tasks_of(Ctx *ctx) {
    if (kernel::GuestCpu *cpu = kernel::cpu_of(ctx); cpu && cpu->on_fiber) {
        int i = kernel::cpu_index(cpu);
        return {&g_tasks[i], cpu};
    }
    return {&host_tasks.tasks, nullptr};
}

// the fiber running the caller now
fiber::Fiber *running_fiber(const Where &w) { return w.cpu ? w.cpu->running : &host_tasks.self; }

uint32_t slot_addr(const Tasks &ts, int index) { return ts.table + uint32_t(index) * 4; }

// what a task fiber's argument names: the guest thread (or -1, a host thread's) and the slot
void *task_arg(const Where &w, int index) {
    const int cpu = w.cpu ? kernel::cpu_index(w.cpu) : -1;
    return reinterpret_cast<void *>(intptr_t((cpu + 1) * SLOTS + index));
}

// the first thing a task's fiber runs: unpacks the frame Task_Create built
void task_main(void *arg) {
    const intptr_t v = reinterpret_cast<intptr_t>(arg);
    const int cpu = int(v / SLOTS) - 1, index = int(v % SLOTS);
    Tasks &ts = cpu >= 0 ? g_tasks[cpu] : host_tasks.tasks;
    Ctx &c = *ts.ctx;
    uint32_t frame = mem::read32(slot_addr(ts, index)) + 4; // past the resume address
    for (int r = 0; r < 12; r++, frame += 4) c.r[r] = mem::read32(frame);
    const uint32_t entry = mem::read32(frame);
    c.r[2] = entry;
    c.r[13] = frame + 4;
    c.r[14] = 0;
    recomp_call_indirect(&c, entry);
    fatal("tasks: task %d's entry %08x returned instead of calling Task_Exit", index, entry);
}

void switch_task(const Where &w, fiber::Fiber *to) {
    Tasks &ts = *w.tasks;
    fiber::Fiber *from = ts.running;
    ts.running = to;
    if (w.cpu) w.cpu->running = to;
    fiber::switch_to(from, to);
}

void give_turn(const Where &w, Ctx *ctx, int index) {
    Tasks &ts = *w.tasks;
    Slot &slot = ts.slots[index];
    const uint32_t table_sp = mem::read32(slot_addr(ts, index));
    if (slot.fiber && table_sp != slot.sp) { // another task in this slot now
        fiber::destroy(slot.fiber);
        slot = Slot{};
    }
    ts.runner_regs = *ctx;
    if (!slot.fiber) {
        slot.fiber = fiber::create(task_main, task_arg(w, index));
        slot.sp = table_sp;
    }
    switch_task(w, slot.fiber);
    *ctx = ts.runner_regs;
    if (ts.exited) {
        fiber::destroy(ts.exited);
        ts.exited = nullptr;
    }
}

int current_index(const Tasks &ts, Ctx *ctx, const char *what) {
    const uint32_t index = mem::read32(ts.current);
    if (index >= uint32_t(SLOTS) || !ts.runner || ts.slots[index].fiber != ts.running)
        recomp_unhandled(ctx, ctx->r[14], what);
    return int(index);
}

} // namespace

void reset() {
    Tasks &ts = host_tasks.tasks;
    free_inactive(ts);
    if (!ts.running || ts.running == ts.runner) {
        ts.ctx = nullptr;
        ts.current = 0;
        ts.table = 0;
    }
}

void release(kernel::GuestCpu *cpu) {
    const int i = kernel::cpu_index(cpu);
    if (i >= 0) free_all(g_tasks[i]);
}

size_t live_fiber_count() { return fiber::live_count(); }

size_t guard_page_size() { return host_page_size(); }

const char *fiber_backend_name() {
#if defined(_WIN32)
    return "win64";
#elif defined(__aarch64__)
    return "aapcs64";
#else
    return "x86-64";
#endif
}

void state(state::Io &io) {
    io.section("TASK");
    auto fiber_ref = [&io](fiber::Fiber *&f) {
        int32_t i = fiber::index_of(f);
        io.value(i);
        if (io.loading()) {
            f = i < 0 ? nullptr : fiber::at(i);
            if (i >= 0 && !f) io.fail("a task's fiber is not in the savestate");
        }
    };
    for (int c = 0; c < kernel::MAX_GUEST_CPUS && io.ok(); c++) {
        Tasks &ts = g_tasks[c];
        for (Slot &slot : ts.slots) {
            fiber_ref(slot.fiber);
            io.value(slot.sp);
            io.value(slot.regs);
        }
        fiber_ref(ts.runner);
        fiber_ref(ts.running);
        io.value(ts.runner_regs);
        fiber_ref(ts.exited);
        uint8_t has_ctx = ts.ctx ? 1 : 0;
        io.value(has_ctx);
        if (io.loading()) ts.ctx = has_ctx ? &kernel::cpu_at(c)->ctx : nullptr;
        io.value(ts.current);
        io.value(ts.table);
    }
}

} // namespace hle::task

using namespace hle::task;

extern "C" void recomp_task(Ctx *ctx, uint32_t kind, uint32_t current, uint32_t table) {
    if (ctx) ctx->excl_valid = 0;
    const Where w = tasks_of(ctx);
    Tasks &tasks = *w.tasks;
    if (kind == 1) { // Task_RunAll
        if (!tasks.runner) tasks.runner = tasks.running = running_fiber(w);
        if (tasks.table != 0 && tasks.table != table && tasks.running == tasks.runner) free_inactive(tasks);
        tasks.current = current;
        tasks.table = table;
        fiber::Fiber *was = tasks.running;
        tasks.ctx = ctx;
        for (int index = 0; index < SLOTS; index++) {
            mem::write32(current, uint32_t(index));
            if (mem::read32(slot_addr(tasks, index)) == 0) {
                // free the fiber at once when a task slot was cancelled from outside
                Slot &slot = tasks.slots[index];
                if (slot.fiber) {
                    fiber::destroy(slot.fiber);
                    slot = Slot{};
                }
                continue;
            }
            give_turn(w, ctx, index);
        }
        tasks.running = was;
        if (w.cpu) w.cpu->running = was;
        return;
    }
    tasks.current = current;
    tasks.table = table;
    switch (kind) {
    case 2:   // Task_Yield
    case 4: { // the same, keeping r0-r11 (they come back with the rest of the registers)
        const int index = current_index(tasks, ctx, "Task_Yield outside a task");
        Slot &slot = tasks.slots[index];
        // the sp the guest would store: the return address pushed (and r0-r11 for the other one)
        slot.sp = ctx->r[13] - (kind == 4 ? 14 : 1) * 4;
        mem::write32(slot_addr(tasks, index), slot.sp);
        slot.regs = *ctx;
        switch_task(w, tasks.runner);
        *ctx = slot.regs;
        tasks.ctx = ctx;
        return;
    }
    case 3: { // Task_Exit
        const int index = current_index(tasks, ctx, "Task_Exit outside a task");
        mem::write32(slot_addr(tasks, index), 0);
        if (tasks.exited && tasks.exited != tasks.slots[index].fiber) fiber::destroy(tasks.exited);
        tasks.exited = tasks.slots[index].fiber;
        tasks.slots[index] = Slot{};
        switch_task(w, tasks.runner);
        std::abort(); // an ended task is never switched back to
    }
    default: recomp_unhandled(ctx, ctx->r[15], "unknown task system call");
    }
}
