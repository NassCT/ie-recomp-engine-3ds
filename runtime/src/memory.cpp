#include "memory.h"

#include "log.h"
#include "recomp.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <memory>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#if defined(__linux__) && defined(__x86_64__)
#include <fcntl.h>
#include <ucontext.h>
#define NTR_WATCH_SUPPORTED 1
#endif
#endif
#include <cstdio>
#include <cstdlib>
#include <ctime>


uint8_t *recomp_mem = nullptr;

namespace mem {
namespace {
constexpr uint64_t SPACE = uint64_t(1) << 32;
constexpr size_t PAGE_WORDS = size_t((SPACE / PAGE) / 64);
// Serializes init/commit/decommit so OS page protections and committed bits stay consistent;
// is_committed() and guest_address() remain lock-free for fault handlers and fast reads.
std::mutex mem_lock;
std::unique_ptr<std::atomic<uint64_t>[]> committed;
// write tracking (see memory.h): the pages written since the last take_written
std::unique_ptr<std::atomic<uint64_t>[]> written;
std::atomic<bool> faults_handled{false};
std::atomic<bool> tracking_on{false};
std::atomic<uint64_t> write_faults{0};
// Hot pages: written (faulted) in two takes in a row, they are left writable and reported as
// written at every take, instead of faulting again after each capture (a page the game writes all
// the time: its stacks, its heap, the 3D's buffers). A fault costs a few microseconds (more under
// Windows); comparing a page that was not written after all costs less. Every HOT_RESET takes the
// hot set is dropped and protected again, so a page the game stopped writing leaves it.
constexpr unsigned HOT_RESET = 32;
std::unique_ptr<uint64_t[]> hot, faulted_last;
unsigned takes_since_reset = 0;
// A fault opens the pages around it too, when they are all in use: what a game writes lies together, and comparing
// three pages for nothing costs less than another fault (measured in an IE3 match: 2,600 faults a second, 800 by four).
constexpr size_t FAULT_PAGES = 4;

// The system protects memory by its own pages, 16 KiB on Apple silicon: a "block" is the guest
// pages one of them holds (1 where the sizes match). A block is accessible while any of its pages
// is committed, so there a stray access to a free page beside a committed one does not fault.
size_t host_page = PAGE;
size_t block_pages = 1;

uint64_t block_down(uint64_t a) { return a & ~uint64_t(host_page - 1); }
uint64_t block_up(uint64_t a) { return block_down(a + host_page - 1); }

// the bits of `page`'s block in its word (a block never crosses a word: at most 16 pages)
uint64_t block_mask(size_t page) {
    return ((uint64_t(1) << block_pages) - 1) << (page % 64 & ~(block_pages - 1));
}

bool block_committed(size_t page) {
    return (committed[page / 64].load(std::memory_order_acquire) & block_mask(page)) != 0;
}

// The whole block: it becomes writable as one, so a write to any of its pages would go unseen.
void mark_written(size_t page) { written[page / 64].fetch_or(block_mask(page), std::memory_order_acq_rel); }

// sets the protection of the blocks of [addr, addr+size), blocks with a committed page only
bool protect(uint32_t addr, uint32_t size, bool writable) {
#ifdef _WIN32
    DWORD old = 0;
    return VirtualProtect(recomp_mem + addr, size, writable ? PAGE_READWRITE : PAGE_READONLY, &old) != 0;
#else
    const uint64_t from = block_down(addr), to = block_up(uint64_t(addr) + size);
    return mprotect(recomp_mem + from, size_t(to - from), writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0;
#endif
}

// protects every run of committed pages. With `only` (words of the same layout as `committed`),
// just the pages whose bit is set there, as few calls as it can: a span of committed pages from one
// such page to the next is protected in one call when the gap is short, since the pages between
// are read-only already (each call costs a system call and a TLB flush on every core).
// Called with mem_lock held.
bool protect_committed(bool writable, const uint64_t *only = nullptr) {
    constexpr size_t GAP = 64; // pages
    bool ok = true;
    size_t run = 0, length = 0; // the span being built
    size_t last = 0;            // its last page with a bit in `only`
    auto flush = [&] {
        if (length) {
            if (only) length = last - run + 1; // not past the last page that needs it
            ok &= protect(uint32_t(run * PAGE), uint32_t(length * PAGE), writable);
        }
        length = 0;
    };
    for (size_t w = 0; w < PAGE_WORDS; w++) {
        const uint64_t bits = committed[w].load(std::memory_order_acquire);
        if (!bits) {
            flush();
            continue;
        }
        if (only && !only[w] && !length) continue; // nothing to start here
        for (size_t b = 0; b < 64; b++) {
            const size_t page = w * 64 + b;
            if (!((bits >> b) & 1)) {
                flush();
                continue;
            }
            const bool wanted = !only || ((only[w] >> b) & 1);
            if (length) {
                if (only && !wanted && page - last > GAP) {
                    flush(); // too far from the last one: this span ends there
                    continue;
                }
                length++;
            } else if (wanted) {
                run = page;
                length = 1;
            }
            if (wanted) last = page;
        }
    }
    flush();
    return ok;
}

size_t host_page_size() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return size_t(info.dwPageSize);
#else
    const size_t real = size_t(sysconf(_SC_PAGESIZE));
    // NTR_HOST_PAGE=16384: behave as on a system with larger pages (to test Apple silicon elsewhere)
    if (const char *env = std::getenv("NTR_HOST_PAGE"); env && *env) {
        const size_t asked = size_t(std::strtoul(env, nullptr, 0));
        if (asked > real && asked <= 16 * PAGE && std::has_single_bit(asked)) return asked;
    }
    return real;
#endif
}

void check_range(uint32_t addr, uint32_t size) {
    if (addr % PAGE || size % PAGE || uint64_t(addr) + size > SPACE)
        fatal("bad memory range %08x+%08x", addr, size);
}

// --- NTR_WATCH (memory.h) ----------------------------------------------------------------------
struct WatchRange {
    uint32_t addr = 0, size = 0;
    bool reads = false, writes = false;
};
constexpr int WATCH_MAX_RANGES = 8;
WatchRange watch_ranges[WATCH_MAX_RANGES];
int watch_count = 0;
bool (*watch_describe)(uintptr_t, char *, size_t) = nullptr;
int watch_fd = 2;
long watch_max = 200000;
std::atomic<long> watch_lines{0};

void watch_parse() {
    static bool parsed = false;
    if (parsed) return;
    parsed = true;
#ifdef NTR_WATCH_SUPPORTED
    const char *env = std::getenv("NTR_WATCH");
    if (!env || !*env) return;
    const char *p = env;
    while (*p && watch_count < WATCH_MAX_RANGES) {
        char *end = nullptr;
        WatchRange r;
        r.addr = uint32_t(std::strtoul(p, &end, 16));
        r.size = 4;
        if (end && *end == '+') r.size = uint32_t(std::strtoul(end + 1, &end, 16));
        r.writes = true;
        if (end && *end == ':') {
            ++end;
            r.reads = *end == 'r';
            r.writes = *end == 'w' || (end[0] == 'r' && end[1] == 'w');
            while (*end && *end != ',') ++end;
        }
        if (r.size) watch_ranges[watch_count++] = r;
        if (!end || *end != ',') break;
        p = end + 1;
    }
    if (const char *f = std::getenv("NTR_WATCH_LOG"); f && *f) {
        int fd = open(f, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) watch_fd = fd;
    }
    if (const char *m = std::getenv("NTR_WATCH_MAX"); m && *m) watch_max = std::atol(m);
#endif
}

// the protection a watched page needs (PROT_NONE when a range on it logs reads); -1: not watched
int watch_prot(uint32_t page_addr) {
#ifdef NTR_WATCH_SUPPORTED
    int prot = -1;
    for (int i = 0; i < watch_count; ++i) {
        const WatchRange &r = watch_ranges[i];
        if (uint64_t(page_addr) + PAGE <= r.addr || page_addr >= uint64_t(r.addr) + r.size) continue;
        prot = r.reads ? PROT_NONE : (prot == PROT_NONE ? PROT_NONE : PROT_READ);
    }
    return prot;
#else
    (void)page_addr;
    return -1;
#endif
}

// protects the watched pages of [addr, addr+size) (committed now)
void watch_arm(uint32_t addr, uint32_t size) {
#ifdef NTR_WATCH_SUPPORTED
    for (int i = 0; i < watch_count; ++i) {
        const WatchRange &r = watch_ranges[i];
        for (uint64_t a = page_down(r.addr); a < uint64_t(r.addr) + r.size; a += PAGE) {
            if (a < addr || a >= uint64_t(addr) + size) continue;
            const int prot = watch_prot(uint32_t(a));
            if (prot >= 0) mprotect(recomp_mem + a, PAGE, prot);
        }
    }
#else
    (void)addr, (void)size;
#endif
}

#ifdef NTR_WATCH_SUPPORTED
struct WatchPending {
    uint32_t page = 0, addr = 0;
    bool active = false, log_after = false;
    uint32_t before = 0;
    char where[160];
};
thread_local WatchPending watch_pending[2];

void watch_write(const char *buf, int n) {
    if (n <= 0) return;
    if (watch_lines.fetch_add(1, std::memory_order_relaxed) >= watch_max) return;
    (void)!::write(watch_fd, buf, size_t(n) < 256 ? size_t(n) : 255);
}

long watch_ms() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return long(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

const WatchRange *watch_find(uint32_t addr) {
    for (int i = 0; i < watch_count; ++i)
        if (addr >= watch_ranges[i].addr && uint64_t(addr) < uint64_t(watch_ranges[i].addr) + watch_ranges[i].size)
            return &watch_ranges[i];
    return nullptr;
}
#endif
} // namespace

void init() {
    std::lock_guard lk(mem_lock);
    if (recomp_mem && committed) return;
    // At the same address in every run when the system lets us: savestates then find guest
    // memory where they left it (they move the pointers to it otherwise).
#if defined(__aarch64__)
    void *const preferred = reinterpret_cast<void *>(uintptr_t(0x5000000000ull));
#else
    void *const preferred = reinterpret_cast<void *>(uintptr_t(0x180000000000ull));
#endif
#ifdef _WIN32
    void *p = VirtualAlloc(preferred, SPACE, MEM_RESERVE, PAGE_NOACCESS);
    if (!p) p = VirtualAlloc(nullptr, SPACE, MEM_RESERVE, PAGE_NOACCESS);
#else
#ifdef MAP_FIXED_NOREPLACE
    void *p = mmap(preferred, SPACE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
#else
    void *p = mmap(preferred, SPACE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
#endif
    if (p != MAP_FAILED && p != preferred) {
        munmap(p, SPACE);
        p = MAP_FAILED;
    }
    if (p == MAP_FAILED) p = mmap(nullptr, SPACE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) p = nullptr;
#endif
    if (!p) fatal("could not reserve 4 GiB of address space for guest memory");
    auto table = std::make_unique<std::atomic<uint64_t>[]>(PAGE_WORDS);
    for (size_t i = 0; i < PAGE_WORDS; i++) table[i].store(0, std::memory_order_relaxed);
    written = std::make_unique<std::atomic<uint64_t>[]>(PAGE_WORDS);
    for (size_t i = 0; i < PAGE_WORDS; i++) written[i].store(0, std::memory_order_relaxed);
    host_page = host_page_size();
    if (host_page < PAGE || host_page > 16 * PAGE || !std::has_single_bit(host_page))
        fatal("memory pages of %zu bytes are not supported", host_page);
    block_pages = host_page / PAGE;
    recomp_mem = static_cast<uint8_t *>(p);
    committed = std::move(table);
    watch_parse();
}

void commit(uint32_t addr, uint32_t size) {
    std::lock_guard lk(mem_lock);
    if (!recomp_mem || !committed) fatal("guest memory not initialized");
    check_range(addr, size);
    if (!size) return;
#ifdef _WIN32
    if (!VirtualAlloc(recomp_mem + addr, size, MEM_COMMIT, PAGE_READWRITE))
#else
    // with larger system pages, tracking may have made the blocks at both ends read-only: they
    // become writable whole, so their other pages count as written too (mark_written)
    if (!protect(addr, size, true))
#endif
        fatal("could not commit guest memory %08x+%08x", addr, size);
    for (uint64_t a = addr; a < uint64_t(addr) + size; a += PAGE) {
        size_t page = size_t(a / PAGE);
        // a free page of a block in use may hold what a stray write left: a new page is zero-filled
        if (block_pages > 1 && !is_committed(uint32_t(a)) && block_committed(page)) std::memset(recomp_mem + a, 0, PAGE);
        committed[page / 64].fetch_or(uint64_t(1) << (page % 64), std::memory_order_release);
        if (tracking_on.load(std::memory_order_acquire)) mark_written(page); // writable, untracked
    }
    if (watch_count) watch_arm(addr, size);
}

void decommit(uint32_t addr, uint32_t size) {
    std::lock_guard lk(mem_lock);
    if (!recomp_mem || !committed) fatal("guest memory not initialized");
    check_range(addr, size);
    if (!size) return;
    // Clear committed bits before revoking OS page access so concurrent is_committed() checks
    // never observe a page as readable once it becomes PROT_NONE / MEM_DECOMMIT.
    for (uint64_t a = addr; a < uint64_t(addr) + size; a += PAGE) {
        size_t page = size_t(a / PAGE);
        committed[page / 64].fetch_and(~(uint64_t(1) << (page % 64)), std::memory_order_release);
    }
#ifdef _WIN32
    if (!VirtualFree(recomp_mem + addr, size, MEM_DECOMMIT))
        fatal("could not decommit guest memory %08x+%08x", addr, size);
#else
    // drop the pages (so recommit is zero-filled), then make them inaccessible; a block at either
    // end stays while another of its pages is in use (commit clears the page if it comes back)
    uint64_t from = block_down(addr), to = block_up(uint64_t(addr) + size);
    if (from < to && block_committed(size_t(from / PAGE))) from += host_page;
    if (from < to && block_committed(size_t((to - 1) / PAGE))) to -= host_page;
    if (from >= to) return;
    void *r = mmap(recomp_mem + from, size_t(to - from), PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
    if (r == MAP_FAILED || r != recomp_mem + from) fatal("could not decommit guest memory %08x+%08x", addr, size);
#endif
}

bool is_committed(uint32_t addr) {
    if (!recomp_mem || !committed) return false;
    size_t page = size_t(addr / PAGE);
    return (committed[page / 64].load(std::memory_order_acquire) >> (page % 64)) & 1;
}

uint8_t *ptr(uint32_t addr) { return recomp_mem + addr; }

uint32_t read32(uint32_t addr) {
    uint32_t v;
    std::memcpy(&v, recomp_mem + addr, 4);
    return v;
}

void write32(uint32_t addr, uint32_t value) { std::memcpy(recomp_mem + addr, &value, 4); }

bool guest_address(const void *host, uint32_t *out) {
    if (!recomp_mem || !host) return false;
    auto p = static_cast<const uint8_t *>(host);
    if (p < recomp_mem || uint64_t(p - recomp_mem) >= SPACE) return false;
    *out = uint32_t(p - recomp_mem);
    return true;
}

void committed_pages(std::vector<uint32_t> &out) {
    out.clear();
    if (!committed) return;
    for (size_t w = 0; w < PAGE_WORDS; w++) {
        uint64_t bits = committed[w].load(std::memory_order_acquire);
        while (bits) {
            const int b = std::countr_zero(bits);
            out.push_back(uint32_t(w * 64 + size_t(b)));
            bits &= bits - 1;
        }
    }
}

void write_faults_handled() { faults_handled.store(true, std::memory_order_release); }

bool on_write_fault(const void *host) {
    uint32_t addr;
    if (!faults_handled.load(std::memory_order_acquire) || !written || !guest_address(host, &addr)) return false;
    // guest memory is always readable and writable when committed: a fault on a committed page is
    // a write to a page tracking made read-only
    if (!is_committed(addr)) return false;
    write_faults.fetch_add(1, std::memory_order_relaxed);
    const size_t page = addr / PAGE, first = page & ~(FAULT_PAGES - 1);
    const uint64_t around = ((uint64_t(1) << FAULT_PAGES) - 1) << (first % 64);
    if (FAULT_PAGES > block_pages && (committed[page / 64].load(std::memory_order_acquire) & around) == around) {
        written[page / 64].fetch_or(around, std::memory_order_acq_rel);
        if (protect(uint32_t(first * PAGE), uint32_t(FAULT_PAGES * PAGE), true)) return true;
    }
    mark_written(page);
    return protect(page_down(addr), PAGE, true); // its whole block (mark_written too)
}

bool start_tracking() {
    std::lock_guard lk(mem_lock);
    if (tracking_on.load(std::memory_order_acquire)) return true;
    if (!recomp_mem || !committed || !faults_handled.load(std::memory_order_acquire) || watch_count)
        return false;
    for (size_t w = 0; w < PAGE_WORDS; w++) written[w].store(0, std::memory_order_relaxed);
    if (!hot) hot = std::make_unique<uint64_t[]>(PAGE_WORDS), faulted_last = std::make_unique<uint64_t[]>(PAGE_WORDS);
    std::fill_n(hot.get(), PAGE_WORDS, 0), std::fill_n(faulted_last.get(), PAGE_WORDS, 0);
    takes_since_reset = 0;
    tracking_on.store(true, std::memory_order_release);
    if (!protect_committed(false)) {
        protect_committed(true);
        tracking_on.store(false, std::memory_order_release);
        LOG("memory: write tracking could not start (page protection refused)");
        return false;
    }
    return true;
}

void stop_tracking() {
    std::lock_guard lk(mem_lock);
    if (!tracking_on.load(std::memory_order_acquire)) return;
    protect_committed(true);
    tracking_on.store(false, std::memory_order_release);
    for (size_t w = 0; w < PAGE_WORDS; w++) written[w].store(0, std::memory_order_relaxed);
}

bool tracking() { return tracking_on.load(std::memory_order_acquire); }

uint64_t write_fault_count() { return write_faults.load(std::memory_order_relaxed); }

void take_written(std::vector<uint32_t> &out) {
    out.clear();
    std::lock_guard lk(mem_lock);
    if (!tracking_on.load(std::memory_order_acquire)) return;
    static std::vector<uint64_t> taken(PAGE_WORDS);
    bool any = false;
    const bool reset = ++takes_since_reset >= HOT_RESET;
    if (reset) takes_since_reset = 0;
    for (size_t w = 0; w < PAGE_WORDS; w++) {
        const uint64_t live = committed[w].load(std::memory_order_acquire);
        const uint64_t faulted = written[w].exchange(0, std::memory_order_acq_rel) & live;
        // a hot page is writable: it may have been written without a fault
        uint64_t bits = faulted | (hot[w] & live);
        // pages that stay writable: hot ones, and those faulted in this take and the last one
        const uint64_t keep = reset ? 0 : (hot[w] | (faulted & faulted_last[w])) & live;
        faulted_last[w] = faulted;
        hot[w] = keep;
        taken[w] = bits & ~keep; // made read-only again
        any |= taken[w] != 0;
        while (bits) {
            out.push_back(uint32_t(w * 64 + size_t(std::countr_zero(bits))));
            bits &= bits - 1;
        }
    }
    if (any && !protect_committed(false, taken.data())) {
        // could not protect them again (too many mappings?): stop, the caller compares everything
        protect_committed(true);
        tracking_on.store(false, std::memory_order_release);
        LOG("memory: write tracking stopped (page protection refused)");
    }
}

void before_host_write(uint32_t addr, uint32_t size) {
    if (!size || !tracking_on.load(std::memory_order_acquire)) return;
    std::lock_guard lk(mem_lock);
    if (!tracking_on.load(std::memory_order_acquire)) return;
    const uint64_t end = std::min<uint64_t>(uint64_t(addr) + size, SPACE);
    for (uint64_t a = page_down(addr); a < end; a += PAGE) {
        if (!is_committed(uint32_t(a))) continue;
        mark_written(size_t(a / PAGE));
        protect(uint32_t(a), PAGE, true);
    }
}

} // namespace mem

namespace mem {

bool watch_on() { return watch_count > 0; }
void set_watch_describer(bool (*describe)(uintptr_t host_pc, char *buf, size_t size)) { watch_describe = describe; }

bool watch_fault(const void *host, void *ucontext) {
#ifdef NTR_WATCH_SUPPORTED
    if (!watch_count || !recomp_mem) return false;
    uint32_t addr;
    if (!guest_address(host, &addr) || !is_committed(addr)) return false;
    const uint32_t page = page_down(addr);
    const int prot = watch_prot(page);
    if (prot < 0) return false;
    auto *uc = static_cast<ucontext_t *>(ucontext);
    WatchPending *slot = !watch_pending[0].active ? &watch_pending[0] : &watch_pending[1];
    if (slot->active) return false; // a third page in one instruction: not ours to handle
    const bool is_write = (uc->uc_mcontext.gregs[REG_ERR] & 2) != 0;
    mprotect(recomp_mem + page, PAGE, PROT_READ | PROT_WRITE);
    slot->active = true;
    slot->page = page;
    slot->addr = addr;
    slot->log_after = false;
    if (const WatchRange *r = watch_find(addr); r && (is_write ? r->writes : r->reads)) {
        const void *pc = reinterpret_cast<const void *>(uc->uc_mcontext.gregs[REG_RIP]);
        if (!watch_describe || !watch_describe(uintptr_t(pc), slot->where, sizeof slot->where))
            std::snprintf(slot->where, sizeof slot->where, "host %p", pc);
        uint32_t aligned = addr & ~3u, value;
        std::memcpy(&value, recomp_mem + aligned, 4);
        if (is_write) {
            slot->before = value;
            slot->log_after = true;
        } else {
            char buf[256];
            const int n = std::snprintf(buf, sizeof buf, "[watch] %ld R %08x [%08x]=%08x %s\n", watch_ms(), addr,
                                        aligned, value, slot->where);
            watch_write(buf, n);
        }
    }
    uc->uc_mcontext.gregs[REG_EFL] |= 0x100; // the trap flag: SIGTRAP after this one instruction
    return true;
#else
    (void)host, (void)ucontext;
    return false;
#endif
}

bool watch_trap(void *ucontext) {
#ifdef NTR_WATCH_SUPPORTED
    if (!watch_pending[0].active) return false;
    for (WatchPending &p : watch_pending) {
        if (!p.active) continue;
        if (p.log_after) {
            const uint32_t aligned = p.addr & ~3u;
            uint32_t value;
            std::memcpy(&value, recomp_mem + aligned, 4);
            char buf[256];
            const int n = std::snprintf(buf, sizeof buf, "[watch] %ld W %08x [%08x]=%08x->%08x %s\n", watch_ms(),
                                        p.addr, aligned, p.before, value, p.where);
            watch_write(buf, n);
        }
        const int prot = watch_prot(p.page);
        if (prot >= 0 && is_committed(p.page)) mprotect(recomp_mem + p.page, PAGE, prot);
        p.active = false;
    }
    static_cast<ucontext_t *>(ucontext)->uc_mcontext.gregs[REG_EFL] &= ~0x100LL;
    return true;
#else
    (void)ucontext;
    return false;
#endif
}

} // namespace mem
