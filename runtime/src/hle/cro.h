#pragma once
// CRO modules: the 3DS's dynamic code modules, loaded by ldr:ro (hle/ldr_ro.cpp).
//
// Copyright (c) 2026 NassCT. The loading, rebasing and linking logic is ported from Zakuro
// (fearkov, MIT; zakuro-core/src/cro), see THIRD_PARTY.md.
//
// A module's code was recompiled ahead of time as position-independent C (tools/recomp,
// cro_lookup.c); loading one points that code at the address it runs from.

#include "recomp.h"

#include <cstdint>
#include <string>
#include <vector>

namespace state {
class Io;
}

namespace cro {

// the recompiled function at guest address `addr` in a loaded module, or null
RecompFn lookup(uint32_t addr);

// Snapshot of currently linked dynamic (non-static) CRO module names, safe to call from any thread.
std::vector<std::string> loaded_modules();

// Monotonically increasing counter bumped whenever the linked dynamic CRO set changes.
uint64_t module_generation();

// Monotonically increasing counter bumped whenever recompiled CRO code mappings change
// (place_code, remove_code, reset_for_test, initialize) so indirect-call caches stay coherent.
uint64_t code_generation();

// Optional callback invoked when a dynamic CRO module is loaded or linked.
using ModuleLoadedCallback = void (*)(const std::string &name);
void set_module_loaded_callback(ModuleLoadedCallback cb);

// ldr:ro's work; all return a result code (0 for success). Call with the kernel lock held.
uint32_t initialize(uint32_t buffer, uint32_t size, uint32_t address);
uint32_t load(uint32_t buffer, uint32_t address, uint32_t size, uint32_t data, uint32_t data_size, uint32_t bss,
              uint32_t bss_size, bool auto_link, uint32_t fix_level, uint32_t *fixed_size);
uint32_t link(uint32_t address);
uint32_t unlink(uint32_t address);
uint32_t unload(uint32_t address);

// savestates: the loaded modules and where their recompiled code runs
void state(state::Io &io);

} // namespace cro
