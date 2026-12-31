#pragma once
// The pipelines the game is known to ask for (blending, depth, stencil, shader), made by a thread of their own from the
// start. A driver compiles the shader again for each: tens of milliseconds, and the game stood still, its sound too, when
// one was made as something was drawn that way for the first time. SDL has no cache of them.
//
// A pipeline that is not in the list, or whose turn has not come, is made by the one who needs it, as before.
// Header-only and SDL-independent, for the unit test. YW2_FPS=1 names each pipeline as the game first asks for it: "made
// now", if it is not in the list, could be added here.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "shader_select.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <span>
#include <system_error>
#include <thread>
#include <unordered_map>

namespace pica::gpu {

// Seen in the towns, the menus and the matches of IE3, in the order the game comes to them.
inline constexpr PipelineKey kForeseenPipelines[] = {
    {0x00000000, 0, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1},
    {0x00000000, 0, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0},
    {0x00000000, 0, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 2},
    {0x1C1C0000, 1, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1},
    {0x1C1C0000, 1, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {0x76760000, 1, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1},
    {0x76760000, 1, 15, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 2},
    {0x01010000, 1, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0},
    {0x01010000, 1, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1},
    {0x01760000, 1, 15, 1, 4, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0},
    {0x76760000, 1, 15, 1, 5, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1},
    {0x76760000, 1, 15, 1, 4, 0, 1, 3, 0, 0, 2, 255, 255, 1, 1},
    {0x01010000, 1, 15, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 1, 2},
    {0x01760000, 1, 15, 1, 4, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2},
    {0x76760000, 1, 15, 1, 5, 1, 0, 0, 0, 0, 0, 0, 0, 1, 2},
    {0x76760000, 1, 15, 1, 4, 0, 1, 3, 0, 0, 2, 255, 255, 1, 2},
    {0x76760000, 1, 15, 1, 5, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2},
    {0x01760000, 1, 15, 1, 4, 1, 1, 1, 0, 0, 2, 255, 255, 1, 2},
    {0x01760000, 1, 15, 1, 4, 1, 1, 3, 0, 0, 0, 255, 255, 1, 2},
    {0x01010000, 1, 15, 1, 4, 1, 1, 1, 0, 0, 2, 255, 255, 1, 2},
    {0x01010000, 1, 15, 1, 4, 1, 1, 3, 0, 0, 0, 255, 255, 1, 2},
    {0x01760000, 1, 15, 1, 4, 0, 1, 3, 0, 0, 2, 255, 255, 1, 2},
    {0x01760000, 1, 15, 0, 0, 0, 1, 1, 0, 0, 2, 255, 255, 1, 2},
    {0x01760000, 1, 15, 1, 4, 0, 1, 3, 0, 0, 0, 255, 255, 1, 2},
    {0x01760000, 1, 15, 1, 4, 0, 1, 1, 0, 0, 2, 255, 255, 1, 2},
};

template <class Pipeline> class PipelinesAhead {
public:
    using Make = std::function<Pipeline(const PipelineKey &)>;

    ~PipelinesAhead() { stop([](Pipeline) {}); }

    void start(std::span<const PipelineKey> keys, Make make) {
        waiting_.assign(keys.begin(), keys.end());
        make_ = std::move(make);
        try {
            thread_ = std::thread([this] { work(); });
        } catch (const std::system_error &) {
            waiting_.clear(); // each will be made when it is needed
        }
    }

    // The pipeline of that key, waited for when it is being made; null: to be made by the caller. Given once.
    Pipeline take(const PipelineKey &key) {
        std::unique_lock lk(lock_);
        made_.wait(lk, [&] { return !(busy_ && now_ == key); });
        if (const auto it = ready_.find(key); it != ready_.end()) {
            const Pipeline p = it->second;
            ready_.erase(it);
            return p;
        }
        std::erase(waiting_, key);
        return Pipeline{};
    }

    // Once the one being made is done: no more of them. Those nobody took go to `release`.
    template <class Release> void stop(Release release) {
        {
            std::lock_guard lk(lock_);
            waiting_.clear();
        }
        if (thread_.joinable()) thread_.join();
        for (const auto &[key, p] : ready_) release(p);
        ready_.clear();
    }

private:
    void work() {
        std::unique_lock lk(lock_);
        while (!waiting_.empty()) {
            now_ = waiting_.front();
            waiting_.pop_front();
            busy_ = true;
            lk.unlock();
            const Pipeline p = make_(now_);
            lk.lock();
            busy_ = false;
            if (p) ready_.emplace(now_, p);
            made_.notify_all();
        }
    }

    std::mutex lock_;
    std::condition_variable made_;
    std::deque<PipelineKey> waiting_;
    std::unordered_map<PipelineKey, Pipeline, PipelineKeyHash> ready_;
    PipelineKey now_{};
    bool busy_ = false;
    Make make_;
    std::thread thread_;
};

} // namespace pica::gpu
