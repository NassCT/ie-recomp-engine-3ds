// How much memory the rewind may take: 256 MB, and less while the PC is short of it, so that a small PC or a phone does
// not start to swap, or end the game, for a few more seconds to go back. Header-only, so that a test can check it alone.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rewind_memory {

constexpr size_t kMegabyte = size_t(1) << 20;
constexpr size_t kFull = 256 * kMegabyte, kLeast = 32 * kMegabyte;
constexpr uint64_t kShort = 400 * uint64_t(kMegabyte);  // less than this left: the rewind gives back what is missing
constexpr uint64_t kPlenty = 700 * uint64_t(kMegabyte); // more than this: it grows again, by kGrowth at a time
constexpr size_t kGrowth = 32 * kMegabyte;
// The game waits while states are dropped: so many at each capture, and no more.
constexpr size_t kDropsAtOnce = 16;
constexpr size_t kGiveBack = 32 * kMegabyte;

// The next budget, from the one now, what the kept states take and the memory the PC has left (0: not known).
// `full`: the most it may be.
inline size_t budget(size_t now, size_t used, uint64_t left, size_t full = kFull) {
    const size_t least = std::min(kLeast, full);
    if (!left) return now;
    if (left < kShort) {
        const uint64_t missing = kShort - left;
        const size_t fits = used > missing ? size_t(used - missing) : 0;
        return std::min(now, std::max(least, fits));
    }
    if (left > kPlenty && now < full) return std::min(full, now + kGrowth);
    return now;
}

// The memory the system can still give without swapping, 0 where it does not say.
inline uint64_t available() {
#if defined(_WIN32)
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof status;
    return GlobalMemoryStatusEx(&status) ? uint64_t(status.ullAvailPhys) : 0;
#elif defined(__linux__)
    static const char *const path = std::getenv("NTR_MEMINFO") ? std::getenv("NTR_MEMINFO") : "/proc/meminfo"; // another file: for the tests
    std::FILE *f = std::fopen(path, "r");
    if (!f) return 0;
    char line[128];
    unsigned long long kilobytes = 0;
    while (std::fgets(line, sizeof line, f))
        if (std::sscanf(line, "MemAvailable: %llu", &kilobytes) == 1) break;
    std::fclose(f);
    return uint64_t(kilobytes) * 1024;
#else
    return 0;
#endif
}

} // namespace rewind_memory
