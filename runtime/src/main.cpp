#include "dump.h"
#include "cartridge_fd.h"
#include "fault_report.h"
#include "frontend/games.h"
#include "mods.h"
#include "frontend/frontend.h"
#include "frontend/handoff.h"
#include "hle/fs.h"
#include "game/closed_services.h"
#include "game/go_walk.h"
#include "game/link_plus.h"
#include "game/other_versions.h"
#include "game/one_eye.h"
#include "game/wide_field.h"
#include "game/save_store.h"
#include "game_code.h"
#include "kernel/kernel.h"
#include "loader.h"
#include "log.h"
#include "memory.h"
#include "savestate.h"

#include "frontend/session.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#include <jni.h>
#endif

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/time.h>
#include <unistd.h>
#if defined(__linux__)
#include <ucontext.h> // the profiler (Linux only)
#endif

#include <map>
#endif

namespace {
GameImage game;

#if defined(__ANDROID__)
// GameActivity owns the dedicated ParcelFileDescriptor until SDL really runs
// this entry point. Merely returning argv does not transfer ownership: if SDL
// never starts or argv is invalid, Java closes its pending PFD on destruction.
// This handshake detaches exactly once, with an expected-number check on Java's
// held object; never close an arbitrary numeric descriptor supplied by argv.
int take_verified_android_fd(int expected) {
    auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    if (!env) return -1;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!activity) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return -1;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID take = cls ? env->GetMethodID(cls, "takeVerifiedCartridgeFd", "(I)I") : nullptr;
    if (!take || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (cls) env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
        return -1;
    }
    const jint owned = env->CallIntMethod(activity, take, jint(expected));
    const bool failed = env->ExceptionCheck();
    if (failed) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    // Java promises no exception after detaching; if JNI failed, the return
    // value is not a valid ownership token, so do not close it by number.
    if (failed || owned < 0) return -1;
    if (owned != expected) { close(owned); return -1; }
    return owned;
}

struct OwnedAndroidFd {
    explicit OwnedAndroidFd(int value) : fd(value) {}
    ~OwnedAndroidFd() { if (fd >= 0) close(fd); }
    OwnedAndroidFd(const OwnedAndroidFd &) = delete;
    OwnedAndroidFd &operator=(const OwnedAndroidFd &) = delete;
    int fd;
};
#endif

// on the game thread: load the dump (with its update, if there is one) and run it
void game_main(const char *dump_path) {
    std::string update; // its update (frontend::use_update, or found by the launcher)
    if (auto id = peek_program_id(dump_path)) update = frontend::update_for(*id);
    open_dump(dump_path, update);
    const frontend::KnownDump *known = frontend::find_dump(dump().program_id());
    mods::apply(dump(), known ? known->game : "", dump().program_id(), game::other_versions::tables(dump(), dump().program_id()));
    mem::init();
    if (!game_code::linked()) { // the clockwork program: the game's code is its module
        std::string why;
        if (!known) fatal("IE Recomp doesn't recognize this game.");
        if (!game_code::load_module(frontend::code_binary(*known, dump().has_update()), &why)) fatal("%s", why.c_str());
    }
    game_code::warm_up();
    game = load_game();
    const char *stem = frontend::ie_stem(dump().program_id());
    savestate::init(stem ? stem : "ie3");
    kernel::init(game);
    if (!known || std::string(known->game) == "ie3") { // on that game's own code addresses
        game::one_eye::install();
        game::closed_services::install();
        game::link_plus::install();
        game::other_versions::install();
        game::wide_field::install();
    }
    if (known && std::string(known->game) == "iego") {
        game::go_walk::install();
        hle::fs::wait_for_frames(frontend::game_frame_count);
    }
    kernel::run(game);
}

#ifndef _WIN32
void on_quit(int) { kernel::dump_threads(); }

// YW2_PROFILE=<file>: samples the host program counter of whichever thread is using CPU
// (SIGPROF), and on SIGTERM/SIGINT writes "<count> <offset in executable>" lines for
// `addr2line -f -C -e ie3_eur`
#if defined(__linux__) && defined(__x86_64__)
constexpr size_t PROFILE_MAX = 1 << 22;
uintptr_t *profile_samples;
std::atomic<size_t> profile_count{0};
const char *profile_path;

void on_prof(int, siginfo_t *, void *uc) {
    size_t i = profile_count.fetch_add(1, std::memory_order_relaxed);
    if (i < PROFILE_MAX) profile_samples[i] = uintptr_t(static_cast<ucontext_t *>(uc)->uc_mcontext.gregs[REG_RIP]);
}

void write_profile(int) {
    signal(SIGPROF, SIG_IGN);
    Dl_info info{};
    dladdr(reinterpret_cast<void *>(&write_profile), &info);
    uintptr_t base = uintptr_t(info.dli_fbase);
    std::map<uintptr_t, size_t> hist;
    size_t n = std::min(profile_count.load(), PROFILE_MAX);
    for (size_t i = 0; i < n; i++) hist[profile_samples[i]]++;
    // "<count> <offset>" for the game binary; "<count> lib:<library>:<symbol>" for shared libraries
    if (FILE *f = std::fopen(profile_path, "w")) {
        for (auto [pc, c] : hist) {
            Dl_info d{};
            if (dladdr(reinterpret_cast<void *>(pc), &d) && d.dli_fbase != info.dli_fbase) {
                const char *lib = d.dli_fname ? std::strrchr(d.dli_fname, '/') : nullptr;
                std::fprintf(f, "%zu lib:%s:%s:%#lx\n", c, lib ? lib + 1 : "?", d.dli_sname ? d.dli_sname : "?",
                             (unsigned long)(pc - uintptr_t(d.dli_fbase)));
            } else {
                std::fprintf(f, "%zu %#lx\n", c, (unsigned long)(pc - base));
            }
        }
        std::fclose(f);
    }
    _exit(0);
}

void start_profiler() {
    profile_path = std::getenv("YW2_PROFILE");
    if (!profile_path) return;
    profile_samples = new uintptr_t[PROFILE_MAX];
    struct sigaction sa {};
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, nullptr);
    signal(SIGTERM, write_profile);
    signal(SIGINT, write_profile);
    itimerval t{{0, 1000}, {0, 1000}}; // 1 kHz of CPU time
    setitimer(ITIMER_PROF, &t, nullptr);
}
#else
void start_profiler() {}
#endif

#endif
} // namespace

#include "platform.h"

#if defined(__ANDROID__)
// Called by SDLActivity in the isolated game process.
extern "C" __attribute__((visibility("default"))) int ie3_android_main(int argc, char **argv) {
#else
int main(int argc, char **argv) {
#endif
    log_cfg::init();
    install_fault_handler();
    kernel::host_thread_started = use_fault_stack;
#ifndef _WIN32
    signal(SIGQUIT, on_quit); // Ctrl+\ prints the guest threads
    start_profiler();
#endif
    auto print_usage = [&](std::FILE *out) {
        std::fprintf(out,
                     "IE Recomp 3DS engine\n"
                     "usage: %s [--launcher | --play] [--headless] [--benchmark] [--data-dir <dir>] "
                     "[--shots-dir <dir> | --captures-dir <dir>] [--config <file.ini>] [--module-dir <dir>] "
                     "[--mods <mod1,mod2>] [--update <update (.cia/.cxi)>] "
                     "[--check-save <ina3?_save.dat>] "
                     "[your decrypted game dump (.3ds/.cci/.cxi/.cia)]\n",
                     argv[0]);
    };
    const char *dump = nullptr;
#if defined(__ANDROID__)
    std::optional<int> cartridge_descriptor;
#endif
    bool force_launcher = false, play = false, end_of_opts = false;
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (!end_of_opts && std::strcmp(arg, "--") == 0) {
            end_of_opts = true;
            continue;
        }
        if (end_of_opts || arg[0] != '-' || arg[1] == '\0') {
            dump = arg;
            continue;
        }
        auto next_val = [&](const char *opt) -> const char * {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "option %s requires a value\n", opt);
                print_usage(stderr);
                return nullptr;
            }
            return argv[++i];
        };
        if (std::strcmp(arg, "--launcher") == 0) force_launcher = true;
        else if (std::strcmp(arg, "--play") == 0) play = true; // straight into the game
#if defined(__ANDROID__)
        else if (std::strcmp(arg, "--cartridge-fd") == 0) {
            const char *v = next_val(arg);
            if (!v || cartridge_descriptor) return 2;
            cartridge_descriptor = cartridge_fd::parse(v);
            if (!cartridge_descriptor) {
                std::fprintf(stderr, "Invalid Android cartridge descriptor.\n");
                return 2;
            }
        }
#endif
        else if (std::strcmp(arg, "--headless") == 0) frontend::set_headless(true);
        else if (std::strcmp(arg, "--benchmark") == 0) frontend::set_benchmark_cli(true);
        else if (std::strcmp(arg, "--data-dir") == 0) {
            const char *v = next_val(arg);
            if (!v) return 2;
            platform::set_data_dir(v);
        } else if (std::strcmp(arg, "--shots-dir") == 0 || std::strcmp(arg, "--captures-dir") == 0) {
            const char *v = next_val(arg);
            if (!v) return 2;
            platform::set_shots_dir(v);
        } else if (std::strcmp(arg, "--config") == 0) {
            const char *v = next_val(arg);
            if (!v) return 2;
            platform::set_config_path(v);
        } else if (std::strcmp(arg, "--module-dir") == 0) {
            const char *v = next_val(arg);
            if (!v) return 2;
            platform::set_module_dir(v);
        } else if (std::strcmp(arg, "--mods") == 0) {
            const char *v = next_val(arg);
            if (!v) return 2;
            mods::set_enabled_override(v);
        } else if (std::strcmp(arg, "--update") == 0) {
            const char *v = next_val(arg);
            if (!v) return 2;
            if (!frontend::use_update(v)) {
                std::fprintf(stderr, "%s isn't a decrypted update IE Recomp can read\n", v);
                return 1;
            }
        } else if (std::strcmp(arg, "--check-save") == 0) { // no game, no window (game/save_store.h)
            const char *v = next_val(arg);
            if (!v) return 2;
            return game::check_save(v);
        } else if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
            print_usage(stdout);
            return 0;
        } else {
            std::fprintf(stderr, "unknown option: %s\n", arg);
            print_usage(stderr);
            return 2;
        }
    }
#if defined(__ANDROID__)
    // Android's application, not the desktop launcher, prepares the module and
    // provides the private data directory. Never fall back to spawning a tool
    // or a game executable on the phone.
    if (!play || force_launcher || dump || !cartridge_descriptor || platform::data_dir_override().empty() || platform::module_dir().empty()) {
        std::fprintf(stderr, "Android requires --play, --cartridge-fd, --data-dir and --module-dir (no dump pathname).\n");
        return 2;
    }
    {
        OwnedAndroidFd received(take_verified_android_fd(*cartridge_descriptor));
        if (received.fd < 0) {
            std::fprintf(stderr, "The verified Android cartridge descriptor is no longer available.\n");
            return 1;
        }
        if (!set_android_cartridge_fd(received.fd)) {
            std::fprintf(stderr, "The Android cartridge must be a readable, seekable local document.\n");
            return 1;
        }
        // The native reader retained its own duplicate; close the transferred
        // descriptor here, whether registration succeeded or not.
    }
    dump = android_cartridge_source();
    const auto route = frontend::route(dump);
    if (route.kind != frontend::Route::HERE) {
        const std::string problem = route.kind == frontend::Route::OTHER
            ? "Android requires a matching installed game module." : frontend::route_problem(route);
        std::fprintf(stderr, "%s\n", problem.c_str());
        set_android_cartridge_fd(-1); // no game reader started: release the retained duplicate
        return 1;
    }
#endif
    frontend::run(game_main, dump, force_launcher, play);
    return 0;
}
