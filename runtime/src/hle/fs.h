#pragma once
// Host-side save file flush hook (call before std::_Exit or ControlArchive commit).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hle::fs {

// Flushes all open host save/extdata/sdmc file streams safely without taking the kernel lock.
void flush_all();

// Optional callback invoked when a non-empty write to a save archive file is flushed to disk.
using SaveWriteCallback = void (*)(const std::filesystem::path &path, uint64_t bytes_written);
void set_save_write_callback(SaveWriteCallback cb);

// Keeps a game's save file in place of the plain file (game/save_store.h). The game's reads and
// writes then go to the bytes of open(); a complete write goes to commit() before the game is told it
// is done. Called without the kernel lock held for commit().
class SaveStore {
public:
    virtual ~SaveStore() = default;
    // a file of the save archive this store keeps
    virtual bool owns(const std::filesystem::path &path) const = 0;
    // the save's bytes; false: the plain file serves (none, or not one the store knows)
    virtual bool open(const std::filesystem::path &path, std::vector<uint8_t> &bytes) = 0;
    // true once safely on the disk
    virtual bool commit(const std::filesystem::path &path, const std::vector<uint8_t> &bytes) = 0;
    // the game deletes the file
    virtual void removed(const std::filesystem::path &path) = 0;
    // a name of the save folder the game must not see
    virtual bool hidden(const std::string &name) const = 0;
};
void set_save_store(SaveStore *store);

// The disk refused the last save (full, unplugged...). Its bytes are kept, and the game goes on with
// them; retry_refused_saves() hands them to the store again. Any thread, without the kernel lock.
bool save_refused();
void retry_refused_saves();
uint32_t refused_saves_written(); // how many were written after all

} // namespace hle::fs
