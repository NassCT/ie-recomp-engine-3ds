#include "game_code.h"

#include "kernel/fiber.h"
#include "log.h"
#include "platform.h"
#include "recomp_module.h"

#include <SDL3/SDL.h>

extern "C" void recomp_svc(Ctx *ctx, uint32_t imm, uint32_t addr);
extern "C" void recomp_trace_enter(const Ctx *ctx, uint32_t addr);

namespace game_code {
namespace {
const RecompEntry *loaded_functions = nullptr;
size_t loaded_count = 0;
const RecompModule *loaded_cro_modules = nullptr;
size_t loaded_cro_count = 0;
} // namespace

bool linked() { return clockwork_linked_functions != nullptr; }

const RecompEntry *functions() { return linked() ? clockwork_linked_functions : loaded_functions; }
size_t function_count() { return linked() ? *clockwork_linked_function_count : loaded_count; }
const RecompModule *cro_modules() { return linked() ? clockwork_linked_cro_modules : loaded_cro_modules; }
size_t cro_module_count() {
    if (!linked()) return loaded_cro_count;
    return clockwork_linked_cro_module_count ? *clockwork_linked_cro_module_count : 0;
}

std::filesystem::path module_path(const std::string &binary) {
#if defined(_WIN32)
    const char *ext = ".dll";
#elif defined(__APPLE__)
    const char *ext = ".dylib";
#else
    const char *ext = ".so";
#endif
    std::error_code ec;
    if (auto dir = platform::module_dir(); !dir.empty()) {
        return dir / (binary + ext);
    }
    if (const char *base = SDL_GetBasePath()) {
        auto beside = std::filesystem::path(base) / (binary + ext);
        if (std::filesystem::is_regular_file(beside, ec)) return beside;
    }
    return platform::data_dir() / "modules" / (binary + ext);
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
