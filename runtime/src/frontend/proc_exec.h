#pragma once
// Direct subprocess execution from an argv vector, without invoking a shell (no popen / sh -c / cmd.exe).
// Also hosts Windows CommandLineToArgvW argument escaping shared with handoff.h.
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace frontend {

// Escapes a single argument for Windows CommandLineToArgvW / CRT _execv / CreateProcessW parsing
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

// Joins an argv vector into a Windows CreateProcessW command line string using quote_win_arg.
inline std::string build_win_command_line(const std::vector<std::string> &args) {
    std::string cmd;
    for (size_t i = 0; i < args.size(); i++) {
        if (i > 0) cmd.push_back(' ');
        cmd += quote_win_arg(args[i]);
    }
    return cmd;
}

// Quotes a file path for linker response files (@objects.rsp) parsed by MSVC link, GCC, and Clang.
inline std::string quote_rsp_arg(const std::string &s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

// Formats an argv vector for human-readable build logs (never passed to a shell).
inline std::string format_command_for_log(const std::vector<std::string> &args) {
    return build_win_command_line(args);
}

struct ProcessResult {
    bool spawned = false;
    int exit_code = -1;
    std::string output;

    bool ok() const { return spawned && exit_code == 0; }
};

// Launches `args[0]` directly with `args` (no shell), merges stdout+stderr, streams each line
// (without trailing CR/LF) to `on_line` if provided, and waits for process completion.
// Returns true iff the process spawned and exited with code 0.
bool run_process_streaming(const std::vector<std::string> &args,
                           const std::function<void(const std::string &)> &on_line,
                           const std::filesystem::path &cwd = {},
                           int *exit_code_out = nullptr);

// Launches `args[0]` directly with `args` (no shell) and captures merged stdout+stderr + exit status.
ProcessResult capture_process(const std::vector<std::string> &args,
                              const std::filesystem::path &cwd = {});

} // namespace frontend
