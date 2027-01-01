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
                workers_.emplace_back([this] { work(); });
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

    // Runs `fn(lane, total_lanes)` for each lane in [0, total_lanes) and waits for all of them. Each lane is taken by
    // whoever is free, the caller included: a worker whose core another program holds does not keep the rest waiting,
    // unless it had already begun. Falls back to the caller alone with a single lane or once shut down.
    void run_lanes(const std::function<void(int, int)> &fn) {
        std::lock_guard dlk(dispatch_lock_);
        {
            std::lock_guard lk(lock_);
            if (!stop_ && lanes_ > 1 && !workers_.empty()) {
                job_ = &fn;
                job_lanes_ = pending_ = lanes_;
                next_lane_ = 0;
                wake_.notify_all();
            }
        }
        if (!job_) { // only this function writes it, one call at a time
            fn(0, 1);
            return;
        }
        struct WaitGuard {
            Pool &pool;
            ~WaitGuard() {
                std::unique_lock lk(pool.lock_);
                pool.pending_ -= pool.job_lanes_ - pool.next_lane_; // those nobody took: `fn` threw
                pool.next_lane_ = pool.job_lanes_;
                pool.done_.wait(lk, [&] { return pool.pending_ == 0; });
                pool.job_ = nullptr;
            }
        } guard{*this};
        std::unique_lock lk(lock_);
        while (next_lane_ < job_lanes_) run_next(lk);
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
    // Takes the next lane of the job and runs it; `lk` holds `lock_`, given back meanwhile.
    void run_next(std::unique_lock<std::mutex> &lk) {
        struct Done {
            Pool &pool;
            std::unique_lock<std::mutex> &lk;
            ~Done() {
                lk.lock();
                if (--pool.pending_ == 0) pool.done_.notify_all();
            }
        };
        const int lane = next_lane_++, total_lanes = job_lanes_;
        const auto &fn = *job_;
        lk.unlock();
        Done done{*this, lk};
        fn(lane, total_lanes);
    }

    void work() {
        std::unique_lock lk(lock_);
        for (;;) {
            wake_.wait(lk, [&] { return stop_ || next_lane_ < job_lanes_; });
            if (next_lane_ >= job_lanes_) return; // stop_ is set and nothing is left to take
            run_next(lk);
        }
    }

    int lanes_ = 1;
    int job_lanes_ = 0;
    int next_lane_ = 0; // of the job: the lanes from here on are not taken yet
    int pending_ = 0;   // lanes not finished, taken or not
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
