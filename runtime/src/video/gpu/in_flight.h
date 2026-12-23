#pragma once
// The command buffers given to the GPU and not finished yet, oldest first, and how many there may be.
//
// SDL keeps, for each one, its own descriptor sets and uniform buffers, and never gives them back: it
// reuses them. Without a limit, a GPU that falls behind (a hitch, a slow card, Vulkan on the CPU) had
// dozens waiting, and each set of them grew to the largest list drawn. On Mesa's software Vulkan, where
// a descriptor set is a memory mapping, the process ran out of mappings within minutes.
//
// Header-only and SDL-independent, for the unit test.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <cstddef>
#include <cstring>
#include <deque>

namespace pica::gpu {

// A frame of the game is four to eight command buffers (its lists, clears and copies to the screens): a
// GPU that keeps up never reaches the limit, one that doesn't is two or three frames late at most.
inline constexpr size_t kInFlight = 16;
// Vulkan on the CPU: nothing is gained by running ahead of it, and each one costs thousands of mappings.
inline constexpr size_t kInFlightSoftware = 3;

inline size_t in_flight_limit(const char *device_name) {
    return device_name && std::strstr(device_name, "llvmpipe") ? kInFlightSoftware : kInFlight;
}

template <class Fence> class InFlight {
public:
    size_t limit = kInFlight;

    // One more, just submitted (null: the submission gave no fence). `done(fence)` tells if it finished,
    // `wait(fence)` returns once it did, `release(fence)` gives it back. True when it had to wait.
    template <class Done, class Wait, class Release> bool add(Fence fence, Done done, Wait wait, Release release) {
        if (fence) fences_.push_back(fence);
        while (!fences_.empty() && done(fences_.front())) pop(release);
        return drain(limit, wait, release);
    }

    // Waits until at most `most` are left.
    template <class Wait, class Release> bool drain(size_t most, Wait wait, Release release) {
        const bool waits = fences_.size() > most;
        while (fences_.size() > most) {
            wait(fences_.front());
            pop(release);
        }
        return waits;
    }

    size_t size() const { return fences_.size(); }

private:
    template <class Release> void pop(Release release) {
        release(fences_.front());
        fences_.pop_front();
    }
    std::deque<Fence> fences_;
};

} // namespace pica::gpu
