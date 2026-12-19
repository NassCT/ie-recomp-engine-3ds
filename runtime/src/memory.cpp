#include "memory.h"

#include "log.h"
#include "recomp.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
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

} // namespace mem
