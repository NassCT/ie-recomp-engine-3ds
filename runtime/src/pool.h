#pragma once
// Reusable fixed-size worker pool for parallel vertex shading and software rasterization.
// Joins all worker threads cleanly on early shutdown or destruction without deadlock or UAF.

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

class Pool {
public:
    explicit Pool(int requested_lanes = 0) {
        int target = requested_lanes;
        if (target <= 0) {
            unsigned hw = std::thread::hardware_concurrency();
            target = int(std::clamp(hw ? hw : 1u, 1u, 8u));
        } else {
            target = std::clamp(target, 1, 8);
        }
        lanes_ = 1;
        for (int i = 1; i < target; i++) {
            try {
                workers_.emplace_back([this, i] { work(i); });
                lanes_++;
            } catch (const std::system_error &) {
                break;
            }
        }
    }

    Pool(const Pool &) = delete;
    Pool &operator=(const Pool &) = delete;

    ~Pool() { shutdown(); }

    int lane_count() const { return lanes_; }
    bool stopped() const { return stopped_.load(std::memory_order_acquire); }

    // Signals all workers to exit after any in-flight batch completes and joins every worker.
    // Safe to call immediately after construction (early shutdown) or multiple times.
    void shutdown() {
        std::lock_guard slk(shutdown_lock_);
        std::vector<std::thread> to_join;
        {
            std::lock_guard lk(lock_);
            stop_ = true;
            stopped_.store(true, std::memory_order_release);
            wake_.notify_all();
            to_join.swap(workers_);
        }
        for (auto &w : to_join) {
            if (w.joinable() && w.get_id() != std::this_thread::get_id()) w.join();
        }
    }

    // Runs `fn(lane, total_lanes)` across [0, total_lanes) and waits for all lanes to finish.
    // Falls back to synchronous execution on the caller if single-lane or already shut down.
    void run_lanes(const std::function<void(int, int)> &fn) {
        std::lock_guard dlk(dispatch_lock_);
        int active_lanes = 1;
        {
            std::lock_guard lk(lock_);
            if (stop_ || lanes_ <= 1 || workers_.empty()) {
                active_lanes = 1;
            } else {
                active_lanes = lanes_;
                job_ = &fn;
                job_lanes_ = active_lanes;
                pending_ = active_lanes - 1;
                generation_++;
                wake_.notify_all();
            }
        }
        if (active_lanes == 1) {
            fn(0, 1);
            return;
        }
        struct WaitGuard {
            Pool &pool;
            ~WaitGuard() {
                std::unique_lock lk(pool.lock_);
                pool.done_.wait(lk, [&] { return pool.pending_ == 0; });
                pool.job_ = nullptr;
            }
        } guard{*this};
        fn(0, active_lanes);
    }

    // Splits [0, count) evenly across lanes and invokes `fn(begin, end)` for non-empty slices.
    void run_slices(size_t count, size_t min_parallel, const std::function<void(size_t, size_t)> &fn) {
        if (count == 0) return;
        if (lanes_ <= 1 || count < min_parallel || stopped_.load(std::memory_order_acquire)) {
            fn(0, count);
            return;
        }
        run_lanes([&](int lane, int total_lanes) {
            size_t per = (count + size_t(total_lanes) - 1) / size_t(total_lanes);
            size_t begin = std::min(count, per * size_t(lane));
            size_t end = std::min(count, begin + per);
            if (begin < end) fn(begin, end);
        });
    }

private:
    void work(int lane) {
        uint64_t seen = 0;
        for (;;) {
            const std::function<void(int, int)> *fn = nullptr;
            int total_lanes = 1;
            {
                std::unique_lock lk(lock_);
                wake_.wait(lk, [&] { return stop_ || generation_ != seen; });
                if (generation_ == seen) return; // stop_ is set and no unconsumed batch remains
                seen = generation_;
                fn = job_;
                total_lanes = job_lanes_;
            }
            if (fn) (*fn)(lane, total_lanes);
            std::lock_guard lk(lock_);
            if (--pending_ == 0) done_.notify_all();
        }
    }

    int lanes_ = 1;
    int job_lanes_ = 1;
    int pending_ = 0;
    uint64_t generation_ = 0;
    bool stop_ = false;
    std::atomic<bool> stopped_{false};
    const std::function<void(int, int)> *job_ = nullptr;
    std::mutex dispatch_lock_;
    std::mutex shutdown_lock_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::condition_variable done_;
    std::vector<std::thread> workers_;
};
