#include "autobuild.h"

#include "dump.h"
#include "game_code.h"
#include "handoff.h"
#include "log.h"
#include "platform.h"
#include "proc_exec.h"
#include "recomp_module.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <thread>

namespace fs = std::filesystem;

namespace frontend {
namespace {

#if defined(_WIN32)
constexpr const char *EXE = ".exe";
constexpr char PATH_SEP = ';';
#else
constexpr const char *EXE = "";
constexpr char PATH_SEP = ':';
#endif

// the checkout this program was built from, as its build folder's CMakeCache.txt records it
struct SourceTree {
    fs::path root, build, cmake;
    std::map<std::string, std::string> cache; // KEY -> value
    fs::path cargo;

    // where executable `binary`'s generated code goes (the CMake variable <BINARY>_GENERATED_DIR)
    fs::path generated(const std::string &binary) const {
        std::string key = binary;
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        auto it = cache.find(key + "_GENERATED_DIR");
        return it == cache.end() ? fs::path() : fs::path(it->second);
    }
};

// A packaged release: the clockwork program with the tools and the module's sources next to it
// (tools/ctrx, tools/recomp, sdk/). Games are built as modules with the C compiler on this PC
struct Kit {
    fs::path ctrx, recomp, sdk;
    bool msvc = false;  // Windows: Visual Studio's cl.exe and link.exe; elsewhere a cc-like compiler
    std::string cc;     // compiler executable (cc/clang/gcc, or full path to cl.exe)
    std::string linker; // Windows MSVC: full path to link.exe
    std::string msvc_bin, msvc_inc, msvc_lib;
};

// `exe` on the PATH, or empty
fs::path on_path(const std::string &exe) {
    std::error_code ec;
    if (const char *path = std::getenv("PATH")) {
        std::string all = path;
        for (size_t at = 0; at <= all.size();) {
            size_t end = all.find(PATH_SEP, at);
            if (end == std::string::npos) end = all.size();
            if (end > at)
                if (fs::path p = fs::path(all.substr(at, end - at)) / exe; fs::is_regular_file(p, ec)) return p;
            at = end + 1;
        }
    }
    return {};
}

fs::path find_cargo() {
    std::error_code ec;
    std::string exe = std::string("cargo") + EXE;
    if (const char *c = std::getenv("CARGO"); c && fs::is_regular_file(c, ec)) return c;
    const char *home = std::getenv("CARGO_HOME");
    std::string fallback = home ? std::string(home) : std::string(std::getenv("HOME") ? std::getenv("HOME") : "") + "/.cargo";
    if (fs::path p = fs::path(fallback) / "bin" / exe; fs::is_regular_file(p, ec)) return p;
    return on_path(exe);
}

#if defined(_WIN32)
std::vector<uint64_t> parse_dotted_version(const std::string &s) {
    std::vector<uint64_t> parts;
    size_t i = 0;
    while (i < s.size()) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return {};
        uint64_t v = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            v = v * 10 + uint64_t(s[i] - '0');
            i++;
        }
        parts.push_back(v);
        if (i < s.size()) {
            if (s[i] != '.') return {};
            i++;
        }
    }
    return parts;
}

std::string trim_ascii(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) start++;
    return s.substr(start);
}

// Discovers cl.exe, link.exe, MSVC CRT and Windows 10 SDK headers/libs directly from disk
// without spawning cmd.exe or vcvars64.bat.
bool find_msvc_tools(const fs::path &vs_root, Kit &k) {
    std::error_code ec;
    fs::path msvc_base = vs_root / "VC" / "Tools" / "MSVC";
    if (!fs::is_directory(msvc_base, ec)) return false;

    fs::path vc_dir;
    {
        std::ifstream def(vs_root / "VC" / "Auxiliary" / "Build" / "Microsoft.VCToolsVersion.default.txt");
        std::string line;
        if (def && std::getline(def, line)) {
            fs::path cand = msvc_base / trim_ascii(line);
            if (fs::is_regular_file(cand / "bin" / "Hostx64" / "x64" / "cl.exe", ec) &&
                fs::is_regular_file(cand / "bin" / "Hostx64" / "x64" / "link.exe", ec)) {
                vc_dir = cand;
            }
        }
    }
    if (vc_dir.empty()) {
        std::vector<uint64_t> best_ver;
        for (const auto &e : fs::directory_iterator(msvc_base, ec)) {
            if (!e.is_directory(ec)) continue;
            auto ver = parse_dotted_version(e.path().filename().string());
            if (ver.empty()) continue;
            if (!fs::is_regular_file(e.path() / "bin" / "Hostx64" / "x64" / "cl.exe", ec) ||
                !fs::is_regular_file(e.path() / "bin" / "Hostx64" / "x64" / "link.exe", ec))
                continue;
            if (vc_dir.empty() || ver > best_ver) {
                best_ver = std::move(ver);
                vc_dir = e.path();
            }
        }
    }
    if (vc_dir.empty()) return false;

    const char *sdk_env = std::getenv("WindowsSdkDir");
    const char *pf = std::getenv("ProgramFiles(x86)");
    fs::path kit_root = (sdk_env && *sdk_env) ? fs::path(sdk_env)
                                              : fs::path(pf ? pf : "C:\\Program Files (x86)") / "Windows Kits" / "10";
    fs::path kit_inc_root = kit_root / "Include";
    fs::path kit_lib_root = kit_root / "Lib";
    if (!fs::is_directory(kit_inc_root, ec) || !fs::is_directory(kit_lib_root, ec)) return false;

    std::string best_sdk;
    std::vector<uint64_t> best_sdk_ver;
    for (const auto &e : fs::directory_iterator(kit_inc_root, ec)) {
        if (!e.is_directory(ec)) continue;
        std::string name = e.path().filename().string();
        auto ver = parse_dotted_version(name);
        if (ver.empty()) continue;
        if (!fs::is_directory(kit_inc_root / name / "ucrt", ec) ||
            !fs::is_directory(kit_lib_root / name / "ucrt" / "x64", ec) ||
            !fs::is_directory(kit_lib_root / name / "um" / "x64", ec))
            continue;
        if (best_sdk.empty() || ver > best_sdk_ver) {
            best_sdk_ver = std::move(ver);
            best_sdk = std::move(name);
        }
    }
    if (best_sdk.empty()) return false;

    fs::path vc_bin = vc_dir / "bin" / "Hostx64" / "x64";
    k.msvc = true;
    k.cc = (vc_bin / "cl.exe").string();
    k.linker = (vc_bin / "link.exe").string();
    k.msvc_bin = vc_bin.string();
    k.msvc_inc = (vc_dir / "include").string() + ";" + (kit_inc_root / best_sdk / "ucrt").string() + ";" +
                 (kit_inc_root / best_sdk / "um").string() + ";" + (kit_inc_root / best_sdk / "shared").string();
    k.msvc_lib = (vc_dir / "lib" / "x64").string() + ";" + (kit_lib_root / best_sdk / "ucrt" / "x64").string() + ";" +
                 (kit_lib_root / best_sdk / "um" / "x64").string();
    return true;
}

void prepend_env_list(const char *name, const std::string &prefix) {
    const char *cur = std::getenv(name);
    std::string combined = (cur && *cur) ? (prefix + ";" + cur) : prefix;
    _putenv_s(name, combined.c_str());
}
#endif

std::optional<SourceTree> find_source_tree(std::string *why) {
    auto fail = [&](const char *reason) -> std::optional<SourceTree> {
        if (why) *why = reason;
        return std::nullopt;
    };
    const char *base = SDL_GetBasePath();
    if (!base) return fail("Can't tell where this program is.");
    SourceTree t;
    t.build = base;
    std::ifstream in(t.build / "CMakeCache.txt");
    if (!in) return fail("This copy can't build games: its tools folder is missing.");
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#' || line[0] == '/') continue;
        auto colon = line.find(':'), eq = line.find('=');
        if (colon == std::string::npos || eq == std::string::npos || colon > eq) continue;
        t.cache[line.substr(0, colon)] = line.substr(eq + 1);
    }
    t.root = t.cache["CMAKE_HOME_DIRECTORY"];
    t.cmake = t.cache["CMAKE_COMMAND"];
    std::error_code ec;
    if (t.root.empty() || !fs::is_regular_file(t.root / "Cargo.toml", ec) || !fs::is_directory(t.root / "tools" / "recomp", ec))
        return fail("The source code this was built from isn't there any more.");
    if (t.cmake.empty() || !fs::is_regular_file(t.cmake, ec)) return fail("CMake isn't there any more.");
    t.cargo = find_cargo();
    if (t.cargo.empty()) return fail("Building games needs Rust (cargo): https://rustup.rs");
    return t;
}

// whether this is a packaged release; nullopt (with `why` set only if it is one that can't build)
std::optional<Kit> find_kit(std::string *why) {
    auto fail = [&](const char *reason) -> std::optional<Kit> {
        if (why) *why = reason;
        return std::nullopt;
    };
    const char *base = SDL_GetBasePath();
    if (!base || game_code::linked()) return std::nullopt;
    Kit k;
    k.ctrx = fs::path(base) / "tools" / (std::string("ctrx") + EXE);
    k.recomp = fs::path(base) / "tools" / (std::string("recomp") + EXE);
    k.sdk = fs::path(base) / "sdk";
    std::error_code ec;
    if (!fs::is_regular_file(k.ctrx, ec) || !fs::is_regular_file(k.recomp, ec) || !fs::is_regular_file(k.sdk / "module.c", ec))
        return std::nullopt;
    if (const char *cc = std::getenv("CC"); cc && *cc) {
        k.cc = cc;
        return k;
    }
#if defined(_WIN32)
    // Visual Studio (or its Build Tools) with the C++ workload, found the way its installer records it
    const char *pf = std::getenv("ProgramFiles(x86)");
    fs::path vswhere = fs::path(pf ? pf : "C:\\Program Files (x86)") / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
    if (fs::is_regular_file(vswhere, ec)) {
        auto found = capture_process({vswhere.string(), "-latest", "-products", "*", "-requires",
                                      "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property",
                                      "installationPath"});
        if (found.ok()) {
            std::string dir = trim_ascii(found.output);
            if (!dir.empty() && find_msvc_tools(fs::path(dir), k)) return k;
        }
    }
    return fail("Building games needs Visual Studio's C++ compiler: install \"Build Tools for Visual Studio\" with "
                "\"Desktop development with C++\" (free, visualstudio.microsoft.com/downloads), then open IE Recomp again.");
#else
    for (const char *cc : {"cc", "clang", "gcc"})
        if (fs::path p = on_path(cc); !p.empty() && capture_process({p.string(), "--version"}).ok()) {
            k.cc = p.string();
            return k;
        }
#if defined(__APPLE__)
    return fail("Building games needs Apple's C compiler: run  xcode-select --install  in Terminal, then open IE Recomp again.");
#else
    return fail("Building games needs a C compiler: install gcc or clang (e.g. the build-essential or base-devel "
                "package), then open IE Recomp again.");
#endif
#endif
}

// found once: the launcher asks often
struct Builder {
    std::optional<Kit> kit;
    std::optional<SourceTree> tree;
    std::string why; // when neither can build
};
const Builder &builder() {
    static const Builder b = [] {
        Builder b;
        std::string kit_why;
        b.kit = find_kit(&kit_why);
        if (b.kit || !kit_why.empty()) {
            b.why = kit_why;
            return b; // a packaged copy builds modules, or says why it can't
        }
        b.tree = find_source_tree(&b.why);
        return b;
    }();
    return b;
}

fs::path marker(const SourceTree &t, const std::string &binary) { return t.generated(binary) / "clockwork-dumps.txt"; }
// a module's record of what it was built from: "v<module version>" then the program ids
fs::path module_marker(const std::string &binary) {
    fs::path p = game_code::module_path(binary);
    return p.replace_extension(".txt");
}

// the program ids an executable (or module) was last built from by the launcher; none if it never
// was, or if a module was built for another module version
std::optional<std::set<uint64_t>> read_marker(const fs::path &path, bool versioned) {
    std::ifstream in(path);
    if (!in) return std::nullopt;
    std::set<uint64_t> ids;
    std::string line;
    if (versioned && (!std::getline(in, line) || line != "v" + std::to_string(CLOCKWORK_MODULE_VERSION))) return std::nullopt;
    while (std::getline(in, line))
        if (!line.empty()) ids.insert(std::strtoull(line.c_str(), nullptr, 16));
    return ids;
}

void write_marker(const fs::path &path, bool versioned, const std::vector<std::pair<uint64_t, std::string>> &dumps) {
    std::ofstream m(path);
    if (versioned) m << "v" << CLOCKWORK_MODULE_VERSION << "\n";
    for (auto &[id, dump_path] : dumps) {
        char hex[20];
        std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)id);
        m << hex << "\n";
    }
}

std::string hex_id(uint64_t id) {
    char dir[24];
    std::snprintf(dir, sizeof dir, "%016llx", (unsigned long long)id);
    return dir;
}

std::string version_name(uint64_t id) {
    const KnownDump *d = find_dump(id);
    const GameInfo *g = d ? find_game(d->game) : nullptr;
    if (!d) return "?";
    std::string v = version_label(*d);
    return !v.empty() ? v : g ? g->title : d->game;
}

// One build's progress, shared by the steps and the log
struct Run {
    std::shared_ptr<BuildJob> job;
    std::ofstream log;
    std::mutex log_lock;

    // (never holding log_lock and job->lock at once)
    void note(const std::string &line) {
        std::lock_guard ll(log_lock);
        log << line << "\n";
        log.flush();
    }
    void step(const std::string &what) {
        note("== " + what);
        LOG("build: %s", what.c_str());
        std::lock_guard lk(job->lock);
        job->step = what, job->step_index++, job->progress = -1;
    }
    void fail(const std::string &binary, const std::string &why) {
        note("!! " + why);
        LOG("build: %s failed: %s", binary.c_str(), why.c_str());
        std::lock_guard lk(job->lock);
        job->error = why, job->running = false, job->finished = true, job->ok = false;
    }
    void succeed(const std::string &binary) {
        LOG("build: %s built", binary.c_str());
        std::lock_guard lk(job->lock);
        job->running = false, job->finished = true, job->ok = true, job->progress = 1;
    }
    // runs a command directly (no shell); its output goes to the log, its last line to the job.
    // `ninja` reads ninja's "[12/340] ..." lines as the step's progress
    bool run(const std::vector<std::string> &args, const fs::path &cwd = {}, bool ninja = false) {
        note("$ " + format_command_for_log(args));
        return run_process_streaming(
            args,
            [&](const std::string &line) {
                note(line);
                std::lock_guard lk(job->lock);
                job->last_line = line;
                int done = 0, total = 0;
                if (ninja && std::sscanf(line.c_str(), "[%d/%d]", &done, &total) == 2 && total > 0)
                    job->progress = float(done) / float(total);
            },
            cwd);
    }
};

// in a source checkout: the game's executable, with the tools run by cargo and the build by CMake
void build_executable(Run &r, const SourceTree &t, const std::string &binary,
                      const std::vector<std::pair<uint64_t, std::string>> &dumps) {
    fs::path gen = t.generated(binary);
    if (gen.empty()) return r.fail(binary, "CMake doesn't know " + binary + "'s generated code folder (an older build folder?).");
    std::string cargo = t.cargo.string(), cmake = t.cmake.string();
    std::vector<fs::path> unpacked;
    for (auto &[id, path] : dumps) {
        fs::path out = t.root / "extracted" / hex_id(id);
        r.step("Unpacking " + version_name(id) + (update_of(peek_program_id(path).value_or(0)) ? " (update)" : ""));
        if (!r.run({cargo, "run", "--release", "-p", "ctrx", "--", path, out.string()}, t.root))
            return r.fail(binary, "Couldn't unpack " + path + ".");
        unpacked.push_back(out);
    }
    r.step("Recompiling to C");
    std::vector<std::string> emit = {cargo, "run", "--release", "-p", "recomp", "--", "emit", unpacked[0].string(), gen.string()};
    for (size_t i = 1; i < unpacked.size(); i++) emit.push_back(unpacked[i].string());
    if (!r.run(emit, t.root)) return r.fail(binary, "The recompiler stopped.");
    r.step("Setting up the build");
    if (!r.run({cmake, "-S", t.root.string(), "-B", t.build.string()}, t.root))
        return r.fail(binary, "CMake couldn't set up the build.");
    r.step("Compiling (this takes a while)");
    if (!r.run({cmake, "--build", t.build.string(), "--target", binary}, t.root, true))
        return r.fail(binary, "Compiling stopped.");
    write_marker(marker(t, binary), false, dumps);
    r.succeed(binary);
}

// Visual Studio's environment (INCLUDE, LIB, PATH for cl.exe and link.exe), configured directly
// from discovered toolchain paths once per process without invoking cmd.exe.
bool enter_msvc(Run &r, const Kit &k) {
#if defined(_WIN32)
    static bool done = false;
    if (done) return true;
    if (k.msvc_bin.empty() || k.msvc_inc.empty() || k.msvc_lib.empty()) return false;
    prepend_env_list("PATH", k.msvc_bin);
    prepend_env_list("INCLUDE", k.msvc_inc);
    prepend_env_list("LIB", k.msvc_lib);
    r.note("(Visual Studio: " + k.cc + ")");
    done = true;
    return true;
#else
    (void)r, (void)k;
    return false;
#endif
}

// in a packaged copy: the game's module, with the bundled tools and this PC's C compiler, in the
// data folder's build/ (removed afterwards)
void build_module(Run &r, const Kit &k, const std::string &binary, const std::vector<std::pair<uint64_t, std::string>> &dumps) {
    std::error_code ec;
    fs::path work = platform::data_dir() / "build" / binary, gen = work / "c", obj = work / "obj";
    fs::remove_all(work, ec);
    fs::create_directories(gen, ec);
    fs::create_directories(obj, ec);
    std::vector<fs::path> unpacked;
    for (auto &[id, path] : dumps) {
        fs::path out = work / hex_id(id);
        r.step("Unpacking " + version_name(id) + (update_of(peek_program_id(path).value_or(0)) ? " (update)" : ""));
        if (!r.run({k.ctrx.string(), "--code-only", path, out.string()}))
            return r.fail(binary, "Couldn't unpack " + path + ".");
        unpacked.push_back(out);
    }
    r.step("Recompiling to C");
    std::vector<std::string> emit = {k.recomp.string(), "emit", unpacked[0].string(), gen.string()};
    for (size_t i = 1; i < unpacked.size(); i++) emit.push_back(unpacked[i].string());
    if (!r.run(emit)) return r.fail(binary, "The recompiler stopped.");

    r.step("Compiling (this takes a while)");
    if (k.msvc && !enter_msvc(r, k)) return r.fail(binary, "Visual Studio's compiler couldn't be set up (" + k.cc + ").");
    std::vector<fs::path> sources;
    for (auto &e : fs::directory_iterator(gen, ec))
        if (e.path().extension() == ".c") sources.push_back(e.path());
    sources.push_back(k.sdk / "module.c");
    sources.push_back(k.sdk / "arm_ops.c");
    std::sort(sources.begin(), sources.end());
    // VFP multiply-accumulate rounds the product separately (no FMA contraction); signed arithmetic
    // wraps like the ARM instructions it came from
    auto compile = [&](const fs::path &src, const fs::path &o) -> std::vector<std::string> {
        if (k.msvc) {
            return {k.cc, "/nologo", "/c", "/O2", "/fp:precise", "/fp:contract-", "/w",
                    "/I" + k.sdk.string(), "/I" + gen.string(), src.string(), "/Fo" + o.string()};
        }
        return {k.cc, "-c", "-O2", "-fPIC", "-fvisibility=hidden", "-ffp-contract=off", "-fwrapv", "-w",
                "-I" + k.sdk.string(), "-I" + gen.string(), src.string(), "-o", o.string()};
    };
    std::vector<fs::path> objects;
    for (auto &src : sources) objects.push_back(obj / (src.stem().string() + (k.msvc ? ".obj" : ".o")));
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> failed{false};
    unsigned workers = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned w = 0; w < workers; w++)
        pool.emplace_back([&] {
            for (size_t i; !failed && (i = next++) < sources.size();) {
                if (!r.run(compile(sources[i], objects[i]))) failed = true;
                size_t n = ++done;
                std::lock_guard lk(r.job->lock);
                r.job->progress = float(n) / float(sources.size());
                r.job->last_line = "Compiled " + sources[i].filename().string();
            }
        });
    for (auto &t : pool) t.join();
    if (failed) return r.fail(binary, "Compiling stopped (see build.log).");

    r.step("Linking");
    fs::path rsp = work / "objects.rsp";
    {
        std::ofstream list(rsp);
        for (auto &o : objects) list << quote_rsp_arg(o.generic_string()) << "\n";
    }
    fs::path out = game_code::module_path(binary), staged = work / out.filename();
    fs::create_directories(out.parent_path(), ec);
    std::vector<std::string> link;
    if (k.msvc) {
        link = {k.linker, "/nologo", "/DLL", "/OUT:" + staged.string(), "@" + rsp.string()};
    } else {
#if defined(__APPLE__)
        link = {k.cc, "-dynamiclib", "-o", staged.string(), "@" + rsp.string()};
#else
        link = {k.cc, "-shared", "-o", staged.string(), "@" + rsp.string(), "-lm"};
#endif
    }
    if (!r.run(link)) return r.fail(binary, "Linking stopped (see build.log).");
    fs::remove(out, ec);
    fs::rename(staged, out, ec);
    if (ec) return r.fail(binary, "Couldn't put the game in " + out.string() + ": " + ec.message());
    write_marker(module_marker(binary), true, dumps);
    fs::remove_all(work, ec);
    r.succeed(binary);
}

} // namespace

bool can_build_games(std::string *why) {
    const Builder &b = builder();
    if (why) *why = b.why;
    return b.kit || b.tree;
}

bool needs_build(const KnownDump &dump) {
    const Builder &b = builder();
    std::string binary = code_binary(dump);
    if (b.kit) {
        auto ids = read_marker(module_marker(binary), true);
        return !module_available(binary.c_str()) || !ids || !ids->count(dump.program_id);
    }
    if (!binary_available(binary.c_str())) return true;
    if (!b.tree) return false;
    auto ids = read_marker(marker(*b.tree, binary), false);
    return ids && !ids->count(dump.program_id);
}

void start_build(const std::shared_ptr<BuildJob> &job, const std::string &binary,
                 std::vector<std::pair<uint64_t, std::string>> dumps) {
    std::sort(dumps.begin(), dumps.end()); // the same main version every time
    std::string title;
    {
        const KnownDump *d = dumps.empty() ? nullptr : find_dump(dumps[0].first);
        const GameInfo *g = d ? find_game(d->game) : nullptr;
        title = g ? g->title : binary;
        std::string versions;
        for (auto &[id, path] : dumps)
            if (const KnownDump *k = find_dump(id); k && !version_label(*k).empty())
                versions += (versions.empty() ? "" : ", ") + version_label(*k);
        if (!versions.empty()) title += ": " + versions;
    }
    const Builder &b = builder();
    {
        std::lock_guard lk(job->lock);
        job->running = true, job->finished = job->ok = false;
        job->binary = binary, job->title = title, job->error.clear(), job->last_line.clear();
        job->step_index = 0, job->step_count = int(dumps.size()) + 3, job->progress = -1;
        job->log_path = (platform::data_dir() / "build.log").string();
    }
    std::thread([job, binary, dumps, &b] {
        Run r{job, std::ofstream(job->log_path), {}};
        if (b.kit) return build_module(r, *b.kit, binary, dumps);
        if (b.tree) return build_executable(r, *b.tree, binary, dumps);
        r.fail(binary, b.why);
    }).detach();
}

} // namespace frontend
