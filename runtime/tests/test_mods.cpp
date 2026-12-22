// Standalone Release-active unit tests for 3DS mod discovery, hd/textures/ alignment,
// [mods] enabled filtering, and --mods override precedence.

#include "mods.h"
#include "frontend/ie_config.h"

#include <chrono>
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
        {"id": "kits", "label": {"en": "Kits", "fr": "Maillots", "ja": "ユニフォーム"}, "hint": "Which kits",
         "default": "away", "options": [{"id": "home", "label": {"en": "Home", "fr": "Domicile"}}, {"id": "away"}]},
        {"id": "hud", "label": "HUD", "default": "nope", "options": [{"id": "big", "label": "Big"}, {"id": "small", "label": "Small"}]}
    ]})", opts, error));
    CHECK(opts.size() == 2);
    CHECK(opts[0].id == "kits" && opts[0].fallback == "away");
    CHECK(opts[0].label.get("fr") == "Maillots");
    CHECK(opts[0].label.get("ja") == "ユニフォーム");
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

} // namespace

int main() {
    test_legacy_scan_discovers_textures_and_hd_textures();
    test_ini_enabled_filtering_order_and_launcher_layout();
    test_override_setter_state();
    test_options_parse();
    test_option_choices_and_layers();
    std::printf("test_mods: all checks passed\n");
    return 0;
}
