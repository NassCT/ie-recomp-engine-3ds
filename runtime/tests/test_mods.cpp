// Standalone Release-active unit tests for 3DS mod discovery, hd/textures/ alignment,
// [mods] enabled filtering, and --mods override precedence.

#include "mods.h"
#include "audio/sad.h"
#include "frontend/ie_config.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path root;
    TempDir() {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() / ("ie3_test_mods_" + std::to_string(stamp));
        fs::create_directories(root);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void write_file(const fs::path &p, const std::string &text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    CHECK(f.good());
    f << text;
}

void test_legacy_scan_discovers_textures_and_hd_textures() {
    TempDir tmp;
    const fs::path ie3_mods = tmp.root / "mods" / "ie3";
    fs::create_directories(ie3_mods / "01_classic" / "textures");
    fs::create_directories(ie3_mods / "02_hd_pack" / "hd" / "textures");
    fs::create_directories(ie3_mods / "03_both" / "textures");
    fs::create_directories(ie3_mods / "03_both" / "hd" / "textures");
    fs::create_directories(ie3_mods / "04_off" / "textures");
    write_file(ie3_mods / "04_off" / "disabled", "");

    // No INI -> legacy scan of data/mods/ie3/ sorted by name, skipping disabled.
    mods::Discovery d = mods::discover(tmp.root, "ie3");
    CHECK(d.enabled_mods.size() == 3);
    CHECK(d.enabled_mods[0] == ie3_mods / "01_classic");
    CHECK(d.enabled_mods[1] == ie3_mods / "02_hd_pack");
    CHECK(d.enabled_mods[2] == ie3_mods / "03_both");

    CHECK(d.texture_folders.size() == 4);
    CHECK(d.texture_folders[0] == ie3_mods / "01_classic" / "textures");
    CHECK(d.texture_folders[1] == ie3_mods / "02_hd_pack" / "hd" / "textures");
    CHECK(d.texture_folders[2] == ie3_mods / "03_both" / "textures");
    CHECK(d.texture_folders[3] == ie3_mods / "03_both" / "hd" / "textures");

    // INI without [mods] enabled preserves legacy scan cleanly.
    const fs::path ini = tmp.root / "ie3ogre.ini";
    write_file(ini, "[video]\nresolution_3d = 2\n");
    mods::Discovery d_no_section = mods::discover(tmp.root, "ie3", ini);
    CHECK(d_no_section.enabled_mods == d.enabled_mods);
    CHECK(d_no_section.texture_folders == d.texture_folders);
}

void test_ini_enabled_filtering_order_and_launcher_layout() {
    TempDir tmp;
    const fs::path ie3_mods = tmp.root / "mods" / "ie3";
    const fs::path flat_mods = tmp.root / "mods";

    fs::create_directories(ie3_mods / "alpha" / "textures");
    fs::create_directories(ie3_mods / "unused_legacy" / "textures");
    fs::create_directories(flat_mods / "launcher_hd" / "hd" / "textures");
    fs::create_directories(flat_mods / "launcher_dual" / "textures");
    fs::create_directories(flat_mods / "launcher_dual" / "hd" / "textures");
    fs::create_directories(flat_mods / ".hidden_mod" / "hd" / "textures");

    const fs::path ini = tmp.root / "ie3ogre.ini";
    write_file(ini,
               "[video]\nresolution_3d = 2\n\n"
               "[mods]\n"
               "enabled = launcher_hd, alpha, ../escape, .hidden_mod, a/b, nonexistent, alpha, launcher_dual\n");

    mods::Discovery d = mods::discover(tmp.root, "ie3", ini);
    // Exact order from [mods] enabled (NOT alphabetical), deduplicated, unsafe/missing ignored.
    CHECK(d.enabled_mods.size() == 3);
    CHECK(d.enabled_mods[0] == flat_mods / "launcher_hd");
    CHECK(d.enabled_mods[1] == ie3_mods / "alpha");
    CHECK(d.enabled_mods[2] == flat_mods / "launcher_dual");

    CHECK(d.texture_folders.size() == 4);
    CHECK(d.texture_folders[0] == flat_mods / "launcher_hd" / "hd" / "textures");
    CHECK(d.texture_folders[1] == ie3_mods / "alpha" / "textures");
    CHECK(d.texture_folders[2] == flat_mods / "launcher_dual" / "textures");
    CHECK(d.texture_folders[3] == flat_mods / "launcher_dual" / "hd" / "textures");

    // Explicit empty [mods] enabled disables all mods.
    const fs::path ini_empty = tmp.root / "ie3ogre_empty.ini";
    write_file(ini_empty, "[mods]\nenabled =\n");
    mods::Discovery d_empty = mods::discover(tmp.root, "ie3", ini_empty);
    CHECK(d_empty.enabled_mods.empty());
    CHECK(d_empty.texture_folders.empty());

    // CLI/env override takes precedence over INI [mods] enabled.
    mods::Discovery d_override = mods::discover(tmp.root, "ie3", ini, std::optional<std::string>("alpha"));
    CHECK(d_override.enabled_mods.size() == 1);
    CHECK(d_override.enabled_mods[0] == ie3_mods / "alpha");
    CHECK(d_override.texture_folders.size() == 1);
    CHECK(d_override.texture_folders[0] == ie3_mods / "alpha" / "textures");

    // Empty override disables all mods even when INI enables some.
    mods::Discovery d_override_empty = mods::discover(tmp.root, "ie3", ini, std::optional<std::string>(""));
    CHECK(d_override_empty.enabled_mods.empty());
    CHECK(d_override_empty.texture_folders.empty());
}

void test_override_setter_state() {
    mods::clear_enabled_override();
    CHECK(!mods::enabled_override().has_value());
    mods::set_enabled_override("pack_a, pack_b");
    CHECK(mods::enabled_override().has_value());
    CHECK(*mods::enabled_override() == "pack_a, pack_b");
    mods::clear_enabled_override();
    CHECK(!mods::enabled_override().has_value());
}

// settings.json: options with texts in one or several languages, defaults, bad files refused.
void test_options_parse() {
    std::vector<mods::Option> opts;
    std::string error;
    CHECK(mods::parse_options(R"({"settings": [
        {"id": "kits", "label": {"en": "Kits", "fr": "Maillots", "ja": "ユニフォーム", "pt-BR": "Uniformes"}, "hint": "Which kits",
         "default": "away", "options": [{"id": "home", "label": {"en": "Home", "fr": "Domicile"}}, {"id": "away"}]},
        {"id": "hud", "label": "HUD", "default": "nope", "options": [{"id": "big", "label": "Big"}, {"id": "small", "label": "Small"}]}
    ]})", opts, error));
    CHECK(opts.size() == 2);
    CHECK(opts[0].id == "kits" && opts[0].fallback == "away");
    CHECK(opts[0].label.get("fr") == "Maillots");
    CHECK(opts[0].label.get("ja") == "ユニフォーム");
    CHECK(opts[0].label.get("pt-BR") == "Uniformes");
    CHECK(opts[0].label.get("de") == "Kits");   // English when the language is missing
    CHECK(opts[0].hint.get("it") == "Which kits"); // one text for every language
    CHECK(opts[0].choices[1].label.get("fr") == "away"); // no label: the id
    CHECK(opts[1].fallback == "big");            // unknown default: the first choice

    CHECK(!mods::parse_options("{nope", opts, error));
    CHECK(!mods::parse_options(R"({"settings": [{"id": "a/b", "options": [{"id": "x"}]}]})", opts, error));
    CHECK(!mods::parse_options(R"({"settings": [{"id": "a", "options": []}]})", opts, error));
    CHECK(!mods::parse_options(R"({"settings": [{"id": "a", "options": [{"id": "../x"}]}]})", opts, error));
}

// The player's choices in [mod_settings], and the folders they pick (options/<id>/<choice>/),
// applied right after their mod.
void test_option_choices_and_layers() {
    TempDir tmp;
    const fs::path mod = tmp.root / "mods" / "kits_pack";
    write_file(mod / "mod.ini", "[mod]\nname = Kits Pack\nversion = 1.2\ndescription = New kits\n");
    write_file(mod / "settings.json", R"({"settings": [
        {"id": "kits", "label": "Kits", "default": "home", "options": [{"id": "home"}, {"id": "away"}]},
        {"id": "ball", "label": "Ball", "options": [{"id": "classic"}, {"id": "gold"}]}]})");
    fs::create_directories(mod / "hd" / "textures");
    fs::create_directories(mod / "options" / "kits" / "away" / "hd" / "textures");
    fs::create_directories(mod / "options" / "kits" / "home" / "textures");
    fs::create_directories(mod / "options" / "ball" / "gold" / "romfs");

    mods::ModInfo info = mods::read_mod(mod);
    CHECK(info.name == "Kits Pack" && info.version == "1.2" && info.description == "New kits");
    CHECK(info.options.size() == 2 && info.problem.empty());

    const fs::path ini_path = tmp.root / "ie3ogre.ini";
    write_file(ini_path, "[mods]\nenabled = kits_pack\n");
    frontend::IniFile ini;
    CHECK(ini.load(ini_path));
    CHECK(mods::option_choice(ini, info.name, info.options[0]) == "home"); // the default
    mods::Discovery d = mods::discover(tmp.root, "ie3", ini_path);
    CHECK(d.layers.size() == 2);
    CHECK(d.layers[1] == mod / "options" / "kits" / "home");
    CHECK(d.texture_folders.size() == 2);
    CHECK(d.texture_folders[0] == mod / "hd" / "textures");
    CHECK(d.texture_folders[1] == mod / "options" / "kits" / "home" / "textures");

    mods::set_option_choice(ini, info.name, "kits", "away");
    mods::set_option_choice(ini, info.name, "ball", "gold");
    CHECK(ini.save(ini_path));
    frontend::IniFile again;
    CHECK(again.load(ini_path));
    CHECK(again.get("mod_settings", "Kits Pack / kits") == "away");
    d = mods::discover(tmp.root, "ie3", ini_path);
    CHECK(d.layers.size() == 3);
    CHECK(d.layers[1] == mod / "options" / "kits" / "away");
    CHECK(d.layers[2] == mod / "options" / "ball" / "gold");
    CHECK(d.texture_folders.size() == 2);
    CHECK(d.texture_folders[1] == mod / "options" / "kits" / "away" / "hd" / "textures");

    // a stored choice that is not one of the option's: the default
    again.set("mod_settings", "Kits Pack / kits", "third");
    CHECK(mods::option_choice(again, info.name, info.options[0]) == "home");

    // a broken settings.json: no options, the mod still applies
    write_file(mod / "settings.json", "{\"settings\": 3}");
    info = mods::read_mod(mod);
    CHECK(info.options.empty() && !info.problem.empty());
    d = mods::discover(tmp.root, "ie3", ini_path);
    CHECK(d.layers.size() == 1);
}

// A WAV of a mod's music made into a SAD (Procyon ADPCM, 32728 Hz) decodes back to the same sound,
// in the original stream's channel count, with its header fields set as the game's are.
std::vector<uint8_t> wav_bytes(int channels, uint32_t rate, int bits, const std::vector<int16_t> &samples) {
    std::vector<uint8_t> w;
    auto put = [&](const void *p, size_t n) { w.insert(w.end(), (const uint8_t *)p, (const uint8_t *)p + n); };
    auto u32 = [&](uint32_t v) { put(&v, 4); };
    auto u16 = [&](uint16_t v) { put(&v, 2); };
    const uint32_t data = uint32_t(samples.size() * size_t(bits / 8));
    put("RIFF", 4), u32(36 + data), put("WAVE", 4), put("fmt ", 4), u32(16), u16(1), u16(uint16_t(channels)), u32(rate),
        u32(rate * uint32_t(channels * bits / 8)), u16(uint16_t(channels * bits / 8)), u16(uint16_t(bits));
    put("data", 4), u32(data);
    for (int16_t v : samples) {
        if (bits == 16) u16(uint16_t(v));
        else w.push_back(uint8_t((v >> 8) + 128));
    }
    return w;
}

void test_music_sad_codec() {
    const double pi = 3.14159265358979;
    // 1 s of 440 Hz at 44100 Hz, stereo (right half as loud)
    std::vector<int16_t> st;
    for (int i = 0; i < 44100; i++) {
        const int16_t v = int16_t(8000 * std::sin(2 * pi * 440 * i / 44100.0));
        st.push_back(v), st.push_back(int16_t(v / 2));
    }
    std::string error;
    auto pcm = audio::read_wav(wav_bytes(2, 44100, 16, st), error);
    CHECK(pcm && pcm->channels == 2 && pcm->rate == 44100 && pcm->samples.size() == st.size());
    CHECK(!audio::read_wav(std::vector<uint8_t>(40, 0), error) && !error.empty());

    std::vector<uint8_t> header(audio::kSadHeader, 0);
    std::memcpy(header.data(), "sadl", 4);
    header[0x30] = 1, header[0x32] = 2, header[0x33] = 0xB4;
    std::memcpy(&header[0x20], "A3M03A.SAD", 10);
    CHECK(audio::is_procyon_sad(header));
    const std::vector<uint8_t> sad = audio::make_sad(header, *pcm);
    CHECK(audio::is_procyon_sad(sad));
    CHECK(std::memcmp(&sad[0x20], "A3M03A.SAD", 10) == 0); // other fields kept
    uint32_t size, per_channel;
    std::memcpy(&size, &sad[0x40], 4), std::memcpy(&per_channel, &sad[0x44], 4);
    CHECK(size == sad.size() && per_channel == (size - 0x100) / 2 && (size - 0x100) % 32 == 0);
    auto ch = audio::decode_sad(sad);
    CHECK(ch && ch->size() == 2);
    const size_t n = (*ch)[0].size();
    CHECK(n >= 32700 && n <= 32760); // 1 s at 32728 Hz, whole frames
    // compare with the sine at 32728 Hz (skip the first samples: the resampler's edge)
    double err = 0, ref = 0, err_r = 0;
    for (size_t i = 100; i + 100 < n; i++) {
        const double want = 8000 * std::sin(2 * pi * 440 * double(i) / 32728.0);
        err += ((*ch)[0][i] - want) * ((*ch)[0][i] - want), ref += want * want;
        err_r += ((*ch)[1][i] - want / 2) * ((*ch)[1][i] - want / 2);
    }
    const double snr = 10 * std::log10(ref / err), snr_r = 10 * std::log10(ref / 4 / err_r);
    std::printf("test_mods: SAD round trip %.1f dB (left), %.1f dB (right)\n", snr, snr_r);
    CHECK(snr > 30 && snr_r > 25);

    // a mono 8-bit WAV into a mono stream
    std::vector<int16_t> mono;
    for (int i = 0; i < 16000; i++) mono.push_back(int16_t(8000 * std::sin(2 * pi * 300 * i / 16000.0)));
    pcm = audio::read_wav(wav_bytes(1, 16000, 8, mono), error);
    CHECK(pcm && pcm->channels == 1);
    header[0x32] = 1;
    auto one = audio::decode_sad(audio::make_sad(header, *pcm));
    CHECK(one && one->size() == 1 && (*one)[0].size() >= 32700);
    // a stereo stream from a mono WAV: both channels the same
    header[0x32] = 2;
    auto two = audio::decode_sad(audio::make_sad(header, *pcm));
    CHECK(two && two->size() == 2 && (*two)[0] == (*two)[1]);
}

} // namespace

void test_technique_stages() {
    const auto hide = [](uint8_t v) { return uint8_t(uint8_t(v << 2 | v >> 6) ^ 0xAD); };
    std::vector<uint8_t> commands(4 * 36, 0), stats(5 * 72, hide(0));
    commands[2 * 36 + 0x14] = 101, commands[3 * 36 + 0x14] = 1; // 1: does not evolve, 2: V2 and V3, 3: L2 to L5
    const uint8_t cases[5][3] = {{1, 2, 0}, {2, 5, 3}, {2, 3, 3}, {3, 5, 5}, {9, 2, 0}}; // technique, stage, stage after
    for (size_t i = 0; i < 5; i++) stats[i * 72 + 57] = hide(cases[i][0]), stats[i * 72 + 56] = hide(cases[i][1]);
    CHECK(mods::fit_technique_stages(stats, commands) == 3);
    for (size_t i = 0; i < 5; i++) CHECK(stats[i * 72 + 56] == hide(cases[i][2]) && stats[i * 72 + 57] == hide(cases[i][0]));
    CHECK(mods::fit_technique_stages(stats, commands) == 0);
    CHECK(mods::fit_technique_stages(stats, {}) == 0);
}

void test_tables_of_two_mods() {
    CHECK(mods::table_row("fr/inazuma3_ogre/data_iz/logic/unitstat.dat") == 72 && mods::table_row("inazuma3_ogre/data_iz/logic/games.dat") == 48);
    CHECK(mods::table_row("fr/inazuma3_ogre/data_iz/logic/other.dat") == 0 && mods::table_row("unitstat.dat") == 0);
    const std::vector<uint8_t> game = {1, 1, 2, 2, 3, 3, 4};
    std::vector<uint8_t> table = {9, 1, 2, 9, 3, 3, 4}; // the first mod: rows 0 and 1
    CHECK(mods::add_rows(table, game, {1, 1, 8, 2, 3, 3, 8}, 2)); // the second: row 1, and the end that is no whole row
    CHECK((table == std::vector<uint8_t>{9, 1, 8, 2, 3, 3, 8}));
    const auto before = table;
    CHECK(!mods::add_rows(table, game, {1, 1}, 2) && !mods::add_rows(table, {}, table, 2) && table == before);
}

int main() {
    test_legacy_scan_discovers_textures_and_hd_textures();
    test_ini_enabled_filtering_order_and_launcher_layout();
    test_override_setter_state();
    test_options_parse();
    test_option_choices_and_layers();
    test_music_sad_codec();
    test_technique_stages();
    test_tables_of_two_mods();
    std::printf("test_mods: all checks passed\n");
    return 0;
}
