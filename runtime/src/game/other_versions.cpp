// The transfers of the other versions' teams (other_versions.h).
//
// The tables and the scripts are changed as a mod would, under the player's mods. The teams open are the screen's own two lists,
// filled as it opens from the save (+0x4F0, a bit a team, which the story sets): the two are added there, never in the save. A
// player who joins is a usual one, whom the game keeps with the option off.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "other_versions.h"

#include "cartridge_files.h"
#include "dialogue_view.h"
#include "dump.h"
#include "frontend/ie_config.h"
#include "frontend/games.h"
#include "hle/service.h"
#include "level5.h"
#include "log.h"
#include "native_page.h"
#include "platform.h"

#include <fstream>
#include <iterator>
#include <map>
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

std::vector<uint8_t> file_bytes(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Written once: a resume asks for the same files, dates included (mods::applied_print).
bool write(const fs::path &made, const std::string &name, const std::vector<uint8_t> &data) {
    const fs::path to = made / "include" / fs::path(name);
    std::error_code ec;
    if (fs::file_size(to, ec) == data.size() && !ec && file_bytes(to) == data) return true;
    fs::create_directories(to.parent_path(), ec);
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(data.data()), std::streamsize(data.size()));
    if (out.flush()) return true;
    LOG("other versions: can't write %s", to.string().c_str());
    return false;
}

// The archive of the game's files.
struct Files {
    level5::Reader read;
    std::map<std::string, level5::Arc0::File> files;

    std::vector<uint8_t> bytes(const std::string &name) const { // empty: none
        const auto at = files.find(name);
        if (at == files.end() || at->second.size > (64u << 20)) return {};
        std::vector<uint8_t> data(size_t(at->second.size));
        if (!read(at->second.offset, data.data(), data.size())) return {};
        if (data.size() > 4 && std::string_view(reinterpret_cast<const char *>(data.data()), 4) == "SSZL") data = unpack_sszl(data);
        return data;
    }
};

const char *const kLanguages[] = {"en/", "fr/", "es/", "it/", "de/"};
const std::string kOgre = "inazuma3_ogre/data_iz/", kOthers = "inazuma3/data_iz/";

// The language the game runs in, among the cartridge's.
std::string language(const Files &in) {
    const int running = int(hle::console_identity().language);
    const char *const wanted = running == dialogue_view::kFrench    ? "fr/"
                               : running == dialogue_view::kGerman  ? "de/"
                               : running == dialogue_view::kItalian ? "it/"
                               : running == dialogue_view::kSpanish ? "es/"
                                                                    : "en/";
    for (const char *at : {wanted, "en/", "fr/", "es/", "it/", "de/"})
        if (in.files.contains(at + kOgre + "logic/usearch.dat")) return at;
    return {};
}

// The scripts of the 22 players with the texts of the other versions (take_places).
bool texts(const Files &in, const fs::path &made) {
    const std::string at = language(in);
    const auto pack = [&](const std::string &tree, const char *name) { return std::pair(in.bytes(at + tree + "script/" + name + ".pkh"), in.bytes(at + tree + "script/" + name + ".pkb")); };
    auto scripts = pack(kOgre, "eve"), said = pack(kOgre, "evet");
    const auto other_scripts = pack(kOthers, "eve"), other_said = pack(kOthers, "evet");
    for (const Team &team : kTeams)
        for (uint32_t uid = team.first_uid; uid <= team.last_uid; uid++) {
            const uint32_t id = 33000000 + uid;
            std::vector<uint8_t> script = unpack_lz10(packed_entry(scripts.first, scripts.second, id));
            const std::vector<uint8_t> text = packed_entry(other_said.first, other_said.second, id);
            if (text.empty() || !take_places(script, unpack_lz10(packed_entry(other_scripts.first, other_scripts.second, id))) ||
                !put_packed(scripts.first, scripts.second, id, store_lz10(script)) || !put_packed(said.first, said.second, id, text)) {
                LOG("other versions: the texts of %u aren't what this knows", unsigned(uid));
                return false;
            }
        }
    const std::string to = at + kOgre + "script/";
    return write(made, to + "eve.pkh", scripts.first) && write(made, to + "eve.pkb", scripts.second) && write(made, to + "evet.pkh", said.first) &&
           write(made, to + "evet.pkb", said.second);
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
    const std::string teams = kOgre + "logic/HeadhuntList.dat"; // one for every language
    for (const std::string &path : dump.romfs_paths()) {
        const auto file = path.ends_with(".fa") ? dump.romfs_file(path) : std::nullopt;
        if (!file) continue;
        Files in;
        in.read = [&dump, at = *file](uint64_t off, void *out, uint64_t n) { return off + n <= at.size && dump.read_romfs(at.offset + off, out, n) == n; };
        const auto archive = level5::read_archive(in.read, file->size);
        if (!archive || !archive->files.contains(teams)) continue;
        in.files = archive->files;

        std::vector<uint8_t> list = in.bytes(teams);
        bool fine = list_teams(list) && write(made, teams, list);
        int languages = 0;
        for (const char *at : kLanguages) {
            const std::string name = at + kOgre + "logic/usearch.dat";
            if (!fine || !in.files.contains(name)) continue;
            std::vector<uint8_t> search = in.bytes(name);
            fine = offer_players(search) == 22 && write(made, name, search);
            languages++;
        }
        g_on = fine && languages;
        // Without the texts a transfer still works, a few lines in Japanese. Only a whole set of them, of this start, stays.
        const std::string running = g_on && texts(in, made) ? language(in) : std::string();
        std::error_code ec;
        for (const char *at : kLanguages)
            if (at != running) fs::remove_all(made / "include" / fs::path(at + kOgre + "script"), ec);
        break;
    }
    LOG("other versions: %s", g_on ? "their transfers are open" : "this cartridge isn't one this knows; left off");
    return g_on ? made : fs::path{};
}

void install() {
    if (g_on) kernel::add_call_hook({kFrame}, on_search);
}

} // namespace game::other_versions
