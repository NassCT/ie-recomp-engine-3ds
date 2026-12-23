// Standalone Release-active unit tests for Level-5 cooperative task fibers (3DS-15):
// - Native AAPCS64 fiber switcher on ARM64 (macOS Apple Silicon & Linux ARM64), Win32 fibers on
//   Windows, and ucontext on POSIX x86_64;
// - Dynamic host page size (sysconf(_SC_PAGESIZE)) for PROT_NONE guard pages;
// - Bit-for-bit callee-saved register preservation (x19-x28, d8-d15, 16-byte sp alignment, FPCR)
//   across concurrent multi-task yield/resume switches on ARM64;
// - Up to 16 concurrent task slots with deep stack frames and staggered exit;
// - Leak-free fiber cleanup across Task_Exit, external cancellation, slot replacement, guest table
//   switch, explicit hle::task::reset(), and OS thread teardown (~Tasks()).

#include "hle/task.h"
#include "kernel/fiber.h"
#include "kernel/kernel.h"
#include "memory.h"
#include "recomp.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

#if !defined(_WIN32) && defined(__aarch64__)
struct Arm64CalleeRegs {
    uint64_t x[10]; // x19..x28
    uint64_t d[8];  // d8..d15 raw IEEE-754 bits
    uint64_t sp_mod16;
};
static_assert(offsetof(Arm64CalleeRegs, x) == 0);
static_assert(offsetof(Arm64CalleeRegs, d) == 80);
static_assert(offsetof(Arm64CalleeRegs, sp_mod16) == 144);

extern "C" void test_arm64_yield_preserve(void (*yield_fn)(void *), void *arg,
                                          const Arm64CalleeRegs *seed, Arm64CalleeRegs *after);

#ifdef __APPLE__
#define TEST_ASM_NAME(sym) "_" #sym
#define TEST_ASM_ELF_ONLY(directive) ""
#else
#define TEST_ASM_NAME(sym) #sym
#define TEST_ASM_ELF_ONLY(directive) directive
#endif

// Loads all AAPCS64 callee-saved registers (x19-x28, d8-d15) from `seed`, calls yield_fn(arg)
// which switches fibers while those registers are live, then records them back into `after`.
asm(R"(
    .text
    .globl )" TEST_ASM_NAME(test_arm64_yield_preserve) R"(
)" TEST_ASM_ELF_ONLY(".type test_arm64_yield_preserve, %function") R"(
    .p2align 4
)" TEST_ASM_NAME(test_arm64_yield_preserve) R"(:
    sub sp, sp, #192
    stp x29, x30, [sp, #0]
    stp x19, x20, [sp, #16]
    stp x21, x22, [sp, #32]
    stp x23, x24, [sp, #48]
    stp x25, x26, [sp, #64]
    stp x27, x28, [sp, #80]
    stp d8,  d9,  [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    str x3,       [sp, #160]

    mov x9, x0
    mov x0, x1
    ldp x19, x20, [x2, #0]
    ldp x21, x22, [x2, #16]
    ldp x23, x24, [x2, #32]
    ldp x25, x26, [x2, #48]
    ldp x27, x28, [x2, #64]
    ldp d8,  d9,  [x2, #80]
    ldp d10, d11, [x2, #96]
    ldp d12, d13, [x2, #112]
    ldp d14, d15, [x2, #128]

    blr x9

    ldr x10, [sp, #160]
    stp x19, x20, [x10, #0]
    stp x21, x22, [x10, #16]
    stp x23, x24, [x10, #32]
    stp x25, x26, [x10, #48]
    stp x27, x28, [x10, #64]
    stp d8,  d9,  [x10, #80]
    stp d10, d11, [x10, #96]
    stp d12, d13, [x10, #112]
    stp d14, d15, [x10, #128]
    mov x11, sp
    and x11, x11, #15
    str x11, [x10, #144]

    ldp d14, d15, [sp, #144]
    ldp d12, d13, [sp, #128]
    ldp d10, d11, [sp, #112]
    ldp d8,  d9,  [sp, #96]
    ldp x27, x28, [sp, #80]
    ldp x25, x26, [sp, #64]
    ldp x23, x24, [sp, #48]
    ldp x21, x22, [sp, #32]
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp, #0]
    add sp, sp, #192
    ret
)" TEST_ASM_ELF_ONLY(".size test_arm64_yield_preserve, .-test_arm64_yield_preserve") R"(
)");

static uint64_t read_fpcr() {
    uint64_t v = 0;
    asm volatile("mrs %0, fpcr" : "=r"(v));
    return v;
}

static void write_fpcr(uint64_t v) { asm volatile("msr fpcr, %0" : : "r"(v)); }
#endif

namespace {

constexpr uint32_t TEST_BASE = 0x08400000u;
constexpr uint32_t CUR_ADDR = TEST_BASE + 0x0000u;
constexpr uint32_t TABLE_A = TEST_BASE + 0x0100u;
constexpr uint32_t TABLE_B = TEST_BASE + 0x0200u;
constexpr uint32_t FRAMES_BASE = TEST_BASE + 0x1000u;

constexpr uint32_t ENTRY_BASIC = 0x00200010u;
constexpr uint32_t ENTRY_YIELD_KEEP = 0x00200020u;
constexpr uint32_t ENTRY_CONCURRENT = 0x00200030u;
constexpr uint32_t ENTRY_FOREVER = 0x00200040u;
constexpr uint32_t ENTRY_REPLACED = 0x00200050u;
constexpr uint32_t ENTRY_ARM64_REGS = 0x00200060u;
constexpr uint32_t ENTRY_ARM64_FPCR = 0x00200070u;

uint32_t g_active_table = TABLE_A;
int g_basic_steps = 0;
int g_yield_keep_steps = 0;
std::array<int, 16> g_slot_turns{};
std::array<int, 16> g_slot_exited{};
std::array<uint64_t, 16> g_slot_stack_checksum{};
int g_forever_runs = 0;
int g_replaced_runs = 0;

#if !defined(_WIN32) && defined(__aarch64__)
constexpr int kRegTasks = 3;
Arm64CalleeRegs g_arm64_seeds[kRegTasks]{};
Arm64CalleeRegs g_arm64_after[kRegTasks]{};
int g_arm64_rounds_done[kRegTasks]{};
uint64_t g_fpcr_observed[2]{};
int g_fpcr_done[2]{};

void arm64_do_yield(void *p) {
    auto *ctx = static_cast<Ctx *>(p);
    recomp_task(ctx, 2, CUR_ADDR, g_active_table);
}
#endif

// Writes a Task_Create frame: [resume=0][r0..r11][entry] at guest address `frame_addr`
// and registers it in `table[slot]`.
void seed_slot(uint32_t table, int slot, uint32_t frame_addr, uint32_t entry, uint32_t r0, uint32_t r1 = 0) {
    mem::write32(frame_addr + 0, 0);
    for (int r = 0; r < 12; r++) {
        uint32_t val = uint32_t(0x1000u + slot * 0x100u + r);
        if (r == 0) val = r0;
        if (r == 1) val = r1;
        mem::write32(frame_addr + 4 + uint32_t(r) * 4, val);
    }
    mem::write32(frame_addr + 4 + 12 * 4, entry);
    mem::write32(table + uint32_t(slot) * 4, frame_addr);
}

// Recursive helper touching >64 KiB of host fiber stack to validate multi-page demand-paged stacks.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
uint64_t
deep_stack_walk(int depth, uint32_t slot, Ctx *ctx) {
    volatile uint32_t buf[512]; // 2 KiB per frame -> 40 frames = 80 KiB
    for (int i = 0; i < 512; i += 64) buf[i] = uint32_t(depth * 131 + int(slot) * 17 + i);
    uint64_t acc = buf[0] ^ (uint64_t(buf[448]) << 32);
    if (depth == 0) {
        // Yield right at maximum stack depth so the whole 80 KiB stack must stay intact across switch.
        recomp_task(ctx, 2, CUR_ADDR, g_active_table);
        return acc;
    }
    acc += deep_stack_walk(depth - 1, slot, ctx);
    for (int i = 0; i < 512; i += 64) {
        CHECK(buf[i] == uint32_t(depth * 131 + int(slot) * 17 + i));
    }
    return acc;
}

} // namespace

extern "C" void recomp_call_indirect(Ctx *ctx, uint32_t entry) {
    switch (entry) {
    case ENTRY_BASIC: {
        CHECK(ctx->r[0] == 0xCAFEBABEu);
        CHECK(ctx->r[1] == 0x12345678u);
        CHECK(ctx->r[2] == ENTRY_BASIC);
        CHECK(ctx->r[14] == 0);
        for (int turn = 0; turn < 4; turn++) {
            g_basic_steps++;
            ctx->r[3] = uint32_t(0xAA00u + turn);
            ctx->excl_valid = 1;
            recomp_task(ctx, 2, CUR_ADDR, g_active_table); // Task_Yield
            CHECK(ctx->excl_valid == 0);
            CHECK(ctx->r[3] == uint32_t(0xAA00u + turn));
        }
        g_basic_steps++;
        recomp_task(ctx, 3, CUR_ADDR, g_active_table); // Task_Exit
        break;
    }
    case ENTRY_YIELD_KEEP: {
        const uint32_t orig_sp = ctx->r[13];
        for (int r = 0; r < 12; r++) ctx->r[r] = uint32_t(0x55000000u + r * 0x1111u);
        for (int s = 0; s < 32; s++) ctx->s[s] = uint32_t(0x99000000u + s);
        ctx->n = 1;
        ctx->z = 0;
        ctx->c = 1;
        ctx->v = 0;
        ctx->q = 1;
        ctx->ge = 0xAu;
        ctx->fpscr = 0x03000010u;
        ctx->tls = 0x1FF82200u;

        g_yield_keep_steps++;
        recomp_task(ctx, 4, CUR_ADDR, g_active_table); // Task_Yield (kind=4, preserving r0-r11)
        // Stored sp in guest table must equal orig_sp - 14*4 for kind=4.
        CHECK(mem::read32(g_active_table + 4) == orig_sp - 14u * 4u);
        for (int r = 0; r < 12; r++) CHECK(ctx->r[r] == uint32_t(0x55000000u + r * 0x1111u));
        for (int s = 0; s < 32; s++) CHECK(ctx->s[s] == uint32_t(0x99000000u + s));
        CHECK(ctx->n == 1 && ctx->z == 0 && ctx->c == 1 && ctx->v == 0 && ctx->q == 1 && ctx->ge == 0xAu);
        CHECK(ctx->fpscr == 0x03000010u && ctx->tls == 0x1FF82200u);

        g_yield_keep_steps++;
        recomp_task(ctx, 3, CUR_ADDR, g_active_table); // Task_Exit
        break;
    }
    case ENTRY_CONCURRENT: {
        const int slot = int(ctx->r[0]);
        const int target_yields = int(ctx->r[1]);
        CHECK(slot >= 0 && slot < 16);
        uint64_t local_acc = uint64_t(slot + 1) * 0x9E3779B97F4A7C15ull;
        for (int y = 0; y < target_yields; y++) {
            g_slot_turns[size_t(slot)]++;
            if (y == 0 && (slot % 4 == 0)) {
                local_acc ^= deep_stack_walk(36, uint32_t(slot), ctx);
            } else {
                recomp_task(ctx, (y & 1) ? 4 : 2, CUR_ADDR, g_active_table);
            }
            CHECK(ctx->r[0] == uint32_t(slot));
            local_acc = (local_acc ^ uint64_t(y + 1)) * 0x100000001b3ull;
        }
        g_slot_stack_checksum[size_t(slot)] = local_acc;
        g_slot_exited[size_t(slot)] = 1;
        recomp_task(ctx, 3, CUR_ADDR, g_active_table); // Task_Exit
        break;
    }
    case ENTRY_FOREVER: {
        for (;;) {
            g_forever_runs++;
            recomp_task(ctx, 2, CUR_ADDR, g_active_table);
        }
        break;
    }
    case ENTRY_REPLACED: {
        g_replaced_runs++;
        recomp_task(ctx, 2, CUR_ADDR, g_active_table);
        g_replaced_runs++;
        recomp_task(ctx, 3, CUR_ADDR, g_active_table);
        break;
    }
#if !defined(_WIN32) && defined(__aarch64__)
    case ENTRY_ARM64_REGS: {
        const int id = int(ctx->r[0]);
        CHECK(id >= 0 && id < kRegTasks);
        for (int round = 0; round < 3; round++) {
            test_arm64_yield_preserve(arm64_do_yield, ctx, &g_arm64_seeds[id], &g_arm64_after[id]);
            CHECK(g_arm64_after[id].sp_mod16 == 0);
            for (int r = 0; r < 10; r++) CHECK(g_arm64_after[id].x[r] == g_arm64_seeds[id].x[r]);
            for (int d = 0; d < 8; d++) CHECK(g_arm64_after[id].d[d] == g_arm64_seeds[id].d[d]);
            g_arm64_rounds_done[id]++;
        }
        recomp_task(ctx, 3, CUR_ADDR, g_active_table);
        break;
    }
    case ENTRY_ARM64_FPCR: {
        const int id = int(ctx->r[0]);
        CHECK(id == 0 || id == 1);
        // RMode bits [23:22]: 1 = +Inf (FE_UPWARD), 2 = -Inf (FE_DOWNWARD).
        const uint64_t rmode = (id == 0) ? (1ull << 22) : (2ull << 22);
        const uint64_t orig = read_fpcr();
        write_fpcr((orig & ~(3ull << 22)) | rmode);
        recomp_task(ctx, 2, CUR_ADDR, g_active_table);
        const uint64_t resumed = read_fpcr();
        g_fpcr_observed[id] = resumed & (3ull << 22);
        write_fpcr(orig);
        g_fpcr_done[id] = 1;
        recomp_task(ctx, 3, CUR_ADDR, g_active_table);
        break;
    }
#endif
    default:
        std::fprintf(stderr, "unexpected task entry %08x\n", entry);
        std::abort();
    }
}

// no guest threads here: every task belongs to the calling host thread
namespace kernel {
GuestCpu *cpu_of(const Ctx *) { return nullptr; }
int cpu_index(const GuestCpu *) { return -1; }
GuestCpu *cpu_at(int) { return nullptr; }
} // namespace kernel

extern "C" void recomp_unhandled(Ctx *, uint32_t, const char *what) {
    std::fprintf(stderr, "unexpected recomp_unhandled: %s\n", what ? what : "(null)");
    std::abort();
}

static void test_backend_and_guard_page_size() {
    const size_t page = hle::task::guard_page_size();
    CHECK(page >= 4096);
    CHECK((page & (page - 1)) == 0); // power of 2
#ifndef _WIN32
    const long sys_page = sysconf(_SC_PAGESIZE);
    CHECK(sys_page > 0 && page == size_t(sys_page));
#endif
#ifdef _WIN32
    CHECK(std::strcmp(hle::task::fiber_backend_name(), "win64") == 0);
#elif defined(__aarch64__)
    CHECK(std::strcmp(hle::task::fiber_backend_name(), "aapcs64") == 0);
#else
    CHECK(std::strcmp(hle::task::fiber_backend_name(), "x86-64") == 0);
#endif
    CHECK(hle::task::live_fiber_count() == 0);
}

// A savestate goes on only with the very same machine code (its stacks hold return addresses).
static void test_code_hash() {
    const uint64_t own = fiber::code_hash();
    CHECK(own != fiber::hash_ranges({})); // some code was found
    CHECK(own == fiber::code_hash());
    fiber::game_code_probe = reinterpret_cast<void *>(&std::fopen); // the C library, as a game's module
    if (fiber::images().size() == 2) CHECK(fiber::code_hash() != own);
    fiber::game_code_probe = nullptr;
    CHECK(own == fiber::code_hash());

    std::array<uint8_t, 4099> code{};
    const auto hash = [&] { return fiber::hash_ranges({{reinterpret_cast<uintptr_t>(code.data()), code.size()}}); };
    const uint64_t before = hash();
    for (size_t at : {size_t(0), size_t(2049), code.size() - 1}) { // one byte, the same size
        code[at] ^= 1;
        CHECK(hash() != before);
        code[at] ^= 1;
    }
    CHECK(hash() == before);
}

static void test_basic_yield_resume_and_exit() {
    std::memset(mem::ptr(TABLE_A), 0, 0x100);
    g_active_table = TABLE_A;
    g_basic_steps = 0;
    g_yield_keep_steps = 0;

    seed_slot(TABLE_A, 0, FRAMES_BASE + 0x0000u, ENTRY_BASIC, 0xCAFEBABEu, 0x12345678u);
    seed_slot(TABLE_A, 1, FRAMES_BASE + 0x0100u, ENTRY_YIELD_KEEP, 0);

    Ctx runner_ctx{};
    runner_ctx.r[0] = 0xDEADBEEFu;
    runner_ctx.r[11] = 0x0BADF00Du;

    // Turn 1: slot 0 yields (step 1), slot 1 yields with kind=4 (step 1). Both fibers live.
    recomp_task(&runner_ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(runner_ctx.r[0] == 0xDEADBEEFu && runner_ctx.r[11] == 0x0BADF00Du);
    CHECK(g_basic_steps == 1);
    CHECK(g_yield_keep_steps == 1);
    CHECK(hle::task::live_fiber_count() == 2);

    // Turn 2: slot 0 yields (step 2), slot 1 exits -> freed immediately!
    recomp_task(&runner_ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_basic_steps == 2);
    CHECK(g_yield_keep_steps == 2);
    CHECK(mem::read32(TABLE_A + 4) == 0);
    CHECK(hle::task::live_fiber_count() == 1);

    // Turns 3..5: slot 0 finishes its remaining yields and exits.
    for (int t = 3; t <= 5; t++) recomp_task(&runner_ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_basic_steps == 5);
    CHECK(mem::read32(TABLE_A + 0) == 0);
    CHECK(hle::task::live_fiber_count() == 0);
}

static void test_sixteen_concurrent_slots_and_deep_stacks() {
    std::memset(mem::ptr(TABLE_A), 0, 0x100);
    g_active_table = TABLE_A;
    g_slot_turns.fill(0);
    g_slot_exited.fill(0);
    g_slot_stack_checksum.fill(0);

    for (int slot = 0; slot < 16; slot++) {
        seed_slot(TABLE_A, slot, FRAMES_BASE + uint32_t(slot) * 0x100u, ENTRY_CONCURRENT, uint32_t(slot),
                  uint32_t(slot + 1));
    }

    Ctx ctx{};
    // Turn 1: all 16 slots are active concurrently!
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(hle::task::live_fiber_count() == 16);
    for (int slot = 0; slot < 16; slot++) {
        CHECK(g_slot_turns[size_t(slot)] == 1);
        CHECK(g_slot_exited[size_t(slot)] == 0);
    }

    // Turns 2..17: slot (turn - 2) finishes and frees its fiber on each turn.
    for (int turn = 2; turn <= 17; turn++) {
        recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
        const int exited_so_far = turn - 1;
        CHECK(hle::task::live_fiber_count() == size_t(16 - exited_so_far));
    }

    for (int slot = 0; slot < 16; slot++) {
        CHECK(g_slot_turns[size_t(slot)] == slot + 1);
        CHECK(g_slot_exited[size_t(slot)] == 1);
        CHECK(g_slot_stack_checksum[size_t(slot)] != 0);
        CHECK(mem::read32(TABLE_A + uint32_t(slot) * 4) == 0);
    }
    CHECK(hle::task::live_fiber_count() == 0);
}

static void test_cancellation_replacement_table_switch_reset_and_teardown() {
    std::memset(mem::ptr(TABLE_A), 0, 0x100);
    std::memset(mem::ptr(TABLE_B), 0, 0x100);
    g_active_table = TABLE_A;
    g_forever_runs = 0;
    g_replaced_runs = 0;

    Ctx ctx{};
    // 1) External cancellation: zero table[slot] without Task_Exit.
    for (int s = 0; s < 4; s++) {
        seed_slot(TABLE_A, s, FRAMES_BASE + uint32_t(s) * 0x100u, ENTRY_FOREVER, uint32_t(s));
    }
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_forever_runs == 4);
    CHECK(hle::task::live_fiber_count() == 4);

    mem::write32(TABLE_A + 0, 0);
    mem::write32(TABLE_A + 8, 0);
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_forever_runs == 6); // only slots 1 and 3 ran
    CHECK(hle::task::live_fiber_count() == 2);

    // 2) External replacement: overwrite slot 1 with a brand-new frame address (no zeroing first).
    seed_slot(TABLE_A, 1, FRAMES_BASE + 0x2000u, ENTRY_REPLACED, 0);
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_replaced_runs == 1);
    CHECK(hle::task::live_fiber_count() == 2); // old slot 1 fiber freed, new one live
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_replaced_runs == 2); // replaced task exited
    CHECK(hle::task::live_fiber_count() == 1); // only slot 3 remains

    // 3) Switching to a different guest task table (e.g. ina_menu -> ina_main3ogre) retires old fibers.
    g_active_table = TABLE_B;
    seed_slot(TABLE_B, 0, FRAMES_BASE + 0x2100u, ENTRY_FOREVER, 0);
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_B);
    CHECK(hle::task::live_fiber_count() == 1); // slot 3 from TABLE_A was freed!

    // 4) Explicit hle::task::reset() frees every live fiber on this thread immediately.
    hle::task::reset();
    CHECK(hle::task::live_fiber_count() == 0);

    // 5) Worker thread exiting while 6 fibers are still yielded (~Tasks() teardown frees all of them).
    std::thread worker([] {
        std::memset(mem::ptr(TABLE_A), 0, 0x100);
        g_active_table = TABLE_A;
        for (int s = 0; s < 6; s++) {
            seed_slot(TABLE_A, s, FRAMES_BASE + uint32_t(s) * 0x100u, ENTRY_FOREVER, uint32_t(s));
        }
        Ctx wctx{};
        recomp_task(&wctx, 1, CUR_ADDR, TABLE_A);
        CHECK(hle::task::live_fiber_count() == 6);
    });
    worker.join();
    CHECK(hle::task::live_fiber_count() == 0);

    // 6) Stress loop: 150 cycles of create -> yield -> cancel/reset with zero leaked fibers.
    g_active_table = TABLE_A;
    for (int iter = 0; iter < 150; iter++) {
        std::memset(mem::ptr(TABLE_A), 0, 0x100);
        seed_slot(TABLE_A, iter & 15, FRAMES_BASE + 0x0000u, ENTRY_FOREVER, uint32_t(iter));
        recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
        CHECK(hle::task::live_fiber_count() == 1);
        mem::write32(TABLE_A + uint32_t(iter & 15) * 4, 0);
        recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
        CHECK(hle::task::live_fiber_count() == 0);
    }
}

#if !defined(_WIN32) && defined(__aarch64__)
static void test_arm64_callee_saved_registers_and_fpcr() {
    std::memset(mem::ptr(TABLE_A), 0, 0x100);
    g_active_table = TABLE_A;

    for (int id = 0; id < kRegTasks; id++) {
        g_arm64_rounds_done[id] = 0;
        std::memset(&g_arm64_after[id], 0, sizeof(Arm64CalleeRegs));
        for (int r = 0; r < 10; r++) {
            g_arm64_seeds[id].x[r] =
                (uint64_t(id + 1) << 56) | (uint64_t(19 + r) << 48) | (0x0123456789ABCDEFull ^ (uint64_t(r) * 0x1111111111111111ull) ^ (uint64_t(id) * 0x0F0F0F0F0F0F0F0Full));
        }
        for (int d = 0; d < 8; d++) {
            // Distinct valid non-NaN IEEE-754 double bit patterns in d8..d15.
            g_arm64_seeds[id].d[d] = 0x3FF0000000000000ull | (uint64_t(id + 1) << 44) |
                                     (uint64_t(8 + d) << 36) | (uint64_t(0xA55A1234u + id * 97 + d * 13));
        }
        seed_slot(TABLE_A, id, FRAMES_BASE + uint32_t(id) * 0x100u, ENTRY_ARM64_REGS, uint32_t(id));
    }

    Ctx ctx{};
    // 3 yield rounds + 1 final exit turn = 4 Task_RunAll passes; tasks interleave and clobber
    // x19-x28 and d8-d15 with distinct bit patterns on every single fiber swap!
    for (int turn = 0; turn < 4; turn++) {
        recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    }
    for (int id = 0; id < kRegTasks; id++) {
        CHECK(g_arm64_rounds_done[id] == 3);
        CHECK(mem::read32(TABLE_A + uint32_t(id) * 4) == 0);
    }
    CHECK(hle::task::live_fiber_count() == 0);

    // FPCR preservation across fiber switches between two tasks with opposite rounding modes.
    std::memset(mem::ptr(TABLE_A), 0, 0x100);
    g_fpcr_observed[0] = g_fpcr_observed[1] = 0;
    g_fpcr_done[0] = g_fpcr_done[1] = 0;
    seed_slot(TABLE_A, 0, FRAMES_BASE + 0x0000u, ENTRY_ARM64_FPCR, 0);
    seed_slot(TABLE_A, 1, FRAMES_BASE + 0x0100u, ENTRY_ARM64_FPCR, 1);

    const uint64_t runner_fpcr_before = read_fpcr();
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK((read_fpcr() & (3ull << 22)) == (runner_fpcr_before & (3ull << 22)));
    recomp_task(&ctx, 1, CUR_ADDR, TABLE_A);
    CHECK(g_fpcr_done[0] == 1 && g_fpcr_done[1] == 1);
    CHECK(g_fpcr_observed[0] == (1ull << 22));
    CHECK(g_fpcr_observed[1] == (2ull << 22));
    CHECK((read_fpcr() & (3ull << 22)) == (runner_fpcr_before & (3ull << 22)));
    CHECK(hle::task::live_fiber_count() == 0);
}
#endif

int main() {
    mem::init();
    mem::commit(TEST_BASE, 4 * mem::PAGE);
    std::memset(mem::ptr(TEST_BASE), 0, 4 * mem::PAGE);

    test_backend_and_guard_page_size();
    test_code_hash();
    test_basic_yield_resume_and_exit();
    test_sixteen_concurrent_slots_and_deep_stacks();
    test_cancellation_replacement_table_switch_reset_and_teardown();
#if !defined(_WIN32) && defined(__aarch64__)
    test_arm64_callee_saved_registers_and_fpcr();
#endif

    hle::task::reset();
    CHECK(hle::task::live_fiber_count() == 0);
    mem::decommit(TEST_BASE, 4 * mem::PAGE);
    std::printf("test_task_fiber (%s, guard=%zu): all checks passed\n", hle::task::fiber_backend_name(),
                hle::task::guard_page_size());
    return 0;
}
