// Release-active unit tests for shell-free subprocess execution (SEC-S-14 / 3DS-43).
#include "frontend/proc_exec.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <process.h>
#define GETPID() _getpid()
#else
#include <unistd.h>
#define GETPID() getpid()
#endif

namespace fs = std::filesystem;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

namespace {

int run_child_mode(int argc, char **argv) {
    std::string mode = argv[1];
    if (mode == "--child-dump") {
        for (int i = 2; i < argc; i++) {
            std::cout << "ARG:" << argv[i] << "\n";
        }
        return 0;
    }
    if (mode == "--child-exit" && argc >= 3) {
        return std::atoi(argv[2]);
    }
    if (mode == "--child-stderr") {
        std::cout << "from-stdout\n";
        std::cout.flush();
        std::cerr << "from-stderr\n";
        std::cerr.flush();
        return 0;
    }
    if (mode == "--child-cwd") {
        std::cout << fs::current_path().string() << "\n";
        return 0;
    }
    if (mode == "--child-stream") {
#if defined(_WIN32)
        // Prevent Windows CRT text mode from translating "\r\n" into "\r\r\n".
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::string long_line(10000, 'X');
        std::cout << "first-line\r\n" << long_line << "\ntrailing-no-newline";
        std::cout.flush();
        return 0;
    }
    return 99;
}

void test_quoting_helpers() {
    using frontend::build_win_command_line;
    using frontend::quote_rsp_arg;
    using frontend::quote_win_arg;

    CHECK(quote_win_arg("") == "\"\"");
    CHECK(quote_win_arg("plain") == "plain");
    CHECK(quote_win_arg("a b") == "\"a b\"");
    CHECK(quote_win_arg("say \"hi\"") == "\"say \\\"hi\\\"\"");
    CHECK(quote_win_arg("C:\\Path With Spaces\\") == "\"C:\\Path With Spaces\\\\\"");
    CHECK(quote_win_arg("a\\\"b") == "\"a\\\\\\\"b\"");
    CHECK(build_win_command_line({"cl.exe", "/I C:\\Dir\\", "a \"b\""}) ==
          "cl.exe \"/I C:\\Dir\\\\\" \"a \\\"b\\\"\"");
    CHECK(quote_rsp_arg("/tmp/a \"b\"\\c.o") == "\"/tmp/a \\\"b\\\"\\\\c.o\"");
}

void test_no_shell_injection_self(const std::string &self_exe, const fs::path &tmp_dir) {
    fs::path marker = tmp_dir / "pwn_self_marker";
    std::error_code ec;
    fs::remove(marker, ec);

    std::string m = marker.string();
    std::vector<std::string> hostile = {
        "$(touch " + m + ")",
        "`touch " + m + "`",
        "; touch " + m,
        "& touch " + m,
        "| echo hacked",
        "> " + m,
        "hello world",
        "single'quote and \"double\" quote",
        "trailing\\slash\\",
        "$HOME %PATH% !VAR!",
        "",
    };

    std::vector<std::string> cmd;
    cmd.push_back(self_exe);
    cmd.push_back("--child-dump");
    for (const auto &a : hostile) cmd.push_back(a);

    std::vector<std::string> lines;
    int code = -1;
    bool ok = frontend::run_process_streaming(cmd, [&](const std::string &line) { lines.push_back(line); }, {}, &code);
    CHECK(ok);
    CHECK(code == 0);
    CHECK(!fs::exists(marker, ec));
    CHECK(lines.size() == hostile.size());
    for (size_t i = 0; i < hostile.size(); i++) {
        CHECK(lines[i] == "ARG:" + hostile[i]);
    }
}

void test_no_shell_injection_posix_bin(const fs::path &tmp_dir) {
#if !defined(_WIN32)
    fs::path marker = tmp_dir / "pwn_posix_marker";
    std::error_code ec;
    fs::remove(marker, ec);

    std::string m = marker.string();
    std::string payload1 = "$(touch " + m + ")";
    std::string payload2 = "`id`; echo hack & | \"quoted\" 'single' $HOME";

    const char *printf_bin = fs::exists("/usr/bin/printf", ec) ? "/usr/bin/printf" : "/bin/echo";
    std::vector<std::string> cmd;
    if (std::strcmp(printf_bin, "/usr/bin/printf") == 0) {
        cmd = {printf_bin, "%s\n%s\n", payload1, payload2};
    } else {
        cmd = {printf_bin, payload1, payload2};
    }

    auto res = frontend::capture_process(cmd);
    CHECK(res.ok());
    CHECK(res.exit_code == 0);
    CHECK(!fs::exists(marker, ec));
    if (std::strcmp(printf_bin, "/usr/bin/printf") == 0) {
        CHECK(res.output == payload1 + "\n" + payload2 + "\n");
    } else {
        CHECK(res.output == payload1 + " " + payload2 + "\n");
    }
#else
    (void)tmp_dir;
#endif
}

void test_exit_codes_stderr_cwd_and_streaming(const std::string &self_exe, const fs::path &tmp_dir) {
    // Real exit codes
    auto r0 = frontend::capture_process({self_exe, "--child-exit", "0"});
    CHECK(r0.spawned && r0.exit_code == 0 && r0.ok());

    auto r42 = frontend::capture_process({self_exe, "--child-exit", "42"});
    CHECK(r42.spawned && r42.exit_code == 42 && !r42.ok());

    int stream_code = -1;
    bool stream_ok = frontend::run_process_streaming({self_exe, "--child-exit", "7"}, {}, {}, &stream_code);
    CHECK(!stream_ok);
    CHECK(stream_code == 7);

    // Merged stdout + stderr
    auto merged = frontend::capture_process({self_exe, "--child-stderr"});
    CHECK(merged.ok());
    CHECK(merged.output.find("from-stdout") != std::string::npos);
    CHECK(merged.output.find("from-stderr") != std::string::npos);

    // Working directory
    fs::path sub = tmp_dir / "child cwd dir";
    std::error_code ec;
    fs::create_directories(sub, ec);
    auto cwd_res = frontend::capture_process({self_exe, "--child-cwd"}, sub);
    CHECK(cwd_res.ok());
    std::string out_cwd = cwd_res.output;
    while (!out_cwd.empty() && (out_cwd.back() == '\n' || out_cwd.back() == '\r')) out_cwd.pop_back();
    CHECK(fs::equivalent(fs::path(out_cwd), sub, ec));

    // Streaming: CRLF, >4 KiB long line, trailing partial line without '\n'
    std::vector<std::string> lines;
    CHECK(frontend::run_process_streaming({self_exe, "--child-stream"},
                                          [&](const std::string &line) { lines.push_back(line); }));
    CHECK(lines.size() == 3);
    CHECK(lines[0] == "first-line");
    CHECK(lines[1].size() == 10000 && lines[1][0] == 'X' && lines[1].back() == 'X');
    CHECK(lines[2] == "trailing-no-newline");

    // Validation & nonexistent binary / cwd
    CHECK(!frontend::capture_process({}).spawned);
    CHECK(!frontend::capture_process({""}).spawned);
    std::string with_nul = "abc";
    with_nul.push_back('\0');
    with_nul += "def";
    CHECK(!frontend::capture_process({self_exe, with_nul}).spawned);

    auto missing_bin = frontend::capture_process({(tmp_dir / "definitely_no_such_binary_xyz").string()});
    CHECK(!missing_bin.spawned);
    CHECK(missing_bin.exit_code == -1);
    CHECK(!missing_bin.ok());

    auto bad_cwd = frontend::capture_process({self_exe, "--child-exit", "0"}, tmp_dir / "no_such_subdir");
    CHECK(!bad_cwd.spawned);
    CHECK(!bad_cwd.ok());
}

void test_concurrent_spawns(const std::string &self_exe) {
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; t++) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 6; i++) {
                std::string token = "t" + std::to_string(t) + "_i" + std::to_string(i) + " $(nope)";
                auto res = frontend::capture_process({self_exe, "--child-dump", token});
                if (!res.ok() || res.output.find("ARG:" + token) == std::string::npos) {
                    failures++;
                }
            }
        });
    }
    for (auto &th : threads) th.join();
    CHECK(failures.load() == 0);
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 2 && std::strncmp(argv[1], "--child-", 8) == 0) {
        return run_child_mode(argc, argv);
    }

    std::error_code ec;
    fs::path self_path = fs::absolute(fs::path(argv[0]), ec);
    CHECK(!ec && !self_path.empty());

    fs::path tmp_dir = fs::temp_directory_path(ec) / ("clockwork_proc_exec_test_" + std::to_string(GETPID()));
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);

    test_quoting_helpers();
    test_no_shell_injection_self(self_path.string(), tmp_dir);
    test_no_shell_injection_posix_bin(tmp_dir);
    test_exit_codes_stderr_cwd_and_streaming(self_path.string(), tmp_dir);
    test_concurrent_spawns(self_path.string());

    fs::remove_all(tmp_dir, ec);
    std::printf("test_proc_exec: all checks passed\n");
    return 0;
}
