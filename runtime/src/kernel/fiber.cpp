// Fibers with our own context switch (see fiber.h).
//
// Copyright (c) 2026 NassCT. The same design as the fibers of IE Recomp's DS engine
// (ie-recomp-engine, runtime/src/fiber.cpp, MIT).
//
// Switching away from a fiber pushes its callee-saved registers onto its own stack and records
// the resulting stack pointer in its Fiber; switching back pops them. Pool stacks come from one
// region reserved at a fixed virtual address. A savestate stores the live part of each stack and
// writes it back to the very same addresses. Code the stacks return into (the executable, the
// game's code module) may load elsewhere in another run: the savestate records where it was and
// moves every word of the stacks that pointed into it (state()).
//
// On Windows the stack bounds of the thread information block are swapped along with the fiber,
// as SwitchToFiber does, because exception dispatch and stack probes check against them.
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#include "fiber.h"

#include "log.h"
#include "state_io.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#if defined(__linux__)
#include <dlfcn.h>
#include <link.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#endif
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif
#ifndef MAP_FIXED_NOREPLACE
// older systems and macOS: the address is then a hint, honoured whenever it is free
#define MAP_FIXED_NOREPLACE 0
#endif
#endif

extern "C" {
// Saves the current context on the current stack, stores the stack pointer in *save_sp, then
// resumes the context saved at load_sp.
void clockwork_fiber_swap(void **save_sp, void *load_sp);
// First code a new fiber runs: passes the Fiber, parked in a callee-saved register, on.
void clockwork_fiber_start();
void clockwork_fiber_main(fiber::Fiber *f);
}

#if defined(_MSC_VER) && !defined(__clang__)
// MSVC has no inline assembly for x64: the switch is in fiber_win64.asm (same frame as below).
#else
#ifdef __APPLE__
#define FIBER_ASM_NAME(sym) "_" #sym
#define FIBER_ASM_ELF_ONLY(directive) ""
#else
#define FIBER_ASM_NAME(sym) #sym
#define FIBER_ASM_ELF_ONLY(directive) directive
#endif

#ifdef _WIN32
// Microsoft x64 ABI. Saved frame, from the stack pointer up (232 bytes, then the return address):
//   0..159  xmm6-xmm15     160 MXCSR     164 x87 control word
//   168 r15  176 r14  184 r13  192 r12  200 rsi  208 rdi  216 rbx  224 rbp
asm(R"(
    .text
    .def clockwork_fiber_swap; .scl 2; .type 32; .endef
    .globl clockwork_fiber_swap
    .p2align 4
clockwork_fiber_swap:
    subq $232, %rsp
    movq %rbp, 224(%rsp)
    movq %rbx, 216(%rsp)
    movq %rdi, 208(%rsp)
    movq %rsi, 200(%rsp)
    movq %r12, 192(%rsp)
    movq %r13, 184(%rsp)
    movq %r14, 176(%rsp)
    movq %r15, 168(%rsp)
    fnstcw 164(%rsp)
    stmxcsr 160(%rsp)
    movdqu %xmm15, 144(%rsp)
    movdqu %xmm14, 128(%rsp)
    movdqu %xmm13, 112(%rsp)
    movdqu %xmm12, 96(%rsp)
    movdqu %xmm11, 80(%rsp)
    movdqu %xmm10, 64(%rsp)
    movdqu %xmm9, 48(%rsp)
    movdqu %xmm8, 32(%rsp)
    movdqu %xmm7, 16(%rsp)
    movdqu %xmm6, 0(%rsp)
    movq %rsp, (%rcx)

    movq %rdx, %rsp
    movdqu 0(%rsp), %xmm6
    movdqu 16(%rsp), %xmm7
    movdqu 32(%rsp), %xmm8
    movdqu 48(%rsp), %xmm9
    movdqu 64(%rsp), %xmm10
    movdqu 80(%rsp), %xmm11
    movdqu 96(%rsp), %xmm12
    movdqu 112(%rsp), %xmm13
    movdqu 128(%rsp), %xmm14
    movdqu 144(%rsp), %xmm15
    ldmxcsr 160(%rsp)
    fldcw 164(%rsp)
    movq 168(%rsp), %r15
    movq 176(%rsp), %r14
    movq 184(%rsp), %r13
    movq 192(%rsp), %r12
    movq 200(%rsp), %rsi
    movq 208(%rsp), %rdi
    movq 216(%rsp), %rbx
    movq 224(%rsp), %rbp
    addq $232, %rsp
    retq

    .def clockwork_fiber_start; .scl 2; .type 32; .endef
    .globl clockwork_fiber_start
    .p2align 4
clockwork_fiber_start:
    movq %rbx, %rcx
    subq $32, %rsp
    callq clockwork_fiber_main
    ud2
)");
#elif defined(__aarch64__)
// AAPCS64 (Linux, Android, macOS). Saved frame of 176 bytes, keeping sp 16-byte aligned:
//   0 x19/x20  16 x21/x22  32 x23/x24  48 x25/x26  64 x27/x28  80 x29/x30
//   96 d8/d9  112 d10/d11  128 d12/d13  144 d14/d15  160 FPCR
// The return goes through x30, so a new fiber has clockwork_fiber_start there and its Fiber in x19.
asm(R"(
    .text
    .globl )" FIBER_ASM_NAME(clockwork_fiber_swap) R"(
)" FIBER_ASM_ELF_ONLY(".type clockwork_fiber_swap, %function") R"(
    .p2align 4
)" FIBER_ASM_NAME(clockwork_fiber_swap) R"(:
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
)" FIBER_ASM_ELF_ONLY(".size clockwork_fiber_swap, .-clockwork_fiber_swap") R"(

    .globl )" FIBER_ASM_NAME(clockwork_fiber_start) R"(
)" FIBER_ASM_ELF_ONLY(".type clockwork_fiber_start, %function") R"(
    .p2align 4
)" FIBER_ASM_NAME(clockwork_fiber_start) R"(:
    mov x0, x19
    bl )" FIBER_ASM_NAME(clockwork_fiber_main) R"(
    brk #0
)" FIBER_ASM_ELF_ONLY(".size clockwork_fiber_start, .-clockwork_fiber_start") R"(
)");
#else
// System V x86-64 (Linux, macOS). Saved frame, from the stack pointer up (56 bytes, then the
// return address):
//   0 MXCSR  4 x87 control word  8 r15  16 r14  24 r13  32 r12  40 rbx  48 rbp
asm(R"(
    .text
    .globl )" FIBER_ASM_NAME(clockwork_fiber_swap) R"(
)" FIBER_ASM_ELF_ONLY(".type clockwork_fiber_swap, @function") R"(
    .p2align 4
)" FIBER_ASM_NAME(clockwork_fiber_swap) R"(:
    subq $56, %rsp
    movq %rbp, 48(%rsp)
    movq %rbx, 40(%rsp)
    movq %r12, 32(%rsp)
    movq %r13, 24(%rsp)
    movq %r14, 16(%rsp)
    movq %r15, 8(%rsp)
    fnstcw 4(%rsp)
    stmxcsr 0(%rsp)
    movq %rsp, (%rdi)

    movq %rsi, %rsp
    ldmxcsr 0(%rsp)
    fldcw 4(%rsp)
    movq 8(%rsp), %r15
    movq 16(%rsp), %r14
    movq 24(%rsp), %r13
    movq 32(%rsp), %r12
    movq 40(%rsp), %rbx
    movq 48(%rsp), %rbp
    addq $56, %rsp
    retq
)" FIBER_ASM_ELF_ONLY(".size clockwork_fiber_swap, .-clockwork_fiber_swap") R"(

    .globl )" FIBER_ASM_NAME(clockwork_fiber_start) R"(
)" FIBER_ASM_ELF_ONLY(".type clockwork_fiber_start, @function") R"(
    .p2align 4
)" FIBER_ASM_NAME(clockwork_fiber_start) R"(:
    movq %rbx, %rdi
    callq )" FIBER_ASM_NAME(clockwork_fiber_main) R"(
    ud2
)" FIBER_ASM_ELF_ONLY(".size clockwork_fiber_start, .-clockwork_fiber_start") R"(
)");
#endif
#endif

namespace fiber {
namespace {

constexpr size_t GUARD_SIZE = size_t(64) << 10; // inaccessible pages under every stack catch overflows
constexpr size_t SLOT_STRIDE = GUARD_SIZE + STACK_SIZE;
#if defined(__aarch64__)
// 256 GiB fits in the 39-bit (512 GiB) user address space many ARM64 systems have.
constexpr uintptr_t PREFERRED_BASE = 0x4000000000ull;
#else
// 36 TiB is unused on both Windows and Linux.
constexpr uintptr_t PREFERRED_BASE = 0x240000000000ull;
#endif

// Shape of the frame clockwork_fiber_swap pops (see the layouts above): its size, and where the
// register that hands the Fiber to clockwork_fiber_start sits (rbx, or x19 on ARM64).
#ifdef _WIN32
constexpr size_t INIT_FRAME = 232;
constexpr size_t INIT_FIBER_SLOT = 216;
constexpr size_t MIN_FRAME = INIT_FRAME + 8; // saved registers + return address
constexpr uintptr_t SP_ALIGN = 8;
#elif defined(__aarch64__)
constexpr size_t INIT_FRAME = 176;
constexpr size_t INIT_FIBER_SLOT = 0;
constexpr size_t INIT_LINK_SLOT = 88; // x30
constexpr size_t MIN_FRAME = INIT_FRAME;
constexpr uintptr_t SP_ALIGN = 16;
#else
constexpr size_t INIT_FRAME = 56;
constexpr size_t INIT_FIBER_SLOT = 40;
constexpr size_t MIN_FRAME = INIT_FRAME + 8;
constexpr uintptr_t SP_ALIGN = 8;
#endif

Fiber pool[POOL_SIZE];
uint8_t *stacks_base = nullptr;
bool stacks_fixed = false;
std::mutex pool_lock; // create/destroy come from several host threads

void *reserve_address_space(size_t bytes, bool *fixed) {
#ifdef _WIN32
    void *where = VirtualAlloc(reinterpret_cast<void *>(PREFERRED_BASE), bytes, MEM_RESERVE, PAGE_NOACCESS);
    *fixed = where != nullptr;
    if (!where) where = VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_NOACCESS);
    return where;
#else
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    void *where = mmap(reinterpret_cast<void *>(PREFERRED_BASE), bytes, PROT_NONE, flags | MAP_FIXED_NOREPLACE, -1, 0);
    if (where != MAP_FAILED && where != reinterpret_cast<void *>(PREFERRED_BASE)) {
        munmap(where, bytes); // the hint was not honoured
        where = MAP_FAILED;
    }
    *fixed = where != MAP_FAILED;
    if (where == MAP_FAILED) where = mmap(nullptr, bytes, PROT_NONE, flags, -1, 0);
    return where == MAP_FAILED ? nullptr : where;
#endif
}

void setup_region() {
    if (stacks_base) return;
    const size_t bytes = POOL_SIZE * SLOT_STRIDE;
    void *where = reserve_address_space(bytes, &stacks_fixed);
    if (!where) fatal("could not reserve %zu MiB of address space for the fibers", bytes >> 20);
    stacks_base = static_cast<uint8_t *>(where);
    if (!stacks_fixed)
        LOG("fibers: stacks at %p instead of %p; savestates only load in this session", where,
            reinterpret_cast<void *>(PREFERRED_BASE));
    for (int slot = 0; slot < POOL_SIZE; ++slot) pool[slot].stack = stacks_base + slot * SLOT_STRIDE + GUARD_SIZE;
}

// Backs a slot's stack with memory the first time it is used; it stays backed afterwards.
void ensure_committed(Fiber &f) {
    if (f.committed) return;
#ifdef _WIN32
    const bool ok = VirtualAlloc(f.stack, STACK_SIZE, MEM_COMMIT, PAGE_READWRITE) != nullptr;
    f.tib_base = f.stack + STACK_SIZE;
    f.tib_limit = f.stack;
#else
    const bool ok = mprotect(f.stack, STACK_SIZE, PROT_READ | PROT_WRITE) == 0;
#endif
    if (!ok) fatal("could not back a fiber's stack with memory");
    f.committed = true;
}

uint8_t *stack_end(const Fiber &f) { return f.stack + STACK_SIZE; }

template <class T> void put(uint8_t *at, T value) { std::memcpy(at, &value, sizeof value); }

// Lays out, at the top of the fiber's stack, the frame clockwork_fiber_swap expects, so that the
// first switch to the fiber "returns" into clockwork_fiber_start with the Fiber in the hand-over
// register, default floating-point control state and an aligned stack. Returns the stack pointer.
void *initial_frame(Fiber &f) {
    Fiber *const self = &f;
    void (*const start)() = clockwork_fiber_start;
#if defined(__aarch64__)
    uint8_t *frame = stack_end(f) - INIT_FRAME;
    std::memset(frame, 0, INIT_FRAME); // FPCR 0: round to nearest, no traps
    put(frame + INIT_FIBER_SLOT, self);
    put(frame + INIT_LINK_SLOT, start);
#else
    uint8_t *return_slot = stack_end(f) - 8;
    uint8_t *frame = return_slot - INIT_FRAME;
    std::memset(frame, 0, INIT_FRAME);
#ifdef _WIN32
    put<uint32_t>(frame + 160, 0x1F80); // MXCSR: all exceptions masked
    put<uint16_t>(frame + 164, 0x037F); // x87: all exceptions masked, extended precision
#else
    put<uint32_t>(frame + 0, 0x1F80);
    put<uint16_t>(frame + 4, 0x037F);
#endif
    put(frame + INIT_FIBER_SLOT, self);
    put(return_slot, start);
#endif
    return frame;
}

} // namespace
} // namespace fiber

#ifdef _WIN32
long (*fiber::crash_filter)(void *) = nullptr;
#endif

#ifdef _MSC_VER
namespace {
long ask_crash_filter(EXCEPTION_POINTERS *info) {
    return fiber::crash_filter ? fiber::crash_filter(info) : EXCEPTION_CONTINUE_SEARCH;
}
} // namespace
#endif

extern "C" void clockwork_fiber_main(fiber::Fiber *f) {
#ifdef _MSC_VER
    __try {
        f->entry(f->arg);
    } __except (ask_crash_filter(GetExceptionInformation())) {
        TerminateProcess(GetCurrentProcess(), GetExceptionCode());
    }
#else
    f->entry(f->arg);
#endif
    fatal("a fiber's entry function returned");
}

namespace fiber {

Fiber *create(void (*entry)(void *), void *arg) {
    std::lock_guard lk(pool_lock);
    setup_region();
    for (Fiber &f : pool) {
        if (f.used) continue;
        ensure_committed(f);
        f.used = true;
        f.entry = entry;
        f.arg = arg;
        f.sp = initial_frame(f);
        return &f;
    }
    fatal("all %d fibers are in use", POOL_SIZE);
}

void destroy(Fiber *f) {
    if (!f || !f->stack) return;
    std::lock_guard lk(pool_lock);
    f->used = false; // the slot keeps its committed stack for whichever fiber takes it next
}

void switch_to(Fiber *from, Fiber *to) {
    if (from == to) return;
#ifdef _WIN32
    auto *tib = reinterpret_cast<NT_TIB *>(NtCurrentTeb());
    from->tib_base = tib->StackBase;
    from->tib_limit = tib->StackLimit;
    if (to->tib_base) {
        tib->StackBase = to->tib_base;
        tib->StackLimit = to->tib_limit;
    }
#endif
    clockwork_fiber_swap(&from->sp, to->sp);
}

size_t live_count() {
    std::lock_guard lk(pool_lock);
    size_t n = 0;
    for (const Fiber &f : pool) n += f.used ? 1 : 0;
    return n;
}

uintptr_t region() {
    std::lock_guard lk(pool_lock);
    setup_region();
    return reinterpret_cast<uintptr_t>(stacks_base);
}

bool region_fixed() {
    std::lock_guard lk(pool_lock);
    setup_region();
    return stacks_fixed;
}

int index_of(const Fiber *f) {
    if (!f || f < pool || f >= pool + POOL_SIZE) return -1;
    return int(f - pool);
}

Fiber *at(int index) {
    if (index < 0 || index >= POOL_SIZE) return nullptr;
    return pool[index].used ? &pool[index] : nullptr;
}

namespace {
// where the image holding `probe` is loaded: its first byte and the size of all its segments; `code`
// gets the ones that hold machine code
Range image_of(const void *probe, std::vector<Range> *code = nullptr) {
    Range r;
    if (!probe) return r;
#if defined(_WIN32)
    HMODULE module = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(probe), &module) &&
        module) {
        auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(module);
        auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(reinterpret_cast<const uint8_t *>(module) + dos->e_lfanew);
        r.base = reinterpret_cast<uintptr_t>(module);
        r.size = nt->OptionalHeader.SizeOfImage;
        const IMAGE_SECTION_HEADER *section = IMAGE_FIRST_SECTION(nt);
        for (int k = 0; code && k < nt->FileHeader.NumberOfSections; k++)
            if (section[k].Characteristics & IMAGE_SCN_MEM_EXECUTE)
                code->push_back({r.base + section[k].VirtualAddress, section[k].Misc.VirtualSize});
    }
#elif defined(__linux__)
    Dl_info info{};
    if (dladdr(probe, &info) && info.dli_fbase) {
        struct Want {
            uintptr_t fbase;
            Range out;
            std::vector<Range> *code;
        } want{reinterpret_cast<uintptr_t>(info.dli_fbase), {}, code};
        dl_iterate_phdr(
            [](dl_phdr_info *i, size_t, void *data) {
                auto *w = static_cast<Want *>(data);
                uintptr_t lo = ~uintptr_t(0), hi = 0;
                for (int k = 0; k < i->dlpi_phnum; k++) {
                    const auto &ph = i->dlpi_phdr[k];
                    if (ph.p_type != PT_LOAD) continue;
                    lo = std::min<uintptr_t>(lo, i->dlpi_addr + ph.p_vaddr);
                    hi = std::max<uintptr_t>(hi, i->dlpi_addr + ph.p_vaddr + ph.p_memsz);
                }
                if (hi <= lo || w->fbase < lo || w->fbase >= hi) return 0;
                w->out.base = lo;
                w->out.size = hi - lo;
                for (int k = 0; w->code && k < i->dlpi_phnum; k++) {
                    const auto &ph = i->dlpi_phdr[k];
                    if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X) && (ph.p_flags & PF_R))
                        w->code->push_back({uintptr_t(i->dlpi_addr + ph.p_vaddr), uintptr_t(ph.p_filesz)});
                }
                return 1;
            },
            &want);
        r = want.out;
    }
#elif defined(__APPLE__)
    Dl_info info{};
    if (dladdr(probe, &info) && info.dli_fbase) {
        const uint32_t count = _dyld_image_count();
        for (uint32_t idx = 0; idx < count; ++idx) {
            const mach_header *hdr = _dyld_get_image_header(idx);
            if (reinterpret_cast<const void *>(hdr) != info.dli_fbase || hdr->magic != MH_MAGIC_64) continue;
            const intptr_t slide = _dyld_get_image_vmaddr_slide(idx);
            const auto *hdr64 = reinterpret_cast<const mach_header_64 *>(hdr);
            const uint8_t *cmd = reinterpret_cast<const uint8_t *>(hdr64 + 1);
            uintptr_t lo = ~uintptr_t(0), hi = 0;
            for (uint32_t c = 0; c < hdr64->ncmds; ++c) {
                const auto *lc = reinterpret_cast<const load_command *>(cmd);
                if (lc->cmdsize < sizeof(load_command)) break;
                if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(segment_command_64)) {
                    const auto *seg = reinterpret_cast<const segment_command_64 *>(cmd);
                    if (std::strcmp(seg->segname, "__PAGEZERO") != 0 && seg->vmsize > 0) {
                        const uintptr_t s = uintptr_t(seg->vmaddr) + uintptr_t(slide);
                        lo = std::min(lo, s);
                        hi = std::max(hi, s + uintptr_t(seg->vmsize));
                        if (code && (seg->initprot & 4 /* VM_PROT_EXECUTE */)) code->push_back({s, uintptr_t(seg->filesize)});
                    }
                }
                cmd += lc->cmdsize;
            }
            if (hi > lo) {
                r.base = lo;
                r.size = hi - lo;
            }
            break;
        }
    }
#endif
    return r;
}
} // namespace

// the executable (this file is part of it) and the game's code, when it is a module of its own
void *game_code_probe = nullptr; // set by game_code.cpp when it loads a module

std::vector<Range> images() {
    std::vector<Range> out;
    out.push_back(image_of(reinterpret_cast<const void *>(&clockwork_fiber_main)));
    Range module = image_of(game_code_probe);
    if (module.size && module.base != out[0].base) out.push_back(module);
    return out;
}

uint64_t hash_ranges(const std::vector<Range> &ranges) {
    uint64_t h = 0xCBF29CE484222325ull;
    const auto mix = [&](uint64_t w) { h = (h ^ w) * 0x100000001B3ull, h ^= h >> 29; };
    for (const Range &r : ranges) {
        const auto *p = reinterpret_cast<const uint8_t *>(r.base);
        uintptr_t i = 0;
        for (uint64_t w; i + 8 <= r.size; i += 8) std::memcpy(&w, p + i, 8), mix(w);
        for (; i < r.size; i++) mix(p[i]);
        mix(r.size);
    }
    return h;
}

uint64_t code_hash() { // a few tens of megabytes: once for each set of images
    static std::mutex lock;
    static std::vector<Range> done;
    static uint64_t hash = 0;
    std::vector<Range> code;
    const Range own = image_of(reinterpret_cast<const void *>(&clockwork_fiber_main), &code);
    if (const Range module = image_of(game_code_probe); module.size && module.base != own.base)
        image_of(game_code_probe, &code);
    std::lock_guard lk(lock);
    const bool same = std::equal(code.begin(), code.end(), done.begin(), done.end(),
                                 [](const Range &a, const Range &b) { return a.base == b.base && a.size == b.size; });
    if (!same || code.empty()) hash = hash_ranges(code), done = code;
    return hash;
}

void state(state::Io &io, const std::vector<Range> &moved_from, const std::vector<Range> &moved_to) {
    io.section("FIBR");
    if (!io.ok()) return;
    const bool loading = io.loading();
    auto relocate = [&](uint64_t v) -> uint64_t {
        for (size_t i = 0; i < moved_from.size() && i < moved_to.size(); i++) {
            const Range &a = moved_from[i], &b = moved_to[i];
            if (a.base == b.base || !a.size) continue;
            if (v >= a.base && v - a.base < a.size) return v - a.base + b.base;
        }
        return v;
    };
    bool moved = false;
    for (size_t i = 0; i < moved_from.size() && i < moved_to.size(); i++)
        moved = moved || (moved_from[i].base != moved_to[i].base && moved_from[i].size);
    std::lock_guard lk(pool_lock);
    setup_region();
    for (Fiber &f : pool) {
        uint8_t in_use = f.used ? 1 : 0;
        io.value(in_use);
        if (!io.ok()) return;
        if (loading) {
            f.used = false;
            if (in_use > 1) return io.fail("bad fiber flag");
        }
        if (!in_use) continue;
        uint64_t entry = reinterpret_cast<uintptr_t>(f.entry);
        uint64_t arg = reinterpret_cast<uintptr_t>(f.arg);
        uint64_t sp = reinterpret_cast<uintptr_t>(f.sp);
        io.value(entry);
        io.value(arg);
        io.value(sp);
        if (!io.ok()) return;
        if (loading) {
            sp = relocate(sp); // the stack region itself may sit elsewhere in this run
            const uintptr_t lo = reinterpret_cast<uintptr_t>(f.stack);
            const uintptr_t hi = reinterpret_cast<uintptr_t>(stack_end(f));
            if ((sp & (SP_ALIGN - 1)) != 0 || sp < lo || sp > hi - MIN_FRAME) return io.fail("fiber stack pointer outside its stack");
            ensure_committed(f);
            f.used = true;
            f.entry = reinterpret_cast<void (*)(void *)>(uintptr_t(relocate(entry)));
            f.arg = reinterpret_cast<void *>(uintptr_t(relocate(arg)));
            f.sp = reinterpret_cast<void *>(uintptr_t(sp));
        }
        uint8_t *live = static_cast<uint8_t *>(f.sp);
        io.bytes(live, size_t(stack_end(f) - live));
        if (!io.ok()) {
            if (loading) f.used = false;
            return;
        }
        if (loading && moved) {
            // return addresses and saved registers are 8-byte aligned on the stack
            for (uint8_t *at = live; at + 8 <= stack_end(f); at += 8) {
                uint64_t word;
                std::memcpy(&word, at, 8);
                const uint64_t w = relocate(word);
                if (w != word) std::memcpy(at, &w, 8);
            }
        }
    }
}

} // namespace fiber
