#pragma once
// Level-5's cooperative task system (hle/task.cpp), run on fibers of the pool (kernel/fiber.h).
//
// Copyright (c) 2026 NassCT.
#include "recomp.h"

#include <cstddef>
#include <cstdint>

namespace fiber {
struct Fiber;
}
namespace kernel {
struct GuestCpu;
}
namespace state {
class Io;
}

namespace hle::task {

constexpr int SLOTS = 16;

struct Slot {
    fiber::Fiber *fiber = nullptr;
    uint32_t sp = 0; // the value last stored in the guest's table; another one means a new task
    Ctx regs{};
};

// The tasks of one guest thread (the task system runs on the thread that calls Task_RunAll).
struct Tasks {
    Slot slots[SLOTS];
    fiber::Fiber *runner = nullptr;
    fiber::Fiber *running = nullptr; // the fiber running now: the runner's or a task's
    Ctx runner_regs{};
    fiber::Fiber *exited = nullptr; // a task that ended (a fiber can't free itself)
    Ctx *ctx = nullptr;
    uint32_t current = 0, table = 0; // guest addresses
};

// Frees every inactive task fiber of the calling host thread's tasks (direct calls, tests).
void reset();
// Frees the task fibers of a guest thread that ended (from its host thread's own stack).
void release(kernel::GuestCpu *cpu);

// Number of fibers in use (the pool's, tasks and threads together).
size_t live_fiber_count();
// Host virtual memory page size.
size_t guard_page_size();
// The fiber switcher ("x86-64", "win64" or "aapcs64").
const char *fiber_backend_name();

// For savestates: the tasks of every guest thread, fibers by their index in the pool.
void state(state::Io &io);

} // namespace hle::task
