#pragma once
// Page-granular coalescing free-list allocator for the 3DS linear heap ([0x14000000, 0x18000000),
// 64 MiB). Reuses freed linear ranges safely and enforces a hard upper bound so cumulative
// allocations can never overflow into the shared font mapping at 0x18000000.
//
// Pure header with zero OS/SDL dependencies, tested standalone by runtime/tests/test_linear_alloc.cpp.

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>

namespace kernel {

class LinearAllocator {
public:
    explicit LinearAllocator(uint32_t base = 0x14000000u, uint32_t capacity = 0x04000000u,
                             uint32_t page_size = 0x1000u)
        : base_(base), capacity_(capacity), page_size_(page_size ? page_size : 0x1000u) {
        reset();
    }

    void reset() {
        free_blocks_.clear();
        if (capacity_ > 0) free_blocks_[base_] = capacity_;
        used_ = 0;
    }

    uint32_t base() const { return base_; }
    uint32_t capacity() const { return capacity_; }
    uint64_t end() const { return uint64_t(base_) + capacity_; }
    uint32_t page_size() const { return page_size_; }
    uint32_t used() const { return used_; }
    uint32_t free_bytes() const { return capacity_ - used_; }
    size_t free_block_count() const { return free_blocks_.size(); }

    uint32_t largest_free_block() const {
        uint32_t best = 0;
        for (const auto &[addr, sz] : free_blocks_) best = std::max(best, sz);
        return best;
    }

    bool contains(uint32_t addr, uint32_t size) const {
        const uint64_t s = addr;
        const uint64_t e = s + size;
        return s >= base_ && e <= end();
    }

    // Allocates `size` bytes (rounded up to page_size_) from the lowest-address fitting free block.
    // Returns std::nullopt when size == 0 or no contiguous free range fits within the 64 MiB arena.
    std::optional<uint32_t> alloc(uint32_t size) {
        if (size == 0) return std::nullopt;
        const uint64_t aligned = align_up(size);
        if (aligned == 0 || aligned > capacity_) return std::nullopt;
        const uint32_t need = uint32_t(aligned);
        for (auto it = free_blocks_.begin(); it != free_blocks_.end(); ++it) {
            if (it->second < need) continue;
            const uint32_t addr = it->first;
            const uint32_t rem = it->second - need;
            free_blocks_.erase(it);
            if (rem > 0) free_blocks_[addr + need] = rem;
            used_ += need;
            return addr;
        }
        return std::nullopt;
    }

    // Reserves an exact page-aligned range [addr, addr + size) if it lies completely inside a free
    // block. Returns false on misalignment, out-of-bounds, or overlap with an active allocation.
    bool alloc_at(uint32_t addr, uint32_t size) {
        if (size == 0 || (addr % page_size_) != 0 || (size % page_size_) != 0 || !contains(addr, size))
            return false;
        auto it = free_blocks_.upper_bound(addr);
        if (it == free_blocks_.begin()) return false;
        --it;
        const uint32_t blk_start = it->first;
        const uint64_t blk_end = uint64_t(blk_start) + it->second;
        const uint64_t req_end = uint64_t(addr) + size;
        if (blk_start > addr || req_end > blk_end) return false;
        free_blocks_.erase(it);
        if (addr > blk_start) free_blocks_[blk_start] = addr - blk_start;
        if (req_end < blk_end) free_blocks_[uint32_t(req_end)] = uint32_t(blk_end - req_end);
        used_ += size;
        return true;
    }

    // Frees [addr, addr + size), coalescing with adjacent free blocks and ignoring already-free
    // pages so partial frees and idempotent double-frees cannot corrupt accounting.
    // Returns the exact number of previously allocated bytes reclaimed.
    uint32_t free(uint32_t addr, uint32_t size) {
        if (size == 0 || (addr % page_size_) != 0 || (size % page_size_) != 0) return 0;
        const uint64_t s = std::max<uint64_t>(addr, base_);
        const uint64_t e = std::min<uint64_t>(uint64_t(addr) + size, end());
        if (s >= e) return 0;

        auto it = free_blocks_.upper_bound(uint32_t(s));
        if (it != free_blocks_.begin()) {
            auto prev = std::prev(it);
            if (uint64_t(prev->first) + prev->second >= s) it = prev;
        }

        uint64_t merged_start = s;
        uint64_t merged_end = e;
        uint64_t already_free = 0;

        while (it != free_blocks_.end() && uint64_t(it->first) <= e) {
            const uint64_t bs = it->first;
            const uint64_t be = bs + it->second;
            const uint64_t ov_s = std::max(s, bs);
            const uint64_t ov_e = std::min(e, be);
            if (ov_e > ov_s) already_free += (ov_e - ov_s);
            merged_start = std::min(merged_start, bs);
            merged_end = std::max(merged_end, be);
            it = free_blocks_.erase(it);
        }

        free_blocks_[uint32_t(merged_start)] = uint32_t(merged_end - merged_start);
        const uint32_t freed = uint32_t((e - s) - already_free);
        used_ -= freed;
        return freed;
    }

    // for savestates: the free blocks and the bytes in use, read and written back as they are
    std::map<uint32_t, uint32_t> &free_blocks() { return free_blocks_; }
    uint32_t &used_bytes() { return used_; }

private:
    uint64_t align_up(uint64_t v) const {
        return (v + page_size_ - 1) & ~uint64_t(page_size_ - 1);
    }

    uint32_t base_;
    uint32_t capacity_;
    uint32_t page_size_;
    uint32_t used_ = 0;
    std::map<uint32_t, uint32_t> free_blocks_;
};

// Removes [addr, addr + size) from a map of non-overlapping [base -> Region{size, ...}], splitting
// any partially overlapped region cleanly into its surviving prefix and/or suffix.
template <typename Region>
void erase_region_range(std::map<uint32_t, Region> &regions, uint32_t addr, uint32_t size) {
    if (size == 0) return;
    const uint64_t s = addr;
    const uint64_t e = s + size;

    auto it = regions.upper_bound(addr);
    if (it != regions.begin()) {
        auto prev = std::prev(it);
        if (uint64_t(prev->first) + prev->second.size > s) it = prev;
    }

    while (it != regions.end() && uint64_t(it->first) < e) {
        const uint32_t rs = it->first;
        const uint64_t re = uint64_t(rs) + it->second.size;
        Region orig = it->second;
        it = regions.erase(it);

        if (rs < s) {
            Region left = orig;
            left.size = uint32_t(s - rs);
            regions[rs] = left;
        }
        if (re > e) {
            Region right = orig;
            right.size = uint32_t(re - e);
            regions[uint32_t(e)] = right;
        }
    }
}

} // namespace kernel
