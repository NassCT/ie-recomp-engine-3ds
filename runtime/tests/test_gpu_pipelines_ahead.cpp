// The pipelines made ahead of the game (video/gpu/pipelines_ahead.h), with numbers for pipelines.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/gpu/pipelines_ahead.h"

#include <atomic>
#include <cstdio>
#include <iterator>
#include <set>
#include <vector>

using namespace pica::gpu;

namespace {

int failures = 0;
void check(bool ok, const char *what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    failures++;
}

PipelineKey key(uint32_t n) {
    PipelineKey k;
    k.blend_cfg = n;
    return k;
}

// `make` stops at the first key until it is let go
struct Gate {
    std::mutex lock;
    std::condition_variable changed;
    bool inside = false, open = false;
    std::atomic<int> made{0};
    int make(const PipelineKey &k) {
        std::unique_lock lk(lock);
        inside = true, changed.notify_all();
        changed.wait(lk, [&] { return open; });
        made++;
        return int(k.blend_cfg);
    }
    void wait_inside() {
        std::unique_lock lk(lock);
        changed.wait(lk, [&] { return inside; });
    }
    void let_go() {
        std::lock_guard lk(lock);
        open = true, changed.notify_all();
    }
};

} // namespace

int main() {
    const std::vector<PipelineKey> keys = {key(1), key(2), key(3)};
    {
        Gate gate;
        PipelinesAhead<int> ahead;
        check(ahead.take(key(1)) == 0, "nothing before it starts");
        ahead.start(keys, [&](const PipelineKey &k) { return gate.make(k); });
        gate.wait_inside(); // the first is being made
        check(ahead.take(key(2)) == 0, "one whose turn has not come is left to the caller");
        check(ahead.take(key(9)) == 0, "so is one that is not in the list");
        std::thread later([&] { gate.let_go(); });
        check(ahead.take(key(1)) == 1, "the one being made is waited for");
        later.join();
        std::set<int> left;
        ahead.stop([&](int p) { left.insert(p); });
        check(!left.contains(1) && !left.contains(2), "one that was taken is not given back, nor made twice");
        check(gate.made == 1 + int(left.size()), "each is made once");
        check(ahead.take(key(3)) == 0, "nothing once it stopped");
    }
    {
        PipelinesAhead<int> ahead;
        std::atomic<int> begun{0};
        ahead.start(keys, [&](const PipelineKey &k) {
            begun++;
            return k.blend_cfg == 2 ? 0 : int(k.blend_cfg);
        });
        while (begun < 3) std::this_thread::yield(); // (asked for before its turn, one is left out)
        check(ahead.take(key(3)) == 3, "the last one");
        check(ahead.take(key(2)) == 0, "one that failed is left to the caller");
        check(ahead.take(key(1)) == 1 && ahead.take(key(1)) == 0, "given once");
        ahead.stop([](int) {});
    }
    std::set<uint64_t> seen;
    for (const PipelineKey &k : kForeseenPipelines) {
        check(k.color_mask <= 15 && k.frag_variant <= 2, "a key of the list is one the renderer can ask for");
        check(k.blend || !k.blend_cfg, "without blending, no factors: the renderer never asks for that one");
        check(k.has_depth || (!k.depth_test && !k.depth_write && !k.stencil), "without depth, no tests of it");
        seen.insert(PipelineKeyHash{}(k));
    }
    check(seen.size() == std::size(kForeseenPipelines), "no pipeline twice in the list");
    if (!failures) std::printf("pipelines ahead: ok\n");
    return failures != 0;
}
