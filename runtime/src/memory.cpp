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
#endif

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

void mark_written(size_t page) { written[page / 64].fetch_or(uint64_t(1) << (page % 64), std::memory_order_acq_rel); }

// sets the protection of [addr, addr+size), committed pages only
bool protect(uint32_t addr, uint32_t size, bool writable) {
#ifdef _WIN32
    DWORD old = 0;
    return VirtualProtect(recomp_mem + addr, size, writable ? PAGE_READWRITE : PAGE_READONLY, &old) != 0;
#else
    return mprotect(recomp_mem + addr, size, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0;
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
    return size_t(sysconf(_SC_PAGESIZE));
#endif
}

void check_range(uint32_t addr, uint32_t size) {
    if (addr % PAGE || size % PAGE || uint64_t(addr) + size > SPACE)
        fatal("bad memory range %08x+%08x", addr, size);
}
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
    recomp_mem = static_cast<uint8_t *>(p);
    committed = std::move(table);
}

void commit(uint32_t addr, uint32_t size) {
    std::lock_guard lk(mem_lock);
    if (!recomp_mem || !committed) fatal("guest memory not initialized");
    check_range(addr, size);
    if (!size) return;
#ifdef _WIN32
    if (!VirtualAlloc(recomp_mem + addr, size, MEM_COMMIT, PAGE_READWRITE))
#else
    if (mprotect(recomp_mem + addr, size, PROT_READ | PROT_WRITE) != 0)
#endif
        fatal("could not commit guest memory %08x+%08x", addr, size);
    for (uint64_t a = addr; a < uint64_t(addr) + size; a += PAGE) {
        size_t page = size_t(a / PAGE);
        committed[page / 64].fetch_or(uint64_t(1) << (page % 64), std::memory_order_release);
        if (tracking_on.load(std::memory_order_acquire)) mark_written(page); // writable, untracked
    }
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
    // drop the pages (so recommit is zero-filled), then make them inaccessible
    void *r = mmap(recomp_mem + addr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED | MAP_NORESERVE, -1, 0);
    if (r == MAP_FAILED || r != recomp_mem + addr) fatal("could not decommit guest memory %08x+%08x", addr, size);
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
    mark_written(addr / PAGE);
    write_faults.fetch_add(1, std::memory_order_relaxed);
    return protect(page_down(addr), PAGE, true);
}

bool start_tracking() {
    std::lock_guard lk(mem_lock);
    if (tracking_on.load(std::memory_order_acquire)) return true;
    if (!recomp_mem || !committed || !faults_handled.load(std::memory_order_acquire) || host_page_size() != PAGE)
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
