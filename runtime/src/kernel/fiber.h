#pragma once
// Fibers for the guest's threads and Level-5's tasks, with our own context switch.
//
// Copyright (c) 2026 NassCT. The same design as the fibers of IE Recomp's DS engine
// (ie-recomp-engine, runtime/src/fiber.cpp, MIT).
//
// Every guest thread runs its recompiled code on a fiber of the pool below, and each of
// Level-5's tasks on one more. All the pool's stacks are carved out of one region reserved at
// a fixed address, so a savestate can store the live part of each stack and write it back to the
// very same addresses later, in this run or in another run of the same build (savestate.cpp).
// A host thread's own stack is never part of a savestate: it only drives the fiber (see the
// "gate" in kernel.cpp).
#include <cstddef>
#include <cstdint>
#include <vector>

namespace state {
class Io;
}

namespace fiber {

struct Fiber {
    void *sp = nullptr;       // saved stack pointer while the fiber is not running
    uint8_t *stack = nullptr; // lowest address of its stack; null for a host thread's own stack
    void (*entry)(void *) = nullptr;
    void *arg = nullptr;
    bool used = false;      // the slot holds a live fiber
    bool committed = false; // its stack pages are backed by memory
#ifdef _WIN32
    void *tib_base = nullptr; // StackBase / StackLimit to install while it runs
    void *tib_limit = nullptr;
#endif
};

constexpr size_t STACK_SIZE = size_t(4) << 20; // 4 MiB per fiber, backed as it is touched
constexpr int POOL_SIZE = 128;

// A new suspended fiber that runs entry(arg) when first switched to; entry must never return.
Fiber *create(void (*entry)(void *), void *arg);
// frees a fiber that is not running
void destroy(Fiber *f);
// Saves the running context into `from` (a pool fiber, or a host thread's own Fiber) and runs
// `to`. Returns when something switches back to `from`.
void switch_to(Fiber *from, Fiber *to);

// fibers in use
size_t live_count();
// base of the stack region (part of a savestate's identity)
uintptr_t region();
// true when the region sits at its preferred address (savestates then load in another run)
bool region_fixed();

#ifdef _WIN32
// Windows only asks SetUnhandledExceptionFilter's filter at the bottom of a thread's own stack: a crash on a
// fiber's stack would end the program without a word. Every fiber asks this one, with the
// EXCEPTION_POINTERS; the process then ends. Null: Windows' own way.
extern long (*crash_filter)(void *exception_pointers);
#endif

int index_of(const Fiber *f); // -1 for null
Fiber *at(int index);         // null for a slot not in use

// For savestates: where code and data the stacks point into were in this run (the executable
// and the game's code module), so another run can move those pointers (relocate).
struct Range {
    uintptr_t base = 0, size = 0;
};
std::vector<Range> images();
// What the machine code of these images is, wherever they are loaded: the stacks of a state hold return
// addresses, so only the very same code can go on from them. Images of the same size are not enough.
uint64_t code_hash();
uint64_t hash_ranges(const std::vector<Range> &ranges); // (the bytes there)
// an address inside the game's code module, when the game's code is one (set by game_code.cpp)
extern void *game_code_probe;
// Saves or loads every fiber of the pool: entry, argument, stack pointer and the live part of
// the stack. When loading, words of the stacks that pointed into a range of `moved_from` are
// moved to the same place of the matching range of `moved_to`.
void state(state::Io &io, const std::vector<Range> &moved_from, const std::vector<Range> &moved_to);

} // namespace fiber
