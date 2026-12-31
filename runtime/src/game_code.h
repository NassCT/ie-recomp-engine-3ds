#pragma once
// The recompiled code being run: linked into this executable (a game's own executable, built with
// CMake), or loaded from a game module (the clockwork program of a packaged release, which holds
// no game code; see recomp_module.h).
#include "recomp.h"

#include <cstdint>
#include <filesystem>
#include <string>

// this executable's own recompiled code: set in the per-executable file CMake writes; null in the
// clockwork program
extern "C" const RecompEntry *const clockwork_linked_functions;
extern "C" const size_t *const clockwork_linked_function_count;
// its CRO modules' recompiled code (null when it has none, or in the clockwork program)
extern "C" const RecompModule *const clockwork_linked_cro_modules;
extern "C" const size_t *const clockwork_linked_cro_module_count;

namespace game_code {

// every recompiled function by guest address, sorted (in the clockwork program, empty until a
// module is loaded)
const RecompEntry *functions();
size_t function_count();
// the recompiled code of the game's CRO modules
const RecompModule *cro_modules();
size_t cro_module_count();

// whether this executable has a game's code in it
bool linked();

// the recompiled guest function whose host code starts nearest below `host_pc` (within 1 MiB):
// "guest function 0012abcd" or "ina_main3ogre+0x1234 (guest 00c7c234)"; false if none. Allocates
// nothing (for the fault handler)
bool describe_host_pc(uintptr_t host_pc, char *buf, size_t size);

// where executable `binary`'s module is built (in the data folder): modules/<binary>.<so|dll|dylib>
std::filesystem::path module_path(const std::string &binary);

// reads the game's code from the disk, on a thread of its own, before the game gets to it. Its pages are otherwise
// read one by one as they first run, and a guest thread that waits for one keeps the guest CPU: on a slow or busy
// disk, the first launch then stood still for seconds before the title screen, its sound late.
void warm_up();

// loads `binary`'s module after the guest memory is reserved; on failure, `why` says why
bool load_module(const std::string &binary, std::string *why);

} // namespace game_code
