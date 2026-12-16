#include "discord.h"

#include "log.h"
#include "ui/ui_lang.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#include <sys/un.h>
#include <unistd.h>
#endif

namespace frontend::discord {

namespace {

constexpr const char *kDefaultAppId = "1579259552942260304";
constexpr const char *kLogoUrl = "https://raw.githubusercontent.com/NassCT/ie-recomp/main/assets/discord/logo.png";
constexpr int64_t kRetryNs = 20'000'000'000;
constexpr int64_t kMaxRetryNs = 300'000'000'000;
constexpr int64_t kSendGapNs = 4'000'000'000;
constexpr int64_t kReadyWaitNs = 3'000'000'000;
constexpr uint32_t kMaxMessage = 64 * 1024;

enum Op : uint32_t { kHandshake = 0, kFrame = 1, kClose = 2, kPing = 3, kPong = 4 };

int64_t now_ns() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

uint32_t read_le32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

void write_le32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}

std::string json_escape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 8);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(char(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

std::string clip_field(std::string text) {
    if (text.size() > 127) text.resize(127);
    return text;
}

#ifdef _WIN32
class IpcChannel {
public:
    ~IpcChannel() { close(); }

    bool open() {
        for (int n = 0; n < 10; ++n) {
            wchar_t name[32];
            swprintf(name, 32, L"\\\\.\\pipe\\discord-ipc-%d", n);
            HANDLE h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            handle_ = h;
            return true;
        }
        return false;
    }
    bool is_open() const { return handle_ != INVALID_HANDLE_VALUE; }
    void close() {
        if (is_open()) CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    bool write(const void *data, size_t size) {
        DWORD written = 0;
        return WriteFile(handle_, data, DWORD(size), &written, nullptr) && written == size;
    }
    bool read(void *data, size_t size) {
        auto *p = static_cast<uint8_t *>(data);
        while (size > 0) {
            DWORD got = 0;
            if (!ReadFile(handle_, p, DWORD(size), &got, nullptr) || got == 0) return false;
            p += got;
            size -= got;
        }
        return true;
    }
    bool readable(bool &broken) {
        DWORD pending = 0;
        broken = !PeekNamedPipe(handle_, nullptr, 0, nullptr, &pending, nullptr);
        return broken || pending > 0;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};
#else
class IpcChannel {
public:
    ~IpcChannel() { close(); }

    bool open() {
        std::vector<std::string> roots;
        for (const char *var : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
            const char *value = std::getenv(var);
            if (!value || !*value) continue;
            std::string root = value;
            while (root.size() > 1 && root.back() == '/') root.pop_back();
            if (std::find(roots.begin(), roots.end(), root) == roots.end()) roots.push_back(root);
        }
        if (std::find(roots.begin(), roots.end(), "/tmp") == roots.end()) roots.push_back("/tmp");
        static const char *const kSubdirs[] = {
            "", "app/com.discordapp.Discord/", "snap.discord/",
            ".flatpak/com.discordapp.Discord/xdg-run/",
        };
        for (const std::string &root : roots) {
            for (const char *sub : kSubdirs) {
                for (int n = 0; n < 10; ++n) {
                    const std::string path = root + "/" + sub + "discord-ipc-" + std::to_string(n);
                    sockaddr_un addr{};
                    addr.sun_family = AF_UNIX;
                    if (path.size() >= sizeof addr.sun_path) continue;
                    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
                    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
                    if (fd < 0) return false;
                    if (::connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof addr) == 0) {
#ifdef SO_NOSIGPIPE
                        const int one = 1;
                        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                        timeval tv{};
                        tv.tv_sec = 2;
                        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                        fd_ = fd;
                        return true;
                    }
                    ::close(fd);
                }
            }
        }
        return false;
    }
    bool is_open() const { return fd_ >= 0; }
    void close() {
        if (is_open()) ::close(fd_);
        fd_ = -1;
    }
    bool write(const void *data, size_t size) {
        auto *p = static_cast<const uint8_t *>(data);
        while (size > 0) {
            const ssize_t sent = send(fd_, p, size, MSG_NOSIGNAL);
            if (sent <= 0) return false;
            p += sent;
            size -= size_t(sent);
        }
        return true;
    }
    bool read(void *data, size_t size) {
        auto *p = static_cast<uint8_t *>(data);
        while (size > 0) {
            const ssize_t got = recv(fd_, p, size, 0);
            if (got <= 0) return false;
            p += got;
            size -= size_t(got);
        }
        return true;
    }
    bool readable(bool &broken) {
        pollfd entry{fd_, POLLIN, 0};
        const int ready = poll(&entry, 1, 0);
        broken = ready < 0 || (entry.revents & (POLLERR | POLLNVAL));
        return broken || (ready > 0 && (entry.revents & (POLLIN | POLLHUP)));
    }

private:
    int fd_ = -1;
};
#endif

struct State {
    std::string title;
    std::string subtitle;
    std::string place;
    bool paused = false;
};

struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    State state;
    uint64_t version = 0;
    std::string app_id;
    int64_t started = 0;
};

Shared *g_shared = nullptr;

class Client {
public:
    explicit Client(Shared &shared) : shared_(shared) {}

    void run() {
        constexpr uint64_t kNothingSent = ~0ull;
        uint64_t sent_version = kNothingSent;
        int64_t next_attempt = 0;
        int64_t last_sent = -kSendGapNs;
        for (;;) {
            State st;
            uint64_t version;
            {
                std::unique_lock lk(shared_.mutex);
                shared_.wake.wait_for(lk, std::chrono::seconds(1));
                st = shared_.state;
                version = shared_.version;
            }
            const int64_t now = now_ns();
            if (!channel_.is_open()) {
                if (now < next_attempt) continue;
                next_attempt = now + retry_ns_;
                if (!connect()) continue;
                retry_ns_ = kRetryNs;
                sent_version = kNothingSent;
            }
            if (!handle_incoming()) {
                channel_.close();
                continue;
            }
            if (version == sent_version || now - last_sent < kSendGapNs) continue;
            if (!send(kFrame, build_activity(st))) {
                channel_.close();
                continue;
            }
            sent_version = version;
            last_sent = now;
        }
    }

private:
    bool send(uint32_t op, const std::string &body) {
        uint8_t header[8];
        write_le32(header, op);
        write_le32(header + 4, uint32_t(body.size()));
        return channel_.write(header, sizeof header) && channel_.write(body.data(), body.size());
    }

    bool receive(uint32_t &op, std::string &body) {
        uint8_t header[8];
        if (!channel_.read(header, sizeof header)) return false;
        op = read_le32(header);
        const uint32_t size = read_le32(header + 4);
        if (size > kMaxMessage) return false;
        body.assign(size, '\0');
        return channel_.read(body.data(), size);
    }

    bool handle_incoming() {
        for (;;) {
            bool broken = false;
            if (!channel_.readable(broken)) return true;
            uint32_t op = 0;
            std::string body;
            if (broken || !receive(op, body)) return false;
            if (op == kClose) return false;
            if (op == kPing && !send(kPong, body)) return false;
        }
    }

    bool connect() {
        if (!channel_.open()) return false;
        std::string handshake = "{\"v\":1,\"client_id\":" + json_escape(shared_.app_id) + "}";
        if (!send(kHandshake, handshake)) {
            channel_.close();
            return false;
        }
        const int64_t deadline = now_ns() + kReadyWaitNs;
        while (now_ns() < deadline) {
            bool broken = false;
            if (!channel_.readable(broken)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
            uint32_t op = 0;
            std::string body;
            if (broken || !receive(op, body)) break;
            if (op == kFrame && body.find("\"READY\"") != std::string::npos) {
                LOG("discord: connected");
                return true;
            }
            if (op == kClose) {
                retry_ns_ = std::min(retry_ns_ * 2, kMaxRetryNs);
                break;
            }
        }
        channel_.close();
        return false;
    }

    std::string build_activity(const State &st) {
        std::string details = clip_field(st.title.empty() ? "Inazuma Eleven 3" : st.title);
        if (!st.place.empty() && details.size() + st.place.size() + 6 < 128) {
            details += " · ";
            details += st.place;
        }
        std::string state = clip_field(st.paused ? ui::L("Paused") : ui::L("Playing"));
        std::string large_text = st.subtitle.empty() ? "IE Recomp" : st.subtitle;
#ifdef _WIN32
        unsigned long pid = GetCurrentProcessId();
#else
        unsigned long pid = static_cast<unsigned long>(getpid());
#endif
        std::ostringstream out;
        out << "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" << pid << ",\"activity\":{"
            << "\"details\":" << json_escape(details)
            << ",\"state\":" << json_escape(state)
            << ",\"assets\":{\"large_image\":" << json_escape(kLogoUrl)
            << ",\"large_text\":" << json_escape(clip_field(large_text)) << "}"
            << ",\"timestamps\":{\"start\":" << shared_.started << "}"
            << "}},\"nonce\":" << json_escape(std::to_string(++nonce_)) << "}";
        return out.str();
    }

    Shared &shared_;
    IpcChannel channel_;
    uint64_t nonce_ = 0;
    int64_t retry_ns_ = kRetryNs;
};

template <typename Fn> void mutate(Fn &&fn) {
    if (!g_shared) return;
    {
        std::lock_guard lk(g_shared->mutex);
        fn(g_shared->state);
        g_shared->version++;
    }
    g_shared->wake.notify_one();
}

} // namespace

void start(const std::string &game_title, const std::string &edition_subtitle) {
    if (g_shared) return;
    const char *override_id = std::getenv("NTR_DISCORD_APP_ID");
    std::string app_id = override_id && *override_id ? override_id : kDefaultAppId;
    if (app_id.empty()) return;
    g_shared = new Shared;
    g_shared->app_id = std::move(app_id);
    g_shared->started = int64_t(std::time(nullptr));
    g_shared->state.title = game_title;
    g_shared->state.subtitle = edition_subtitle;
    std::thread([shared = g_shared] { Client(*shared).run(); }).detach();
}

void set_paused(bool paused) {
    mutate([paused](State &s) { s.paused = paused; });
}

void set_place(const std::string &place) {
    mutate([&place](State &s) { s.place = place; });
}

void refresh_language() {
    mutate([](State &) {});
}

} // namespace frontend::discord
