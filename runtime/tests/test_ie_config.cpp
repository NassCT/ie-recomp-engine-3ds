#include "frontend/ie_config.h"

#include <cassert>
#include <cstdio>
#include <filesystem>

using namespace frontend;

static void test_defaults_and_mapping() {
    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3 - Team Ogre Attacks!"));

    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    assert(v.fullscreen == true);
    assert(v.vsync_mode == "auto");
    assert(v.effective_vsync == true);
    assert(v.widescreen_mode == "auto");
    assert(v.effective_widescreen == true);
    assert(v.layout == "hybrid");
    assert(v.swap_screens == false);
    assert(v.resolution_3d == 2);
    assert(v.filter == "nearest");
    assert(v.interpolate_3d == false);
    assert(v.api == "auto");
    assert(v.gpu_renderer == true);
    assert(v.volume == 35);
    assert(v.mute == false);
    assert(v.mute_unfocused == false);
    assert(v.ui_language == "en");
    assert(v.game_language == "auto");
    assert(v.ctr_language == 1);
    assert(v.button_icons == "auto");
    assert(v.achievement_popups == true);
    assert(v.keys_by_position == true);
    assert(v.keyboard["A"].size() == 1 && v.keyboard["A"][0] == "V");
    assert(v.keyboard["SELECT"].size() == 3);
    assert(v.keyboard["CIRCLE_UP"].size() == 1 && v.keyboard["CIRCLE_UP"][0] == "W");
    assert(v.keyboard["menu"].size() == 1 && v.keyboard["menu"][0] == "Escape");
    assert(v.gamepad["A"].size() == 1 && v.gamepad["A"][0] == "east");
    assert(v.gamepad["menu"].size() == 1 && v.gamepad["menu"][0] == "guide");
}

static void test_auto_rules() {
    assert(auto_widescreen_for_aspect(16.0f / 9.0f) == "16:9");
    assert(auto_widescreen_for_aspect(21.0f / 9.0f) == "21:9");
    assert(auto_widescreen_for_aspect(4.0f / 3.0f) == "off");
    assert(widescreen_margin_for_mode("off", 16.0f / 9.0f) == 0);
    assert(widescreen_margin_for_mode("16:9", 4.0f / 3.0f) == 14);
    assert(widescreen_margin_for_mode("21:9", 16.0f / 9.0f) == 80);
    assert(widescreen_margin_for_mode("auto", 21.0f / 9.0f) == 80);
    assert(widescreen_margin_for_mode("auto", 16.0f / 9.0f) == 14);
    assert(widescreen_margin_for_mode("auto", 4.0f / 3.0f) == 0);
    assert(auto_vsync_for_refresh(60.0f) == true);
    assert(auto_vsync_for_refresh(120.0f) == true);
    assert(auto_vsync_for_refresh(144.0f) == false);
    assert(auto_vsync_for_refresh(75.0f) == false);

    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3"));
    IeConfigValues narrow = load_ie_values(ini, 4.0f / 3.0f, 144.0f);
    assert(narrow.effective_widescreen == false);
    assert(narrow.effective_widescreen_margin == 0);
    assert(narrow.effective_vsync == false);

    IeConfigValues ultrawide = load_ie_values(ini, 21.0f / 9.0f, 60.0f);
    assert(ultrawide.effective_widescreen == true);
    assert(ultrawide.effective_widescreen_margin == 80);
}

static void test_language_mapping() {
    assert(ie_language_to_ctr("auto", "en") == 1);
    assert(ie_language_to_ctr("auto", "fr") == 2);
    assert(ie_language_to_ctr("auto", "it") == 4);
    assert(ie_language_to_ctr("auto", "ja") == 1);
    assert(ie_language_to_ctr("de", "fr") == 3);
    assert(ie_language_to_ctr("es", "en") == 5);
    assert(ie_language_to_ctr("fr", "en") == 2);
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
    assert(ini.get_bool("video", "fullscreen", true) == false);
    assert(ini.get("video", "post_aa") == "smaa");
    assert(ini.get("custom_section", "keep_me") == "42");

    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    assert(v.fullscreen == false);
    assert(v.resolution_3d_auto == true);
    assert(v.resolution_3d == 2);
    assert(v.smart_layout == false);
    assert(v.keys_by_position == false);
    assert(v.ui_language == "fr");
    assert(v.ctr_language == 2);

    v.volume = 60;
    v.widescreen_mode = "21:9";
    v.keyboard["A"] = {"Space", "V"};
    store_ie_values(ini, v);

    std::string out = ini.serialize();
    assert(out.find("; User comment\n") != std::string::npos);
    assert(out.find("post_aa = smaa\n") != std::string::npos);
    assert(out.find("[custom_section]\nkeep_me = 42\n") != std::string::npos);
    assert(out.find("volume = 60\n") != std::string::npos);
    assert(out.find("resolution_3d = auto\n") != std::string::npos);
    assert(out.find("widescreen = 21:9\n") != std::string::npos);
    assert(out.find("by_position = false\n") != std::string::npos);
    assert(out.find("A = Space, V\n") != std::string::npos);

    IniFile reloaded;
    reloaded.parse(out);
    IeConfigValues v2 = load_ie_values(reloaded, 16.0f / 9.0f, 60.0f);
    assert(v2.volume == 60);
    assert(v2.resolution_3d_auto == true);
    assert(v2.resolution_3d == 2);
    assert(v2.widescreen_mode == "21:9");
    assert(v2.effective_widescreen == true);
    assert(v2.effective_widescreen_margin == 80);
    assert(v2.keys_by_position == false);
    assert(v2.keyboard["A"].size() == 2 && v2.keyboard["A"][0] == "Space" && v2.keyboard["A"][1] == "V");

    // Explicit resolution overrides auto
    v2.resolution_3d_auto = false;
    v2.resolution_3d = 3;
    store_ie_values(reloaded, v2);
    assert(reloaded.serialize().find("resolution_3d = 3\n") != std::string::npos);
}

static void test_resolve_config_path() {
    auto p1 = resolve_ie3_config_path(0x00040000000F7F00ULL, "/tmp/custom.ini", "/data", false);
    assert(p1 == std::filesystem::path("/tmp/custom.ini"));
    auto p2 = resolve_ie3_config_path(0x00040000000F7F00ULL, {}, "/data", true);
    assert(p2 == std::filesystem::path("/data/ie3ogre.ini"));
    auto p3 = resolve_ie3_config_path(0x00040000000F7B00ULL, {}, "/data", true);
    assert(p3 == std::filesystem::path("/data/ie3bomb.ini"));
    auto p4 = resolve_ie3_config_path(0x00040000000F7D00ULL, {}, "/data", true);
    assert(p4 == std::filesystem::path("/data/ie3spark.ini"));
    auto p5 = resolve_ie3_config_path(0x00040000000F7F00ULL, {}, "/data", false);
    assert(p5.empty());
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
    assert(ini_ogre.save(ogre));
    assert(ini_bomb.save(bomb));
    assert(!std::filesystem::exists(ogre.string() + ".tmp"));

    IeConfigValues v = load_ie_values(ini_ogre, 16.0f / 9.0f, 60.0f);
    v.keyboard["A"] = {"K"};
    v.gamepad["A"] = {"south"};
    v.keys_by_position = false;
    store_ie_values(ini_ogre, v);
    assert(ini_ogre.save(ogre));
    propagate_ie3_controls(ogre, v);

    // Existing sibling ie3bomb.ini receives the updated controls without losing its own settings;
    // missing sibling ie3spark.ini is NOT created.
    assert(!std::filesystem::exists(spark));
    IniFile bomb_after;
    assert(bomb_after.load(bomb));
    assert(bomb_after.get("keyboard", "A") == "K");
    assert(bomb_after.get("gamepad", "A") == "south");
    assert(bomb_after.get_bool("keyboard", "by_position", true) == false);
    assert(bomb_after.get("video", "volume_keep") == "custom");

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
