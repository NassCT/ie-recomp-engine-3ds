#pragma once
// The order of the savestate files being written: each is compressed and written by a thread of its own
// while the game goes on, so two saves of one slot, or a save and a load of it, can be under way at once.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>

namespace savestate {

class SlotWrites {
public:
    // a save of `slot` starts; its place in the order
    uint64_t begin(int slot) {
        std::lock_guard lk(lock_);
        slots_[slot].under_way++;
        return ++last_;
    }
    // It ends: `write()` runs, one file at a time, unless a later save of the slot was written already.
    template <class Write> void end(int slot, uint64_t order, Write write) {
        {
            std::lock_guard file(file_);
            bool newest;
            {
                std::lock_guard lk(lock_);
                newest = order > slots_[slot].written;
                if (newest) slots_[slot].written = order;
            }
            if (newest) write();
        }
        std::lock_guard lk(lock_);
        slots_[slot].under_way--;
        ended_.notify_all();
    }
    // before the slot's file is read: the saves of it that started are on the disk
    void wait(int slot) {
        std::unique_lock lk(lock_);
        ended_.wait(lk, [&] { return slots_[slot].under_way == 0; });
    }
    // before the game closes: every save that started is on the disk, false when `limit` passed first
    template <class Limit> bool wait_all(Limit limit) {
        std::unique_lock lk(lock_);
        return ended_.wait_for(lk, limit, [&] {
            for (const auto &[slot, s] : slots_)
                if (s.under_way) return false;
            return true;
        });
    }

private:
    struct Slot {
        int under_way = 0;
        uint64_t written = 0;
    };
    std::mutex file_, lock_;
    std::condition_variable ended_;
    std::map<int, Slot> slots_;
    uint64_t last_ = 0;
};

} // namespace savestate
