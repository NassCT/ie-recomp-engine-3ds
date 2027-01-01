// The transfers of the other versions' teams (other_versions.h).
//
// The two tables are changed as a mod would, under the player's mods. The teams open are the screen's own two lists,
// filled as it opens from the save (+0x4F0, a bit a team, which the story sets): the two are added there, never in the save. A
// player who joins is a usual one, whom the game keeps with the option off.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "other_versions.h"

#include "cartridge_files.h"
#include "dump.h"
#include "frontend/ie_config.h"
#include "frontend/games.h"
#include "level5.h"
#include "log.h"
#include "native_page.h"
#include "platform.h"

#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace game::other_versions {
namespace {

using namespace native;

bool g_on = false;

// The screen that asks for a team, CMainAdventureScreenHeadhuntSearch.
constexpr uint32_t kClass = 0x00F415ECu, kFrame = kModule + 0x26C6D8u;
constexpr uint32_t kSize = 0x1310, kState = 0xFD8, kMostOpen = 64;
// It asks the save twice as it opens: the teams to choose from, and those its list of all the teams names (26AADC).
constexpr uint32_t kOpenLists[] = {40, 0x12A4}; // a count, then a byte a team
constexpr uint32_t kListed = 4; // in this state it makes its list
constexpr uint32_t kMet = 0x08B40A60u + 0x4F8;

bool on_search(Ctx *ctx, uint32_t, RecompFn) {
    const uint32_t screen = ctx->r[0];
    if (!memory.readable(screen, kSize) || memory.u32(screen) != kClass || memory.u8(screen + kState) > kListed) return false;
    const uint64_t met = memory.u32(kMet) | uint64_t(memory.u32(kMet + 4)) << 32;
    for (const uint32_t at : kOpenLists) {
        const uint32_t count = memory.u32(screen + at);
        if (count > kMostOpen) continue;
        if (const uint32_t now = open_teams(mem::ptr(screen + at + 4), count, kMostOpen, met); now != count) mem::write32(screen + at, now);
    }
    return false;
}

bool ends_with(const std::string &s, std::string_view end) {
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

std::vector<uint8_t> file_bytes(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

fs::path tables(Dump &dump, uint64_t program_id) {
    g_on = false;
    const char *stem = frontend::ie_stem(program_id);
    if (!frontend::trials_shown() || !stem || std::string_view(stem).rfind("ie3ogre", 0) != 0) return {};
    frontend::IniFile ini;
    ini.load(frontend::resolve_ie3_config_path(program_id, platform::config_path(), platform::data_dir(), platform::ie_recomp_mode()));
    if (!ini.get_bool("game", "other_versions", false)) return {};

    const fs::path made = platform::data_dir() / "cache" / "other-versions" / stem; // an edition's languages aren't the other's
    std::error_code ec;
    int searches = 0, lists = 0;
    for (const std::string &path : dump.romfs_paths()) {
        const auto file = ends_with(path, ".fa") ? dump.romfs_file(path) : std::nullopt;
        if (!file) continue;
        const auto read = [&](uint64_t off, void *out, uint64_t n) { return off + n <= file->size && dump.read_romfs(file->offset + off, out, n) == n; };
        const auto archive = level5::read_archive(read, file->size);
        if (!archive) continue;
        for (const auto &[name, in] : archive->files) {
            const bool search = ends_with(name, "inazuma3_ogre/data_iz/logic/usearch.dat"); // one for each language
            if (!search && !ends_with(name, "inazuma3_ogre/data_iz/logic/HeadhuntList.dat")) continue;
            if (!in.size || in.size > (1u << 20)) return {};
            std::vector<uint8_t> data(size_t(in.size));
            if (!read(in.offset, data.data(), data.size())) return {};
            if (data.size() > 4 && std::string_view(reinterpret_cast<const char *>(data.data()), 4) == "SSZL") data = unpack_sszl(data);
            if (search ? offer_players(data) != 22 : !list_teams(data)) {
                LOG("other versions: %s isn't the table this knows; left off", name.c_str());
                return {};
            }
            const fs::path to = made / "include" / fs::path(name);
            fs::create_directories(to.parent_path(), ec);
            // Written once: a resume asks for the same files, dates included (mods::applied_print).
            if (file_bytes(to) != data) {
                std::ofstream out(to, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
                if (!out.flush()) {
                    LOG("other versions: can't write %s; left off", to.string().c_str());
                    return {};
                }
            }
            (search ? searches : lists)++;
        }
    }
    g_on = searches && lists;
    LOG("other versions: %d tables of players, %d of teams%s", searches, lists, g_on ? "" : "; left off");
    return g_on ? made : fs::path{};
}

void install() {
    if (g_on) kernel::add_call_hook({kFrame}, on_search);
}

} // namespace game::other_versions
