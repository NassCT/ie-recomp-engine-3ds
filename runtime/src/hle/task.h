#pragma once
// Host fiber lifecycle helpers for Level-5's cooperative task system (hle/task.cpp).
//
// Copyright (c) 2026 NassCT.
#include <cstddef>

namespace hle::task {

// Frees every inactive task fiber owned by the calling thread (safe on session reset/teardown).
void reset();

// Total number of live task fibers currently allocated across all threads.
size_t live_fiber_count();

// Host virtual memory page size used for POSIX PROT_NONE guard pages.
size_t guard_page_size();

// Active fiber switcher backend ("win32", "aapcs64", or "ucontext").
const char *fiber_backend_name();

} // namespace hle::task
