#include "proc_exec.h"

#include <climits>
#include <mutex>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace frontend {
namespace {

std::mutex &spawn_mutex() {
    static std::mutex m;
    return m;
}

bool valid_args(const std::vector<std::string> &args) {
    if (args.empty() || args[0].empty()) return false;
    for (const std::string &a : args) {
        if (a.find('\0') != std::string::npos) return false;
    }
    return true;
}

struct LineSink {
    const std::function<void(const std::string &)> &on_line;
    std::string *raw_out = nullptr;
    std::string pending;

    void push(const char *data, size_t len) {
        if (raw_out) raw_out->append(data, len);
        if (!on_line) return;
        for (size_t i = 0; i < len; i++) {
            char c = data[i];
            if (c == '\n') {
                if (!pending.empty() && pending.back() == '\r') pending.pop_back();
                on_line(pending);
                pending.clear();
            } else {
                pending.push_back(c);
            }
        }
    }

    void finish() {
        if (!on_line || pending.empty()) return;
        if (pending.back() == '\r') pending.pop_back();
        on_line(pending);
        pending.clear();
    }
};

struct SpawnStatus {
    bool spawned = false;
    int exit_code = -1;
};

#if defined(_WIN32)

std::wstring utf8_to_wide(const std::string &s) {
    if (s.empty() || s.size() > size_t(INT_MAX)) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring w(size_t(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), needed);
    return w;
}

SpawnStatus exec_impl(const std::vector<std::string> &args, const std::filesystem::path &cwd, LineSink &sink) {
    if (!valid_args(args)) return {};

    std::wstring cmdline = utf8_to_wide(build_win_command_line(args));
    if (cmdline.empty()) return {};
    std::vector<wchar_t> cmdbuf(cmdline.begin(), cmdline.end());
    cmdbuf.push_back(L'\0');

    std::wstring cwd_w = cwd.empty() ? std::wstring() : cwd.wstring();
    const wchar_t *cwd_ptr = cwd_w.empty() ? nullptr : cwd_w.c_str();

    HANDLE read_pipe = nullptr;
    PROCESS_INFORMATION pi{};
    {
        // Serialize inheritable pipe setup + CreateProcessW across worker threads so sibling
        // processes never inherit another thread's pipe write handle.
        std::lock_guard<std::mutex> lk(spawn_mutex());
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = nullptr;
        sa.bInheritHandle = TRUE;

        HANDLE write_pipe = nullptr;
        if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) return {};
        if (!SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0)) {
            CloseHandle(read_pipe);
            CloseHandle(write_pipe);
            return {};
        }

        HANDLE nul_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = (nul_in != INVALID_HANDLE_VALUE) ? nul_in : INVALID_HANDLE_VALUE;
        si.hStdOutput = write_pipe;
        si.hStdError = write_pipe;

        BOOL created = CreateProcessW(nullptr, cmdbuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                      cwd_ptr, &si, &pi);

        CloseHandle(write_pipe);
        if (nul_in != INVALID_HANDLE_VALUE) CloseHandle(nul_in);

        if (!created) {
            CloseHandle(read_pipe);
            return {};
        }
        CloseHandle(pi.hThread);
    }

    char buf[4096];
    DWORD got = 0;
    while (ReadFile(read_pipe, buf, DWORD(sizeof(buf)), &got, nullptr) && got > 0) {
        sink.push(buf, size_t(got));
    }
    CloseHandle(read_pipe);
    sink.finish();

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    BOOL got_code = GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    return {true, got_code ? int(exit_code) : -1};
}

#else

bool set_cloexec(int fd) {
    int flags = fcntl(fd, F_GETFD);
    return flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

int move_above_stdio_cloexec(int fd) {
    if (fd > 2) return fd;
    int moved = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (moved < 0) return fd;
    close(fd);
    return moved;
}

SpawnStatus exec_impl(const std::vector<std::string> &args, const std::filesystem::path &cwd, LineSink &sink) {
    if (!valid_args(args)) return {};

    // Prepare all buffers before fork() so the child calls only async-signal-safe functions.
    std::vector<char *> argv;
    argv.reserve(args.size() + 1);
    for (const std::string &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);

    std::string cwd_str = cwd.empty() ? std::string() : cwd.string();
    const char *cwd_c = cwd_str.empty() ? nullptr : cwd_str.c_str();

    int pipefd[2] = {-1, -1};
    int errpipe[2] = {-1, -1};
    pid_t pid = -1;
    {
        // Serialize pipe creation + FD_CLOEXEC + fork() across worker threads so no sibling
        // child inherits another thread's pipe write handle.
        std::lock_guard<std::mutex> lk(spawn_mutex());
        if (pipe(pipefd) != 0) return {};
        if (!set_cloexec(pipefd[0]) || !set_cloexec(pipefd[1]) || pipe(errpipe) != 0 ||
            !set_cloexec(errpipe[0]) || !set_cloexec(errpipe[1])) {
            close(pipefd[0]);
            close(pipefd[1]);
            if (errpipe[0] >= 0) close(errpipe[0]);
            if (errpipe[1] >= 0) close(errpipe[1]);
            return {};
        }

        pid = fork();
        if (pid == 0) {
            // Child process: async-signal-safe operations only.
            int out_fd = move_above_stdio_cloexec(pipefd[1]);
            int err_fd = move_above_stdio_cloexec(errpipe[1]);
            if (pipefd[0] != out_fd && pipefd[0] != err_fd) close(pipefd[0]);
            if (errpipe[0] != out_fd && errpipe[0] != err_fd) close(errpipe[0]);

            int devnull = open("/dev/null", O_RDONLY);
            if (devnull >= 0) {
                if (devnull != STDIN_FILENO) {
                    dup2(devnull, STDIN_FILENO);
                    close(devnull);
                } else {
                    fcntl(STDIN_FILENO, F_SETFD, 0);
                }
            }
            dup2(out_fd, STDOUT_FILENO);
            dup2(out_fd, STDERR_FILENO);
            close(out_fd);

            if (cwd_c && chdir(cwd_c) != 0) {
                int err = errno;
                ssize_t ignored = write(err_fd, &err, sizeof(err));
                (void)ignored;
                _exit(127);
            }
            execvp(argv[0], argv.data());
            int err = errno;
            ssize_t ignored = write(err_fd, &err, sizeof(err));
            (void)ignored;
            _exit(127);
        }

        close(pipefd[1]);
        close(errpipe[1]);
        if (pid < 0) {
            close(pipefd[0]);
            close(errpipe[0]);
            return {};
        }
    }

    // Check whether chdir() or execvp() reported an error before exec closed errpipe[1].
    int child_err = 0;
    size_t err_got = 0;
    while (err_got < sizeof(child_err)) {
        ssize_t n = read(errpipe[0], reinterpret_cast<char *>(&child_err) + err_got, sizeof(child_err) - err_got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        err_got += size_t(n);
    }
    close(errpipe[0]);

    char buf[4096];
    for (;;) {
        ssize_t n = read(pipefd[0], buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        sink.push(buf, size_t(n));
    }
    close(pipefd[0]);
    sink.finish();

    int status = 0;
    pid_t waited = -1;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);

    if (err_got > 0) return {false, -1};
    if (waited < 0) return {true, -1};
    if (WIFEXITED(status)) return {true, WEXITSTATUS(status)};
    if (WIFSIGNALED(status)) return {true, 128 + WTERMSIG(status)};
    return {true, -1};
}

#endif

} // namespace

bool run_process_streaming(const std::vector<std::string> &args,
                           const std::function<void(const std::string &)> &on_line,
                           const std::filesystem::path &cwd,
                           int *exit_code_out) {
    LineSink sink{on_line, nullptr, {}};
    SpawnStatus st = exec_impl(args, cwd, sink);
    if (exit_code_out) *exit_code_out = st.exit_code;
    return st.spawned && st.exit_code == 0;
}

ProcessResult capture_process(const std::vector<std::string> &args, const std::filesystem::path &cwd) {
    ProcessResult res;
    std::function<void(const std::string &)> none;
    LineSink sink{none, &res.output, {}};
    SpawnStatus st = exec_impl(args, cwd, sink);
    res.spawned = st.spawned;
    res.exit_code = st.exit_code;
    return res;
}

} // namespace frontend
