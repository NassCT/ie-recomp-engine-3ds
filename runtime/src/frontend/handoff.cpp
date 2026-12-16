#include "handoff.h"

#include "dump.h"
#include "game_code.h"
#include "hle/fs.h"
#include "log.h"
#include "platform.h"
#include "settings.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace frontend {
namespace {

std::filesystem::path binary_path(const char *name) {
    const char *base = SDL_GetBasePath(); // this executable's folder, with a trailing separator
    std::string file = name;
#ifdef _WIN32
    file += ".exe";
#endif
    return std::filesystem::path(base ? base : "") / file;
}

} // namespace

namespace {
std::pair<uint64_t, std::string> update_override; // use_update: the game's program id, and its update
} // namespace

bool use_update(const std::string &path) {
    auto id = peek_program_id(path);
    auto game = id ? update_of(*id) : std::nullopt;
    if (!game) return false;
    update_override = {*game, path};
    return true;
}

std::string update_for(uint64_t program_id) {
    if (update_override.first == program_id) return update_override.second;
    const Settings &s = settings();
    auto it = s.updates.find(program_id);
    std::error_code ec;
    if (it == s.updates.end() || !std::filesystem::is_regular_file(it->second, ec)) return "";
    // remembered before it was checked (an e-manual's content shares the update's program id)
    auto id = peek_program_id(it->second);
    return id && update_of(*id) == program_id ? it->second : "";
}

std::string code_binary(const KnownDump &dump, bool updated) { return std::string(dump.binary) + (updated ? "_upd" : ""); }

std::string code_binary(const KnownDump &dump) { return code_binary(dump, !update_for(dump.program_id).empty()); }

bool module_available(const char *name) {
    std::error_code ec;
    return !game_code::linked() && std::filesystem::is_regular_file(game_code::module_path(name), ec);
}

bool binary_available(const char *name) {
    if (std::strcmp(name, clockwork_binary) == 0 || module_available(name)) return true;
    std::error_code ec;
    return std::filesystem::is_regular_file(binary_path(name), ec);
}

Route route(const std::string &dump_path) {
    auto id = peek_program_id(dump_path);
    if (!id) return {Route::UNREADABLE};
    const KnownDump *d = find_dump(*id);
    if (!d) return {Route::UNKNOWN};
    std::string b = code_binary(*d);
    if (b == clockwork_binary || module_available(b.c_str())) return {Route::HERE, d, b};
    return {binary_available(b.c_str()) ? Route::OTHER : Route::NOT_BUILT, d, b};
}

std::filesystem::path executable_for(const Route &r) {
    return binary_path(r.kind == Route::HERE ? clockwork_binary : r.binary.c_str());
}

std::string route_problem(const Route &r) {
    char buf[256];
    switch (r.kind) {
    case Route::UNREADABLE: return "That file isn't a decrypted .3ds, .cci, .cxi or .cia dump.";
    case Route::UNKNOWN: return "Clockwork doesn't recognize that game (or that region of it) yet.";
    case Route::NOT_BUILT: {
        const GameInfo *g = find_game(r.dump->game);
        std::string v = version_label(*r.dump);
        std::snprintf(buf, sizeof buf, "%s%s%s isn't built yet.", g ? g->title : "?", v.empty() ? "" : ": ", v.c_str());
        return buf;
    }
    default: return "";
    }
}

#ifdef _WIN32
namespace {
std::string quote_win_arg(const std::string &s) {
    if (!s.empty() && s.find_first_of(" \t\n\v\"") == std::string::npos) return s;
    std::string out = "\"";
    size_t slashes = 0;
    for (char c : s) {
        if (c == '\\') {
            slashes++;
        } else if (c == '"') {
            out.append(slashes * 2 + 1, '\\');
            out.push_back('"');
            slashes = 0;
        } else {
            out.append(slashes, '\\');
            out.push_back(c);
            slashes = 0;
        }
    }
    out.append(slashes * 2, '\\');
    out.push_back('"');
    return out;
}
} // namespace
#endif

void play_in(const char *name, const std::string &dump_path) {
    std::string exe = binary_path(name).string();
    LOG("handing %s to %s", dump_path.c_str(), exe.c_str());
    hle::fs::flush_all();
    std::fflush(nullptr);
    // --update goes along, or the other program falls back to the update in the settings
    auto id = peek_program_id(dump_path);
    std::string update = id && update_override.first == *id ? update_override.second : "";
    std::vector<std::string> args;
    args.push_back(exe);
    args.push_back("--play");
    if (auto d = platform::data_dir_override(); !d.empty()) {
        args.push_back("--data-dir");
        args.push_back(d.string());
    }
    if (auto sh = platform::shots_dir_override(); !sh.empty()) {
        args.push_back("--shots-dir");
        args.push_back(sh.string());
    }
    if (auto cfg = platform::config_path(); !cfg.empty()) {
        args.push_back("--config");
        args.push_back(cfg.string());
    }
    if (auto mod = platform::module_dir(); !mod.empty()) {
        args.push_back("--module-dir");
        args.push_back(mod.string());
    }
    if (!update.empty()) {
        args.push_back("--update");
        args.push_back(update);
    }
    args.push_back(dump_path);
#ifdef _WIN32
    std::vector<std::string> quoted;
    quoted.reserve(args.size());
    for (const std::string &a : args) quoted.push_back(quote_win_arg(a));
    std::vector<const char *> argv;
    argv.reserve(quoted.size() + 1);
    for (const std::string &a : quoted) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    _execv(exe.c_str(), argv.data());
#else
    std::vector<const char *> argv;
    argv.reserve(args.size() + 1);
    for (const std::string &a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    execv(exe.c_str(), const_cast<char *const *>(argv.data()));
#endif
    LOG("could not start %s", exe.c_str());
}

} // namespace frontend
