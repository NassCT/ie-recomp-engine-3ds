// fs:USER: archives and files. RomFS reads come straight from the player's dump; save data
// lives in a folder in the user's data directory.
#include "fs.h"
#include "service.h"

#include "dump.h"
#include "log.h"
#include "memory.h"
#include "platform.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace stdfs = std::filesystem;

namespace hle {
namespace {

int (*load_frames)() = nullptr; // fs::wait_for_frames

// result codes (module FS)
constexpr uint32_t ERR_FILE_NOT_FOUND = 0xC8804470;
constexpr uint32_t ERR_PATH_NOT_FOUND = 0xC8804478;
constexpr uint32_t ERR_NOT_FORMATTED = 0xC8A04554;
constexpr uint32_t ERR_ALREADY_EXISTS = 0xC82044BE;
constexpr uint32_t ERR_DIR_ALREADY_EXISTS = 0xC82044B9;
constexpr uint32_t ERR_ARCHIVE_NOT_FOUND = 0xC8804465;
constexpr uint32_t ERR_WRITE_IO = 0xC86044D2;
constexpr uint32_t ERR_UNSUPPORTED = 0xE0C04702;
constexpr uint32_t ERR_EXTDATA_NOT_FOUND = 0xC8A04478; // games create their extdata on this

enum ArchiveId : uint32_t {
    SELF_NCCH = 0x00000003,
    SAVE_DATA = 0x00000004,
    EXT_SAVE_DATA = 0x00000006,
    SHARED_EXT_SAVE_DATA = 0x00000007,
    SYSTEM_SAVE_DATA = 0x00000008,
    SDMC = 0x00000009,
    NCCH = 0x2345678A,
};

enum PathType : uint32_t { PATH_INVALID = 0, PATH_EMPTY = 1, PATH_BINARY = 2, PATH_ASCII = 3, PATH_UTF16 = 4 };

struct Path {
    uint32_t type;
    std::vector<uint8_t> data;

    std::string text() const {
        std::string s;
        if (type == PATH_ASCII) {
            for (uint8_t c : data) {
                if (!c) break;
                s.push_back(char(c));
            }
        } else if (type == PATH_UTF16) {
            for (size_t i = 0; i + 1 < data.size(); i += 2) {
                uint16_t c = uint16_t(data[i] | (data[i + 1] << 8));
                if (!c) break;
                // save paths are ASCII in practice; keep anything else visible but harmless
                s.push_back(c < 0x80 ? char(c) : '_');
            }
        }
        return s;
    }
};

Path read_path(uint32_t type, uint32_t size, uint32_t addr) {
    Path p{type, {}};
    uint32_t clamped = std::min<uint32_t>(size, 0x10000u);
    if (clamped && mem::range_committed(addr, clamped))
        p.data.assign(mem::ptr(addr), mem::ptr(addr) + clamped);
    return p;
}

stdfs::path strip_trailing_sep(const stdfs::path &p) {
    stdfs::path norm = p.lexically_normal();
    if (norm.filename().empty() && norm.has_parent_path() && norm != norm.root_path())
        norm = norm.parent_path();
    return norm;
}

bool is_archive_root(const stdfs::path &root, const stdfs::path &p) {
    if (root.empty() || p.empty()) return true;
    if (strip_trailing_sep(p) == strip_trailing_sep(root)) return true;
    std::error_code ec;
    return stdfs::equivalent(p, root, ec) && !ec;
}

// Rejects empty, root, or parent-escaping paths before destructive or mutating archive ops.
bool is_safe_archive_child(const stdfs::path &root, const stdfs::path &target) {
    if (root.empty() || target.empty() || is_archive_root(root, target)) return false;
    stdfs::path r = strip_trailing_sep(root);
    stdfs::path t = strip_trailing_sep(target);
    stdfs::path rel = t.lexically_relative(r);
    if (rel.empty() || rel == ".") return false;
    auto first = rel.begin();
    if (first == rel.end() || *first == "..") return false;
    return true;
}

// Maps a guest path under `root`, refusing anything that could traverse or escape it.
std::optional<stdfs::path> host_path(const stdfs::path &root, const Path &p) {
    if (root.empty()) return std::nullopt;
    if (p.type != PATH_EMPTY && p.type != PATH_ASCII && p.type != PATH_UTF16) return std::nullopt;
    std::string text = p.text();
    for (unsigned char ch : text) {
        if (ch < 0x20 || ch == '\\' || ch == ':') return std::nullopt;
    }
    stdfs::path base = strip_trailing_sep(root);
    stdfs::path out = base;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('/', start);
        if (end == std::string::npos) end = text.size();
        std::string part = text.substr(start, end - start);
        if (part == "..") return std::nullopt;
        if (!part.empty() && part != ".") out /= part;
        start = end + 1;
    }
    out = strip_trailing_sep(out);
    if (out != base && !is_safe_archive_child(base, out)) return std::nullopt;
    return out;
}

void format_short_83(const std::string &name, uint8_t stem_out[8], uint8_t ext_out[3]) {
    std::memset(stem_out, 0, 8);
    std::memset(ext_out, 0, 3);
    std::string stem = stdfs::path(name).stem().string();
    std::string ext = stdfs::path(name).extension().string();
    if (!ext.empty()) ext = ext.substr(1);
    for (size_t i = 0; i < 8 && i < stem.size(); i++)
        stem_out[i] = uint8_t(std::toupper(static_cast<unsigned char>(stem[i])));
    for (size_t i = 0; i < 3 && i < ext.size(); i++)
        ext_out[i] = uint8_t(std::toupper(static_cast<unsigned char>(ext[i])));
}

// paths in savestates, as UTF-8. A path inside the data folder is stored relative to it ("@state/..."),
// so a savestate loaded from another folder (moved install, other computer) keeps writing the game's
// save into the current data folder, not into the folder of the session that made the savestate.
// Older savestates hold absolute paths and still load as before.
constexpr std::string_view STATE_PREFIX = "@state/";

std::string utf8_of(const stdfs::path &p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string path_text(const stdfs::path &p) {
    if (!p.empty() && p.is_absolute()) {
        const stdfs::path rel = p.lexically_normal().lexically_relative(platform::state_dir().lexically_normal());
        if (!rel.empty() && *rel.begin() != "..") {
            if (rel == ".") return std::string(STATE_PREFIX);
            const std::u8string g = rel.generic_u8string();
            return std::string(STATE_PREFIX) + std::string(g.begin(), g.end());
        }
    }
    return utf8_of(p);
}

stdfs::path path_from(const std::string &s) {
    if (s.rfind(STATE_PREFIX, 0) == 0) {
        const std::string rest = s.substr(STATE_PREFIX.size());
        const stdfs::path rel(std::u8string(rest.begin(), rest.end()));
        return rel.empty() ? platform::state_dir() : platform::state_dir() / rel;
    }
    return stdfs::path(std::u8string(s.begin(), s.end()));
}

// ---- files ----

struct File;
std::mutex host_files_lock;
std::set<File *> open_host_files;
std::atomic<fs::SaveWriteCallback> save_write_cb{nullptr};
std::atomic<fs::SaveStore *> save_store{nullptr};

// A save file kept by the store: the same bytes for every session open on it (host_files_lock).
struct StoredSave {
    stdfs::path path;
    std::vector<uint8_t> bytes;
    uint64_t version = 0, committed = 0; // of the bytes: written by the game, and safely on the disk
    std::mutex commit_lock;              // one commit at a time, never taken with host_files_lock held
};
std::map<stdfs::path, std::weak_ptr<StoredSave>> stored_saves;
// The saves the disk refused (full, unplugged...), kept after the game closed them to be written again.
std::map<stdfs::path, std::shared_ptr<StoredSave>> refused_saves; // host_files_lock
std::atomic<uint32_t> refused_written{0};

// Hands what the game wrote to the store. True when nothing is left to write; `wrote`: this call wrote it.
bool commit_stored(const std::shared_ptr<StoredSave> &shared, bool *wrote = nullptr) {
    StoredSave &save = *shared;
    std::lock_guard one(save.commit_lock);
    std::vector<uint8_t> bytes;
    uint64_t version = 0;
    {
        std::lock_guard lk(host_files_lock);
        if (save.version == save.committed) return true;
        bytes = save.bytes;
        version = save.version;
    }
    fs::SaveStore *store = save_store.load(std::memory_order_acquire);
    const bool ok = store && store->commit(save.path, bytes);
    std::lock_guard lk(host_files_lock);
    if (!ok) {
        refused_saves[save.path] = shared;
        return false;
    }
    save.committed = version;
    if (wrote) *wrote = true;
    if (save.version == version && refused_saves.erase(save.path)) refused_written++;
    return true;
}

// The game deletes the save at `path`: what the disk refused of it is not wanted any more.
void forget_refused(const stdfs::path &path) {
    std::shared_ptr<StoredSave> save;
    {
        std::lock_guard lk(host_files_lock);
        if (const auto it = stored_saves.find(path); it != stored_saves.end()) save = it->second.lock();
    }
    if (!save) return;
    std::lock_guard one(save->commit_lock); // after a write under way, which can still be refused
    std::lock_guard lk(host_files_lock);
    if (!refused_saves.contains(path)) return;
    save->committed = save->version;
    refused_saves.erase(path);
}

// The save at `path` when the store keeps it; null: the plain file serves.
std::shared_ptr<StoredSave> open_stored(const stdfs::path &path) {
    fs::SaveStore *store = save_store.load(std::memory_order_acquire);
    if (!store || !store->owns(path)) return nullptr;
    {
        std::lock_guard lk(host_files_lock);
        if (auto open = stored_saves[path].lock()) return open;
    }
    auto save = std::make_shared<StoredSave>();
    save->path = path;
    if (!store->open(path, save->bytes)) return nullptr;
    std::lock_guard lk(host_files_lock);
    stored_saves[path] = save;
    return save;
}

// The same, but nothing is written: false when the store keeps the save and it is missing, not whole, or not
// yet written as the game left it.
bool look_stored(const stdfs::path &path, std::shared_ptr<StoredSave> &found) {
    found = nullptr;
    fs::SaveStore *store = save_store.load(std::memory_order_acquire);
    if (!store || !store->owns(path)) return true;
    {
        std::lock_guard lk(host_files_lock);
        if (refused_saves.contains(path)) return false;
        if (const auto it = stored_saves.find(path); it != stored_saves.end()) found = it->second.lock();
        if (found) return found->version == found->committed;
    }
    auto save = std::make_shared<StoredSave>();
    save->path = path;
    if (!store->look(path, save->bytes)) return false;
    std::lock_guard lk(host_files_lock);
    stored_saves[path] = found = save;
    return true;
}

// Leaves the kernel lock for a while (the disk can take its time), for the timers and the sound.
struct WithoutKernelLock {
    std::unique_lock<std::mutex> *lk;
    explicit WithoutKernelLock(std::unique_lock<std::mutex> *l) : lk(l && l->owns_lock() ? l : nullptr) {
        if (lk) lk->unlock();
    }
    ~WithoutKernelLock() {
        if (lk) lk->lock();
    }
};

struct File : Service {
    // RomFS-backed (read-only: the game's, or its update's) or a host file
    bool romfs = false, update = false;
    bool icon = false; // the game's own name and icons (with `romfs`: read only, from the cartridge)
    bool is_save_archive = false;
    bool has_nonzero_write = false;
    uint64_t bytes_written = 0;
    bool writable = false;
    std::fstream host;
    stdfs::path host_path;
    std::shared_ptr<StoredSave> stored; // in place of `host`

    File() : Service("fs file") {}

    const char *dynamic_kind() const override { return "fs.file"; }
    // savestates: the file is opened again by its path (its contents are the disk's, as the
    // game's own save is not part of a savestate)
    void state(state::Io &io) override {
        io.flag(romfs);
        io.flag(icon);
        io.flag(update);
        io.flag(is_save_archive);
        io.flag(has_nonzero_write);
        io.value(bytes_written);
        io.flag(writable);
        std::string path = path_text(host_path);
        io.string(path);
        if (!io.loading() || !io.ok() || romfs) return;
        host_path = path_from(path);
        if (io.disk_untouched) return open_untouched(io);
        if (stored) commit_stored(stored);
        stored = is_save_archive ? open_stored(host_path) : nullptr;
        std::lock_guard lk(host_files_lock);
        if (host.is_open()) host.close();
        if (stored) return;
        std::error_code ec;
        if (!stdfs::exists(host_path, ec)) std::ofstream(host_path, std::ios::binary);
        host.open(host_path, std::ios::binary | std::ios::in | (writable ? std::ios::out : std::ios::openmode{}));
        open_host_files.insert(this);
    }
    void open_untouched(state::Io &io) {
        const auto refuse = [&](const char *why) { io.fail(host_path.filename().string() + ": " + why); };
        std::shared_ptr<StoredSave> found;
        std::error_code ec;
        if (stored || host.is_open()) return refuse("already open");
        if (!fs::in_data_folder(host_path)) return refuse("outside the data folder");
        if (!stdfs::is_regular_file(host_path, ec)) return refuse("no longer there");
        if (is_save_archive && !look_stored(host_path, found)) return refuse("the save is not whole");
        stored = found;
        if (stored) return;
        std::lock_guard lk(host_files_lock);
        host.open(host_path, std::ios::binary | std::ios::in | (writable ? std::ios::out : std::ios::openmode{}));
        if (!host.is_open()) return refuse("cannot be opened");
        open_host_files.insert(this);
    }
    ~File() override {
        if (stored) commit_stored(stored); // a write the game never closed
        std::lock_guard lk(host_files_lock);
        open_host_files.erase(this);
        if (host.is_open()) {
            host.flush();
            host.close();
        }
    }

    void flush_locked() {
        if (host.is_open()) host.flush();
    }

    // what the game wrote in several times
    // true: nothing of it is left to write
    bool commit_open(Request &req) {
        if (!stored) return true;
        WithoutKernelLock unlocked(req.lock);
        return commit_stored(stored);
    }

    uint64_t size() {
        if (icon) return dump().icon().size();
        if (romfs) return update ? dump().update_romfs_size() : dump().romfs_size();
        std::lock_guard lk(host_files_lock);
        if (stored) return stored->bytes.size();
        flush_locked();
        std::error_code ec;
        auto sz = stdfs::file_size(host_path, ec);
        return ec ? 0 : uint64_t(sz);
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0802: { // Read(offset, size) -> bytes read, into a mapped buffer
            uint64_t offset = uint64_t(req.arg(0)) | (uint64_t(req.arg(1)) << 32);
            uint32_t len = req.arg(2), desc = req.arg(3), dest = req.arg(4);
            if (len && !mem::range_committed(dest, len)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            uint64_t got = 0;
            if (len) {
                mem::before_host_write(dest, len); // the OS may read straight into it
                if (icon) {
                    const std::vector<uint8_t> &data = dump().icon();
                    got = offset < data.size() ? std::min<uint64_t>(len, data.size() - offset) : 0;
                    if (got) std::memcpy(mem::ptr(dest), data.data() + offset, size_t(got));
                } else if (romfs) {
                    const bool is_update = update;
                    if (req.lock && req.lock->owns_lock()) {
                        // Perform read-only RomFS host I/O into a local buffer outside k().lock so
                        // periodic timers (DSP audio frames, VBlank) and higher-priority guest
                        // threads (sound mixer) keep running during large asset/CRO loads.
                        constexpr uint32_t kStackBufBytes = 4096;
                        constexpr uint32_t kHeavyReadBytes = 0x4000;
                        uint8_t stack_buf[kStackBufBytes];
                        std::vector<uint8_t> heap_buf;
                        uint8_t *tmp = stack_buf;
                        if (len > kStackBufBytes) {
                            heap_buf.resize(len);
                            tmp = heap_buf.data();
                        }
                        kernel::Thread *self = nullptr;
                        if (len >= kHeavyReadBytes && req.lock->mutex() == &kernel::k().lock && !kernel::fixed_clock()) {
                            self = kernel::current_thread();
                            if (self) kernel::release_cpu();
                        }
                        // the main thread (1) waits for its own loads: nothing to be ahead of
                        const bool held = self && load_frames && fs::load_waits(len, self->id);
                        const int first_frame = held ? load_frames() : 0;
                        const uint64_t asked = held ? kernel::ticks() : 0;
                        req.lock->unlock();
                        {
                            struct ReacquireGuard {
                                std::unique_lock<std::mutex> *lk;
                                kernel::Thread *self;
                                ~ReacquireGuard() {
                                    lk->lock();
                                    if (self) kernel::reacquire_cpu(*lk, self);
                                }
                            } guard{req.lock, self};
                            got = is_update ? dump().read_update_romfs(offset, tmp, len)
                                            : dump().read_romfs(offset, tmp, len);
                            while (held && fs::load_held(load_frames() - first_frame,
                                                         kernel::ticks_to_ns(kernel::ticks() - asked)))
                                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        }
                        if (got && !mem::range_committed(dest, uint32_t(got))) {
                            req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                            break;
                        }
                        if (got) std::memcpy(mem::ptr(dest), tmp, size_t(got));
                    } else {
                        got = is_update ? dump().read_update_romfs(offset, mem::ptr(dest), len)
                                        : dump().read_romfs(offset, mem::ptr(dest), len);
                    }
                } else {
                    std::lock_guard lk(host_files_lock);
                    if (stored) {
                        const uint64_t end = stored->bytes.size();
                        got = offset < end ? std::min<uint64_t>(len, end - offset) : 0;
                        if (got) std::memcpy(mem::ptr(dest), stored->bytes.data() + offset, size_t(got));
                    } else {
                        host.clear();
                        host.seekg(std::streamoff(offset));
                        host.read(reinterpret_cast<char *>(mem::ptr(dest)), len);
                        got = uint64_t(host.gcount());
                    }
                }
            }
            LOG_IPC("fs Read %s %#llx+%#x -> %#llx", romfs ? (update ? "update-romfs" : "romfs") : "file", (unsigned long long)offset, len,
                    (unsigned long long)got);
            auto r = req.reply(2, 2);
            r.push(uint32_t(got));
            r.push(desc);
            r.push(dest);
            // the fixed clock has no host wait above: the same hold, in the game's own time. The answer is
            // already written, so a savestate taken meanwhile resumes with nothing left to do here.
            if (romfs && load_frames && kernel::fixed_clock() && req.lock && req.lock->owns_lock()) {
                kernel::Thread *self = kernel::current_thread();
                if (self && fs::load_waits(len, self->id)) {
                    self->wait_id = kernel::k().next_wait_id++;
                    kernel::arm_wait_timeout(self, fs::kHeldLoadFixedNs);
                    kernel::block_current(*req.lock, kernel::WaitKind::Sleep);
                    kernel::complete_wait(self);
                }
            }
            break;
        }
        case 0x0803: { // Write(offset, size, flush flags) from a mapped buffer -> bytes written
            uint64_t offset = uint64_t(req.arg(0)) | (uint64_t(req.arg(1)) << 32);
            uint32_t len = req.arg(2), desc = req.arg(4), src = req.arg(5);
            if (romfs) {
                req.reply(1, 0, ERR_UNSUPPORTED);
                break;
            }
            if (len && !mem::range_committed(src, len)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            const uint8_t *src_ptr = len ? mem::ptr(src) : nullptr;
            bool chunk_nonzero = false;
            if (is_save_archive && src_ptr) {
                for (uint32_t i = 0; i < len; ++i) {
                    if (src_ptr[i] != 0) {
                        chunk_nonzero = true;
                        break;
                    }
                }
            }
            bool ok = false;
            bool fire_save_cb = false;
            uint64_t total_written = 0;
            bool whole = false; // the whole save in one write, as the game does: safe before it goes on
            if (stored) {
                std::lock_guard lk(host_files_lock);
                const uint64_t end = stored->bytes.size();
                ok = writable && offset <= end && len <= end - offset;
                if (ok && len > 0) {
                    std::memcpy(stored->bytes.data() + offset, src_ptr, len);
                    stored->version++;
                    bytes_written += len;
                    if (chunk_nonzero) has_nonzero_write = true;
                    total_written = bytes_written;
                    whole = offset == 0 && len == end;
                    fire_save_cb = whole && has_nonzero_write;
                }
            } else {
                std::lock_guard lk(host_files_lock);
                host.clear();
                host.seekp(std::streamoff(offset));
                if (len) host.write(reinterpret_cast<const char *>(src_ptr), len);
                host.flush();
                ok = !host.fail();
                if (ok && len > 0) {
                    bytes_written += len;
                    if (chunk_nonzero) has_nonzero_write = true;
                    total_written = bytes_written;
                    fire_save_cb = is_save_archive && has_nonzero_write;
                }
            }
            if (whole) {
                WithoutKernelLock unlocked(req.lock);
                ok = commit_stored(stored);
            }
            if (!ok) {
                LOG("fs: write to %s did not complete", host_path.string().c_str());
                auto r = req.reply(2, 2, ERR_WRITE_IO);
                r.push(0);
                r.push(desc);
                r.push(src);
                break;
            }
            if (fire_save_cb) {
                if (auto cb = save_write_cb.load(std::memory_order_acquire)) cb(host_path, total_written);
            }
            auto r = req.reply(2, 2);
            r.push(len);
            r.push(desc);
            r.push(src);
            break;
        }
        case 0x0804: { // GetSize
            auto r = req.reply(3, 0);
            r.push64(size());
            break;
        }
        case 0x0805: { // SetSize(size)
            uint64_t n = uint64_t(req.arg(0)) | (uint64_t(req.arg(1)) << 32);
            if (!romfs) {
                if (stored && n != stored->bytes.size()) { // not a save the store knows: the plain file
                    commit_stored(stored);
                    std::lock_guard lk(host_files_lock);
                    stored.reset();
                    host.open(host_path, std::ios::binary | std::ios::in | std::ios::out);
                }
                std::lock_guard lk(host_files_lock);
                flush_locked();
                std::error_code ec;
                if (!stored) stdfs::resize_file(host_path, n, ec);
            }
            req.reply(1, 0);
            break;
        }
        case 0x0808: { // Close
            uint64_t total_written = 0;
            bool fire_save_cb = false;
            const bool written = commit_open(req);
            {
                std::lock_guard lk(host_files_lock);
                open_host_files.erase(this);
                if (host.is_open()) {
                    host.flush();
                    host.close();
                }
                stored.reset(); // the next open reads the disk again
                total_written = bytes_written;
                fire_save_cb = written && is_save_archive && has_nonzero_write && total_written > 0;
            }
            if (fire_save_cb) {
                if (auto cb = save_write_cb.load(std::memory_order_acquire)) cb(host_path, total_written);
            }
            req.reply(1, 0);
            break;
        }
        case 0x0809: { // Flush
            uint64_t total_written = 0;
            bool fire_save_cb = false;
            const bool written = commit_open(req);
            {
                std::lock_guard lk(host_files_lock);
                flush_locked();
                total_written = bytes_written;
                fire_save_cb = written && is_save_archive && has_nonzero_write && total_written > 0;
            }
            if (fire_save_cb) {
                if (auto cb = save_write_cb.load(std::memory_order_acquire)) cb(host_path, total_written);
            }
            req.reply(1, 0);
            break;
        }
        case 0x080A: // SetPriority
            req.reply(1, 0);
            break;
        case 0x080B: { // GetPriority
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x080C: { // OpenLinkFile -> another session to this same file
            auto r = req.reply(1, 2);
            auto self = std::static_pointer_cast<File>(shared_from_this());
            r.push_handles({kernel::add_handle(std::make_shared<kernel::Session>(self))}, true);
            break;
        }
        default:
            unimplemented(*this, req);
        }
    }
};

// ---- directories ----

struct Directory : Service {
    struct Entry {
        std::string name;
        bool dir;
        uint64_t size;
    };
    std::vector<Entry> entries;
    size_t next = 0;

    Directory() : Service("fs directory") {}

    const char *dynamic_kind() const override { return "fs.directory"; }
    void state(state::Io &io) override {
        uint64_t n = entries.size();
        io.value(n);
        if (io.loading()) {
            if (n > 0x100000) return io.fail("too many directory entries");
            entries.assign(size_t(n), {});
        }
        for (Entry &e : entries) {
            io.string(e.name);
            io.flag(e.dir);
            io.value(e.size);
        }
        uint64_t at = next;
        io.value(at);
        next = size_t(at);
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0801: { // Read(count) -> entries read, into a mapped buffer of 0x228-byte entries
            uint32_t count = req.arg(0), desc = req.arg(1), dest = req.arg(2), n = 0;
            if (count && !mem::range_committed(dest, uint64_t(count) * 0x228ull)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            for (; n < count && next < entries.size(); n++, next++) {
                uint8_t *e = mem::ptr(dest + n * 0x228);
                std::memset(e, 0, 0x228);
                const Entry &en = entries[next];
                std::string name = en.name;
                for (size_t i = 0; i < name.size() && i < 0x105; i++) {
                    e[i * 2] = uint8_t(name[i]); // UTF-16LE
                }
                // 8.3 short name and extension, upper case
                format_short_83(name, e + 0x20C, e + 0x215);
                e[0x219] = 1;
                bool dir = en.dir;
                e[0x21B] = dir;
                uint64_t size = dir ? 0 : en.size;
                std::memcpy(e + 0x220, &size, 8);
            }
            auto r = req.reply(2, 2);
            r.push(n);
            r.push(desc);
            r.push(dest);
            break;
        }
        case 0x0802: // Close
            req.reply(1, 0);
            break;
        default:
            unimplemented(*this, req);
        }
    }
};

// ---- archives ----

struct Archive {
    uint32_t id;
    stdfs::path root; // empty for RomFS-backed archives
};

// shared extdata holding the system-wide Play Coin count
constexpr uint32_t PLAY_COINS_EXTDATA = 0xF000000B;

void create_play_coins(const stdfs::path &root) {
    std::error_code ec;
    stdfs::path file = root / "gamecoin.dat";
    if (stdfs::exists(file, ec)) return;
    stdfs::create_directories(root, ec);
    // magic, total coins, coins today, total steps, steps today, last date (year, month, day)
    struct {
        uint32_t magic = 0x4F00;
        uint16_t total_coins = 42, coins_today = 0;
        uint32_t total_steps = 0, steps_today = 0;
        uint16_t year = 2014;
        uint8_t month = 12, day = 29;
    } coins;
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char *>(&coins), sizeof coins);
    out.flush();
    LOG("fs: created %s", file.string().c_str());
}

// Each game's save data (and its secure values) is kept apart, by program id (or saves/<stem> in
// IE Recomp mode). What lives on the SD card stays at the top and is shared, as on the console.
const stdfs::path &game_root() {
    static const stdfs::path root = [] {
        stdfs::path r = platform::game_dir(dump().program_id());
        std::error_code ec;
        stdfs::create_directories(r, ec);
        return r;
    }();
    return root;
}

struct FsUser : Service {
    std::map<uint64_t, Archive> archives;
    uint64_t next_archive = 1;

    FsUser() : Service("fs:USER") {}

    void state(state::Io &io) override {
        uint64_t n = archives.size();
        io.value(n);
        if (io.saving()) {
            for (auto &[h, a] : archives) {
                uint64_t hh = h;
                io.value(hh);
                io.value(a.id);
                std::string root = path_text(a.root);
                io.string(root);
            }
        } else {
            archives.clear();
            for (uint64_t i = 0; i < n && io.ok(); i++) {
                uint64_t h = 0;
                Archive a{};
                std::string root;
                io.value(h);
                io.value(a.id);
                io.string(root);
                a.root = path_from(root);
                if (io.disk_untouched && !a.root.empty() && !fs::in_data_folder(a.root))
                    io.fail("an archive outside the data folder");
                archives[h] = a;
            }
        }
        io.value(next_archive);
    }

    stdfs::path save_root() const { return game_root() / "save"; }
    // SD-card extra data, by extdata id
    stdfs::path extdata_root(uint32_t low, uint32_t high) const {
        char name[24];
        std::snprintf(name, sizeof name, "%08x%08x", high, low);
        return platform::state_dir() / "extdata" / name;
    }
    stdfs::path secure_value_path(uint32_t slot) const {
        return game_root() / ("save_secure_value_" + std::to_string(slot) + ".bin");
    }

    // The console's format erases everything. A save the store keeps goes to its history first, and
    // the history stays.
    void clear_save_folder() const {
        std::error_code ec;
        fs::SaveStore *store = save_store.load(std::memory_order_acquire);
        if (!store) {
            stdfs::remove_all(save_root(), ec);
            return;
        }
        std::vector<stdfs::path> all;
        for (auto it = stdfs::directory_iterator(save_root(), ec), end = stdfs::directory_iterator();
             !ec && it != end; it.increment(ec)) {
            all.push_back(it->path());
        }
        for (const stdfs::path &p : all) {
            if (store->owns(p)) forget_refused(p), store->removed(p);
        }
        for (const stdfs::path &p : all) {
            if (p.filename() != "history") stdfs::remove_all(p, ec);
        }
    }

    // opens archive `id`; result code on failure
    uint32_t open_archive(uint32_t id, const Path &path, Archive *out) {
        std::error_code ec;
        switch (id) {
        case SELF_NCCH:
        case NCCH:
            *out = {id, {}};
            return kernel::RESULT_OK;
        case SAVE_DATA:
            if (!stdfs::exists(save_root(), ec)) return ERR_NOT_FORMATTED;
            *out = {id, save_root()};
            return kernel::RESULT_OK;
        case EXT_SAVE_DATA: { // binary path: media type, extdata id low, high
            uint32_t w[3] = {};
            std::memcpy(w, path.data.data(), std::min<size_t>(path.data.size(), sizeof w));
            stdfs::path root = extdata_root(w[1], w[2]);
            if (!stdfs::exists(root, ec)) return ERR_EXTDATA_NOT_FOUND;
            *out = {id, root};
            return kernel::RESULT_OK;
        }
        case SDMC: {
            stdfs::path root = platform::state_dir() / "sdmc";
            stdfs::create_directories(root, ec);
            *out = {id, root};
            return kernel::RESULT_OK;
        }
        case SHARED_EXT_SAVE_DATA: {
            // binary path: media type, extdata id (u64)
            uint32_t ext_id = path.data.size() >= 8 ? uint32_t(path.data[4] | (path.data[5] << 8) |
                                                                (path.data[6] << 16) | (path.data[7] << 24))
                                                     : 0;
            char name[16];
            std::snprintf(name, sizeof name, "%08x", ext_id);
            stdfs::path root = platform::state_dir() / "extdata" / "shared" / name;
            if (ext_id == PLAY_COINS_EXTDATA) create_play_coins(root);
            if (!stdfs::exists(root, ec)) {
                LOG("fs: shared extdata %08x not present", ext_id);
                return ERR_ARCHIVE_NOT_FOUND;
            }
            *out = {id, root};
            return kernel::RESULT_OK;
        }
        default: {
            std::string bytes;
            for (uint8_t b : path.data) {
                char buf[4];
                std::snprintf(buf, sizeof buf, "%02x", b);
                bytes += buf;
            }
            LOG("fs: archive %#x (path type %u: %s) unsupported; returning %#x", id, path.type,
                bytes.c_str(), ERR_ARCHIVE_NOT_FOUND);
            return ERR_ARCHIVE_NOT_FOUND;
        }
        }
    }

    Archive *archive(uint32_t lo, uint32_t hi) {
        auto it = archives.find(uint64_t(lo) | (uint64_t(hi) << 32));
        return it == archives.end() ? nullptr : &it->second;
    }

    // opens a file in an archive; result code, and the file on success
    uint32_t open_file(const Archive &a, const Path &path, uint32_t flags, std::shared_ptr<File> *out) {
        auto f = std::make_shared<File>();
        if (a.root.empty()) {
            // RomFS: binary path whose first word is the content type (0 = RomFS, 5 = the update's
            // RomFS, which a game with no update installed doesn't find)
            uint32_t type = 0;
            if (path.data.size() >= 4) std::memcpy(&type, path.data.data(), 4);
            if (type == 5 && !dump().has_update()) return ERR_FILE_NOT_FOUND;
            if (type == 2 && path.data.size() >= 12 && std::memcmp(&path.data[4], "icon\0\0\0", 8) == 0 &&
                !dump().icon().empty()) { // the game reads there which network agreement it asks for
                f->romfs = f->icon = true;
                *out = f;
                return kernel::RESULT_OK;
            }
            if (type != 0 && type != 5) {
                LOG("fs: NCCH content type %u not supported (%zu bytes: %.8s)", type, path.data.size(),
                    path.data.size() >= 12 ? std::string(path.data.begin() + 4, path.data.begin() + 12).c_str() : "");
                return ERR_FILE_NOT_FOUND;
            }
            f->romfs = true, f->update = type == 5;
            if (f->update) LOG("fs: the game opened its update's RomFS");
            *out = f;
            return kernel::RESULT_OK;
        }
        auto p = host_path(a.root, path);
        if (!p || !is_safe_archive_child(a.root, *p)) return ERR_PATH_NOT_FOUND;
        std::error_code ec;
        bool write = flags & 2, create = flags & 4;
        if (a.id == SAVE_DATA) f->stored = open_stored(*p);
        if (!stdfs::exists(*p, ec) || ec) {
            if (!create) return ERR_FILE_NOT_FOUND;
            std::ofstream(*p, std::ios::binary);
        }
        f->is_save_archive = (a.id == SAVE_DATA);
        f->writable = write;
        f->host_path = *p;
        {
            std::lock_guard lk(host_files_lock);
            if (!f->stored) {
                f->host.open(*p, std::ios::binary | std::ios::in | (write ? std::ios::out : std::ios::openmode{}));
                if (!f->host) return ERR_FILE_NOT_FOUND;
            }
            open_host_files.insert(f.get());
        }
        *out = f;
        return kernel::RESULT_OK;
    }

    void reply_file(Request &req, uint32_t result, const std::shared_ptr<File> &f, const char *what,
                    const Path &path) {
        LOG_IPC("fs %s \"%s\" -> %08x", what, path.type == PATH_BINARY ? "<binary>" : path.text().c_str(), result);
        if (result != kernel::RESULT_OK) {
            req.reply(1, 0, result);
            return;
        }
        auto r = req.reply(1, 2);
        r.push_handles({kernel::add_handle(std::make_shared<kernel::Session>(f))}, true);
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0801: // Initialize
        case 0x0861: // InitializeWithSdkVersion
        case 0x0862: // SetPriority
            req.reply(1, 0);
            break;
        case 0x0863: { // GetPriority
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x080C: { // OpenArchive(id, path type, size, path) -> archive handle
            Archive a;
            Path path = read_path(req.arg(1), req.arg(2), req.arg(4));
            uint32_t result = open_archive(req.arg(0), path, &a);
            if (req.arg(0) == EXT_SAVE_DATA && path.data.size() >= 12) { // which game's extdata
                uint32_t low, high;
                std::memcpy(&low, path.data.data() + 4, 4);
                std::memcpy(&high, path.data.data() + 8, 4);
                LOG_IPC("fs OpenArchive %#x (extdata %08x%08x) -> %08x", req.arg(0), high, low, result);
            } else {
                LOG_IPC("fs OpenArchive %#x -> %08x", req.arg(0), result);
            }
            if (result != kernel::RESULT_OK) {
                req.reply(1, 0, result);
                break;
            }
            uint64_t h = next_archive++;
            archives[h] = a;
            auto r = req.reply(3, 0);
            r.push64(h);
            break;
        }
        case 0x080D: // ControlArchive(archive, action, ...): commit/flush save data to disk
            fs::flush_all();
            req.reply(1, 0);
            break;
        case 0x080E: // CloseArchive(handle)
            archives.erase(uint64_t(req.arg(0)) | (uint64_t(req.arg(1)) << 32));
            req.reply(1, 0);
            break;
        case 0x0802: { // OpenFile(transaction, archive, path type, size, flags, attributes, path)
            Archive *a = archive(req.arg(1), req.arg(2));
            Path path = read_path(req.arg(3), req.arg(4), req.arg(8));
            std::shared_ptr<File> f;
            uint32_t result = a ? open_file(*a, path, req.arg(5), &f) : kernel::RESULT_INVALID_HANDLE;
            reply_file(req, result, f, "OpenFile", path);
            break;
        }
        case 0x0803: { // OpenFileDirectly(transaction, archive id, archive path, file path, flags, attrs)
            Archive a;
            Path apath = read_path(req.arg(2), req.arg(3), req.arg(9));
            Path fpath = read_path(req.arg(4), req.arg(5), req.arg(11));
            uint32_t result = open_archive(req.arg(1), apath, &a);
            std::shared_ptr<File> f;
            if (result == kernel::RESULT_OK) result = open_file(a, fpath, req.arg(6), &f);
            reply_file(req, result, f, "OpenFileDirectly", fpath);
            break;
        }
        case 0x0804:   // DeleteFile(transaction, archive, path type, size, path)
        case 0x0806:   // DeleteDirectory
        case 0x0807: { // DeleteDirectoryRecursively
            Archive *a = archive(req.arg(1), req.arg(2));
            Path path = read_path(req.arg(3), req.arg(4), req.arg(6));
            auto p = a && !a->root.empty() ? host_path(a->root, path) : std::nullopt;
            uint32_t result;
            std::error_code ec;
            if (!p || !is_safe_archive_child(a->root, *p) || !stdfs::exists(*p, ec) || ec) {
                result = req.id() == 0x0804 ? ERR_FILE_NOT_FOUND : ERR_PATH_NOT_FOUND;
            } else {
                fs::SaveStore *store = save_store.load(std::memory_order_acquire);
                if (store && a->id == SAVE_DATA && store->owns(*p)) forget_refused(*p), store->removed(*p);
                else if (req.id() == 0x0807) stdfs::remove_all(*p, ec);
                else stdfs::remove(*p, ec);
                result = ec ? ERR_PATH_NOT_FOUND : kernel::RESULT_OK;
            }
            LOG_IPC("fs Delete \"%s\" -> %08x", path.text().c_str(), result);
            req.reply(1, 0, result);
            break;
        }
        case 0x0805:   // RenameFile(transaction, src archive, src type, src size, dst archive, dst type, dst size)
        case 0x080A: { // RenameDirectory
            Archive *sa = archive(req.arg(1), req.arg(2)), *da = archive(req.arg(5), req.arg(6));
            Path src = read_path(req.arg(3), req.arg(4), req.arg(10));
            Path dst = read_path(req.arg(7), req.arg(8), req.arg(12));
            auto sp = sa && !sa->root.empty() ? host_path(sa->root, src) : std::nullopt;
            auto dp = da && !da->root.empty() ? host_path(da->root, dst) : std::nullopt;
            uint32_t result = ERR_PATH_NOT_FOUND;
            std::error_code ec;
            if (sp && dp && is_safe_archive_child(sa->root, *sp) && is_safe_archive_child(da->root, *dp) &&
                stdfs::exists(*sp, ec) && !ec) {
                if (stdfs::exists(*dp, ec) && !ec) {
                    result = ERR_ALREADY_EXISTS;
                } else {
                    ec.clear();
                    stdfs::rename(*sp, *dp, ec);
                    result = ec ? ERR_PATH_NOT_FOUND : kernel::RESULT_OK;
                }
            }
            req.reply(1, 0, result);
            break;
        }
        case 0x0808: { // CreateFile(transaction, archive, path type, size, attributes, file size, path)
            Archive *a = archive(req.arg(1), req.arg(2));
            Path path = read_path(req.arg(3), req.arg(4), req.arg(9));
            uint64_t size = uint64_t(req.arg(6)) | (uint64_t(req.arg(7)) << 32);
            auto p = a && !a->root.empty() ? host_path(a->root, path) : std::nullopt;
            uint32_t result;
            std::error_code ec;
            if (!p || !is_safe_archive_child(a->root, *p) || !stdfs::exists(p->parent_path(), ec) || ec) {
                result = ERR_PATH_NOT_FOUND;
            } else if (stdfs::exists(*p, ec) && !ec) {
                result = ERR_ALREADY_EXISTS;
            } else {
                std::ofstream out(*p, std::ios::binary);
                bool opened = bool(out);
                out.close();
                if (!opened) {
                    result = ERR_PATH_NOT_FOUND;
                } else {
                    ec.clear();
                    stdfs::resize_file(*p, size, ec);
                    result = ec ? ERR_PATH_NOT_FOUND : kernel::RESULT_OK;
                }
            }
            LOG_IPC("fs CreateFile \"%s\" (%llu bytes) -> %08x", path.text().c_str(), (unsigned long long)size,
                    result);
            req.reply(1, 0, result);
            break;
        }
        case 0x0809: { // CreateDirectory(transaction, archive, path type, size, attributes, path)
            Archive *a = archive(req.arg(1), req.arg(2));
            Path path = read_path(req.arg(3), req.arg(4), req.arg(7));
            auto p = a && !a->root.empty() ? host_path(a->root, path) : std::nullopt;
            std::error_code ec;
            uint32_t result = !p                                         ? ERR_PATH_NOT_FOUND
                              : is_archive_root(a->root, *p)             ? ERR_DIR_ALREADY_EXISTS
                              : !is_safe_archive_child(a->root, *p)      ? ERR_PATH_NOT_FOUND
                              : (stdfs::exists(*p, ec) && !ec)           ? ERR_DIR_ALREADY_EXISTS
                              : (stdfs::create_directory(*p, ec) && !ec) ? kernel::RESULT_OK
                                                                         : ERR_PATH_NOT_FOUND;
            req.reply(1, 0, result);
            break;
        }
        case 0x080B: { // OpenDirectory(archive, path type, size, path) -> directory
            Archive *a = archive(req.arg(0), req.arg(1));
            Path path = read_path(req.arg(2), req.arg(3), req.arg(5));
            auto p = a && !a->root.empty() ? host_path(a->root, path) : std::nullopt;
            std::error_code ec;
            if (!p || !stdfs::is_directory(*p, ec) || ec) {
                req.reply(1, 0, ERR_PATH_NOT_FOUND);
                break;
            }
            auto d = std::make_shared<Directory>();
            auto it = stdfs::directory_iterator(*p, ec);
            if (ec) {
                req.reply(1, 0, ERR_PATH_NOT_FOUND);
                break;
            }
            for (auto end = stdfs::directory_iterator(); !ec && it != end; it.increment(ec)) {
                fs::SaveStore *store = save_store.load(std::memory_order_acquire);
                if (store && a->id == SAVE_DATA && store->hidden(it->path().filename().string())) continue;
                std::error_code eec;
                bool is_dir = it->is_directory(eec);
                if (eec) continue;
                uint64_t sz = 0;
                if (!is_dir) {
                    auto fsz = it->file_size(eec);
                    sz = eec ? 0 : uint64_t(fsz);
                }
                d->entries.push_back({it->path().filename().string(), is_dir, sz});
            }
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(std::make_shared<kernel::Session>(d))}, true);
            break;
        }
        case 0x0812: { // GetFreeBytes(archive)
            auto r = req.reply(3, 0);
            r.push64(512ull << 20);
            break;
        }
        case 0x0817:   // IsSdmcDetected: the user data folder stands in for the SD card
        case 0x0818: { // IsSdmcWritable
            auto r = req.reply(2, 0);
            r.push(1);
            break;
        }
        case 0x0851: { // CreateExtSaveData(media, id low, id high, unknown, dirs, files, size lo/hi, icon size, icon)
            stdfs::path root = extdata_root(req.arg(1), req.arg(2));
            std::error_code ec;
            stdfs::create_directories(root, ec);
            LOG("fs: created extra save data %s", root.string().c_str());
            req.reply(1, 0);
            break;
        }
        case 0x0852: { // DeleteExtSaveData(media, id low, id high, unknown)
            std::error_code ec;
            stdfs::remove_all(extdata_root(req.arg(1), req.arg(2)), ec);
            req.reply(1, 0);
            break;
        }
        case 0x0821: { // CardSlotIsInserted
            auto r = req.reply(2, 0);
            r.push(1);
            break;
        }
        case 0x0845: { // GetFormatInfo(archive id, path) -> total size, directories, files, duplicate data
            std::error_code ec;
            if (req.arg(0) == SAVE_DATA && !stdfs::exists(save_root(), ec)) {
                req.reply(1, 0, ERR_NOT_FORMATTED);
                break;
            }
            auto r = req.reply(5, 0);
            r.push(512 << 10);
            r.push(32);
            r.push(32);
            r.push(0);
            break;
        }
        // Secure values guard against restoring old saves; the game stores one per slot and
        // checks it against the save. Kept next to the save directory, not inside it.
        case 0x0875: { // SetThisSaveDataSecureValue(?, ?, slot, value lo, value hi, ?)
            uint64_t value = req.arg(3) | (uint64_t(req.arg(4)) << 32);
            std::ofstream out(secure_value_path(req.arg(2)), std::ios::binary);
            out.write(reinterpret_cast<const char *>(&value), sizeof value);
            out.flush();
            req.reply(1, 0);
            break;
        }
        case 0x086F: { // GetThisSaveDataSecureValue(slot) -> exists, is gamecard, value
            uint64_t value = 0;
            bool exists = bool(std::ifstream(secure_value_path(req.arg(0)), std::ios::binary)
                                   .read(reinterpret_cast<char *>(&value), sizeof value));
            auto r = req.reply(5, 0);
            r.push(exists);
            r.push(1);
            r.push64(exists ? value : 0);
            break;
        }
        case 0x084C: // FormatSaveData(archive id, path, block size, dirs, files, buckets, duplicate data)
            if (req.arg(0) == SAVE_DATA) {
                fs::flush_all();
                std::error_code ec;
                clear_save_folder();
                ec.clear();
                for (auto it = stdfs::directory_iterator(game_root(), ec), end = stdfs::directory_iterator();
                     !ec && it != end; it.increment(ec)) {
                    if (it->path().filename().string().starts_with("save_secure_value_")) {
                        std::error_code rec;
                        stdfs::remove(it->path(), rec);
                    }
                }
                ec.clear();
                stdfs::create_directories(save_root(), ec);
                LOG("fs: formatted save data at %s", save_root().string().c_str());
            }
            req.reply(1, 0);
            break;
        default:
            unimplemented(*this, req);
        }
    }
};

} // namespace

namespace fs {
void flush_all() {
    std::vector<std::shared_ptr<StoredSave>> saves;
    {
        std::lock_guard lk(host_files_lock);
        for (File *f : open_host_files) f->flush_locked();
        for (auto &[path, save] : stored_saves) {
            if (auto open = save.lock()) saves.push_back(std::move(open));
        }
    }
    for (const auto &save : saves) commit_stored(save);
}

bool save_refused() {
    std::lock_guard lk(host_files_lock);
    return !refused_saves.empty();
}

uint32_t refused_saves_written() { return refused_written.load(); }

void retry_refused_saves() {
    std::vector<std::shared_ptr<StoredSave>> saves;
    {
        std::lock_guard lk(host_files_lock);
        for (const auto &[path, save] : refused_saves) saves.push_back(save);
    }
    for (const auto &save : saves) {
        bool wrote = false;
        if (!commit_stored(save, &wrote) || !wrote) continue; // not a save deleted meanwhile
        uint64_t size = 0;
        {
            std::lock_guard lk(host_files_lock);
            if (std::any_of(save->bytes.begin(), save->bytes.end(), [](uint8_t b) { return b != 0; })) size = save->bytes.size();
        }
        if (auto cb = save_write_cb.load(std::memory_order_acquire); cb && size) cb(save->path, size);
    }
}

void wait_for_frames(int (*frames)()) { load_frames = frames; }

bool saves_settled() {
    std::lock_guard lk(host_files_lock);
    if (!refused_saves.empty()) return false;
    for (const auto &[path, held] : stored_saves) {
        if (const auto save = held.lock(); save && save->version != save->committed) return false;
    }
    return true;
}

std::vector<stdfs::path> kept_folders() {
    const stdfs::path top = platform::state_dir();
    return {game_root(), top / "extdata", top / "sdmc", top / "cec"};
}

bool in_data_folder(const stdfs::path &p) {
    std::error_code ec, ec2;
    const stdfs::path root = stdfs::weakly_canonical(platform::state_dir(), ec), at = stdfs::weakly_canonical(p, ec2);
    if (ec || ec2 || root.empty()) return false;
    const stdfs::path rel = at.lexically_relative(root);
    return !rel.empty() && *rel.begin() != "..";
}

void set_save_store(SaveStore *store) { save_store.store(store, std::memory_order_release); }

void set_save_write_callback(SaveWriteCallback cb) {
    save_write_cb.store(cb, std::memory_order_release);
}

std::optional<std::filesystem::path> resolve_archive_path(const std::filesystem::path &root, uint32_t path_type,
                                                          const std::vector<uint8_t> &raw) {
    return host_path(root, Path{path_type, raw});
}

bool is_safe_delete_target(const std::filesystem::path &root, const std::filesystem::path &target) {
    return is_safe_archive_child(root, target);
}

void format_short_name_83(const std::string &name, uint8_t stem_out[8], uint8_t ext_out[3]) {
    format_short_83(name, stem_out, ext_out);
}
} // namespace fs

void register_fs() {
    register_service({"fs:USER"}, std::make_shared<FsUser>());
    register_dynamic("fs.file", [] { return std::shared_ptr<Service>(std::make_shared<File>()); });
    register_dynamic("fs.directory", [] { return std::shared_ptr<Service>(std::make_shared<Directory>()); });
}

} // namespace hle
