#include "kernel/linear_alloc.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

constexpr uint32_t kBase = 0x14000000u;
constexpr uint32_t kCapacity = 0x04000000u; // 64 MiB (ends right before shared font at 0x18000000)
constexpr uint32_t kSharedFont = 0x18000000u;
constexpr uint32_t kPage = 0x1000u;

void test_sequential_and_bounds() {
    kernel::LinearAllocator alloc(kBase, kCapacity, kPage);
    CHECK(alloc.used() == 0);
    CHECK(alloc.free_bytes() == kCapacity);
    CHECK(alloc.free_block_count() == 1);

    // Zero size is rejected.
    CHECK(!alloc.alloc(0).has_value());

    // Sequential allocations start at LINEAR_BASE and round up to page granularity.
    auto a = alloc.alloc(0x1234);
    CHECK(a.has_value() && *a == kBase);
    CHECK(alloc.used() == 0x2000u);

    auto b = alloc.alloc(0x01000000u); // 16 MiB
    CHECK(b.has_value() && *b == kBase + 0x2000u);
    CHECK(alloc.used() == 0x01002000u);

    // Request exceeding remaining space fails instead of overflowing into shared font at 0x18000000.
    auto too_big = alloc.alloc(kCapacity);
    CHECK(!too_big.has_value());
    CHECK(alloc.used() == 0x01002000u);

    // Fill the exact remaining space up to 0x18000000.
    const uint32_t rem = alloc.free_bytes();
    auto c = alloc.alloc(rem);
    CHECK(c.has_value() && *c == kBase + 0x01002000u);
    CHECK(*c + rem == kSharedFont);
    CHECK(alloc.used() == kCapacity);
    CHECK(alloc.free_bytes() == 0);
    CHECK(alloc.free_block_count() == 0);

    // Any further allocation returns nullopt (never collides with 0x18000000).
    CHECK(!alloc.alloc(kPage).has_value());
}

void test_free_reuse_and_coalescing() {
    kernel::LinearAllocator alloc(kBase, kCapacity, kPage);
    constexpr uint32_t kBlock = 0x01000000u; // 16 MiB

    auto b0 = alloc.alloc(kBlock);
    auto b1 = alloc.alloc(kBlock);
    auto b2 = alloc.alloc(kBlock);
    auto b3 = alloc.alloc(kBlock);
    CHECK(b0 && b1 && b2 && b3);
    CHECK(*b0 == kBase && *b1 == kBase + kBlock && *b2 == kBase + 2 * kBlock && *b3 == kBase + 3 * kBlock);
    CHECK(alloc.free_bytes() == 0);

    // Free b0 and b2 (non-adjacent -> 2 free blocks).
    CHECK(alloc.free(*b0, kBlock) == kBlock);
    CHECK(alloc.free(*b2, kBlock) == kBlock);
    CHECK(alloc.free_block_count() == 2);
    CHECK(alloc.used() == 2 * kBlock);

    // Free b1 between b0 and b2 -> 3-way coalesce into one 48 MiB block!
    CHECK(alloc.free(*b1, kBlock) == kBlock);
    CHECK(alloc.free_block_count() == 1);
    CHECK(alloc.largest_free_block() == 3 * kBlock);
    CHECK(alloc.used() == kBlock);

    // Allocate 32 MiB from the coalesced block -> reuses kBase.
    auto big = alloc.alloc(2 * kBlock);
    CHECK(big.has_value() && *big == kBase);
    CHECK(alloc.used() == 3 * kBlock);

    // Free remaining allocations -> restores full 64 MiB in 1 block.
    CHECK(alloc.free(*big, 2 * kBlock) == 2 * kBlock);
    CHECK(alloc.free(*b3, kBlock) == kBlock);
    CHECK(alloc.used() == 0);
    CHECK(alloc.free_block_count() == 1);
    CHECK(alloc.largest_free_block() == kCapacity);
}

void test_partial_free_and_double_free() {
    kernel::LinearAllocator alloc(kBase, kCapacity, kPage);
    auto a = alloc.alloc(0x10000u); // 64 KiB at 0x14000000
    CHECK(a.has_value() && *a == kBase);

    // Free a 16 KiB hole in the middle [0x14004000, 0x14008000).
    CHECK(alloc.free(kBase + 0x4000u, 0x4000u) == 0x4000u);
    CHECK(alloc.used() == 0xC000u);

    // Double-free of the same middle hole is a safe no-op.
    CHECK(alloc.free(kBase + 0x4000u, 0x4000u) == 0u);
    CHECK(alloc.used() == 0xC000u);

    // Freeing the entire original 64 KiB range frees only the remaining 48 KiB and coalesces cleanly.
    CHECK(alloc.free(kBase, 0x10000u) == 0xC000u);
    CHECK(alloc.used() == 0u);
    CHECK(alloc.free_block_count() == 1);
    CHECK(alloc.largest_free_block() == kCapacity);

    // Out-of-bounds free does not corrupt state.
    CHECK(alloc.free(kSharedFont, 0x10000u) == 0u);
    CHECK(alloc.free(0x08000000u, 0x10000u) == 0u);
    CHECK(alloc.used() == 0u);
}

void test_alloc_at() {
    kernel::LinearAllocator alloc(kBase, kCapacity, kPage);
    // Reserve a slice in the middle explicitly.
    CHECK(alloc.alloc_at(kBase + 0x100000u, 0x20000u));
    CHECK(alloc.used() == 0x20000u);
    CHECK(alloc.free_block_count() == 2);

    // Overlapping alloc_at must fail.
    CHECK(!alloc.alloc_at(kBase + 0x110000u, 0x20000u));
    CHECK(!alloc.alloc_at(kBase + 0x0F0000u, 0x20000u));
    // Misaligned or out-of-bounds alloc_at must fail.
    CHECK(!alloc.alloc_at(kBase + 0x123u, 0x1000u));
    CHECK(!alloc.alloc_at(kSharedFont, 0x1000u));

    // Normal alloc fits in the lower free region before 0x14100000.
    auto lo = alloc.alloc(0x100000u);
    CHECK(lo.has_value() && *lo == kBase);
    CHECK(alloc.free_block_count() == 1);

    // Free both and verify complete coalesce.
    CHECK(alloc.free(*lo, 0x100000u) == 0x100000u);
    CHECK(alloc.free(kBase + 0x100000u, 0x20000u) == 0x20000u);
    CHECK(alloc.used() == 0);
    CHECK(alloc.free_block_count() == 1);
}

void test_long_session_churn_exceeds_64mib() {
    kernel::LinearAllocator alloc(kBase, kCapacity, kPage);
    // Simulate > 512 MiB of cumulative linear allocations (> 8x the 64 MiB limit).
    uint64_t cumulative = 0;
    std::vector<std::pair<uint32_t, uint32_t>> live;
    uint32_t rng = 0x12345678u;
    for (int step = 0; step < 2000; step++) {
        rng = rng * 1664525u + 1013904223u;
        const uint32_t sz = ((rng >> 16) % 256u + 1u) * kPage; // 4 KiB .. 1 MiB
        while (alloc.largest_free_block() < sz && !live.empty()) {
            const size_t idx = (rng >> 8) % live.size();
            CHECK(alloc.free(live[idx].first, live[idx].second) == live[idx].second);
            live.erase(live.begin() + std::ptrdiff_t(idx));
        }
        auto p = alloc.alloc(sz);
        CHECK(p.has_value());
        CHECK(*p >= kBase && uint64_t(*p) + sz <= kSharedFont);
        live.push_back({*p, sz});
        cumulative += sz;
    }
    CHECK(cumulative > 512ull * 1024u * 1024u);
    for (auto &[addr, sz] : live) CHECK(alloc.free(addr, sz) == sz);
    CHECK(alloc.used() == 0);
    CHECK(alloc.free_block_count() == 1);
    CHECK(alloc.largest_free_block() == kCapacity);
}

void test_erase_region_range() {
    struct Region {
        uint32_t size;
        uint32_t perm;
        uint32_t state;
    };
    std::map<uint32_t, Region> regions;
    regions[kBase] = {0x30000u, 3u, 6u};

    // Split middle: [0x14010000, 0x14020000) removed -> leaves prefix and suffix.
    kernel::erase_region_range(regions, kBase + 0x10000u, 0x10000u);
    CHECK(regions.size() == 2);
    CHECK(regions[kBase].size == 0x10000u && regions[kBase].perm == 3u && regions[kBase].state == 6u);
    CHECK(regions[kBase + 0x20000u].size == 0x10000u && regions[kBase + 0x20000u].state == 6u);

    // Trim prefix of second region and suffix of first region across gap.
    kernel::erase_region_range(regions, kBase + 0x8000u, 0x1C000u);
    CHECK(regions.size() == 2);
    CHECK(regions[kBase].size == 0x8000u);
    CHECK(regions[kBase + 0x24000u].size == 0xC000u);

    // Erase everything remaining in one span.
    kernel::erase_region_range(regions, kBase, 0x30000u);
    CHECK(regions.empty());
}

} // namespace

int main() {
    test_sequential_and_bounds();
    test_free_reuse_and_coalescing();
    test_partial_free_and_double_free();
    test_alloc_at();
    test_long_session_churn_exceeds_64mib();
    test_erase_region_range();
    std::printf("test_linear_alloc: ok\n");
    return 0;
}
