#pragma once
// Android's Storage Access Framework grants an open descriptor, not permission
// to reopen its pathname. Use a retained duplicate and pread (independent logical
// cursors) for every native reader of the exact document Java has verified.
#if defined(__ANDROID__) || defined(IE3_TEST_ANDROID_FD)

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fcntl.h>
#include <istream>
#include <limits>
#include <memory>
#include <optional>
#include <streambuf>
#include <string_view>
#include <system_error>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>

namespace cartridge_fd {

inline constexpr char source[] = ":android-cartridge:";
inline constexpr uint64_t max_size = uint64_t(8) << 30; // same as the phone preparer

inline std::optional<int> parse(std::string_view text) {
    if (text.empty() || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    int fd = -1;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), fd);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || fd < 0) return std::nullopt;
    return fd;
}

class Document {
public:
    ~Document() { if (fd_ >= 0) close(fd_); }
    Document(const Document &) = delete;
    Document &operator=(const Document &) = delete;

    // The caller retains its descriptor. An owning duplicate keeps the same
    // already-open document, even when the provider's path cannot be opened.
    static std::shared_ptr<Document> duplicate(int fd) {
        if (fd < 0) return {};
        int copy;
        do { copy = fcntl(fd, F_DUPFD_CLOEXEC, 0); } while (copy < 0 && errno == EINTR);
        if (copy < 0) return {};
        // Construct with ownership immediately: early failures close the duplicate.
        auto result = std::shared_ptr<Document>(new Document(copy));
        // Do not change the original descriptor's shared seek position for a
        // regular file. Some document providers give a size only through seek.
        struct stat st {};
        if (fstat(copy, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
            result->size_ = uint64_t(st.st_size);
        } else {
            const off_t old = lseek(copy, 0, SEEK_CUR);
            if (old < 0) return {};
            const off_t end = lseek(copy, 0, SEEK_END);
            const off_t restored = lseek(copy, old, SEEK_SET);
            if (end <= 0 || restored != old) return {};
            result->size_ = uint64_t(end);
        }
        if (result->size_ == 0 || result->size_ > max_size) return {};
        // Reject write-only, non-random-access or vanished provider documents
        // before any NCCH parsing. This never changes the open file's position.
        char byte;
        if (result->read(0, &byte, 1) != 1) return {};
        return result;
    }

    uint64_t size() const { return size_; }

    // Short read at EOF/error, never writes outside the destination. The input
    // is bounded before converting offsets to off_t (ARM64 Android is 64-bit).
    size_t read(uint64_t offset, char *out, size_t count) const {
        if (offset >= size_ || count == 0) return 0;
        const uint64_t available = size_ - offset;
        count = size_t(std::min<uint64_t>(count, available));
        size_t done = 0;
        while (done < count) {
            const size_t want = std::min<size_t>(count - done, size_t(std::numeric_limits<ssize_t>::max()));
            ssize_t n = pread(fd_, out + done, want, off_t(offset + done));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            done += size_t(n);
        }
        return done;
    }

private:
    explicit Document(int fd) : fd_(fd) {}
    int fd_ = -1;
    uint64_t size_ = 0;
};

// The engine already parses through std::istream, so keep that same parser
// and read directly into its destination buffers. Each view owns an independent
// logical position even though its descriptor is shared with the verified one.
class Buffer : public std::streambuf {
public:
    explicit Buffer(std::shared_ptr<Document> doc) : doc_(std::move(doc)) {}

protected:
    int_type underflow() override {
        char byte;
        return doc_ && doc_->read(position_, &byte, 1) == 1 ? traits_type::to_int_type(byte) : traits_type::eof();
    }
    int_type uflow() override {
        const int_type c = underflow();
        if (!traits_type::eq_int_type(c, traits_type::eof())) ++position_;
        return c;
    }
    std::streamsize xsgetn(char *out, std::streamsize count) override {
        if (!doc_ || count <= 0) return 0;
        const auto n = doc_->read(position_, out, size_t(count));
        position_ += n;
        return std::streamsize(n);
    }
    std::streamsize showmanyc() override {
        return doc_ ? std::streamsize(doc_->size() - position_) : 0;
    }
    pos_type seekoff(off_type offset, std::ios_base::seekdir dir, std::ios_base::openmode which) override {
        if (!doc_ || (which & std::ios_base::in) == 0 || (which & std::ios_base::out) != 0) return pos_type(off_type(-1));
        uint64_t base;
        if (dir == std::ios_base::beg) base = 0;
        else if (dir == std::ios_base::cur) base = position_;
        else if (dir == std::ios_base::end) base = doc_->size();
        else return pos_type(off_type(-1));
        if (offset < 0) {
            const uint64_t distance = uint64_t(-(offset + 1)) + 1; // also handles min streamoff
            if (distance > base) return pos_type(off_type(-1));
            position_ = base - distance;
        } else {
            if (uint64_t(offset) > doc_->size() - base) return pos_type(off_type(-1));
            position_ = base + uint64_t(offset);
        }
        return pos_type(off_type(position_));
    }
    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }

private:
    std::shared_ptr<Document> doc_;
    uint64_t position_ = 0;
};

class Stream : public std::istream {
public:
    explicit Stream(std::shared_ptr<Document> doc) : std::istream(nullptr), buffer_(std::move(doc)) {
        rdbuf(&buffer_);
    }
private:
    Buffer buffer_;
};

} // namespace cartridge_fd
#endif
