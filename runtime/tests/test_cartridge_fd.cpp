// A synthetic NCCH over an already-open descriptor. No game code or assets.
#include "cartridge_fd.h"
#include "dump.h"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond); std::abort(); } } while (0)

namespace {
constexpr uint64_t kProgram = 0x00040000000F7F00ull; // header identity only

void put32(std::vector<uint8_t> &b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}
void put64(std::vector<uint8_t> &b, size_t at, uint64_t v) {
    for (int i = 0; i < 8; ++i) b[at + i] = uint8_t(v >> (8 * i));
}

std::vector<uint8_t> synthetic() {
    std::vector<uint8_t> b(0xe00);
    std::memcpy(&b[0x100], "NCCH", 4);
    put64(b, 0x118, kProgram);
    put32(b, 0x180, 0x400);
    b[0x18d] = 2; // executable content
    b[0x18f] = 4; // decrypted
    put32(b, 0x1a0, 3); put32(b, 0x1a4, 2); // ExeFS
    put32(b, 0x1b0, 5); put32(b, 0x1b4, 2); // RomFS
    std::memcpy(&b[0x600], ".code", 5);
    put32(b, 0x60c, 4);
    put32(b, 0x800, 0xe12fff1e); // invented test function: bx lr
    std::memcpy(&b[0xa00], "IVFC", 4);
    put32(b, 0xa4c, 9); // level 3 offset = 0x200
    put64(b, 0xa44, 0x200); // declared level 3 size
    for (size_t i = 0; i < 0x200; ++i) b[0xc00 + i] = uint8_t(i ^ 0x5a);
    return b;
}

struct TempFile {
    std::string path;
    int fd = -1;
    explicit TempFile(const std::vector<uint8_t> &bytes) {
        std::string name = (std::filesystem::temp_directory_path() / "ie3-descriptor-test-XXXXXX").string();
        std::vector<char> pattern(name.begin(), name.end()); pattern.push_back(0);
        fd = mkstemp(pattern.data()); CHECK(fd >= 0);
        path = pattern.data();
        size_t at = 0;
        while (at < bytes.size()) {
            ssize_t n = write(fd, bytes.data() + at, bytes.size() - at);
            if (n < 0 && errno == EINTR) continue;
            CHECK(n > 0);
            at += size_t(n);
        }
        CHECK(fsync(fd) == 0);
    }
    void unlink_name() { CHECK(unlink(path.c_str()) == 0); path.clear(); }
    void close_fd() { CHECK(close(fd) == 0); fd = -1; }
    ~TempFile() { if (fd >= 0) close(fd); if (!path.empty()) unlink(path.c_str()); }
};

void test_parse() {
    CHECK(cartridge_fd::parse("0") == 0);
    CHECK(cartridge_fd::parse("42") == 42);
    CHECK(cartridge_fd::parse(std::to_string(std::numeric_limits<int>::max())) == std::numeric_limits<int>::max());
    for (const char *v : {"", "-1", "+1", "3 ", " 3", "4junk", "4\n", "2147483648", "999999999999999999999", "/proc/self/fd/8"})
        CHECK(!cartridge_fd::parse(v));
}

void test_document_reader() {
    auto bytes = synthetic(); TempFile original(bytes);
    CHECK(lseek(original.fd, 123, SEEK_SET) == 123);
    auto doc = cartridge_fd::Document::duplicate(original.fd); CHECK(doc && doc->size() == bytes.size());
    CHECK(lseek(original.fd, 0, SEEK_CUR) == 123);
    cartridge_fd::Stream a(doc), b(doc);
    CHECK(a && b && a.tellg() == std::streampos(0) && b.tellg() == std::streampos(0));
    char first[4]; CHECK(a.seekg(0x100) && a.read(first, 4)); CHECK(std::memcmp(first, "NCCH", 4) == 0);
    CHECK(b.tellg() == std::streampos(0));
    CHECK(b.seekg(-2, std::ios::end)); CHECK(b.peek() == bytes[bytes.size() - 2]);
    CHECK(b.tellg() == std::streampos(bytes.size() - 2)); CHECK(b.get() == bytes[bytes.size() - 2]);
    CHECK(b.get() == bytes.back()); CHECK(b.get() == std::char_traits<char>::eof());
    b.clear(); CHECK(!b.seekg(-1, std::ios::beg));
    b.clear(); CHECK(!b.seekg(1, std::ios::end));
    CHECK(lseek(original.fd, 0, SEEK_CUR) == 123); // no shared seek position changes
    original.unlink_name(); original.close_fd();
    CHECK(a.seekg(0x100) && a.read(first, 4)); CHECK(std::memcmp(first, "NCCH", 4) == 0);
}

void test_dump_reader() {
    auto bytes = synthetic(); TempFile original(bytes);
    // The usual desktop path reader is not changed by the Android option.
    CHECK(peek_program_id(original.path) == kProgram);
    {
        Dump desktop(original.path);
        std::array<uint8_t, 4> disk{};
        CHECK(desktop.read_romfs(19, disk.data(), disk.size()) == disk.size());
        CHECK(std::memcmp(disk.data(), &bytes[0xc00 + 19], disk.size()) == 0);
    }
    CHECK(fchmod(original.fd, 0) == 0);
    if (geteuid() != 0) CHECK(!peek_program_id(original.path)); // no pathname read grant
    CHECK(lseek(original.fd, 17, SEEK_SET) == 17);
    CHECK(set_android_cartridge_fd(original.fd));
    CHECK(lseek(original.fd, 0, SEEK_CUR) == 17);
    original.unlink_name(); original.close_fd(); // no available pathname to reopen
    const char *source = android_cartridge_source();
    CHECK(peek_program_id(source) == kProgram);
    CHECK(peek_smdh(source).empty());
    Dump dump(source);
    CHECK(dump.program_id() == kProgram && dump.code().size() == 4);
    CHECK(dump.romfs_size() == 0x200);
    std::array<uint8_t, 16> read{};
    CHECK(dump.read_romfs(19, read.data(), read.size()) == read.size());
    CHECK(std::memcmp(read.data(), &bytes[0xc00 + 19], read.size()) == 0);
    CHECK(dump.read_romfs(0x1fe, read.data(), read.size()) == 2);
    CHECK(read[0] == bytes[0xdfe] && read[1] == bytes[0xdff]);
    // A vanished or nonseekable provider is refused, never copied/reopened.
    int fds[2]; CHECK(pipe(fds) == 0);
    CHECK(!set_android_cartridge_fd(fds[0]));
    CHECK(fcntl(fds[0], F_GETFD) >= 0); // caller still owns it
    close(fds[0]); close(fds[1]);
    CHECK(!peek_program_id(source));
    CHECK(!set_android_cartridge_fd(-1));
    // Existing reader still owns the verified descriptor even after registry changes.
    CHECK(dump.read_romfs(0, read.data(), read.size()) == read.size());
    CHECK(read[0] == bytes[0xc00]);
}
void test_bad_sizes_and_permissions() {
    TempFile empty({});
    CHECK(!cartridge_fd::Document::duplicate(empty.fd));
    auto bytes = synthetic(); TempFile original(bytes);
    const int write_only = open(original.path.c_str(), O_WRONLY | O_CLOEXEC);
    CHECK(write_only >= 0 && !cartridge_fd::Document::duplicate(write_only));
    CHECK(close(write_only) == 0);
    auto doc = cartridge_fd::Document::duplicate(original.fd); CHECK(doc && doc->size() == bytes.size());
    cartridge_fd::Stream stream(doc);
    CHECK(ftruncate(original.fd, 2) == 0);
    char out[4]; CHECK(!stream.read(out, sizeof out) && stream.gcount() == 2);
    CHECK(doc->read(doc->size(), out, sizeof out) == 0);
}
} // namespace

int main() {
    test_parse(); test_document_reader(); test_dump_reader(); test_bad_sizes_and_permissions();
    std::puts("Android cartridge descriptor reader: independent read/seek, closed/unlinked original, real NCCH/RomFS parser, invalid/pipe FD, desktop path: OK");
}
