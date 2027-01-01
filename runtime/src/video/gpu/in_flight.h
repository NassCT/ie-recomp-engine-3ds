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
#include <utility>

namespace pica::gpu {

// A frame of the game is four to eight command buffers (its lists, clears and copies to the screens): a
// GPU that keeps up never reaches the limit, one that doesn't is two or three frames late at most.
inline constexpr size_t kInFlight = 16;
// Vulkan on the CPU: nothing is gained by running ahead of it, and each one costs thousands of mappings.
inline constexpr size_t kInFlightSoftware = 2;

// The textures made and not ready yet, over which the GPU is waited for. SDL's Vulkan gives it a command buffer
// of its own for each new texture, without a fence for us, so the limit above does not see them: a new place
// makes a hundred at once, and every one of them kept its descriptor sets for good (550 MB in two hours on
// Mesa's software Vulkan). Finished ones count as well, as many again: with a window, SDL takes them back only
// with the window's own picture, or when a fence is waited for.
inline constexpr size_t kTextures = 32;
inline constexpr size_t kTexturesSoftware = 4;

inline size_t in_flight_limit(const char *device_name) {
    return device_name && std::strstr(device_name, "llvmpipe") ? kInFlightSoftware : kInFlight;
}
inline size_t textures_limit(size_t in_flight) { return in_flight <= kInFlightSoftware ? kTexturesSoftware : kTextures; }

template <class Fence> class InFlight {
public:
    size_t limit = kInFlight;
    size_t finished_limit = kTextures; // the command buffers finished that SDL may still hold

    // One more, just submitted (null: the submission gave no fence). `done(fence)` tells if it finished,
    // `wait(fence)` returns once it did, and SDL takes back all that is finished; `release(fence)` gives it
    // back. True when it had to wait.
    template <class Done, class Wait, class Release> bool add(Fence fence, Done done, Wait wait, Release release) {
        if (fence) fences_.push_back({fence, std::exchange(textures_, 0)});
        while (!fences_.empty() && done(fences_.front().fence)) {
            finished_ += 1 + fences_.front().textures;
            if (finished_ >= finished_limit) wait(fences_.front().fence), finished_ = 0; // returns at once
            pop(release);
        }
        return drain(limit, wait, release);
    }

    // Waits until at most `most` are left.
    template <class Wait, class Release> bool drain(size_t most, Wait wait, Release release) {
        const bool waits = fences_.size() > most;
        while (fences_.size() > most) {
            wait(fences_.front().fence), finished_ = 0;
            pop(release);
        }
        return waits;
    }

    size_t size() const { return fences_.size(); }

    // One more texture made: those before a fence are ready when it is.
    void made_texture() { ++textures_; }
    // The textures that may not be ready.
    size_t textures() const {
        size_t n = textures_;
        for (const Entry &e : fences_) n += e.textures;
        return n;
    }

private:
    struct Entry {
        Fence fence;
        size_t textures; // made since the fence before it
    };
    template <class Release> void pop(Release release) {
        release(fences_.front().fence);
        fences_.pop_front();
    }
    std::deque<Entry> fences_;
    size_t textures_ = 0; // made since the last fence
    size_t finished_ = 0; // since SDL last took them back
};

} // namespace pica::gpu
