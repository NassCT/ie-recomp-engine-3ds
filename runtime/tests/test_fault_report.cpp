// What the session log holds after a crash (fault_report.h): the program runs itself again, crashes
// there in one way, and the log it left is read.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "fault_report.h"
#include "frontend/handoff.h"
#include "frontend/proc_exec.h"
#include "frontend/session.h"
#include "game_code.h"
#include "kernel/fiber.h"
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::exit(1);                                                                          \
        }                                                                                          \
    } while (0)

// ---- the parts of the runtime the report asks ----

static std::string mode;
static volatile int *volatile bad_address = reinterpret_cast<volatile int *>(16);

extern "C" const char *const clockwork_binary = "test_fault_report";

namespace mem {
bool guest_address(const void *, uint32_t *) { return false; }
bool on_write_fault(const void *) { return false; }
void write_faults_handled() {}
#ifndef _WIN32
bool watch_fault(const void *, void *) { return false; }
bool watch_trap(void *) { return false; }
void set_watch_describer(bool (*)(uintptr_t, char *, size_t)) {}
#endif
} // namespace mem

namespace game_code {
bool describe_host_pc(uintptr_t, char *, size_t) { return false; }
} // namespace game_code

namespace kernel {
int describe_fault_thread(char *buf, size_t size) {
#ifndef _WIN32
    if (mode == "stuck") // the heap's lock is held by the thread that crashed
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    if (mode == "twice") *bad_address = 1;
    if (mode == "abort-twice") std::abort();
#endif
    return std::snprintf(buf, size, "  the guest thread\n");
}
} // namespace kernel

#ifndef _WIN32
extern "C" [[noreturn]] void __stack_chk_fail();

static int deeper(int n) {
    volatile char room[4096];
    room[n % 4096] = char(n);
    return n < 0 ? 0 : deeper(n + 1) + room[n % 4096];
}
#endif

static int crash(const std::filesystem::path &logs) {
    log_cfg::init();
    install_fault_handler();
    session::Options o;
    o.logs = logs;
    o.tracked = true;
    session::begin(o);
    session::frame(1);
    LOG("the last line of the game");
    if (mode == "fault" || mode == "stuck" || mode == "twice" || mode == "abort-twice") *bad_address = 1;
    if (mode == "abort") std::abort();
    if (mode == "exception") {
        std::thread([] { throw std::runtime_error("no more room"); }).join();
    }
    if (mode == "fiber" || mode == "fiber-exception") { // where the game's own threads run
        static fiber::Fiber host;
        const auto body = [](void *) {
            if (mode == "fiber") *bad_address = 1;
            throw std::runtime_error("no more room");
        };
        fiber::switch_to(&host, fiber::create(body, nullptr));
    }
#ifndef _WIN32
    if (mode == "stack-guard") __stack_chk_fail();
    if (mode == "overflow") {
        std::thread([] {
            use_fault_stack();
            std::printf("%d\n", deeper(0));
        }).join();
    }
#endif
#ifdef __GLIBC__
    if (mode == "heap") {
        void *volatile p = std::malloc(100000);
        for (int i = 1; i <= 16; i++) static_cast<volatile char *>(p)[-i] = 0x7E; // the block's own header
        std::free(p);
    }
#endif
    return 0;
}

static std::string log_after(const std::string &self, const char *how) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::current_path() / (std::string("fault-") + how);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const auto t0 = std::chrono::steady_clock::now();
    const frontend::ProcessResult r = frontend::capture_process({self, "--crash", how, dir.string()});
    CHECK(r.spawned && r.exit_code != 0);
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(30));
    std::string text;
    for (const auto &e : fs::recursive_directory_iterator(dir / "sessions")) {
        std::ifstream in(e.path(), std::ios::binary);
        text.append(std::istreambuf_iterator<char>(in), {});
    }
    fs::remove_all(dir, ec);
    std::printf("---- %s\n%s", how, text.c_str());
    std::fflush(stdout);
    CHECK(text.find("the last line of the game") != std::string::npos);
    return text;
}

int main(int argc, char **argv) {
    if (argc == 4 && std::strcmp(argv[1], "--crash") == 0) {
        mode = argv[2];
        return crash(argv[3]);
    }
    const std::string self = std::filesystem::absolute(argv[0]).string();
    const auto has = [](const std::string &log, const char *what) { return log.find(what) != std::string::npos; };

    std::string log = log_after(self, "fault");
    CHECK(has(log, "fatal: host fault") && has(log, "host pc: ") && has(log, "  the guest thread"));
    CHECK(has(log, "host frame ") && has(log, "reason: crashed"));
    log = log_after(self, "abort");
    CHECK(has(log, "fatal: the program aborted") && has(log, "host frame ") && has(log, "reason: crashed"));
    log = log_after(self, "fiber");
    CHECK(has(log, "fatal: host fault") && has(log, "host pc: ") && has(log, "reason: crashed"));
    log = log_after(self, "fiber-exception");
    CHECK(has(log, "fatal: ") && has(log, "reason: crashed"));
    log = log_after(self, "exception");
    CHECK(has(log, "fatal: ") && has(log, "reason: crashed"));
#ifndef _WIN32
    CHECK(has(log, "fatal: exception not caught: no more room") && has(log, "fatal: the program aborted"));
    log = log_after(self, "stack-guard"); // "*** stack smashing detected ***" itself goes to the terminal only
#ifndef __APPLE__ // macOS ends such a program without calling its handlers (log_after checks that it ends)
    CHECK(has(log, "fatal: the program aborted") && has(log, "reason: crashed"));
#endif
    log = log_after(self, "overflow");
    CHECK(has(log, "fatal: host fault") && has(log, "reason: crashed"));
    // a report that can't go on ends all the same, with its first lines
    for (const char *how : {"stuck", "twice", "abort-twice"}) CHECK(has(log_after(self, how), "fatal: host fault"));
#endif
#ifdef __GLIBC__
    log = log_after(self, "heap");
    CHECK(has(log, "fatal: "));
#endif
    std::printf("test_fault_report: all checks passed\n");
    return 0;
}
