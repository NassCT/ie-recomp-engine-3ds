// The names' two files, found in the running game's cartridge (technique_names.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "technique_names.h"

#include "dump.h"
#include "frontend/settings.h"
#include "level5.h"
#include "log.h"

#include <atomic>
#include <exception>
#include <thread>

namespace game::technique_names {
namespace {

std::vector<std::string> names; // written once, before `ready`
std::atomic<bool> asked{false}, ready{false};

void load() {
    const char *const languages[] = {"en", "fr", "de", "it", "es"}; // the console's numbers, from 1
    const int language = frontend::settings().language;
    const std::string folder = std::string(language >= 1 && language <= 5 ? languages[language - 1] : "en") +
                               "/inazuma3_ogre/data_iz/logic/";
    const auto file = dump().current_file("archive_op.fa");
    if (!file) return;
    const level5::Reader read_archive = [&](uint64_t offset, void *out, uint64_t size) {
        return dump().read_romfs(file->offset + offset, out, size) == size;
    };
    const auto archive = level5::read_archive(read_archive, file->size);
    if (!archive) return;
    const auto bytes = [&](const char *name) {
        std::vector<uint8_t> data;
        const auto it = archive->files.find(folder + name);
        if (it == archive->files.end() || it->second.size > 1u << 20) return data;
        data.resize(size_t(it->second.size));
        if (!read_archive(it->second.offset, data.data(), data.size())) data.clear();
        return data;
    };
    names = read(bytes("command.dat"), bytes("command.STR"));
    LOG("match: %zu command names (%s)", names.size(), folder.c_str());
    ready.store(true, std::memory_order_release);
}

} // namespace

std::string name(int id) {
    if (!asked.exchange(true, std::memory_order_relaxed)) {
        std::thread([] {
            try {
                load();
            } catch (const std::exception &e) {
                LOG("match: the command names cannot be read: %s", e.what());
            }
        }).detach();
    }
    if (!ready.load(std::memory_order_acquire) || id < 0 || size_t(id) >= names.size()) return {};
    return names[size_t(id)];
}

} // namespace game::technique_names
