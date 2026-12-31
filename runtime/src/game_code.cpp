#include "game_code.h"

#include "kernel/fiber.h"
#include "log.h"
#include "platform.h"
#include "recomp_module.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" void recomp_svc(Ctx *ctx, uint32_t imm, uint32_t addr);
extern "C" void recomp_trace_enter(const Ctx *ctx, uint32_t addr);

namespace game_code {
namespace {
const RecompEntry *loaded_functions = nullptr;
size_t loaded_count = 0;
const RecompModule *loaded_cro_modules = nullptr;
size_t loaded_cro_count = 0;

// asks the system to read these pages of a mapped file (only a hint: they come when touched if it does not)
void read_ahead(uintptr_t at, size_t size) {
#if defined(_WIN32)
    WIN32_MEMORY_RANGE_ENTRY range = {reinterpret_cast<void *>(at), size};
    PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0);
#else
    const uintptr_t page = uintptr_t(sysconf(_SC_PAGESIZE)), start = at & ~(page - 1);
    posix_madvise(reinterpret_cast<void *>(start), size + (at - start), POSIX_MADV_WILLNEED);
#endif
}
} // namespace

bool linked() { return clockwork_linked_functions != nullptr; }

bool describe_host_pc(uintptr_t host_pc, char *buf, size_t size) {
    constexpr uintptr_t RANGE = 1u << 20;
    constexpr uintptr_t LAST_RANGE = 1u << 16; // past the last function: the runtime's own code may follow
    uintptr_t best = 0, above = UINTPTR_MAX;
    const RecompEntry *best_entry = nullptr;
    const RecompModule *best_module = nullptr;
    auto scan = [&](const RecompEntry *list, size_t count, const RecompModule *module) {
        for (size_t i = 0; list && i < count; i++) {
            const uintptr_t start = reinterpret_cast<uintptr_t>(list[i].fn);
            if (start > host_pc) {
                if (start < above) above = start;
            } else if (host_pc - start < RANGE && start >= best) {
                best = start, best_entry = &list[i], best_module = module;
            }
        }
    };
    scan(functions(), function_count(), nullptr);
    const RecompModule *mods = cro_modules();
    for (size_t m = 0; mods && m < cro_module_count(); m++) scan(mods[m].functions, mods[m].function_count, &mods[m]);
    if (!best_entry || (above == UINTPTR_MAX && host_pc - best >= LAST_RANGE)) return false;
    if (!best_module)
        std::snprintf(buf, size, "guest function %08x (+%#lx)", best_entry->addr, (unsigned long)(host_pc - best));
    else
        std::snprintf(buf, size, "%s+%#x (guest %08x, +%#lx)", best_module->name, best_entry->addr,
                      best_module->base ? *best_module->base + best_entry->addr : 0u,
                      (unsigned long)(host_pc - best));
    return true;
}

const RecompEntry *functions() { return linked() ? clockwork_linked_functions : loaded_functions; }
size_t function_count() { return linked() ? *clockwork_linked_function_count : loaded_count; }
const RecompModule *cro_modules() { return linked() ? clockwork_linked_cro_modules : loaded_cro_modules; }
size_t cro_module_count() {
    if (!linked()) return loaded_cro_count;
    return clockwork_linked_cro_module_count ? *clockwork_linked_cro_module_count : 0;
}

void warm_up() {
    // The functions are all in one program or module, whose code is mapped whole: from the first to the last,
    // every page can be read.
    uintptr_t first = UINTPTR_MAX, last = 0;
    auto scan = [&](const RecompEntry *list, size_t count) {
        for (size_t i = 0; list && i < count; i++) {
            const uintptr_t at = reinterpret_cast<uintptr_t>(list[i].fn);
            if (!at) continue;
            first = std::min(first, at), last = std::max(last, at);
        }
    };
    scan(functions(), function_count());
    const RecompModule *mods = cro_modules();
    for (size_t m = 0; mods && m < cro_module_count(); m++) scan(mods[m].functions, mods[m].function_count);
    if (first > last) return;
    try {
        std::thread([first, last] {
            constexpr uintptr_t PAGE = 4096;     // the smallest of any system
            constexpr uintptr_t CHUNK = 1 << 20; // asked for in large reads, far quicker than page by page
            for (uintptr_t at = first & ~(PAGE - 1); at <= last; at += CHUNK) {
                const uintptr_t end = std::min(at + CHUNK, last + 1);
                read_ahead(at, end - at);
                // and wait for them, one chunk after the other: the game's own reads get their turn
                for (uintptr_t p = std::max(at, first); p < end; p += PAGE)
                    (void)*reinterpret_cast<const volatile uint8_t *>(p);
            }
        }).detach(); // the code stays loaded for the process's life
    } catch (const std::system_error &) { // no thread to spare: the pages come as they are used, as before
    }
}

std::filesystem::path module_path(const std::string &binary) {
#if defined(_WIN32)
    const char *ext = ".dll";
#elif defined(__APPLE__)
    const char *ext = ".dylib";
#else
    const char *ext = ".so";
#endif
#if defined(__ANDROID__)
    // Android's single app module store requires lib*.so names. The launcher
    // provides the module directory after validating the exact cartridge.
    const std::string filename = "lib" + binary + ext;
#else
    const std::string filename = binary + ext;
#endif
    std::error_code ec;
    if (auto dir = platform::module_dir(); !dir.empty()) {
        return dir / filename;
    }
    if (const char *base = SDL_GetBasePath()) {
        auto beside = std::filesystem::path(base) / filename;
        if (std::filesystem::is_regular_file(beside, ec)) return beside;
    }
    return platform::data_dir() / "modules" / filename;
}

bool load_module(const std::string &binary, std::string *why) {
    std::string path = module_path(binary).string();
    SDL_SharedObject *so = SDL_LoadObject(path.c_str());
    if (!so) {
        *why = "Couldn't load " + path + ": " + SDL_GetError();
        return false;
    }
    auto entry = reinterpret_cast<ClockworkModuleEntry>(SDL_LoadFunction(so, CLOCKWORK_MODULE_ENTRY));
    if (!entry) {
        *why = path + " isn't a Clockwork game module.";
        return false;
    }
    const ClockworkHost host = {CLOCKWORK_MODULE_VERSION, recomp_mem,         recomp_svc,          recomp_call_indirect,
                                recomp_unhandled,         recomp_coproc,      recomp_trace_enter,  recomp_preempt_flag,
                                recomp_preempt,           recomp_task};
    const ClockworkGame *game = entry(&host);
    if (!game) {
        *why = path + " was built for another version of Clockwork: add the dump again to rebuild it.";
        return false;
    }
    loaded_functions = game->functions, loaded_count = game->function_count;
    if (loaded_count) fiber::game_code_probe = reinterpret_cast<void *>(loaded_functions[0].fn);
    loaded_cro_modules = game->cro_modules, loaded_cro_count = game->cro_module_count;
    LOG("game code: %s (%zu functions)", path.c_str(), loaded_count);
    return true; // stays loaded for the process's life
}

} // namespace game_code
