#pragma once
#include <cstdint>
#include <vector>

// The guest's 32-bit address space: 4 GiB reserved up front at recomp_mem, with pages
// committed only where the 3DS would have memory mapped, so stray accesses fault.
namespace mem {

constexpr uint32_t PAGE = 0x1000;

// 3DS application address map
constexpr uint32_t CODE_BASE = 0x00100000;
constexpr uint32_t HEAP_BASE = 0x08000000;
constexpr uint32_t STACK_TOP = 0x10000000;
constexpr uint32_t LINEAR_BASE = 0x14000000; // FCRAM linear heap (old 3DS mapping)
constexpr uint32_t LINEAR_SIZE = 0x04000000; // 64 MiB (ends right before shared font at 0x18000000)
constexpr uint32_t VRAM_BASE = 0x1F000000;
constexpr uint32_t VRAM_SIZE = 0x00600000;
constexpr uint32_t CONFIG_PAGE = 0x1FF80000; // kernel config memory (read-only to apps)
constexpr uint32_t SHARED_PAGE = 0x1FF81000;
constexpr uint32_t TLS_BASE = 0x1FF82000; // 0x200 bytes per thread

void init();
// commits [addr, addr+size) read/write, zero-filled; page-aligned
void commit(uint32_t addr, uint32_t size);
void decommit(uint32_t addr, uint32_t size);
bool is_committed(uint32_t addr);

uint8_t *ptr(uint32_t addr);
uint32_t read32(uint32_t addr);
void write32(uint32_t addr, uint32_t value);

// guest address of a host pointer into guest memory, for fault reporting; false if outside
bool guest_address(const void *host, uint32_t *out);

// The committed page numbers (addr / PAGE), ascending, into `out`.
void committed_pages(std::vector<uint32_t> &out);

// Write tracking, for rewind: committed pages are made read-only and the first write to one
// (a fault) marks it written and makes it writable again, so a capture only looks at the pages
// written since the last one instead of comparing all of guest memory.
// - The fault handlers call on_write_fault first (true: handled, resume the write). They tell
//   memory that they do with write_faults_handled(); tracking never starts before.
// - start_tracking: false where it can't (no fault handler, host pages other than PAGE).
// - take_written: the pages written since the last call (or since start), ascending; they are
//   made read-only again, except hot pages (faulted in two takes in a row), which stay writable
//   and are listed at every take until the hot set is dropped (every 32 takes).
// - write_fault_count: the faults handled so far (a statistic).
// - before_host_write: before the host OS writes into guest memory itself (a file read straight
//   into a guest buffer), which can't fault the way a store does.
void write_faults_handled();
bool on_write_fault(const void *host);
bool start_tracking();
void stop_tracking();
bool tracking();
void take_written(std::vector<uint32_t> &out);
uint64_t write_fault_count();
void before_host_write(uint32_t addr, uint32_t size);

inline uint32_t page_down(uint32_t a) { return a & ~(PAGE - 1); }
inline uint64_t page_up(uint64_t a) {
    if (a > UINT64_MAX - (PAGE - 1)) return UINT64_MAX & ~uint64_t(PAGE - 1);
    return (a + PAGE - 1) & ~uint64_t(PAGE - 1);
}

} // namespace mem
