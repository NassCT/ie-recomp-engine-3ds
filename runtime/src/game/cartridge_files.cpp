// The files of the game's archive (cartridge_files.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "cartridge_files.h"

#include <algorithm>
#include <map>
#include <optional>
#include <unordered_map>

#include "dialogue_view.h"
#include "dump.h"
#include "frontend/ie3_save.h"
#include "hle/service.h"
#include "level5.h"
#include "log.h"

namespace game {
namespace {

constexpr const char *kTree = "inazuma3_ogre/data_iz/";

struct Archive {
    Dump::RomfsFile file{};
    std::map<std::string, level5::Arc0::File> files;
};

// The archive that has the game's data, its tables read once.
const Archive &archive() {
    static const Archive found = [] {
        Archive out;
        Dump &d = dump();
        for (const std::string &path : d.romfs_paths()) {
            if (!path.ends_with(".fa")) continue;
            const auto file = d.current_file(path);
            if (!file) continue;
            const auto read = [&](uint64_t offset, void *to, uint64_t size) {
                return offset + size <= file->size && d.read_romfs(file->offset + offset, to, size) == size;
            };
            auto arc = level5::read_archive(read, file->size);
            if (!arc || !arc->files.contains(std::string(kTree) + "logic/fmt.pkb")) continue;
            out.file = *file;
            out.files = std::move(arc->files);
            break;
        }
        if (out.files.empty()) LOG("[files] no game archive in this cartridge");
        return out;
    }();
    return found;
}

const std::vector<uint8_t> &kept(const std::string &path) {
    static std::unordered_map<std::string, std::vector<uint8_t>> files;
    const auto [at, fresh] = files.try_emplace(path);
    if (!fresh) return at->second;
    const Archive &from = archive();
    const auto entry = from.files.find(path);
    if (entry == from.files.end()) {
        LOG("[files] no %s in the cartridge", path.c_str());
        return at->second;
    }
    at->second.resize(size_t(entry->second.size));
    if (dump().read_romfs(from.file.offset + entry->second.offset, at->second.data(), entry->second.size) != entry->second.size) at->second.clear();
    if (at->second.size() >= 4 && std::equal(at->second.begin(), at->second.begin() + 4, "SSZL")) at->second = unpack_sszl(at->second);
    return at->second;
}

} // namespace

const std::vector<uint8_t> &cartridge_file(const char *path) { return kept(std::string(kTree) + path); }

const std::vector<uint8_t> &translated_file(const char *path) {
    static const std::string folder = [] { // a cartridge has three languages at most: what it lacks is in English there
        using namespace dialogue_view;
        const int language = int(hle::console_identity().language);
        const char *const wanted = language == kFrench    ? "fr/"
                                   : language == kGerman  ? "de/"
                                   : language == kItalian ? "it/"
                                   : language == kSpanish ? "es/"
                                                          : "en/";
        for (const char *at : {wanted, "en/", "fr/", "es/", "it/", "de/"})
            if (archive().files.contains(std::string(at) + kTree + "logic/command.STR")) return std::string(at);
        return std::string();
    }();
    return kept(folder + kTree + path);
}

std::string file_text(const std::vector<uint8_t> &file, size_t offset, size_t size) {
    if (offset >= file.size()) return {};
    size = std::min(size, file.size() - offset);
    std::string out;
    for (size_t from = 0; from < size && file[offset + from];) { // its lines follow each other: ours are cut by the page
        size_t to = from;
        while (to < size && file[offset + to] && file[offset + to] != '\n') to++;
        if (!out.empty()) out += ' ';
        out += frontend::ie3_save::decode_ie3_text(&file[offset + from], to - from);
        from = to < size && file[offset + to] ? to + 1 : to;
    }
    return out;
}

std::vector<uint8_t> packed_file(const std::string &name, uint32_t id) {
    return packed_entry(cartridge_file((name + ".pkh").c_str()), cartridge_file((name + ".pkb").c_str()), id);
}

} // namespace game
