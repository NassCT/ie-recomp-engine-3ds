// The names' files, found in the running game's cartridge (cartridge_names.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "cartridge_names.h"

#include "dump.h"
#include "hle/service.h"
#include "level5.h"
#include "log.h"

#include <atomic>
#include <exception>
#include <thread>

namespace game::cartridge_names {
namespace {

std::vector<std::string> commands; // these two are written once, before `ready`
std::map<int, std::string> teams;
std::atomic<bool> asked{false}, ready{false};

void load() {
    const char *const languages[] = {"en", "fr", "de", "it", "es"}; // the console's numbers, from 1
    const int language = int(hle::console_identity().language); // the one the game runs in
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
    commands = read_commands(bytes("command.dat"), bytes("command.STR"));
    teams = read_teams(bytes("team.pkb"));
    LOG("match: the names of %zu commands and %zu teams (%s)", commands.size(), teams.size(), folder.c_str());
    ready.store(true, std::memory_order_release);
}

bool there() {
    if (!asked.exchange(true, std::memory_order_relaxed)) {
        std::thread([] {
            try {
                load();
            } catch (const std::exception &e) {
                LOG("match: the cartridge's names cannot be read: %s", e.what());
            }
        }).detach();
    }
    return ready.load(std::memory_order_acquire);
}

} // namespace

std::string command(int id) { return there() && id >= 0 && size_t(id) < commands.size() ? commands[size_t(id)] : std::string(); }

std::string team(int number) {
    if (!there()) return {};
    const auto it = teams.find(number);
    return it == teams.end() ? std::string() : it->second;
}

} // namespace game::cartridge_names
