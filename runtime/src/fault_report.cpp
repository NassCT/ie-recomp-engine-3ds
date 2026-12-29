// The report of a crash (fault_report.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "fault_report.h"

#include "frontend/handoff.h"
#include "frontend/session.h"
#include "game_code.h"
#include "kernel/fiber.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

#ifdef _WIN32
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <dlfcn.h>
#if defined(__ANDROID__)
#include <unwind.h>
#else
#include <execinfo.h>
#endif
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#if defined(__linux__)
#include <ucontext.h>
#elif defined(__APPLE__)
#include <sys/ucontext.h>
#endif
#endif

namespace {
// a fault report line: to stderr and to the session log
void fault_write(const char *buf, int n) {
    if (n <= 0) return;
#ifdef _WIN32
    (void)!_write(2, buf, unsigned(n));
#else
    (void)!write(2, buf, size_t(n));
#endif
    log_cfg::write_raw(buf, size_t(n));
}

// an exception nobody caught: what it says, then abort(), reported as the other faults
[[noreturn]] void on_terminate() {
    static std::atomic<bool> entered{false};
    char buf[320];
    int n = 0;
    if (!entered.exchange(true)) {
        if (std::exception_ptr e = std::current_exception()) {
            try {
                std::rethrow_exception(e);
            } catch (const std::exception &x) {
                n = std::snprintf(buf, sizeof buf, "fatal: exception not caught: %.250s\n", x.what());
            } catch (...) {
                n = std::snprintf(buf, sizeof buf, "fatal: exception not caught, of an unknown kind\n");
            }
        }
    }
    fault_write(buf, n);
    std::abort();
}

#ifndef _WIN32
// Android's backtrace() was added at API 33. Use the compiler's unwinder on older
// Android versions (the host already has unwind tables), with the same bounded,
// best-effort reporting as on desktop.
int capture_host_frames(void **frames, int capacity) {
#if defined(__ANDROID__)
    struct Trace {
        void **frames;
        int capacity;
        int count;
    } trace{frames, capacity, 0};
    _Unwind_Backtrace([](_Unwind_Context *context, void *state) {
        auto &t = *static_cast<Trace *>(state);
        const uintptr_t pc = _Unwind_GetIP(context);
        if (!pc || t.count == t.capacity) return _URC_END_OF_STACK;
        t.frames[t.count++] = reinterpret_cast<void *>(pc);
        return _URC_NO_REASON;
    }, &trace);
    return trace.count;
#else
    return backtrace(frames, capacity);
#endif
}

// "libSDL3.so.0+0x1234 (SDL_DrawGPUPrimitives)", "ie3_eur+0x1234", or the guest function it runs
void describe_host_address(const void *addr, char *buf, size_t size) {
    Dl_info d{};
    if (game_code::describe_host_pc(uintptr_t(addr), buf, size)) return;
    if (!dladdr(addr, &d) || !d.dli_fbase) {
        std::snprintf(buf, size, "%p (no module)", addr);
        return;
    }
    const char *name = d.dli_fname ? std::strrchr(d.dli_fname, '/') : nullptr;
    name = name ? name + 1 : (d.dli_fname ? d.dli_fname : "?");
    Dl_info self{};
    dladdr(reinterpret_cast<void *>(&describe_host_address), &self);
    if (self.dli_fbase == d.dli_fbase) name = clockwork_binary;
    if (d.dli_sname)
        std::snprintf(buf, size, "%s+%#lx (%s)", name, (unsigned long)(uintptr_t(addr) - uintptr_t(d.dli_fbase)), d.dli_sname);
    else
        std::snprintf(buf, size, "%s+%#lx", name, (unsigned long)(uintptr_t(addr) - uintptr_t(d.dli_fbase)));
}

// report faults inside guest memory with the guest address, where the host was (its module, or
// the recompiled guest function) and which guest thread it ran
void on_fault(int sig, siginfo_t *info, void *uc) {
    if (sig == SIGSEGV || sig == SIGBUS) { // (the others have no address)
        if (mem::watch_fault(info->si_addr, uc)) return; // NTR_WATCH: logged, the access runs alone
        const int saved_errno = errno;
        const bool handled = mem::on_write_fault(info->si_addr); // rewind's write tracking: the write goes on
        errno = saved_errno;
        if (handled) return;
    }
    static std::atomic<bool> entered{false};
    static pthread_t reporter;
    if (entered.exchange(true)) {
        if (pthread_equal(reporter, pthread_self())) _exit(1); // this report itself faulted: what it wrote stays
        for (;;) pause();                                      // another thread's report is being written
    }
    reporter = pthread_self();
    // The report ends by itself: after damage to the heap, what follows the first lines may wait forever
    // for a lock this very thread holds.
    signal(SIGALRM, [](int) { _exit(1); });
    sigset_t alarm_set;
    sigemptyset(&alarm_set);
    sigaddset(&alarm_set, SIGALRM);
    pthread_sigmask(SIG_UNBLOCK, &alarm_set, nullptr);
    alarm(5);
    uint32_t guest;
    char buf[320];
    int n;
    if (sig == SIGABRT)
        n = std::snprintf(buf, sizeof buf, "fatal: the program aborted (signal %d)\n", sig);
    else if (mem::guest_address(info->si_addr, &guest))
        n = std::snprintf(buf, sizeof buf, "fatal: guest memory fault at %08x (unmapped)\n", guest);
    else
        n = std::snprintf(buf, sizeof buf, "fatal: host fault (signal %d) at %p\n", sig, info->si_addr);
    fault_write(buf, n);
    char where[200];
    void *pc = nullptr;
#if defined(__linux__) && defined(__x86_64__)
    pc = reinterpret_cast<void *>(static_cast<ucontext_t *>(uc)->uc_mcontext.gregs[REG_RIP]);
#elif defined(__linux__) && defined(__aarch64__)
    pc = reinterpret_cast<void *>(static_cast<ucontext_t *>(uc)->uc_mcontext.pc);
#elif defined(__APPLE__) && defined(__aarch64__)
    pc = reinterpret_cast<void *>(__darwin_arm_thread_state64_get_pc(static_cast<ucontext_t *>(uc)->uc_mcontext->__ss));
#elif defined(__APPLE__) && defined(__x86_64__)
    pc = reinterpret_cast<void *>(static_cast<ucontext_t *>(uc)->uc_mcontext->__ss.__rip);
#else
    (void)uc;
#endif
    if (pc) {
        describe_host_address(pc, where, sizeof where);
        n = std::snprintf(buf, sizeof buf, "  host pc: %s\n", where);
        fault_write(buf, n);
    }
    n = kernel::describe_fault_thread(buf, sizeof buf);
    if (n > 0) fault_write(buf, int(std::min(size_t(n), sizeof buf - 1)));
    // not async-signal-safe, but the process is ending and this is what makes faults debuggable
    print_trace();
#if defined(__linux__) || defined(__APPLE__)
    // the host call stack: "module+offset" lines (addr2line -f -C -e <module> <offset>; macOS:
    // atos -o <module> -offset <offset>)
    void *frames[32];
    int count = capture_host_frames(frames, 32);
    for (int i = 1; i < count; i++) {
        describe_host_address(frames[i], where, sizeof where);
        n = std::snprintf(buf, sizeof buf, "  host frame %d: %s\n", i, where);
        fault_write(buf, n);
    }
#endif
    session::crashed();
    alarm(0); // the message waits for the player
    if (fatal_hook) fatal_hook("The game stopped because of an internal error (see the log).");
    _exit(1);
}

// NTR_WATCH: the step after a watched access (the trap flag) protects the page again
void on_trap(int, siginfo_t *, void *uc) {
    if (mem::watch_trap(uc)) return;
    signal(SIGTRAP, SIG_DFL);
    raise(SIGTRAP);
}

} // namespace

void use_fault_stack() {
    constexpr size_t SIZE = size_t(128) << 10;
    struct Stack {
        void *at = MAP_FAILED;
        ~Stack() {
            if (at == MAP_FAILED) return;
            stack_t off{};
            off.ss_flags = SS_DISABLE;
            sigaltstack(&off, nullptr);
            munmap(at, SIZE);
        }
    };
    thread_local Stack stack;
    if (stack.at != MAP_FAILED) return;
    stack.at = mmap(nullptr, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stack.at == MAP_FAILED) return;
    stack_t on{};
    on.ss_sp = stack.at;
    on.ss_size = SIZE;
    sigaltstack(&on, nullptr);
}

void install_fault_handler() {
    struct sigaction sa {};
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    // SIGABRT: a C++ exception nobody caught, the C library on a damaged heap or stack, a driver giving up
    for (int sig : {SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE}) sigaction(sig, &sa, nullptr);
    void *warm[2];
    capture_host_frames(warm, 2); // loads what it needs now, not in a report
    std::set_terminate(on_terminate);
    use_fault_stack();
    if (const char *w = std::getenv("NTR_WATCH"); w && *w) {
        struct sigaction st {};
        st.sa_sigaction = on_trap;
        st.sa_flags = SA_SIGINFO;
        sigaction(SIGTRAP, &st, nullptr);
        mem::set_watch_describer(game_code::describe_host_pc);
    }
    mem::write_faults_handled();
}
#else
// the nearest export of `mod` at or below `addr` (the module's own symbols need its .pdb)
const char *nearest_export(HMODULE mod, uintptr_t addr, uintptr_t *offset) {
    const auto *base = reinterpret_cast<const uint8_t *>(mod);
    const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    const IMAGE_DATA_DIRECTORY &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || !dir.Size) return nullptr;
    const auto *exp = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY *>(base + dir.VirtualAddress);
    const auto *funcs = reinterpret_cast<const DWORD *>(base + exp->AddressOfFunctions);
    const auto *names = reinterpret_cast<const DWORD *>(base + exp->AddressOfNames);
    const auto *ordinals = reinterpret_cast<const WORD *>(base + exp->AddressOfNameOrdinals);
    const uintptr_t rva = addr - uintptr_t(base);
    DWORD best = 0;
    const char *best_name = nullptr;
    for (DWORD i = 0; i < exp->NumberOfNames; i++) {
        if (ordinals[i] >= exp->NumberOfFunctions) continue;
        const DWORD f = funcs[ordinals[i]];
        if (f >= dir.VirtualAddress && f < dir.VirtualAddress + dir.Size) continue; // a forwarder
        if (f <= rva && f >= best) best = f, best_name = reinterpret_cast<const char *>(base + names[i]);
    }
    if (best_name) *offset = rva - best;
    return best_name;
}

// "SDL3.dll+0x1234 (SDL_DrawGPUPrimitives+0x56)", "clockwork+0x1234", or the guest function it runs
void describe_host_address(const void *addr, char *buf, size_t size) {
    if (game_code::describe_host_pc(uintptr_t(addr), buf, size)) return;
    HMODULE mod = nullptr;
    constexpr DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, static_cast<LPCWSTR>(addr), &mod) || !mod) {
        std::snprintf(buf, size, "%p (no module)", addr);
        return;
    }
    char path[MAX_PATH];
    const DWORD len = GetModuleFileNameA(mod, path, MAX_PATH);
    const char *name = "?";
    if (len > 0 && len < MAX_PATH) {
        name = path;
        for (const char *p = path; *p; p++)
            if (*p == '\\' || *p == '/') name = p + 1;
    }
    HMODULE self = nullptr;
    if (GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&describe_host_address), &self) && self == mod)
        name = clockwork_binary;
    const unsigned long long offset = (unsigned long long)(uintptr_t(addr) - uintptr_t(mod));
    uintptr_t from_export = 0;
    if (const char *sym = nearest_export(mod, uintptr_t(addr), &from_export))
        std::snprintf(buf, size, "%s+%#llx (%s+%#llx)", name, offset, sym, (unsigned long long)from_export);
    else
        std::snprintf(buf, size, "%s+%#llx", name, offset);
}

// abort(): a C++ exception nobody caught, the C runtime giving up. Its own report, as it is no exception
void on_abort(int) {
    static std::atomic<bool> entered{false};
    if (!entered.exchange(true)) {
        char buf[320], where[200];
        fault_write(buf, std::snprintf(buf, sizeof buf, "fatal: the program aborted\n"));
        const int n = kernel::describe_fault_thread(buf, sizeof buf);
        if (n > 0) fault_write(buf, int(std::min(size_t(n), sizeof buf - 1)));
        void *frames[32];
        const USHORT count = CaptureStackBackTrace(0, 32, frames, nullptr);
        for (USHORT i = 1; i < count; i++) {
            describe_host_address(frames[i], where, sizeof where);
            fault_write(buf, std::snprintf(buf, sizeof buf, "  host frame %d: %s\n", int(i), where));
        }
        session::crashed();
        if (fatal_hook) fatal_hook("The game stopped because of an internal error (see the log).");
    }
    _exit(1);
}

// an unhandled exception (an access violation...): the same report as the Linux fault handler.
// The process then ends with the exception's code
LONG WINAPI on_unhandled_exception(EXCEPTION_POINTERS *info) {
    static std::atomic<DWORD> reporter{0};
    const DWORD me = GetCurrentThreadId();
    DWORD expected = 0;
    if (!reporter.compare_exchange_strong(expected, me)) {
        if (expected == me) return EXCEPTION_EXECUTE_HANDLER; // this report itself faulted: end now
        for (;;) Sleep(INFINITE);                             // another thread's report is being written
    }
    const EXCEPTION_RECORD *rec = info->ExceptionRecord;
    char buf[320];
    int n;
    uint32_t guest;
    const bool access = rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2;
    const void *fault_addr = access ? reinterpret_cast<const void *>(rec->ExceptionInformation[1]) : nullptr;
    if (access && mem::guest_address(fault_addr, &guest))
        n = std::snprintf(buf, sizeof buf, "fatal: guest memory fault at %08x (unmapped)\n", guest);
    else if (access)
        n = std::snprintf(buf, sizeof buf, "fatal: host fault (exception %08lx, %s) at %p\n", (unsigned long)rec->ExceptionCode,
                          rec->ExceptionInformation[0] == 0 ? "read" : rec->ExceptionInformation[0] == 1 ? "write" : "execute",
                          fault_addr);
    else
        n = std::snprintf(buf, sizeof buf, "fatal: host fault (exception %08lx)\n", (unsigned long)rec->ExceptionCode);
    fault_write(buf, n);
    char where[200];
    describe_host_address(rec->ExceptionAddress, where, sizeof where);
    n = std::snprintf(buf, sizeof buf, "  host pc: %s\n", where);
    fault_write(buf, n);
    n = kernel::describe_fault_thread(buf, sizeof buf);
    if (n > 0) fault_write(buf, int(std::min(size_t(n), sizeof buf - 1)));
    print_trace();
    // the host call stack from the faulting frame: "module+offset" lines (the .pdb gives the names)
#if defined(_M_X64)
    CONTEXT ctx = *info->ContextRecord;
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high); // the fiber's stack, when a guest thread faulted
    for (int i = 0; i < 32 && ctx.Rip; i++) {
        describe_host_address(reinterpret_cast<const void *>(ctx.Rip), where, sizeof where);
        n = std::snprintf(buf, sizeof buf, "  host frame %d: %s\n", i, where);
        fault_write(buf, n);
        DWORD64 image = 0;
        if (PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &image, nullptr)) {
            void *handler_data = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx.Rip, fn, &ctx, &handler_data, &establisher, nullptr);
        } else { // a leaf function: the return address is on top of the stack
            if (ctx.Rsp < low || ctx.Rsp + 8 > high) break;
            ctx.Rip = *reinterpret_cast<const DWORD64 *>(ctx.Rsp);
            ctx.Rsp += 8;
        }
        if (ctx.Rsp < low || ctx.Rsp >= high) break;
    }
#else
    void *frames[32];
    const USHORT count = CaptureStackBackTrace(0, 32, frames, nullptr);
    for (USHORT i = 0; i < count; i++) {
        describe_host_address(frames[i], where, sizeof where);
        n = std::snprintf(buf, sizeof buf, "  host frame %d: %s\n", int(i), where);
        fault_write(buf, n);
    }
#endif
    session::crashed();
    if (fatal_hook) fatal_hook("The game stopped because of an internal error (see the log).");
    return EXCEPTION_EXECUTE_HANDLER;
}

// rewind's write tracking (memory.h): a write to a page it made read-only goes on, before any
// other handler sees it
LONG CALLBACK on_write_fault(EXCEPTION_POINTERS *info) {
    const EXCEPTION_RECORD *r = info->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2 && r->ExceptionInformation[0] == 1 &&
        mem::on_write_fault(reinterpret_cast<const void *>(r->ExceptionInformation[1])))
        return EXCEPTION_CONTINUE_EXECUTION;
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void use_fault_stack() {}

void install_fault_handler() {
    SetUnhandledExceptionFilter(on_unhandled_exception);
    // the game's threads run on fibers
    fiber::crash_filter = [](void *info) -> long { return on_unhandled_exception(static_cast<EXCEPTION_POINTERS *>(info)); };
    signal(SIGABRT, on_abort);
    std::set_terminate(on_terminate);
    if (AddVectoredExceptionHandler(1, on_write_fault)) mem::write_faults_handled();
}
#endif
