#pragma once
// Handing a dump to the executable that has its game's recompiled code: each game is built as its
// own executable next to the others, and any of them can show the launcher. The clockwork program
// plays every game itself, from the game modules built in the data folder.
#include "games.h"

#include <filesystem>
#include <string>
#include <vector>

extern "C" const char *const clockwork_binary; // this executable's name (generated per game by CMake)

namespace frontend {

// whether executable `name` is built next to this one, or (in the clockwork program, which has no
// game of its own) its game module is built
bool binary_available(const char *name);
// whether this is the clockwork program and `name`'s game module is built, so it plays here
bool module_available(const char *name);

// the update found for a game (by its program id) whose file is there; empty if none
std::string update_for(uint64_t program_id);
// --update: `path` is its game's update, whatever the launcher found; false if it isn't an update
bool use_update(const std::string &path);
// the executable (or game module) with a dump's code: with its update, the update's code, which is
// another program, built apart ("blasters_upd"; versions updated alike share it as before)
std::string code_binary(const KnownDump &dump, bool updated);
std::string code_binary(const KnownDump &dump); // with the update found for it, if any

// what to do with a dump
struct Route {
    enum Kind { HERE, OTHER, UNKNOWN, NOT_BUILT, UNREADABLE } kind;
    const KnownDump *dump = nullptr; // when recognized
    std::string binary{};            // and the executable (or module) to play it: code_binary
};
Route route(const std::string &dump_path);

// the program that plays a dump routed HERE or OTHER (this one, or the game's executable)
std::filesystem::path executable_for(const Route &r);

// a sentence saying why a dump can't be played (UNKNOWN, NOT_BUILT, UNREADABLE)
std::string route_problem(const Route &r);

// Escapes a single argument for Windows CommandLineToArgvW / CRT _execv parsing
// (handles empty strings, whitespace, embedded quotes, backslashes before quotes, and trailing backslashes).
inline std::string quote_win_arg(const std::string &s) {
    if (!s.empty() && s.find_first_of(" \t\r\n\v\"") == std::string::npos) return s;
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

struct HandoffOptions {
    std::filesystem::path data_dir;
    std::filesystem::path shots_dir;
    std::filesystem::path config_path;
    std::filesystem::path module_dir;
    std::string update;
};

// Builds the argv vector for relaunching/handing off a dump while preserving launcher CLI options.
inline std::vector<std::string> build_play_args(const std::string &exe, const std::string &dump_path,
                                                const HandoffOptions &opts) {
    std::vector<std::string> args;
    args.push_back(exe);
    args.push_back("--play");
    if (!opts.data_dir.empty()) {
        args.push_back("--data-dir");
        args.push_back(opts.data_dir.string());
    }
    if (!opts.shots_dir.empty()) {
        args.push_back("--shots-dir");
        args.push_back(opts.shots_dir.string());
    }
    if (!opts.config_path.empty()) {
        args.push_back("--config");
        args.push_back(opts.config_path.string());
    }
    if (!opts.module_dir.empty()) {
        args.push_back("--module-dir");
        args.push_back(opts.module_dir.string());
    }
    if (!opts.update.empty()) {
        args.push_back("--update");
        args.push_back(opts.update);
    }
    args.push_back(dump_path);
    return args;
}

// replaces this process with executable `name`, playing `dump_path` without the launcher; returns
// only if that fails
void play_in(const char *name, const std::string &dump_path);

} // namespace frontend
