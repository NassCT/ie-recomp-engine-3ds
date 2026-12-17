#pragma once
// Host-side save file flush hook (call before std::_Exit or ControlArchive commit).
#include <cstdint>
#include <filesystem>

namespace hle::fs {

// Flushes all open host save/extdata/sdmc file streams safely without taking the kernel lock.
void flush_all();

// Optional callback invoked when a non-empty write to a save archive file is flushed to disk.
using SaveWriteCallback = void (*)(const std::filesystem::path &path, uint64_t bytes_written);
void set_save_write_callback(SaveWriteCallback cb);

} // namespace hle::fs
