// The one-time resume file (see resume_file.h).
//
// Copyright (c) 2026 NassCT
#include "resume_file.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <system_error>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace resume_file {

namespace fs = std::filesystem;
bool (*fails)(const char *step) = nullptr;

namespace {

bool broken(const char *step) { return fails && fails(step); }

constexpr char MAGIC[8] = {'I', 'E', 'R', 'E', 'S', 'U', 'M', 'E'};
constexpr uint32_t VERSION = 1;
// magic, version, zero, size, stored, made_by, saves, print of the stored bytes, print of all that
constexpr size_t AT_VERSION = 8, AT_SIZE = 16, AT_STORED = 24, AT_MADE_BY = 32, AT_SAVES = 64, AT_BYTES = 96,
                 AT_HEAD = 128, HEAD = 160;

void put(uint8_t *p, uint64_t v, int n) {
    for (int i = 0; i < n; i++) p[i] = uint8_t(v >> (8 * i));
}
uint64_t get(const uint8_t *p, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v |= uint64_t(p[i]) << (8 * i);
    return v;
}

Print print_of(const void *data, size_t size) {
    Sha256 h;
    h.add(data, size);
    return h.done();
}

fs::path beside(const fs::path &file, const char *suffix) {
    fs::path p = file;
    p += suffix;
    return p;
}

// A plain file, never through a link; made new when it writes.
class Handle {
public:
    Handle(const fs::path &p, bool writing) {
#ifdef _WIN32
        fd_ = writing ? _wopen(p.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE)
                      : _wopen(p.c_str(), _O_RDONLY | _O_BINARY);
#else
        fd_ = writing ? ::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600)
                      : ::open(p.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        struct stat st {};
        if (fd_ >= 0 && (::fstat(fd_, &st) != 0 || !S_ISREG(st.st_mode))) close();
#endif
    }
    ~Handle() { close(); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    explicit operator bool() const { return fd_ >= 0; }

    bool write(const uint8_t *p, size_t n) {
        while (n) {
            const unsigned step = unsigned(std::min<size_t>(n, size_t(1) << 20));
#ifdef _WIN32
            const int done = ::_write(fd_, p, step);
#else
            const ssize_t done = ::write(fd_, p, step);
            if (done < 0 && errno == EINTR) continue;
#endif
            if (done <= 0) return false;
            p += done, n -= size_t(done);
        }
        return true;
    }
    // how many bytes there were, up to n; -1: an error
    int64_t read(uint8_t *p, size_t n) {
        size_t got = 0;
        while (got < n) {
            const unsigned step = unsigned(std::min<size_t>(n - got, size_t(1) << 20));
#ifdef _WIN32
            const int done = ::_read(fd_, p + got, step);
#else
            const ssize_t done = ::read(fd_, p + got, step);
            if (done < 0 && errno == EINTR) continue;
#endif
            if (done < 0) return -1;
            if (!done) break;
            got += size_t(done);
        }
        return int64_t(got);
    }
    bool sync() {
#ifdef _WIN32
        return ::_commit(fd_) == 0;
#else
        return ::fsync(fd_) == 0;
#endif
    }
    bool close() {
        if (fd_ < 0) return true;
        const int fd = fd_;
        fd_ = -1;
#ifdef _WIN32
        return ::_close(fd) == 0;
#else
        return ::close(fd) == 0;
#endif
    }

private:
    int fd_ = -1;
};

// The names in a folder, handed to the disk (Windows does it with the file).
bool sync_folder(const fs::path &folder) {
    if (broken("folder")) return false;
#ifdef _WIN32
    (void)folder;
    return true;
#else
    const int fd = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
#endif
}

bool gone(const fs::path &p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_type::not_found;
}

bool erase(const fs::path &p) {
    std::error_code ec;
    if (!broken("remove")) fs::remove(p, ec);
    return gone(p);
}

} // namespace

void Sha256::block(const uint8_t *p) {
    static constexpr uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        const uint32_t a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3)) + w[i - 7] +
               (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10));
    }
    std::array<uint32_t, 8> s = h_;
    for (int i = 0; i < 64; i++) {
        const uint32_t t1 = s[7] + (std::rotr(s[4], 6) ^ std::rotr(s[4], 11) ^ std::rotr(s[4], 25)) +
                            ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
        const uint32_t t2 = (std::rotr(s[0], 2) ^ std::rotr(s[0], 13) ^ std::rotr(s[0], 22)) +
                            ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        s = {t1 + t2, s[0], s[1], s[2], s[3] + t1, s[4], s[5], s[6]};
    }
    for (int i = 0; i < 8; i++) h_[size_t(i)] += s[size_t(i)];
}

void Sha256::add(const void *data, size_t size) {
    const uint8_t *p = static_cast<const uint8_t *>(data);
    size_t held = size_t(size_ % 64);
    size_ += size;
    if (held) {
        const size_t n = std::min(size, 64 - held);
        std::memcpy(rest_.data() + held, p, n);
        p += n, size -= n;
        if (held + n < 64) return;
        block(rest_.data());
    }
    for (; size >= 64; p += 64, size -= 64) block(p);
    if (size) std::memcpy(rest_.data(), p, size);
}

void Sha256::add(const std::string &text) {
    uint8_t n[8];
    put(n, text.size(), 8);
    add(n, 8);
    add(text.data(), text.size());
}

Print Sha256::done() {
    const uint64_t bits = size_ * 8;
    const uint8_t end[64] = {0x80};
    add(end, 1 + (119 - size_ % 64) % 64);
    uint8_t n[8];
    for (int i = 0; i < 8; i++) n[i] = uint8_t(bits >> (56 - 8 * i));
    add(n, 8);
    Print out;
    for (size_t i = 0; i < 32; i++) out[i] = uint8_t(h_[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

static std::atomic<bool> needed{false};
void want() { needed.store(true, std::memory_order_release); }

bool wanted() {
    static const bool on = [] {
        const char *asked = std::getenv("IE3_RESUME");
        return asked && std::strcmp(asked, "1") == 0;
    }();
    return on || needed.load(std::memory_order_acquire);
}

bool print_folders(const std::vector<fs::path> &folders, Print &print, std::string &why) {
    Sha256 h;
    uint64_t total = 0;
    const auto refuse = [&](const fs::path &p, const char *what) {
        why = p.filename().string() + ": " + what;
        return false;
    };
    for (size_t f = 0; f < folders.size(); f++) {
        h.add(std::to_string(f));
        std::error_code ec;
        if (gone(folders[f])) continue;
        std::vector<std::pair<std::string, fs::path>> files;
        auto it = fs::recursive_directory_iterator(folders[f], ec);
        for (const auto end = fs::recursive_directory_iterator(); !ec && it != end; it.increment(ec)) {
            const fs::file_type type = it->symlink_status(ec).type();
            if (ec) break;
            const std::u8string rel = it->path().lexically_relative(folders[f]).generic_u8string();
            if (type == fs::file_type::directory) {
                if (it->path().filename() == "history") it.disable_recursion_pending();
                else files.emplace_back(std::string(rel.begin(), rel.end()) + "/", fs::path());
            } else if (type == fs::file_type::regular) {
                files.emplace_back(std::string(rel.begin(), rel.end()), it->path());
            } else {
                return refuse(it->path(), "not a plain file");
            }
        }
        if (ec) return refuse(folders[f], "cannot be listed");
        std::sort(files.begin(), files.end());
        h.add(std::to_string(files.size()));
        for (const auto &[name, path] : files) {
            h.add(name);
            if (path.empty()) continue;
            Handle in(path, false);
            if (!in) return refuse(path, "cannot be read");
            std::vector<uint8_t> part(size_t(1) << 16);
            Sha256 bytes;
            for (;;) {
                const int64_t n = in.read(part.data(), part.size());
                if (n < 0) return refuse(path, "cannot be read");
                total += uint64_t(n);
                if (total > kMaxSaves) return refuse(path, "too much to check");
                bytes.add(part.data(), size_t(n));
                if (size_t(n) < part.size()) break;
            }
            const Print one = bytes.done();
            h.add(one.data(), one.size());
        }
    }
    print = h.done();
    return true;
}

bool discard(const fs::path &file) {
    const bool was = !gone(file);
    erase(beside(file, ".new"));
    erase(beside(file, ".taken"));
    if (!was) return true;
    return erase(file) && sync_folder(file.parent_path());
}

bool write(const fs::path &file, const Print &made_by, const Print &saves, uint64_t size,
           const std::vector<uint8_t> &packed, std::string &why) {
    const auto refuse = [&](const char *what) {
        why = what;
        discard(file);
        return false;
    };
    if (!discard(file)) return refuse("the one before cannot be removed");
    if (!size || size > kMaxSize || packed.empty() || packed.size() > kMaxSize) return refuse("its size");
    uint8_t head[HEAD] = {};
    std::memcpy(head, MAGIC, sizeof MAGIC);
    put(head + AT_VERSION, VERSION, 4);
    put(head + AT_SIZE, size, 8);
    put(head + AT_STORED, packed.size(), 8);
    std::memcpy(head + AT_MADE_BY, made_by.data(), 32);
    std::memcpy(head + AT_SAVES, saves.data(), 32);
    std::memcpy(head + AT_BYTES, print_of(packed.data(), packed.size()).data(), 32);
    std::memcpy(head + AT_HEAD, print_of(head, AT_HEAD).data(), 32);

    const fs::path fresh = beside(file, ".new");
    {
        Handle out(fresh, true);
        if (!out || broken("open")) return refuse("it cannot be made");
        if (!out.write(head, HEAD) || broken("write") || !out.write(packed.data(), packed.size())) return refuse("it cannot be written");
        if (broken("sync") || !out.sync() || !out.close()) return refuse("the disk did not take it");
    }
    std::error_code ec;
    if (!broken("rename")) fs::rename(fresh, file, ec);
    if (ec || gone(file)) return refuse("it cannot be put in place");
    if (!sync_folder(file.parent_path())) return refuse("the disk did not take its name");
    return true;
}

Taken take(const fs::path &file, const Print &made_by, const Print &saves) {
    Taken out;
    const fs::path taken = beside(file, ".taken");
    erase(beside(file, ".new"));
    erase(taken);
    out.there = !gone(file);
    if (!out.there) return out;
    Handle *reading = nullptr;
    const auto refuse = [&](const char *what) {
        out.why = what;
        out.packed.clear();
        if (reading) reading->close(); // Windows keeps a file that is open
        discard(file);
        return out;
    };
    std::error_code ec;
    if (!broken("rename")) fs::rename(file, taken, ec);
    if (ec || !gone(file) || !sync_folder(file.parent_path())) return refuse("it cannot be used up");

    Handle in(taken, false);
    reading = &in;
    uint8_t head[HEAD] = {};
    if (!in || in.read(head, HEAD) != int64_t(HEAD) || std::memcmp(head, MAGIC, sizeof MAGIC) != 0)
        return refuse("not one of ours");
    if (get(head + AT_VERSION, 4) != VERSION) return refuse("another version");
    if (std::memcmp(head + AT_HEAD, print_of(head, AT_HEAD).data(), 32) != 0) return refuse("damaged");
    if (std::memcmp(head + AT_MADE_BY, made_by.data(), 32) != 0) return refuse("another game, program or set of mods");
    if (std::memcmp(head + AT_SAVES, saves.data(), 32) != 0) return refuse("the saves changed since");
    const uint64_t stored = get(head + AT_STORED, 8);
    out.size = get(head + AT_SIZE, 8);
    const uint64_t there = fs::file_size(taken, ec);
    if (ec || !out.size || out.size > kMaxSize || !stored || stored > kMaxSize || there != HEAD + stored) return refuse("cut");
    out.packed.resize(size_t(stored));
    if (in.read(out.packed.data(), out.packed.size()) != int64_t(stored)) return refuse("cut");
    if (std::memcmp(head + AT_BYTES, print_of(out.packed.data(), out.packed.size()).data(), 32) != 0) return refuse("damaged");
    in.close();
    erase(taken);
    out.good = true;
    return out;
}

} // namespace resume_file
