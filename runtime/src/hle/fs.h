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
    // the save's bytes without writing anything; false when it is not there, or not whole
    virtual bool look(const std::filesystem::path &path, std::vector<uint8_t> &bytes) = 0;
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

// False while a save holds something the disk does not have yet: a write in several parts, or one it refused.
bool saves_settled();
// The folders with everything the game keeps: its save, its secure values, what is on the SD card.
std::vector<std::filesystem::path> kept_folders();

// Inside the data folder, once its links are followed: the only place a state may name when the disk must
// stay as it is (state::Io::disk_untouched).
bool in_data_folder(const std::filesystem::path &path);

// Large loads that wait for the game's own pictures, as `frames` counts them (null: off). A cartridge
// takes longer than a picture to give a place's scenery; Inazuma Eleven GO counts on it. Its loading
// thread asks for the new place, and its main thread frees the old one at its next picture: when the
// bytes come at once, the new scenery finds no memory left and the place stays empty, all blue.
void wait_for_frames(int (*frames)());
constexpr uint32_t kHeldLoadBytes = 0x10000; // only loads this large
constexpr int kHeldLoadFrames = 2;           // the picture under way, and a whole one
constexpr uint64_t kHeldLoadNs = 200000000;  // at most, of the game's time: it may show nothing meanwhile
constexpr int64_t kHeldLoadFixedNs = 70000000; // on the fixed clock, as long as two pictures at 30 a second
constexpr bool load_waits(uint32_t bytes, uint32_t thread_id) { return bytes >= kHeldLoadBytes && thread_id != 1; }
constexpr bool load_held(int frames_since, uint64_t ns_since) {
    return frames_since < kHeldLoadFrames && ns_since < kHeldLoadNs;
}

} // namespace hle::fs
