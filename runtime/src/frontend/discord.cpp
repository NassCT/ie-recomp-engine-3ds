#include "discord.h"

#include "log.h"
#include "memory.h"
#include "ui/ui_lang.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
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
#include <fcntl.h>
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

constexpr int64_t kRetryNs = 20'000'000'000;
constexpr int64_t kMaxRetryNs = 300'000'000'000;
constexpr int64_t kSendGapNs = 4'000'000'000;
constexpr int64_t kReadyWaitNs = 3'000'000'000;
constexpr int64_t kIoTimeoutNs = 2'000'000'000;
#ifdef _WIN32
constexpr uint32_t kIoTimeoutMs = 2000;
#endif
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

#ifdef _WIN32
class IpcChannel {
public:
    ~IpcChannel() { close(); }

    bool open() {
        for (int n = 0; n < 10; ++n) {
            wchar_t name[32];
            swprintf(name, 32, L"\\\\.\\pipe\\discord-ipc-%d", n);
            HANDLE h = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OVERLAPPED, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!ev) {
                CloseHandle(h);
                return false;
            }
            handle_ = h;
            io_event_ = ev;
            return true;
        }
        return false;
    }
    bool is_open() const { return handle_ != INVALID_HANDLE_VALUE; }
    void close() {
        if (is_open()) {
            CancelIoEx(handle_, nullptr);
            CloseHandle(handle_);
        }
        handle_ = INVALID_HANDLE_VALUE;
        if (io_event_) {
            CloseHandle(io_event_);
            io_event_ = nullptr;
        }
    }
    bool write(const void *data, size_t size) {
        const auto *p = static_cast<const uint8_t *>(data);
        const int64_t deadline = now_ns() + kIoTimeoutNs;
        while (size > 0) {
            ResetEvent(io_event_);
            OVERLAPPED ov{};
            ov.hEvent = io_event_;
            DWORD written = 0;
            BOOL ok = WriteFile(handle_, p, DWORD(size), &written, &ov);
            if (!ok) {
                if (GetLastError() != ERROR_IO_PENDING) return false;
                const int64_t rem_ns = deadline - now_ns();
                const DWORD wait_ms = rem_ns > 0 ? DWORD(std::min<int64_t>(rem_ns / 1'000'000, kIoTimeoutMs)) : 0;
                if (WaitForSingleObject(io_event_, wait_ms) != WAIT_OBJECT_0) {
                    CancelIoEx(handle_, &ov);
                    GetOverlappedResult(handle_, &ov, &written, TRUE);
                    return false;
                }
                if (!GetOverlappedResult(handle_, &ov, &written, FALSE)) return false;
            }
            if (written == 0) return false;
            p += written;
            size -= size_t(written);
        }
        return true;
    }
    bool read(void *data, size_t size) {
        auto *p = static_cast<uint8_t *>(data);
        const int64_t deadline = now_ns() + kIoTimeoutNs;
        while (size > 0) {
            ResetEvent(io_event_);
            OVERLAPPED ov{};
            ov.hEvent = io_event_;
            DWORD got = 0;
            BOOL ok = ReadFile(handle_, p, DWORD(size), &got, &ov);
            if (!ok) {
                if (GetLastError() != ERROR_IO_PENDING) return false;
                const int64_t rem_ns = deadline - now_ns();
                const DWORD wait_ms = rem_ns > 0 ? DWORD(std::min<int64_t>(rem_ns / 1'000'000, kIoTimeoutMs)) : 0;
                if (WaitForSingleObject(io_event_, wait_ms) != WAIT_OBJECT_0) {
                    CancelIoEx(handle_, &ov);
                    GetOverlappedResult(handle_, &ov, &got, TRUE);
                    return false;
                }
                if (!GetOverlappedResult(handle_, &ov, &got, FALSE)) return false;
            }
            if (got == 0) return false;
            p += got;
            size -= size_t(got);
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
    HANDLE io_event_ = nullptr;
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
                    fcntl(fd, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
                    const int one = 1;
                    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                    timeval tv{};
                    tv.tv_sec = 2;
                    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                    if (::connect(fd, reinterpret_cast<const sockaddr *>(&addr), sizeof addr) == 0) {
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
        const auto *p = static_cast<const uint8_t *>(data);
        const int64_t deadline = now_ns() + kIoTimeoutNs;
        while (size > 0) {
            const ssize_t sent = send(fd_, p, size, MSG_NOSIGNAL);
            if (sent < 0 && errno == EINTR && now_ns() < deadline) continue;
            if (sent <= 0) return false;
            p += sent;
            size -= size_t(sent);
        }
        return true;
    }
    bool read(void *data, size_t size) {
        auto *p = static_cast<uint8_t *>(data);
        const int64_t deadline = now_ns() + kIoTimeoutNs;
        while (size > 0) {
            const ssize_t got = recv(fd_, p, size, 0);
            if (got < 0 && errno == EINTR && now_ns() < deadline) continue;
            if (got <= 0) return false;
            p += got;
            size -= size_t(got);
        }
        return true;
    }
    bool readable(bool &broken) {
        pollfd entry{fd_, POLLIN, 0};
        int ready = 0;
        do {
            ready = poll(&entry, 1, 0);
        } while (ready < 0 && errno == EINTR);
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
        if (!send(kHandshake, build_handshake_payload(shared_.app_id))) {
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
                // Never log the READY body or the user's Discord display name.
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
#ifdef _WIN32
        unsigned long pid = GetCurrentProcessId();
#else
        unsigned long pid = static_cast<unsigned long>(getpid());
#endif
        return build_localized_activity(st.title, st.subtitle, st.place, st.paused, shared_.started, pid, ++nonce_);
    }

    Shared &shared_;
    IpcChannel channel_;
    uint64_t nonce_ = 0;
    int64_t retry_ns_ = kRetryNs;
};

template <typename Fn> void mutate(Fn &&fn) {
    if (!g_shared) return;
    bool changed = false;
    {
        std::lock_guard lk(g_shared->mutex);
        changed = fn(g_shared->state);
        if (changed) g_shared->version++;
    }
    if (changed) g_shared->wake.notify_one();
}

} // namespace

std::string place_for_cro_modules(const std::vector<std::string> &modules, bool gameplay_active) {
    const char *key = place_key_for_cro_modules(modules, gameplay_active);
    if (!key) return {};
    if (std::strcmp(key, "Story mode") == 0) return ui::L("Story mode");
    if (std::strcmp(key, "Title screen") == 0) return ui::L("Title screen");
    return ui::L(key);
}

ie3_save::Ie3MemoryState read_live_ie3_memory_state(const std::vector<std::string> &loaded_modules) {
    if (!ie3_save::is_ina_main3ogre_loaded(loaded_modules)) return {};
    if (!mem::is_committed(ie3_save::kVaDataBase) || !mem::is_committed(ie3_save::kVaBssGuardEnd)) return {};
    for (uint32_t page = ie3_save::kVaDataBase; page <= ie3_save::kVaBssGuardEnd; page += mem::PAGE) {
        if (!mem::is_committed(page)) return {};
    }
    const size_t window_bytes =
        static_cast<size_t>(ie3_save::kVaBssGuardEnd - ie3_save::kVaDataBase) + static_cast<size_t>(mem::PAGE);
    return ie3_save::parse_memory_window(mem::ptr(ie3_save::kVaDataBase), window_bytes);
}

namespace {

std::string format_ie3_place(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                             bool gameplay_active, bool localized) {
    if (st.valid && st.scene_id != 0) {
        switch (st.scene_id) {
        case ie3_save::kSceneTitle:
        case ie3_save::kSceneLogo:
            return localized ? ui::L("Title screen") : "Title screen";
        case ie3_save::kSceneEndroll:
            return localized ? ui::L("Credits") : "Credits";
        case ie3_save::kScenePlay: {
            char buf[256];
            const unsigned home = st.home_score;
            const unsigned away = st.away_score;
            if (st.is_4v4) {
                if (!st.opponent_team_name.empty()) {
                    const char *fmt = localized ? ui::L("4v4 Battle vs %s (%u-%u)") : "4v4 Battle vs %s (%u-%u)";
                    std::snprintf(buf, sizeof buf, fmt, st.opponent_team_name.c_str(), home, away);
                } else {
                    const char *fmt = localized ? ui::L("4v4 Battle (%u-%u)") : "4v4 Battle (%u-%u)";
                    std::snprintf(buf, sizeof buf, fmt, home, away);
                }
            } else {
                if (!st.opponent_team_name.empty()) {
                    const char *fmt = localized ? ui::L("Match vs %s (%u-%u)") : "Match vs %s (%u-%u)";
                    std::snprintf(buf, sizeof buf, fmt, st.opponent_team_name.c_str(), home, away);
                } else {
                    const char *fmt = localized ? ui::L("Match (%u-%u)") : "Match (%u-%u)";
                    std::snprintf(buf, sizeof buf, fmt, home, away);
                }
            }
            return std::string(buf);
        }
        case ie3_save::kSceneAdventure: {
            std::string phase;
            if (st.live_chapter == 1 && st.story_step < ie3_save::kPrologueStepMax) {
                phase = localized ? ui::L("Prologue") : "Prologue";
            } else if (st.live_chapter >= 1 && st.live_chapter <= 10) {
                char buf[64];
                const char *fmt = localized ? ui::L("Chapter %d") : "Chapter %d";
                std::snprintf(buf, sizeof buf, fmt, static_cast<int>(st.live_chapter));
                phase = buf;
            } else if (st.live_chapter > 10) {
                phase = localized ? ui::L("Post-game") : "Post-game";
            } else {
                return localized ? ui::L("Story mode") : "Story mode";
            }
            if (!st.location_name.empty()) {
                phase += " · ";
                phase += st.location_name;
            }
            return phase;
        }
        default:
            break;
        }
    }
    if (localized) return place_for_cro_modules(modules, gameplay_active);
    const char *key = place_key_for_cro_modules(modules, gameplay_active);
    return key ? std::string(key) : std::string();
}

} // namespace

std::string place_for_ie3_state(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                                bool gameplay_active) {
    return format_ie3_place(st, modules, gameplay_active, true);
}

std::string english_place_for_ie3_state(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                                        bool gameplay_active) {
    return format_ie3_place(st, modules, gameplay_active, false);
}

std::string build_localized_activity(const std::string &title, const std::string &subtitle, const std::string &place,
                                     bool paused, int64_t started, unsigned long pid, uint64_t nonce) {
    ActivityPayload payload;
    payload.title = title;
    payload.subtitle = subtitle;
    payload.place = place;
    payload.state_label = paused ? ui::L("Paused") : ui::L("Playing");
    payload.started = started;
    payload.pid = pid;
    payload.nonce = nonce;
    return build_activity_payload(payload);
}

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
    mutate([paused](State &s) {
        if (s.paused == paused) return false;
        s.paused = paused;
        return true;
    });
}

void set_place(const std::string &place) {
    mutate([&place](State &s) {
        if (s.place == place) return false;
        s.place = place;
        return true;
    });
}

void refresh_language() {
    mutate([](State &) { return true; });
}

} // namespace frontend::discord
