// The limit on the command buffers the GPU has not finished (video/gpu/in_flight.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/gpu/in_flight.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

int main() {
    using namespace pica::gpu;
    CHECK(in_flight_limit("llvmpipe (LLVM 20.1.2, 256 bits)") == kInFlightSoftware);
    CHECK(in_flight_limit("NVIDIA GeForce RTX 3060") == kInFlight);
    CHECK(in_flight_limit(nullptr) == kInFlight);
    CHECK(kInFlightSoftware > 0 && kInFlightSoftware < kInFlight);

    std::set<int> finished;
    std::vector<int> waited, released;
    const auto done = [&](int f) { return finished.count(f) != 0; };
    const auto wait = [&](int f) { waited.push_back(f), finished.insert(f); };
    const auto release = [&](int f) {
        CHECK(finished.count(f)); // never given back while the GPU has it
        released.push_back(f);
    };

    // a GPU that finishes nothing by itself: the limit holds, the oldest first
    InFlight<int> q;
    q.limit = 3;
    size_t most = 0;
    for (int f = 1; f <= 100; f++) {
        const bool had_to = q.add(f, done, wait, release);
        CHECK(had_to == (f > 3));
        most = std::max(most, q.size());
    }
    CHECK(most == 3);
    CHECK(waited.size() == 97 && released.size() == 97);
    CHECK(std::is_sorted(released.begin(), released.end()) && released.front() == 1);

    // one that keeps up: no wait, nothing kept
    waited.clear();
    for (int f = 101; f <= 200; f++) {
        for (int g = 98; g < f; g++) finished.insert(g);
        CHECK(!q.add(f, done, wait, release));
        CHECK(q.size() == 1);
    }
    CHECK(waited.empty());

    // a submission that gave no fence is not counted
    CHECK(!q.add(0, done, wait, release));
    CHECK(q.size() == 1);

    // the end: everything waited for and given back, once
    CHECK(q.drain(0, wait, release));
    CHECK(q.size() == 0 && released.size() == 200);
    CHECK(std::set<int>(released.begin(), released.end()).size() == 200);
    CHECK(!q.drain(0, wait, release));
    std::printf("test_gpu_in_flight: all checks passed\n");
    return 0;
}
