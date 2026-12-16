#include "platform.h"

#include "frontend/games.h"
#include "log.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>

#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace platform {
namespace {

const char *non_empty_env(const char *name) {
    const char *v = std::getenv(name);
    return v && *v ? v : nullptr;
}

std::filesystem::path g_data_override;
std::filesystem::path g_shots_override;
std::filesystem::path g_config_override;
std::filesystem::path g_module_override;

} // namespace

void set_data_dir(const std::filesystem::path &dir) { g_data_override = dir; }
void set_shots_dir(const std::filesystem::path &dir) { g_shots_override = dir; }
void set_config_path(const std::filesystem::path &path) { g_config_override = path; }
void set_module_dir(const std::filesystem::path &dir) { g_module_override = dir; }
std::filesystem::path data_dir_override() { return g_data_override; }
std::filesystem::path shots_dir_override() { return g_shots_override; }

bool ie_recomp_mode() {
    return !g_data_override.empty() || !g_config_override.empty() || non_empty_env("NTR_DATA_DIR") != nullptr ||
           non_empty_env("NTR_CONFIG") != nullptr;
}

std::filesystem::path config_path() {
    if (!g_config_override.empty()) return g_config_override;
    if (auto p = non_empty_env("NTR_CONFIG")) return std::filesystem::path(p);
    return {};
}

std::filesystem::path module_dir() {
    if (!g_module_override.empty()) return g_module_override;
    if (auto p = non_empty_env("IE3_MODULE_DIR")) return std::filesystem::path(p);
    return {};
}

std::filesystem::path data_dir() {
    static std::filesystem::path dir = [] {
        if (!g_data_override.empty()) {
            std::filesystem::create_directories(g_data_override);
            return g_data_override;
        }
        if (auto ntr = non_empty_env("NTR_DATA_DIR")) {
            std::filesystem::path d(ntr);
            std::filesystem::create_directories(d);
            return d;
        }
        std::filesystem::path base;
#if defined(_WIN32)
        if (auto appdata = non_empty_env("APPDATA")) base = appdata;
#elif defined(__APPLE__)
        if (auto home = non_empty_env("HOME")) base = std::filesystem::path(home) / "Library" / "Application Support";
#else
        if (auto xdg = non_empty_env("XDG_DATA_HOME")) base = xdg;
        else if (auto home = non_empty_env("HOME")) base = std::filesystem::path(home) / ".local" / "share";
#endif
        if (base.empty()) fatal("could not find a user data directory");
        auto d = base / "yw2-recomp";
        std::filesystem::create_directories(d);
        return d;
    }();
    return dir;
}

std::filesystem::path shots_dir() {
    if (!g_shots_override.empty()) return g_shots_override;
    if (auto p = non_empty_env("NTR_SHOTS_DIR")) return std::filesystem::path(p);
    return data_dir() / "captures";
}

std::filesystem::path state_dir() {
    static std::filesystem::path dir = [] {
        const char *v = non_empty_env("YW2_STATE_DIR");
        if (!v) return data_dir();
        std::filesystem::path d = v;
        std::filesystem::create_directories(d);
        return d;
    }();
    return dir;
}

std::filesystem::path game_dir(uint64_t program_id) {
    if (!non_empty_env("YW2_STATE_DIR") && ie_recomp_mode()) {
        if (const char *stem = frontend::ie_stem(program_id)) {
            return state_dir() / "saves" / stem;
        }
    }
    char id[17];
    std::snprintf(id, sizeof id, "%016llx", (unsigned long long)program_id);
    return state_dir() / "games" / id;
}

int instance_slot() {
    static const int slot = [] {
        for (int n = 0; n < 16; n++) {
            std::filesystem::path lock = data_dir() / ("instance-" + std::to_string(n) + ".lock");
#if defined(_WIN32)
            // no sharing: a second process can't open it while this one has it open
            HANDLE h = CreateFileW(lock.wstring().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) return n; // kept open until the process ends
#else
            int fd = open(lock.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
            if (fd < 0) break;
            if (flock(fd, LOCK_EX | LOCK_NB) == 0) return n; // kept until the process ends
            close(fd);
#endif
        }
        return 0;
    }();
    return slot;
}

namespace {

uint64_t mix64(uint64_t x) { // splitmix64
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

uint64_t console_id_from(uint64_t bits) { return (bits & 0x7FFFFFFFFull) | ((bits >> 32) & 0xFFFF) << 48; }

} // namespace

uint64_t console_id() {
    static const uint64_t id = [] {
        std::filesystem::path file = data_dir() / "console_id";
        uint64_t base = 0;
        if (std::ifstream in(file); in) in >> std::hex >> base;
        if (!base) {
            std::random_device rd;
            base = console_id_from(uint64_t(rd()) << 32 | rd());
            std::ofstream(file) << std::hex << base << "\n";
            LOG("made this console's id: %016llx", (unsigned long long)base);
        }
        int slot = instance_slot();
        uint64_t mine = slot ? console_id_from(mix64(base + uint64_t(slot))) : base;
        if (slot) LOG("window %d on this PC: console id %016llx", slot + 1, (unsigned long long)mine);
        return mine;
    }();
    return id;
}

} // namespace platform
