#include "frontend/ie_config.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using namespace frontend;

static void test_defaults_and_mapping() {
    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3 - Team Ogre Attacks!"));

    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.fullscreen == true);
    CHECK(v.vsync_mode == "auto");
    CHECK(v.effective_vsync == true);
    CHECK(v.widescreen_mode == "auto");
    CHECK(v.effective_widescreen == true);
    CHECK(v.layout == "hybrid");
    CHECK(v.swap_screens == false);
    CHECK(v.resolution_3d == 2);
    CHECK(v.filter == "nearest");
    CHECK(v.interpolate_3d == false);
    CHECK(v.api == "auto");
    CHECK(v.gpu_renderer == true);
    CHECK(v.volume == 35);
    CHECK(v.mute == false);
    CHECK(v.mute_unfocused == false);
    CHECK(v.ui_language == "en");
    CHECK(v.game_language == "auto");
    CHECK(v.ctr_language == 1);
    CHECK(v.button_icons == "auto");
    CHECK(v.achievement_popups == true);
    CHECK(v.keys_by_position == true);
    CHECK(v.keyboard["A"].size() == 1 && v.keyboard["A"][0] == "V");
    CHECK(v.keyboard["SELECT"].size() == 3);
    CHECK(v.keyboard["CIRCLE_UP"].size() == 1 && v.keyboard["CIRCLE_UP"][0] == "W");
    CHECK(v.keyboard["menu"].size() == 1 && v.keyboard["menu"][0] == "Escape");
    CHECK(v.gamepad["A"].size() == 1 && v.gamepad["A"][0] == "east");
    CHECK(v.gamepad["menu"].size() == 1 && v.gamepad["menu"][0] == "guide");
}

static void test_auto_rules() {
    CHECK(auto_widescreen_for_aspect(16.0f / 9.0f) == "16:9");
    CHECK(auto_widescreen_for_aspect(21.0f / 9.0f) == "21:9");
    CHECK(auto_widescreen_for_aspect(4.0f / 3.0f) == "off");
    CHECK(widescreen_margin_for_mode("off", 16.0f / 9.0f) == 0);
    CHECK(widescreen_margin_for_mode("16:9", 4.0f / 3.0f) == 14);
    CHECK(widescreen_margin_for_mode("21:9", 16.0f / 9.0f) == 80);
    CHECK(widescreen_margin_for_mode("auto", 21.0f / 9.0f) == 80);
    CHECK(widescreen_margin_for_mode("auto", 16.0f / 9.0f) == 14);
    CHECK(widescreen_margin_for_mode("auto", 4.0f / 3.0f) == 0);
    CHECK(auto_vsync_for_refresh(60.0f) == true);
    CHECK(auto_vsync_for_refresh(120.0f) == true);
    CHECK(auto_vsync_for_refresh(144.0f) == false);
    CHECK(auto_vsync_for_refresh(75.0f) == false);

    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3"));
    IeConfigValues narrow = load_ie_values(ini, 4.0f / 3.0f, 144.0f);
    CHECK(narrow.effective_widescreen == false);
    CHECK(narrow.effective_widescreen_margin == 0);
    CHECK(narrow.effective_vsync == false);

    IeConfigValues ultrawide = load_ie_values(ini, 21.0f / 9.0f, 60.0f);
    CHECK(ultrawide.effective_widescreen == true);
    CHECK(ultrawide.effective_widescreen_margin == 80);
}

static void test_language_mapping() {
    CHECK(ie_language_to_ctr("auto", "en") == 1);
    CHECK(ie_language_to_ctr("auto", "fr") == 2);
    CHECK(ie_language_to_ctr("auto", "it") == 4);
    CHECK(ie_language_to_ctr("auto", "ja") == 1);
    CHECK(ie_language_to_ctr("de", "fr") == 3);
    CHECK(ie_language_to_ctr("es", "en") == 5);
    CHECK(ie_language_to_ctr("fr", "en") == 2);
}

static void test_preserves_comments_and_unknown_keys() {
    const std::string src =
        "; User comment\n"
        "[video]\n"
        "fullscreen = false\n"
        "resolution_3d = auto\n"
        "smart_layout = false\n"
        "post_aa = smaa\n"
        "\n"
        "[custom_section]\n"
        "keep_me = 42\n"
        "\n"
        "[ui]\n"
        "language = fr\n"
        "\n"
        "[keyboard]\n"
        "by_position = false\n";

    IniFile ini;
    ini.parse(src);
    CHECK(ini.get_bool("video", "fullscreen", true) == false);
    CHECK(ini.get("video", "post_aa") == "smaa");
    CHECK(ini.get("custom_section", "keep_me") == "42");

    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.fullscreen == false);
    CHECK(v.resolution_3d_auto == true);
    CHECK(v.resolution_3d == 2);
    CHECK(v.smart_layout == false);
    CHECK(v.keys_by_position == false);
    CHECK(v.ui_language == "fr");
    CHECK(v.ctr_language == 2);

    v.volume = 60;
    v.widescreen_mode = "21:9";
    v.keyboard["A"] = {"Space", "V"};
    store_ie_values(ini, v);

    std::string out = ini.serialize();
    CHECK(out.find("; User comment\n") != std::string::npos);
    CHECK(out.find("post_aa = smaa\n") != std::string::npos);
    CHECK(out.find("[custom_section]\nkeep_me = 42\n") != std::string::npos);
    CHECK(out.find("volume = 60\n") != std::string::npos);
    CHECK(out.find("resolution_3d = auto\n") != std::string::npos);
    CHECK(out.find("widescreen = 21:9\n") != std::string::npos);
    CHECK(out.find("by_position = false\n") != std::string::npos);
    CHECK(out.find("A = Space, V\n") != std::string::npos);

    IniFile reloaded;
    reloaded.parse(out);
    IeConfigValues v2 = load_ie_values(reloaded, 16.0f / 9.0f, 60.0f);
    CHECK(v2.volume == 60);
    CHECK(v2.resolution_3d_auto == true);
    CHECK(v2.resolution_3d == 2);
    CHECK(v2.widescreen_mode == "21:9");
    CHECK(v2.effective_widescreen == true);
    CHECK(v2.effective_widescreen_margin == 80);
    CHECK(v2.keys_by_position == false);
    CHECK(v2.keyboard["A"].size() == 2 && v2.keyboard["A"][0] == "Space" && v2.keyboard["A"][1] == "V");

    // Explicit resolution overrides auto
    v2.resolution_3d_auto = false;
    v2.resolution_3d = 3;
    store_ie_values(reloaded, v2);
    CHECK(reloaded.serialize().find("resolution_3d = 3\n") != std::string::npos);
}

static void test_resolve_config_path() {
    auto p1 = resolve_ie3_config_path(0x00040000000F7F00ULL, "/tmp/custom.ini", "/data", false);
    CHECK(p1 == std::filesystem::path("/tmp/custom.ini"));
    auto p2 = resolve_ie3_config_path(0x00040000000F7F00ULL, {}, "/data", true);
    CHECK(p2 == std::filesystem::path("/data/ie3ogre.ini"));
    auto p3 = resolve_ie3_config_path(0x00040000000F7B00ULL, {}, "/data", true);
    CHECK(p3 == std::filesystem::path("/data/ie3bomb.ini"));
    auto p4 = resolve_ie3_config_path(0x00040000000F7D00ULL, {}, "/data", true);
    CHECK(p4 == std::filesystem::path("/data/ie3spark.ini"));
    auto p5 = resolve_ie3_config_path(0x00040000000F7F00ULL, {}, "/data", false);
    CHECK(p5.empty());
}

static void test_atomic_save_and_control_propagation() {
    std::error_code ec;
    auto tmp_dir = std::filesystem::temp_directory_path() / "ie3_test_ie_config";
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    auto ogre = tmp_dir / "ie3ogre.ini";
    auto bomb = tmp_dir / "ie3bomb.ini";
    auto spark = tmp_dir / "ie3spark.ini";

    IniFile ini_ogre, ini_bomb;
    ini_ogre.parse(default_ie3_ini("Inazuma Eleven 3 - Team Ogre Attacks!"));
    ini_bomb.parse(default_ie3_ini("Inazuma Eleven 3 - Bomb Blast"));
    ini_bomb.set("video", "volume_keep", "custom");
    CHECK(ini_ogre.save(ogre));
    CHECK(ini_bomb.save(bomb));
    CHECK(!std::filesystem::exists(ogre.string() + ".tmp"));

    IeConfigValues v = load_ie_values(ini_ogre, 16.0f / 9.0f, 60.0f);
    v.keyboard["A"] = {"K"};
    v.gamepad["A"] = {"south"};
    v.keys_by_position = false;
    store_ie_values(ini_ogre, v);
    CHECK(ini_ogre.save(ogre));
    propagate_ie3_controls(ogre, v);

    // Existing sibling ie3bomb.ini receives the updated controls without losing its own settings;
    // missing sibling ie3spark.ini is NOT created.
    CHECK(!std::filesystem::exists(spark));
    IniFile bomb_after;
    CHECK(bomb_after.load(bomb));
    CHECK(bomb_after.get("keyboard", "A") == "K");
    CHECK(bomb_after.get("gamepad", "A") == "south");
    CHECK(bomb_after.get_bool("keyboard", "by_position", true) == false);
    CHECK(bomb_after.get("video", "volume_keep") == "custom");

    std::filesystem::remove_all(tmp_dir, ec);
}

int main() {
    test_defaults_and_mapping();
    test_auto_rules();
    test_language_mapping();
    test_preserves_comments_and_unknown_keys();
    test_resolve_config_path();
    test_atomic_save_and_control_propagation();
    std::printf("test_ie_config: ok\n");
    return 0;
}
