// A small file the program rewrites (the settings, the achievements), which a power cut, a crash or a full disk must not
// lose: written beside the old one, handed to the disk, then renamed over it; and read with a good copy at hand, for the
// disks and the tools that damage it all the same.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace safe_file {

inline std::filesystem::path beside(const std::filesystem::path &file, const char *end) {
    std::filesystem::path out = file;
    out += end;
    return out;
}

inline std::FILE *open(const std::filesystem::path &file, const char *mode) {
#ifdef _WIN32
    return _wfopen(file.c_str(), mode[0] == 'r' ? L"rb" : L"wb");
#else
    return std::fopen(file.c_str(), mode);
#endif
}

// Flush: wait until the disk has it, which a slow one can take a tenth of a second for.
enum class Flush { No, Yes };

inline bool write(const std::filesystem::path &file, const std::string &text, Flush flush = Flush::Yes) {
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    const std::filesystem::path fresh = beside(file, ".tmp");
    std::FILE *out = open(fresh, "wb");
    bool ok = out != nullptr;
    if (out) {
        ok = std::fwrite(text.data(), 1, text.size(), out) == text.size();
        ok = std::fflush(out) == 0 && ok;
#ifdef _WIN32
        if (flush == Flush::Yes) ok = _commit(_fileno(out)) == 0 && ok;
#else
        if (flush == Flush::Yes) ok = fsync(fileno(out)) == 0 && ok;
#endif
        ok = std::fclose(out) == 0 && ok;
    }
    if (ok) {
        std::filesystem::rename(fresh, file, ec);
        ok = !ec;
    }
    if (!ok) std::filesystem::remove(fresh, ec);
    return ok;
}

// A folder a new file fits in: neither read-only nor on a full disk.
inline bool room_in(const std::filesystem::path &folder) {
    const std::filesystem::path probe = folder / "write-test";
    const bool ok = write(probe, std::string(65536, '-'), Flush::No);
    std::error_code ec;
    std::filesystem::remove(probe, ec);
    return ok;
}

// The file, then its good copy: for a folder that must not change when the program only starts.
inline bool write_both(const std::filesystem::path &file, const std::string &text) {
    return write(file, text) && (write(beside(file, ".bak"), text, Flush::No), true);
}

inline bool read(const std::filesystem::path &file, std::string &text) {
    std::FILE *in = open(file, "rb");
    if (!in) return false;
    text.clear();
    char part[65536];
    for (size_t n; (n = std::fread(part, 1, sizeof part, in)) != 0;) text.append(part, n);
    const bool ok = !std::ferror(in);
    std::fclose(in);
    return ok;
}

enum class State {
    Missing,  // no file, or none that can be read now
    Good,
    Repaired, // damaged: `text` is the last good copy
    Lost,     // damaged, and no good copy: `text` is what it holds
};

// `good(text)`: the file is whole. A good one is kept as <file>.bak (unless `keep` is off: who writes the file then writes
// its copy too, write_both); a damaged one is put aside as <file>.damaged.
// A missing file stays missing: the player may have removed it to start afresh.
template <class Good>
State load(const std::filesystem::path &file, std::string &text, Good good, bool keep = true) {
    const std::filesystem::path copy = beside(file, ".bak");
    std::string kept;
    const bool have = read(copy, kept) && good(kept);
    if (!read(file, text)) {
        std::error_code ec;
        if (!have || !std::filesystem::exists(file, ec)) return State::Missing;
        text = std::move(kept); // it is there, but another program holds it: what it last held
        return State::Good;
    }
    if (good(text)) {
        if (keep && (!have || kept != text)) write(copy, text);
        return State::Good;
    }
    if (text.empty() && !have) return State::Good; // nothing was ever in it
    std::error_code ec;
    std::filesystem::copy_file(file, beside(file, ".damaged"), std::filesystem::copy_options::overwrite_existing, ec);
    if (!have) return State::Lost;
    text = std::move(kept);
    write(file, text);
    return State::Repaired;
}

// Once the writes without a flush are over: the good copy is the file as it is now, and the disk has it.
template <class Good>
void keep_copy(const std::filesystem::path &file, Good good) {
    std::string text, kept;
    const std::filesystem::path copy = beside(file, ".bak");
    if (read(file, text) && good(text) && !(read(copy, kept) && kept == text)) write(copy, text);
}

// A settings file: text, with at least one "key = value".
inline bool whole_ini(const std::string &text) {
    return text.find('\0') == std::string::npos && text.find('=') != std::string::npos;
}

} // namespace safe_file
