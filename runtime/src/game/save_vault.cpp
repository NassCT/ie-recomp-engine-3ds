// The player's save on disk: see save_vault.h.
//
// Copyright (c) 2026 NassCT. From runtime/game/save_vault.cpp of IE Recomp's DS engine (MIT).
// SPDX-License-Identifier: MIT
#include "save_vault.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace game {

namespace fs = std::filesystem;

namespace {

std::string utf8_string(const fs::path &path) {
    const std::u8string u = path.u8string();
    return std::string(u.begin(), u.end());
}

FILE *open_file(const fs::path &path, const char *mode) {
#ifdef _WIN32
    return _wfopen(path.c_str(), std::wstring(mode, mode + std::char_traits<char>::length(mode)).c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

fs::path with_suffix(fs::path path, const char *suffix) {
    path += suffix;
    return path;
}

bool is_file(const fs::path &path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

// The whole file; nothing when it is not there or cannot be read.
std::optional<std::string> read_file(const fs::path &path) {
    if (!is_file(path)) return std::nullopt;
    FILE *in = open_file(path, "rb");
    if (!in) return std::nullopt;
    std::string bytes;
    char buffer[16384];
    size_t got = 0;
    while ((got = std::fread(buffer, 1, sizeof buffer, in)) > 0) bytes.append(buffer, got);
    const bool ok = std::ferror(in) == 0;
    std::fclose(in);
    if (!ok) return std::nullopt;
    return bytes;
}

// The same, with some patience for a file another program holds for a moment (an antivirus, a
// synchronised folder): about a second.
std::optional<std::string> read_file_waiting(const fs::path &path) {
    std::optional<std::string> bytes = read_file(path);
    for (int n = 0; !bytes && n < 10 && is_file(path); n++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        bytes = read_file(path);
    }
    return bytes;
}

// What a file holds, in short. Not a CRC32: a save is full of its own CRC32s, and an edit that
// puts them right can leave the CRC32 of the whole unchanged.
std::string fingerprint(const std::optional<std::string> &bytes) {
    if (!bytes) return "none";
    uint64_t hash = 0xcbf29ce484222325u; // FNV-1a
    for (const char c : *bytes) hash = (hash ^ uint8_t(c)) * 0x100000001b3u;
    char text[48];
    std::snprintf(text, sizeof text, "%016llx-%zu", static_cast<unsigned long long>(hash), bytes->size());
    return text;
}

constexpr size_t kSetAsideKept = 20;

// Written to <path>.tmp, handed to the disk, then renamed over `path`: a crash or a power cut
// leaves the old file or the new one, never a part of it.
bool write_file(const fs::path &path, const void *data, size_t size, std::string &error) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = with_suffix(path, ".tmp");
    FILE *out = open_file(tmp, "wb");
    bool ok = out != nullptr;
    if (out) {
        ok = std::fwrite(data, 1, size, out) == size;
        ok = std::fflush(out) == 0 && ok;
#ifdef _WIN32
        ok = _commit(_fileno(out)) == 0 && ok;
#else
        ok = fsync(fileno(out)) == 0 && ok;
#endif
        ok = std::fclose(out) == 0 && ok;
    }
    if (ok) {
        fs::rename(tmp, path, ec);
        if (!ec) return true;
    }
    error = "could not write " + utf8_string(path) + (ec ? ": " + ec.message() : "");
    fs::remove(tmp, ec);
    return false;
}

Image to_image(const std::string &bytes) {
    // The game reads the first 64 KiB, whatever follows them.
    return Image(bytes.begin(), bytes.begin() + std::ptrdiff_t(std::min(bytes.size(), kImageSize)));
}

std::string now(const char *format) {
    const std::time_t when = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    gmtime_s(&t, &when);
#else
    gmtime_r(&when, &t);
#endif
    char text[40];
    std::strftime(text, sizeof text, format, &t);
    return text;
}

// Copies by their name: the date, then the number after it ("20261222-143005-2.iesave").
bool older(const std::string &a, const std::string &b) {
    const std::string sa = a.substr(0, 15), sb = b.substr(0, 15);
    if (sa != sb) return sa < sb;
    return std::strtoul(a.c_str() + std::min<size_t>(16, a.size()), nullptr, 10) <
           std::strtoul(b.c_str() + std::min<size_t>(16, b.size()), nullptr, 10);
}

} // namespace

const char *source_name(SaveVault::Source source) {
    switch (source) {
        case SaveVault::Source::None: return "new game";
        case SaveVault::Source::Ours: return "our file";
        case SaveVault::Source::Import: return "taken from the .dat";
        case SaveVault::Source::Finished: return "our file, the .dat written again";
        case SaveVault::Source::Repaired: return "a good copy";
    }
    return "";
}

SaveVault::SaveVault(fs::path console, std::string engine) : console_(std::move(console)), engine_(std::move(engine)) {
    ours_ = console_;
    if (ours_.extension() == ".dat") ours_.replace_extension(".iesave");
    else ours_ += ".iesave";
    part_ = with_suffix(ours_, ".part");
}

fs::path SaveVault::history_dir() const { return console_.parent_path() / "history" / console_.filename(); }

bool SaveVault::write_ours(const Image &image, const SaveInfo &info, std::string &error) {
    const std::string text = encode(image, info);
    // What was written must read back as the same save: checked before the old file is replaced.
    const Decoded back = decode(text);
    if (back.status != DecodeStatus::Ok || back.image != image) {
        error = "the save does not read back: " + back.error;
        return false;
    }
    return write_file(ours_, text.data(), text.size(), error);
}

bool SaveVault::write_console(const Image &image, std::string &error) {
    if (!write_file(console_, image.data(), image.size(), error)) return false;
    print_ = fingerprint(std::string(image.begin(), image.end()));
    return true;
}

// The .dat now; what it was when it was last seen if another program holds it.
std::string SaveVault::console_print() {
    const std::optional<std::string> bytes = read_file_waiting(console_);
    if (bytes || !is_file(console_)) print_ = fingerprint(bytes);
    return print_;
}

bool SaveVault::set_aside(const fs::path &file, const char *why, std::vector<std::string> &notes) {
    const std::optional<std::string> bytes = read_file(file);
    if (!bytes) return !is_file(file);
    const std::string stem = std::string(why) + "-" + now("%Y%m%d-%H%M%S");
    fs::path to;
    for (int n = 1; n < 1000; n++) {
        to = history_dir() / (stem + (n > 1 ? "-" + std::to_string(n) : "") + utf8_string(file.extension()));
        if (!is_file(to)) break;
        if (read_file(to) == bytes) return true; // the same thing is kept already
    }
    std::string error;
    if (write_file(to, bytes->data(), bytes->size(), error)) {
        notes.push_back(utf8_string(file.filename()) + " kept as history/" + utf8_string(console_.filename()) + "/" +
                        utf8_string(to.filename()));
    } else {
        notes.push_back(error);
        return false;
    }
    // One of these for each edit, import or download: the oldest of the same kind go.
    std::vector<fs::path> kept;
    std::error_code ec;
    for (const fs::directory_entry &entry : fs::directory_iterator(history_dir(), ec)) {
        if (utf8_string(entry.path().filename()).rfind(std::string(why) + "-", 0) == 0) kept.push_back(entry.path());
    }
    std::sort(kept.begin(), kept.end(), [&](const fs::path &a, const fs::path &b) {
        const auto key = [&](const fs::path &file) { // the date, then the number after it
            const std::string name = utf8_string(file.filename()).substr(std::string(why).size() + 1);
            const std::string number = name.size() > 16 && name[15] == '-' ? name.substr(16) : "0";
            return std::pair(name.substr(0, 15), std::strtoul(number.c_str(), nullptr, 10));
        };
        return key(a) < key(b);
    });
    for (size_t k = 0; k + kSetAsideKept < kept.size(); k++) fs::remove(kept[k], ec);
    return true;
}

// The newest copy of the history that still reads, set-aside files left out.
bool SaveVault::newest_copy(Image &image, std::string &name) const {
    std::vector<fs::path> copies;
    std::error_code ec;
    for (const fs::directory_entry &entry : fs::directory_iterator(history_dir(), ec)) {
        const std::string file = utf8_string(entry.path().filename());
        if (!file.empty() && file[0] >= '0' && file[0] <= '9') copies.push_back(entry.path());
    }
    std::sort(copies.begin(), copies.end(), [](const fs::path &a, const fs::path &b) {
        return older(utf8_string(a.filename()), utf8_string(b.filename()));
    });
    for (auto it = copies.rbegin(); it != copies.rend(); ++it) {
        const std::optional<std::string> bytes = read_file(*it);
        if (!bytes) continue;
        Image found;
        if (it->extension() == ".iesave") found = decode(*bytes).status == DecodeStatus::Ok ? decode(*bytes).image : Image();
        else if (it->extension() == ".dat") found = to_image(*bytes);
        if (found.size() != kImageSize || !image_usable(found)) continue;
        image = std::move(found);
        name = utf8_string(it->filename());
        return true;
    }
    return false;
}

SaveVault::Opened SaveVault::open() {
    Opened out;
    std::string error;
    const std::optional<std::string> console_bytes = read_file_waiting(console_);
    const bool locked = !console_bytes && is_file(console_);
    const std::optional<std::string> our_bytes = read_file_waiting(ours_);
    const std::optional<std::string> part = read_file_waiting(part_);
    if (!locked) print_ = fingerprint(console_bytes);

    const Image console = console_bytes ? to_image(*console_bytes) : Image();
    const bool console_whole = console.size() == kImageSize;
    const Decoded ours = our_bytes ? decode(*our_bytes) : Decoded();
    const bool ours_good = our_bytes && ours.status == DecodeStatus::Ok;
    if (our_bytes && !ours_good) out.notes.push_back(utf8_string(ours_.filename()) + ": " + ours.error);
    // Nothing but that commit may have happened: the .dat is still the one it was replacing.
    const bool cut_commit = ours_good && part && *part == std::to_string(image_checksum(ours.image)) + " " + print_;
    // Not one byte in the .dat, while our file is there and is not that of an empty save: what a power
    // cut leaves, not a choice. The game's own delete writes both files, and leaves a header.
    const bool zeroed = console_whole && our_bytes && !(ours_good && image_blank(ours.image)) &&
                        std::all_of(console.begin(), console.end(), [](uint8_t b) { return b == 0; });

    const auto take = [&](Source source, const Image &image) {
        out.source = source;
        out.image = image;
    };
    if (locked) {
        // There, but not to be read: neither a removed game nor something to write over.
        out.notes.push_back(utf8_string(console_.filename()) + " is held by another program" +
                            (ours_good ? ": our file is used" : " and there is no other file"));
        if (ours_good) take(Source::Ours, ours.image);
        return out;
    }
    if (ours_good && console_whole && ours.image == console) {
        take(Source::Ours, console);
    } else if (cut_commit) {
        take(Source::Finished, ours.image);
    } else if (!console_bytes) {
        // No .dat: the game was removed (or never made).
        if (our_bytes) {
            removed(out.notes);
        }
    } else if (console_whole && image_usable(console) && !zeroed) {
        // Whatever the .dat holds is the player's choice.
        take(Source::Import, console);
        if (our_bytes) set_aside(ours_, ours_good ? "replaced" : "damaged", out.notes);
    } else if (ours_good && image_usable(ours.image)) {
        set_aside(console_, "damaged", out.notes);
        out.notes.push_back("the .dat is damaged: taken back from " + utf8_string(ours_.filename()));
        take(Source::Repaired, ours.image);
    } else {
        // The .dat is damaged and our file is not there or not right. The history is only used when
        // our file is there: without it nothing says that the copies are those of this .dat (a save
        // of the same name can have been deleted and another one imported since).
        Image better;
        std::string name;
        if (our_bytes && newest_copy(better, name)) {
            set_aside(console_, "damaged", out.notes);
            out.notes.push_back("the .dat is damaged: taken back from history/" + name);
            take(Source::Repaired, better);
        } else if (console_whole) {
            take(Source::Import, console); // the game itself says what is wrong with it
        } else {
            set_aside(console_, "damaged", out.notes);
            out.notes.push_back("the .dat is damaged and there is no copy: new game");
            out.lost = true;
        }
        if (our_bytes) set_aside(ours_, "damaged", out.notes);
    }

    if (out.source != Source::None && out.source != Source::Ours) {
        SaveInfo info = ours.info;
        if (out.source == Source::Import || out.source == Source::Repaired) {
            info = {now("%Y-%m-%dT%H:%M:%SZ"), out.source == Source::Import ? "import" : "repair", engine_};
        }
        // Finished: only the .dat is missing.
        if (out.source != Source::Finished && !write_ours(out.image, info, error)) out.notes.push_back(error);
        if (!(console_whole && console == out.image) && !write_console(out.image, error)) out.notes.push_back(error);
    }
    if (part && (out.source != Source::Finished || error.empty())) {
        std::error_code ec;
        fs::remove(part_, ec);
    }
    return out;
}

bool SaveVault::look(Image &image) {
    const std::optional<std::string> console = read_file(console_), ours = read_file(ours_);
    std::error_code ec;
    if (!console || !ours || console->size() < kImageSize || fs::exists(part_, ec) || ec) return false;
    const Decoded decoded = decode(*ours);
    if (decoded.status != DecodeStatus::Ok || decoded.image != to_image(*console)) return false;
    print_ = fingerprint(console);
    image = decoded.image;
    return true;
}

bool SaveVault::commit(const Image &image, const SaveInfo &info, std::string &error, std::vector<std::string> *notes) {
    error.clear();
    const std::string seen = print_, there = console_print();
    // Another .dat was put there while the game was running: it is replaced, but kept in the history.
    if (!seen.empty() && there != seen) {
        std::vector<std::string> kept;
        if (!set_aside(console_, "replaced", kept)) {
            print_ = seen; // the next commit tries again
            error = kept.empty() ? "the .dat changed and cannot be read" : kept.back();
            return false;
        }
        if (notes) *notes = std::move(kept);
    }
    const std::string mark = std::to_string(image_checksum(image)) + " " + there;
    // 1. the note that a commit of this content began, 2. our file, 3. the export, 4. the note goes.
    // Cut after 1: the note names a file that is not there yet, the old save stays. Cut after 2:
    // open() sees the note and finishes the export, unless the .dat was changed in between.
    if (!write_file(part_, mark.data(), mark.size(), error)) return false;
    std::error_code ec;
    if (!write_ours(image, info, error)) {
        // Still keep the save: the .dat alone holds everything too.
        std::string second;
        fs::remove(part_, ec);
        if (!write_console(image, second)) error += "; " + second;
        return false;
    }
    if (!write_console(image, error)) return true; // the note stays: finished at the next start
    fs::remove(part_, ec);
    return true;
}

void SaveVault::removed(std::vector<std::string> &notes) {
    const bool kept = set_aside(ours_, "removed", notes);
    std::error_code ec;
    if (!kept) { // the history can't be written (a full disk): it stays here under another name
        fs::path aside = ours_;
        aside += ".removed";
        fs::rename(ours_, aside, ec);
    }
    for (const fs::path &file : {ours_, part_, console_}) fs::remove(file, ec);
}

bool SaveVault::companion(const std::string &name) {
    const auto ends = [&](std::string_view end) {
        return name.size() >= end.size() && name.compare(name.size() - end.size(), end.size(), end) == 0;
    };
    return name == "history" || ends(".iesave") || ends(".iesave.part") || ends(".iesave.removed") || ends(".tmp");
}

std::vector<std::string> SaveVault::keep_copy(const std::string &name, size_t keep, std::string &error) {
    const fs::path dir = history_dir();
    if (keep > 0) {
        if (const std::optional<std::string> bytes = read_file(ours_)) {
            write_file(dir / (name + ".iesave"), bytes->data(), bytes->size(), error);
        }
    }
    // The dated copies only ("20261222-143005-2"): what was set aside stays.
    std::vector<std::string> copies;
    std::error_code ec;
    for (const fs::directory_entry &entry : fs::directory_iterator(dir, ec)) {
        const std::string file = utf8_string(entry.path().filename());
        const std::string kind = utf8_string(entry.path().extension());
        if (file[0] >= '0' && file[0] <= '9' && (kind == ".iesave" || kind == ".dat")) copies.push_back(file);
    }
    std::sort(copies.begin(), copies.end(), older);
    while (copies.size() > keep) {
        fs::remove(dir / copies.front(), ec);
        copies.erase(copies.begin());
    }
    return copies;
}

} // namespace game
