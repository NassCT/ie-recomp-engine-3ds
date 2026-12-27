// Guest memory where the system's pages are larger than the guest's (16 KiB on Apple silicon):
// committing, dropping and tracking single 4 KiB pages that share a system page. Run on the
// system's own pages and with NTR_HOST_PAGE=16384.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include <unistd.h>

// what memory.cpp needs of log.cpp
[[noreturn]] void fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
    std::fputc('\n', stderr);
    std::exit(1);
}
int log_cfg::line(const char *, ...) { return 0; }

namespace {
#define CHECK(x) \
    do { \
        if (!(x)) std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x), std::exit(1); \
    } while (0)

void on_fault(int sig, siginfo_t *info, void *) {
    if (mem::on_write_fault(info->si_addr)) return;
    signal(sig, SIG_DFL);
}

constexpr uint32_t P = mem::PAGE;

bool all(uint32_t addr, uint8_t value) {
    const uint8_t *p = mem::ptr(addr);
    return std::all_of(p, p + P, [&](uint8_t b) { return b == value; });
}

void single_pages() {
    const uint32_t base = mem::TLS_BASE; // 2 pages into a 16 KiB block
    for (uint32_t i = 0; i < 9; i++) {
        mem::commit(base + i * P, P);
        CHECK(all(base + i * P, 0));
        std::memset(mem::ptr(base + i * P), int(i + 1), P);
    }
    mem::decommit(base + 3 * P, P);
    CHECK(!mem::is_committed(base + 3 * P) && mem::is_committed(base + 2 * P) && mem::is_committed(base + 4 * P));
    CHECK(all(base + 2 * P, 3) && all(base + 4 * P, 5)); // its neighbours keep what they hold
    mem::commit(base + 3 * P, P);
    CHECK(all(base + 3 * P, 0)); // zero-filled again
    mem::commit(base + 2 * P, 3 * P); // committed already: nothing is lost
    CHECK(all(base + 2 * P, 3) && all(base + 4 * P, 5));
    mem::decommit(base, 9 * P);
    for (uint32_t i = 0; i < 9; i++) CHECK(!mem::is_committed(base + i * P));
    mem::commit(base, 9 * P);
    for (uint32_t i = 0; i < 9; i++) CHECK(all(base + i * P, 0));
    mem::decommit(base, 9 * P);
}

// Random writes, commits and drops: every page that changed since the last take is in the next.
void tracking() {
    constexpr uint32_t PAGES = 96;
    const uint32_t base = mem::HEAP_BASE + P;
    std::mt19937 rng(7);
    std::vector<std::vector<uint8_t>> before(PAGES);
    std::vector<uint32_t> written;
    auto snapshot = [&] {
        for (uint32_t i = 0; i < PAGES; i++) {
            const uint8_t *p = mem::ptr(base + i * P);
            if (mem::is_committed(base + i * P)) before[i].assign(p, p + P);
            else before[i].clear();
        }
    };
    mem::commit(base, PAGES * P);
    CHECK(mem::start_tracking());
    snapshot();
    size_t quiet = 0;
    for (int round = 0; round < 3000; round++) {
        const int writes = int(rng() % 4);
        for (int n = 0; n < writes; n++) {
            // some pages all the time (they become hot), the others now and then
            const uint32_t page = rng() % 3 ? rng() % 7 : rng() % PAGES, a = base + page * P;
            const int what = int(rng() % 40);
            if (what == 0 && mem::is_committed(a)) mem::decommit(a, P);
            else if (!mem::is_committed(a)) mem::commit(a, P);
            else if (what < 5) mem::before_host_write(a, P), std::memset(mem::ptr(a), int(rng()), P);
            else mem::ptr(a)[rng() % P] = uint8_t(rng());
        }
        mem::take_written(written);
        CHECK(mem::tracking());
        for (uint32_t i = 0; i < PAGES; i++) {
            const uint32_t a = base + i * P;
            if (!mem::is_committed(a)) continue;
            const bool same = before[i].size() == P && std::memcmp(before[i].data(), mem::ptr(a), P) == 0;
            const bool listed = std::binary_search(written.begin(), written.end(), a / P);
            CHECK(same || listed);
            quiet += !listed;
        }
        snapshot();
    }
    CHECK(quiet > 3000 * PAGES / 2); // and most of the pages nobody wrote are not
    CHECK(mem::write_fault_count() > 0);
    mem::stop_tracking();
    mem::decommit(base, PAGES * P);
}
} // namespace

int main() {
    struct sigaction sa {};
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO;
    for (int sig : {SIGSEGV, SIGBUS}) sigaction(sig, &sa, nullptr);
    mem::write_faults_handled();
    mem::init();
    single_pages();
    tracking();
    std::puts("ok");
}
