// Standalone Release-active unit tests for 3DS mod discovery, hd/textures/ alignment,
// [mods] enabled filtering, and --mods override precedence.

#include "mods.h"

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

} // namespace

int main() {
    test_legacy_scan_discovers_textures_and_hd_textures();
    test_ini_enabled_filtering_order_and_launcher_layout();
    test_override_setter_state();
    std::printf("test_mods: all checks passed\n");
    return 0;
}
