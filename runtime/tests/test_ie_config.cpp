#include "frontend/discord.h"
#include "frontend/games.h"
#include "frontend/handoff.h"
#include "frontend/ie_config.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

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
    CHECK(v.fps_cap == 60);
    CHECK(v.widescreen_mode == "auto");
    CHECK(v.effective_widescreen_shape == "16:9");
    CHECK(v.effective_widescreen == true);
    CHECK(v.effective_widescreen_margin == 54);
    CHECK(v.layout == "hybrid");
    CHECK(v.phone_screens == "auto" && v.touch_controls == "auto");
    CHECK(!v.match_markers);
    CHECK(v.touch_opacity == 60 && v.touch_size == 100 && v.touch_autohide == 5);
    CHECK(v.second_window == false);
    CHECK(v.swap_screens == false);
    CHECK(v.pip == true);
    CHECK(v.pip_spot == "bottom-right");
    CHECK(v.button_play == false); // hidden for now
    CHECK(v.wide_side == "left");
    CHECK(std::fabs(v.pip_x - 70.0f) < 0.01f);
    CHECK(std::fabs(v.pip_y - 65.0f) < 0.01f);
    CHECK(v.pip_size == 30);
    CHECK(v.resolution_3d_auto == false && v.resolution_3d == 2);
    CHECK(v.screens == "original");
    CHECK(v.text_font == "game_hd");
    CHECK(v.hd_textures == false);
    CHECK(v.filter == "nearest");
    CHECK(v.smooth_textures == false);
    CHECK(v.interpolate_3d == false);
    CHECK(v.api == "auto");
    CHECK(v.gpu_renderer == true);
    CHECK(v.camera_zoom == 100);
    CHECK(v.volume == 35);
    CHECK(v.music_volume == 100 && v.effects_volume == 100 && !v.game_levels_read);
    CHECK(v.mute == false);
    CHECK(v.mute_unfocused == false);
    CHECK(v.ui_language == "en");
    CHECK(v.game_language == "auto");
    CHECK(v.ctr_language == 1);
    CHECK(v.fast_forward_speed == 3);
    CHECK(v.button_icons == "auto");
    CHECK(v.achievement_popups == true);
    CHECK(v.keys_by_position == true);
    CHECK((v.keyboard["A"] == std::vector<std::string>{"V", "J"} && v.keyboard["L"] == std::vector<std::string>{"Q", "Space"}));
    CHECK(v.pad_by_label);
    CHECK(v.keyboard["SELECT"].size() == 3);
    CHECK(v.keyboard["CIRCLE_UP"].size() == 1 && v.keyboard["CIRCLE_UP"][0] == "W");
    CHECK(v.keyboard["menu"].size() == 1 && v.keyboard["menu"][0] == "Escape");
    CHECK(v.keyboard["fast_forward"].size() == 1 && v.keyboard["fast_forward"][0] == "Tab");
    // Auto-A and the pause without the menu, as on DS
    CHECK(v.keyboard["turbo"].size() == 1 && v.keyboard["turbo"][0] == "F");
    CHECK(v.keyboard["turbo_toggle"].size() == 1 && v.keyboard["turbo_toggle"][0] == "F3");
    CHECK(v.keyboard["pause"].size() == 1 && v.keyboard["pause"][0] == "P");
    CHECK(v.keyboard["debug_dump"].size() == 1 && v.keyboard["debug_dump"][0] == "F8" && v.gamepad["debug_dump"].empty());
    CHECK(v.gamepad["turbo"].empty() && v.gamepad["pause"].empty());
    // photo mode and the last goal's replay (as on DS), and their [photo] settings
    CHECK(v.keyboard["photo_mode"].size() == 1 && v.keyboard["photo_mode"][0] == "F10" && v.gamepad["photo_mode"].empty());
    CHECK(v.keyboard["goal_replay"].size() == 1 && v.keyboard["goal_replay"][0] == "G" && v.gamepad["goal_replay"].empty());
    CHECK(v.photo_size == 4 && v.replay_offer && v.replay_seconds == 10 && v.replay_speed == 50);
    // the speedrun timer (off, Solo only) and the match statistics card (on), as on DS ([ui], same keys)
    CHECK(v.text_speed == "game" && normalize_text_speed(" Fast") == "fast" && normalize_text_speed("slow") == "game");
    CHECK(v.match_difficulty == "normal" && normalize_match_difficulty(" Expert") == "expert" &&
          normalize_match_difficulty("easy") == "normal");
    CHECK(!v.match_stats && !v.speedrun_timer && v.speedrun_corner == "top_left");
    CHECK(normalize_speedrun_corner(" Bottom_Right ") == "bottom_right" && normalize_speedrun_corner("middle") == "top_left");
    CHECK(normalize_replay_seconds(7) == 6 && normalize_replay_seconds(11) == 10 && normalize_replay_seconds(30) == 15);
    CHECK(normalize_replay_speed(100) == 100 && normalize_replay_speed(40) == 50 && normalize_replay_speed(10) == 25);
    CHECK(v.keyboard["fast_forward_toggle"].size() == 1 && v.keyboard["fast_forward_toggle"][0] == "F2");
    CHECK(v.gamepad["A"].size() == 1 && v.gamepad["A"][0] == "east");
    CHECK(v.gamepad["menu"].size() == 1 && v.gamepad["menu"][0] == "guide");
    CHECK(v.gamepad["fast_forward"].size() == 1 && v.gamepad["fast_forward"][0] == "righttrigger");
    CHECK(v.gamepad["fast_forward_toggle"].empty());
    // the triggers are rewind (L2) and fast-forward (R2) only, as on the DS games: ZL / ZR (never
    // read by IE3) have no controller default, so nothing else fires with them
    CHECK(v.gamepad["rewind"].size() == 1 && v.gamepad["rewind"][0] == "lefttrigger");
    CHECK(v.gamepad["ZL"].empty() && v.gamepad["ZR"].empty());
    CHECK(v.keyboard["ZL"].size() == 1 && v.keyboard["ZL"][0] == "1");
    CHECK(v.keyboard["ZR"].size() == 1 && v.keyboard["ZR"][0] == "3");
}

static void test_auto_rules_and_widescreen_16_10() {
    // DS-matching aspect thresholds: <1.50 off, [1.50, 1.68) 16:10, [1.68, 2.05) 16:9, >=2.05 21:9
    CHECK(auto_widescreen_for_aspect(4.0f / 3.0f) == "off");
    CHECK(auto_widescreen_for_aspect(1.49f) == "off");
    CHECK(auto_widescreen_for_aspect(1.50f) == "16:10");
    CHECK(auto_widescreen_for_aspect(16.0f / 10.0f) == "16:10");
    CHECK(auto_widescreen_for_aspect(1.67f) == "16:10");
    CHECK(auto_widescreen_for_aspect(1.68f) == "16:9");
    CHECK(auto_widescreen_for_aspect(16.0f / 9.0f) == "16:9");
    CHECK(auto_widescreen_for_aspect(2.04f) == "16:9");
    CHECK(auto_widescreen_for_aspect(2.05f) == "21:9");
    CHECK(auto_widescreen_for_aspect(21.0f / 9.0f) == "21:9");

    CHECK(resolve_widescreen_mode("auto", 16.0f / 10.0f) == "16:10");
    CHECK(resolve_widescreen_mode("16:10", 16.0f / 9.0f) == "16:10");
    CHECK(resolve_widescreen_mode("16:9", 4.0f / 3.0f) == "16:9");
    CHECK(resolve_widescreen_mode("21:9", 16.0f / 9.0f) == "21:9");
    CHECK(resolve_widescreen_mode("off", 21.0f / 9.0f) == "off");

    CHECK(widescreen_margin_for_mode("off", 16.0f / 9.0f) == 0);
    CHECK(widescreen_margin_for_mode("16:10", 16.0f / 9.0f) == 32);
    CHECK(widescreen_margin_for_mode("16:9", 4.0f / 3.0f) == 54);
    CHECK(widescreen_margin_for_mode("21:9", 16.0f / 9.0f) == 120);
    CHECK(widescreen_margin_for_mode("auto", 21.0f / 9.0f) == 120);
    CHECK(widescreen_margin_for_mode("auto", 16.0f / 9.0f) == 54);
    CHECK(widescreen_margin_for_mode("auto", 16.0f / 10.0f) == 32);
    CHECK(widescreen_margin_for_mode("auto", 4.0f / 3.0f) == 0);

    CHECK(auto_vsync_for_refresh(60.0f) == true);
    CHECK(auto_vsync_for_refresh(120.0f) == true);
    CHECK(auto_vsync_for_refresh(144.0f) == false);
    CHECK(auto_vsync_for_refresh(75.0f) == false);

    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3"));

    IeConfigValues narrow = load_ie_values(ini, 4.0f / 3.0f, 144.0f);
    CHECK(narrow.effective_widescreen_shape == "off");
    CHECK(narrow.effective_widescreen == false);
    CHECK(narrow.effective_widescreen_margin == 0);
    CHECK(narrow.effective_vsync == false);

    IeConfigValues deck = load_ie_values(ini, 16.0f / 10.0f, 60.0f);
    CHECK(deck.effective_widescreen_shape == "16:10");
    CHECK(deck.effective_widescreen == true);
    CHECK(deck.effective_widescreen_margin == 32);

    IeConfigValues ultrawide = load_ie_values(ini, 21.0f / 9.0f, 60.0f);
    CHECK(ultrawide.effective_widescreen_shape == "21:9");
    CHECK(ultrawide.effective_widescreen == true);
    CHECK(ultrawide.effective_widescreen_margin == 120);

    // Explicit 16:10 round-trip
    deck.widescreen_mode = "16:10";
    store_ie_values(ini, deck);
    CHECK(ini.serialize().find("widescreen = 16:10\n") != std::string::npos);
    IniFile re;
    re.parse(ini.serialize());
    IeConfigValues v1610 = load_ie_values(re, 16.0f / 9.0f, 60.0f);
    CHECK(v1610.widescreen_mode == "16:10");
    CHECK(v1610.effective_widescreen_shape == "16:10");
    CHECK(v1610.effective_widescreen == true);
    CHECK(v1610.effective_widescreen_margin == 32);
}

static void test_fps_cap_filter_icons_and_pip() {
    IniFile ini;
    ini.parse(
        "[video]\n"
        "fps_cap = 30\n"
        "api = opengl\n"
        "pip_spot = custom\n"
        "pip_x = 12.5\n"
        "pip_y = 24.0\n"
        "pip_size = 44\n"
        "\n"
        "[ui]\n"
        "button_icons = playstation\n"
        "achievement_popups = false\n");

    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.fps_cap == 30);
    CHECK(v.api == "opengl");
    CHECK(v.gpu_renderer == false);
    CHECK(v.pip_spot == "custom");
    CHECK(std::fabs(v.pip_x - 12.5f) < 0.01f);
    CHECK(std::fabs(v.pip_y - 24.0f) < 0.01f);
    CHECK(v.pip_size == 44);
    CHECK(v.button_icons == "playstation");
    CHECK(v.achievement_popups == false);

    store_ie_values(ini, v);
    std::string serialized = ini.serialize();
    CHECK(serialized.find("fps_cap = 30\n") != std::string::npos);
    CHECK(serialized.find("pip_spot = custom\n") != std::string::npos);
    CHECK(serialized.find("pip_size = 44\n") != std::string::npos);
    CHECK(serialized.find("button_icons = playstation\n") != std::string::npos);
    CHECK(serialized.find("achievement_popups = false\n") != std::string::npos);

    // Invalid fps_cap, button_icons, pip_spot, and out-of-range pip values fall back safely
    IniFile bad;
    bad.parse(
        "[video]\n"
        "fps_cap = 45\n"
        "api = vulkan\n"
        "pip_spot = nowhere\n"
        "pip_x = 999\n"
        "pip_y = -5\n"
        "pip_size = 200\n"
        "[ui]\n"
        "button_icons = bogus\n");
    IeConfigValues fb = load_ie_values(bad, 16.0f / 9.0f, 60.0f);
    CHECK(fb.fps_cap == 60);
    // no limit, kept as written
    IniFile free;
    free.parse("[video]\nfps_cap = unlimited\n");
    const IeConfigValues fv = load_ie_values(free, 16.0f / 9.0f, 60.0f);
    CHECK(fv.fps_cap == 0);
    store_ie_values(free, fv);
    CHECK(free.serialize().find("fps_cap = unlimited\n") != std::string::npos);
    CHECK(fb.api == "vulkan");
    CHECK(fb.gpu_renderer == true);
    CHECK(fb.pip_spot == "bottom-right");
    CHECK(std::fabs(fb.pip_x - 100.0f) < 0.01f);
    CHECK(std::fabs(fb.pip_y - 0.0f) < 0.01f);
    CHECK(fb.pip_size == 60);
    CHECK(fb.button_icons == "auto");

    // All valid button_icons choices accepted
    for (const char *choice : {"auto", "xbox", "playstation", "nintendo", "keyboard"}) {
        IniFile ic;
        ic.parse(std::string("[ui]\nbutton_icons = ") + choice + "\n");
        CHECK(load_ie_values(ic, 16.0f / 9.0f, 60.0f).button_icons == choice);
    }

    // « 3D drawn by »: the processor, whatever the api; the choice stays with an api that cannot use the card.
    {
        IniFile doc;
        doc.parse("[video]\napi = vulkan\nrenderer = software\n");
        IeConfigValues by = load_ie_values(doc, 16.0f / 9.0f, 60.0f);
        CHECK(by.processor_3d && !by.gpu_renderer);
        by.api = "opengl", by.processor_3d = false;
        store_ie_values(doc, by);
        CHECK(doc.get("video", "renderer", "") == "gpu");
        CHECK(!load_ie_values(doc, 16.0f / 9.0f, 60.0f).gpu_renderer);
    }

    // Metal GPU backend API choice accepted and enables gpu_renderer
    IniFile metal_ini;
    metal_ini.parse("[video]\napi = metal\n");
    IeConfigValues metal_v = load_ie_values(metal_ini, 16.0f / 9.0f, 60.0f);
    CHECK(metal_v.api == "metal");
    CHECK(metal_v.gpu_renderer == true);
}

static void test_ground_marks_is_a_trial() {
    IniFile ini;
    CHECK(!load_ie_values(ini, 16.0f / 9.0f, 60.0f).ground_marks); // off at first
    ini.parse("[video]\nground_marks = true\n");
    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.ground_marks == trials_shown());
    v.ground_marks = true;
    store_ie_values(ini, v);
    CHECK(ini.serialize().find("ground_marks = true\n") != std::string::npos);
}

static void test_soft_shadows_is_a_trial() {
    IniFile ini;
    CHECK(!load_ie_values(ini, 16.0f / 9.0f, 60.0f).soft_shadows); // off at first
    ini.parse("[video]\nlighting = soft\n");
    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.soft_shadows == trials_shown());
    v.soft_shadows = true;
    store_ie_values(ini, v);
    CHECK(ini.serialize().find("lighting = soft\n") != std::string::npos);
    CHECK(!v.sunlight);
    ini.parse("[video]\nlighting = full\n");
    v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.soft_shadows == trials_shown() && v.sunlight == trials_shown());
    v.soft_shadows = v.sunlight = true;
    store_ie_values(ini, v);
    CHECK(ini.serialize().find("lighting = full\n") != std::string::npos);
    v.soft_shadows = v.sunlight = false;
    store_ie_values(ini, v);
    CHECK(ini.serialize().find("lighting = game\n") != std::string::npos);
}

static void test_language_mapping() {
    CHECK(ie_language_to_ctr("auto", "en") == 1);
    CHECK(ie_language_to_ctr("auto", "fr") == 2);
    CHECK(ie_language_to_ctr("auto", "de") == 3);
    CHECK(ie_language_to_ctr("auto", "it") == 4);
    CHECK(ie_language_to_ctr("auto", "es") == 5);
    CHECK(ie_language_to_ctr("auto", "ja") == 1);
    CHECK(ie_language_to_ctr("de", "fr") == 3);
    CHECK(ie_language_to_ctr("es", "en") == 5);
    CHECK(ie_language_to_ctr("fr", "en") == 2);

    // The cartridge's three languages: EN/FR/DE (AXGP) or EN/ES/IT (AXGZ); else English.
    ie_set_cartridge(0x00040000000F7F00ull);
    CHECK(ie_language_to_ctr("auto", "fr") == 2);
    CHECK(ie_language_to_ctr("auto", "it") == 1);
    CHECK(ie_language_to_ctr("es", "en") == 1);
    ie_set_cartridge(0x00040000000F8000ull);
    CHECK(ie_language_to_ctr("auto", "it") == 4);
    CHECK(ie_language_to_ctr("auto", "fr") == 1);
    CHECK(ie_language_to_ctr("auto", "de") == 1);
    ie_set_cartridge(0);

    IniFile es_ini;
    es_ini.parse("[ui]\nlanguage = es\n");
    IeConfigValues es_v = load_ie_values(es_ini, 16.0f / 9.0f, 60.0f);
    CHECK(es_v.ui_language == "es");
    CHECK(es_v.game_language == "auto");
    CHECK(es_v.ctr_language == 5);

    IniFile de_ini;
    de_ini.parse("[ui]\nlanguage = de\n");
    IeConfigValues de_v = load_ie_values(de_ini, 16.0f / 9.0f, 60.0f);
    CHECK(de_v.ui_language == "de");
    CHECK(de_v.game_language == "auto");
    CHECK(de_v.ctr_language == 3);

    // a community language is kept (the launcher writes it in lower case); the game then speaks English
    const std::pair<const char *, const char *> kept[] = {{"pt-br", "pt-br"}, {"pt-BR", "pt-br"}, {"pt_BR", "pt-br"},
                                                          {"pl", "pl"},       {"est", "est"},     {"deu", "deu"},
                                                          {"zh-Hant-TW", "zh-hant-tw"}, {"es-419", "es-419"}};
    for (const auto &[written, code] : kept) {
        IniFile ini;
        ini.parse(std::string("[ui]\nlanguage = ") + written + "\n");
        const IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
        CHECK(v.ui_language == code);
        CHECK(v.ctr_language == (std::string(code) == "es-419" ? 5 : 1)); // "est" and "deu" are not "es" and "de"
    }
    for (const char *code : {"", "x", "auto", "pt-", "-br", "pt--br", "p t", "4a", "klingon", "pt-brazilian"}) {
        IniFile ini;
        ini.parse(std::string("[ui]\nlanguage = ") + code + "\n");
        CHECK(load_ie_values(ini, 16.0f / 9.0f, 60.0f).ui_language == "en");
    }
}

static void test_first_language() {
    CHECK(ie_first_language("fr") == "fr");
    CHECK(ie_first_language("DE") == "de");
    CHECK(ie_first_language("es-MX") == "es" && ie_first_language("it_IT.UTF-8") == "it" && ie_first_language("ja") == "ja");
    // not one of the six, or nothing: English
    CHECK(ie_first_language("pt") == "en" && ie_first_language("est") == "en" && ie_first_language("C") == "en");
    CHECK(ie_first_language("") == "en");
    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3", ie_first_language("fr")));
    ie_set_cartridge(0x00040000000F7F00ull);
    const IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.ui_language == "fr" && v.game_language == "auto" && v.ctr_language == 2);
    ie_set_cartridge(0);
    ini.parse(default_ie3_ini("Inazuma Eleven 3"));
    CHECK(ini.get("ui", "language", "") == "en");
}

static void test_preserves_comments_and_unknown_keys() {
    const std::string src =
        "; User comment\n"
        "[video]\n"
        "fullscreen = false\n"
        "resolution_3d = auto\n"
        "defaults_from = 2\n"
        "smart_layout = false\n"
        "native_screens = false\n"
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
    CHECK(v.screens == "original"); // the old switch of a test is not followed
    struct Asked {
        const char *interface_, *screens, *text_font;
    };
    // the choices of older files: the console's own screens came with its own letters; ours are off now
    for (const Asked &a : {Asked{"original", "original", "ds"}, Asked{"original_hd", "original", "game_hd"},
                           Asked{"new", "original", "game_hd"}, Asked{"native", "original", "game_hd"}}) {
        ini.set("video", "interface", a.interface_);
        const IeConfigValues read = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
        CHECK(read.screens == a.screens);
        CHECK(read.text_font == a.text_font);
        CHECK(!read.hd_textures);
    }
    {
        IniFile letters;
        letters.parse("[video]\ninterface = original\ntext_font = sharp\nhd_textures = true\n");
        CHECK(load_ie_values(letters, 16.0f / 9.0f, 60.0f).text_font == "sharp");
        CHECK(load_ie_values(letters, 16.0f / 9.0f, 60.0f).hd_textures);
        letters.set("video", "text_font", "other");
        CHECK(load_ie_values(letters, 16.0f / 9.0f, 60.0f).text_font == "game_hd");
    }
    { // an older file, with the size that came with it, then with a chosen one
        IniFile older;
        older.parse("[video]\nresolution_3d = 2\n");
        CHECK(!load_ie_values(older, 16.0f / 9.0f, 60.0f).resolution_3d_auto);
        older.set("video", "resolution_3d", "1");
        CHECK(!load_ie_values(older, 16.0f / 9.0f, 60.0f).resolution_3d_auto);
        older.set("video", "resolution_3d", "2"), older.set("video", "interface", "original");
        CHECK(!load_ie_values(older, 16.0f / 9.0f, 60.0f).resolution_3d_auto);
        older.erase("video", "interface"), older.set("video", "text_font", "game_hd"); // chosen in this version's menu
        CHECK(!load_ie_values(older, 16.0f / 9.0f, 60.0f).resolution_3d_auto);
        for (const char *size : {"6", "8"}) {
            older.set("video", "resolution_3d", size);
            CHECK(load_ie_values(older, 16.0f / 9.0f, 60.0f).resolution_3d == std::atoi(size));
        }
    }
    ini.set("video", "interface", "Original");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60.0f).screens == "original");
    ini.set("video", "interface", "other");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60.0f).screens == "original");
    CHECK(v.keys_by_position == false);
    CHECK(v.ui_language == "fr");
    CHECK(v.ctr_language == 2);

    v.volume = 60;
    v.music_volume = 45;
    v.effects_volume = 0;
    v.game_levels_read = true;
    v.widescreen_mode = "21:9";
    v.fps_cap = 30;
    CHECK(v.show_fps); // on at first
    v.show_fps = true;
    v.resolution_3d = 4; // even if runtime scale changed dynamically, auto must stay "auto" on disk
    v.keyboard["A"] = {"Space", "V"};
    store_ie_values(ini, v);

    std::string out = ini.serialize();
    CHECK(out.find("; User comment\n") != std::string::npos);
    CHECK(out.find("post_aa = smaa\n") != std::string::npos);
    CHECK(out.find("[custom_section]\nkeep_me = 42\n") != std::string::npos);
    CHECK(out.find("volume = 60\n") != std::string::npos);
    CHECK(out.find("resolution_3d = auto\n") != std::string::npos);
    CHECK(out.find("widescreen = 21:9\n") != std::string::npos);
    CHECK(out.find("fps_cap = 30\n") != std::string::npos);
    CHECK(out.find("show_fps = true\n") != std::string::npos);
    CHECK(out.find("by_position = false\n") != std::string::npos);
    CHECK(out.find("A = Space, V\n") != std::string::npos);

    IniFile reloaded;
    reloaded.parse(out);
    IeConfigValues v2 = load_ie_values(reloaded, 16.0f / 9.0f, 60.0f);
    CHECK(v2.volume == 60);
    CHECK(v2.music_volume == 45 && v2.effects_volume == 0 && v2.game_levels_read);
    CHECK(v2.resolution_3d_auto == true);
    CHECK(v2.resolution_3d == 2);
    CHECK(v2.widescreen_mode == "21:9");
    CHECK(v2.effective_widescreen_shape == "21:9");
    CHECK(v2.effective_widescreen == true);
    CHECK(v2.effective_widescreen_margin == 120);
    CHECK(v2.fps_cap == 30);
    CHECK(v2.show_fps);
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
    CHECK(resolve_ie3_config_path(0x00040000000F7F00ULL, {}, "/data", true) == std::filesystem::path("/data/ie3ogre.ini"));
    CHECK(resolve_ie3_config_path(0x00040000000F8000ULL, {}, "/data", true) == std::filesystem::path("/data/ie3ogre-esit.ini"));
    CHECK(resolve_ie3_config_path(0x00040000000F7B00ULL, {}, "/data", true) == std::filesystem::path("/data/ie3bomb.ini"));
    CHECK(resolve_ie3_config_path(0x00040000000F7C00ULL, {}, "/data", true) == std::filesystem::path("/data/ie3bomb-esit.ini"));
    CHECK(resolve_ie3_config_path(0x00040000000F7D00ULL, {}, "/data", true) == std::filesystem::path("/data/ie3spark.ini"));
    CHECK(resolve_ie3_config_path(0x00040000000F7E00ULL, {}, "/data", true) == std::filesystem::path("/data/ie3spark-esit.ini"));
    auto p5 = resolve_ie3_config_path(0x00040000000F7F00ULL, {}, "/data", false);
    CHECK(p5.empty());

    // All 6 European IE3 cartridges are recognized in KNOWN_DUMPS with Region::EUR and binary "ie3_eur".
    for (uint64_t id : {0x00040000000F7B00ULL, 0x00040000000F7C00ULL, 0x00040000000F7D00ULL,
                        0x00040000000F7E00ULL, 0x00040000000F7F00ULL, 0x00040000000F8000ULL}) {
        const KnownDump *d = find_dump(id);
        CHECK(d != nullptr);
        CHECK(d->region == Region::EUR);
        CHECK(std::string(d->binary) == "ie3_eur");
        CHECK(ie_stem(id) != nullptr);
    }
}

static void test_atomic_save_and_control_propagation() {
    std::error_code ec;
    auto tmp_dir = std::filesystem::temp_directory_path() / "ie3_test_ie_config";
    std::filesystem::remove_all(tmp_dir, ec);
    std::filesystem::create_directories(tmp_dir, ec);

    auto ogre = tmp_dir / "ie3ogre.ini";
    auto ogre_esit = tmp_dir / "ie3ogre-esit.ini";
    auto bomb = tmp_dir / "ie3bomb.ini";
    auto bomb_esit = tmp_dir / "ie3bomb-esit.ini";
    auto spark = tmp_dir / "ie3spark.ini";
    auto spark_esit = tmp_dir / "ie3spark-esit.ini";

    IniFile ini_ogre, ini_bomb, ini_ogre_esit, ini_spark_esit;
    ini_ogre.parse(default_ie3_ini("Inazuma Eleven 3 - Team Ogre Attacks!"));
    ini_bomb.parse(default_ie3_ini("Inazuma Eleven 3 - Bomb Blast"));
    ini_ogre_esit.parse(default_ie3_ini("Inazuma Eleven 3 - Team Ogre Attacks!"));
    ini_spark_esit.parse(default_ie3_ini("Inazuma Eleven 3 - Lightning Bolt"));
    ini_bomb.set("video", "volume_keep", "custom");
    ini_ogre_esit.set("ui", "language", "es");
    ini_spark_esit.set("ui", "language", "it");
    CHECK(ini_ogre.save(ogre));
    CHECK(ini_bomb.save(bomb));
    CHECK(ini_ogre_esit.save(ogre_esit));
    CHECK(ini_spark_esit.save(spark_esit));
    CHECK(!std::filesystem::exists(ogre.string() + ".tmp"));

    IeConfigValues v = load_ie_values(ini_ogre, 16.0f / 9.0f, 60.0f);
    v.keyboard["A"] = {"K"};
    v.gamepad["A"] = {"south"};
    v.keys_by_position = false;
    v.button_icons = "nintendo";
    store_ie_values(ini_ogre, v);
    CHECK(ini_ogre.save(ogre));
    CHECK(!std::filesystem::exists(ogre.string() + ".tmp"));
    propagate_ie3_controls(ogre, v);

    // Existing siblings (both En/Fr/De and En/Es/It) receive updated controls & button_icons without
    // losing their own settings; absent siblings (ie3spark.ini, ie3bomb-esit.ini) are NOT created.
    CHECK(!std::filesystem::exists(spark));
    CHECK(!std::filesystem::exists(bomb_esit));
    CHECK(!std::filesystem::exists(bomb.string() + ".tmp"));
    IniFile bomb_after, ogre_esit_after, spark_esit_after;
    CHECK(bomb_after.load(bomb));
    CHECK(bomb_after.get("keyboard", "A") == "K");
    CHECK(bomb_after.get("gamepad", "A") == "south");
    CHECK(bomb_after.get_bool("keyboard", "by_position", true) == false);
    CHECK(bomb_after.get("ui", "button_icons") == "nintendo");
    CHECK(bomb_after.get("video", "volume_keep") == "custom");

    CHECK(ogre_esit_after.load(ogre_esit));
    CHECK(ogre_esit_after.get("keyboard", "A") == "K");
    CHECK(ogre_esit_after.get("gamepad", "A") == "south");
    CHECK(ogre_esit_after.get("ui", "language") == "es");

    CHECK(spark_esit_after.load(spark_esit));
    CHECK(spark_esit_after.get("keyboard", "A") == "K");
    CHECK(spark_esit_after.get("gamepad", "A") == "south");
    CHECK(spark_esit_after.get("ui", "language") == "it");

    std::filesystem::remove_all(tmp_dir, ec);
}

static void test_fast_forward_speed_clamping() {
    CHECK(clamp_fast_forward_speed(-10) == 2);
    CHECK(clamp_fast_forward_speed(0) == 2);
    CHECK(clamp_fast_forward_speed(1) == 2);
    CHECK(clamp_fast_forward_speed(2) == 2);
    CHECK(clamp_fast_forward_speed(4) == 4);
    CHECK(clamp_fast_forward_speed(10) == 10);
    CHECK(clamp_fast_forward_speed(11) == 10);
    CHECK(clamp_fast_forward_speed(999) == 10);

    auto parse_ff = [](const char *val) {
        IniFile ini;
        ini.parse(std::string("[game]\nfast_forward_speed = ") + val + "\n");
        return load_ie_values(ini, 16.0f / 9.0f, 60.0f).fast_forward_speed;
    };
    CHECK(parse_ff("-5") == 2);
    CHECK(parse_ff("0") == 2);
    CHECK(parse_ff("1") == 2);
    CHECK(parse_ff("2") == 2);
    CHECK(parse_ff("6") == 6);
    CHECK(parse_ff("10") == 10);
    CHECK(parse_ff("99") == 10);
    CHECK(parse_ff("99999999999999999999") == 10);
    CHECK(parse_ff("-99999999999999999999") == 2);
    CHECK(parse_ff("4abc") == 3);
    CHECK(parse_ff("fast") == 3);
    CHECK(parse_ff("") == 3);

    // Out-of-range values written through store_ie_values are clamped into 2..10.
    IniFile out;
    out.parse(default_ie3_ini("Inazuma Eleven 3"));
    IeConfigValues v = load_ie_values(out, 16.0f / 9.0f, 60.0f);
    v.fast_forward_speed = 42;
    store_ie_values(out, v);
    CHECK(out.serialize().find("fast_forward_speed = 10\n") != std::string::npos);
    v.fast_forward_speed = 1;
    store_ie_values(out, v);
    CHECK(out.serialize().find("fast_forward_speed = 2\n") != std::string::npos);
}

static void test_multi_binding_roundtrip() {
    IniFile ini;
    ini.parse(
        "[keyboard]\n"
        "A = V, Space, Return\n"
        "SELECT = Left Shift, Right Shift, Backspace\n"
        "fast_forward = Tab, Left Alt\n"
        "fast_forward_toggle = F2, F3\n"
        "\n"
        "[gamepad]\n"
        "A = east, righty+\n"
        "LEFT = dpleft, leftx-\n"
        "fast_forward = righttrigger, rightstick\n"
        "menu = guide, lefttrigger\n");

    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK((v.keyboard["A"] == std::vector<std::string>{"V", "Space", "Return"}));
    CHECK((v.keyboard["SELECT"] == std::vector<std::string>{"Left Shift", "Right Shift", "Backspace"}));
    CHECK((v.keyboard["fast_forward"] == std::vector<std::string>{"Tab", "Left Alt"}));
    CHECK((v.keyboard["fast_forward_toggle"] == std::vector<std::string>{"F2", "F3"}));
    CHECK((v.gamepad["A"] == std::vector<std::string>{"east", "righty+"}));
    CHECK((v.gamepad["LEFT"] == std::vector<std::string>{"dpleft", "leftx-"}));
    CHECK((v.gamepad["fast_forward"] == std::vector<std::string>{"righttrigger", "rightstick"}));
    CHECK((v.gamepad["menu"] == std::vector<std::string>{"guide", "lefttrigger"}));

    store_ie_values(ini, v);
    const std::string saved = ini.serialize();
    CHECK(saved.find("A = V, Space, Return\n") != std::string::npos);
    CHECK(saved.find("SELECT = Left Shift, Right Shift, Backspace\n") != std::string::npos);
    CHECK(saved.find("fast_forward = Tab, Left Alt\n") != std::string::npos);
    CHECK(saved.find("fast_forward_toggle = F2, F3\n") != std::string::npos);
    CHECK(saved.find("A = east, righty+\n") != std::string::npos);
    CHECK(saved.find("LEFT = dpleft, leftx-\n") != std::string::npos);
    CHECK(saved.find("fast_forward = righttrigger, rightstick\n") != std::string::npos);
    CHECK(saved.find("menu = guide, lefttrigger\n") != std::string::npos);

    IniFile reloaded;
    reloaded.parse(saved);
    IeConfigValues v2 = load_ie_values(reloaded, 16.0f / 9.0f, 60.0f);
    CHECK(v2.keyboard["A"] == v.keyboard["A"]);
    CHECK(v2.keyboard["SELECT"] == v.keyboard["SELECT"]);
    CHECK(v2.keyboard["fast_forward"] == v.keyboard["fast_forward"]);
    CHECK(v2.gamepad["A"] == v.gamepad["A"]);
    CHECK(v2.gamepad["LEFT"] == v.gamepad["LEFT"]);
    CHECK(v2.gamepad["fast_forward"] == v.gamepad["fast_forward"]);
    CHECK(v2.gamepad["menu"] == v.gamepad["menu"]);
}

static void test_handoff_win_quoting_and_cli_args() {
    // Windows CommandLineToArgvW quoting edge cases
    CHECK(quote_win_arg("") == "\"\"");
    CHECK(quote_win_arg("--play") == "--play");
    CHECK(quote_win_arg("C:\\Games\\ie3.3ds") == "C:\\Games\\ie3.3ds");
    CHECK(quote_win_arg("C:\\Program Files\\IE Recomp\\ie3.3ds") == "\"C:\\Program Files\\IE Recomp\\ie3.3ds\"");
    CHECK(quote_win_arg("C:\\My Data\\") == "\"C:\\My Data\\\\\"");
    CHECK(quote_win_arg("a b\\\\") == "\"a b\\\\\\\\\"");
    CHECK(quote_win_arg("say \"hi\"") == "\"say \\\"hi\\\"\"");
    CHECK(quote_win_arg("a\\\"b") == "\"a\\\\\\\"b\"");
    CHECK(quote_win_arg("a \\b") == "\"a \\b\"");
    CHECK(quote_win_arg("col1\tcol2") == "\"col1\tcol2\"");

    // CLI option propagation in build_play_args
    HandoffOptions opts;
    opts.data_dir = "/data/ie3";
    opts.shots_dir = "/shots/ie3";
    opts.config_path = "/data/ie3/ie3ogre.ini";
    opts.module_dir = "/modules/ie3";
    opts.update = "/dumps/update.cia";
    std::vector<std::string> args = build_play_args("/bin/clockwork", "/dumps/ie3.3ds", opts);
    std::vector<std::string> expected = {
        "/bin/clockwork", "--play",
        "--data-dir", "/data/ie3",
        "--shots-dir", "/shots/ie3",
        "--config", "/data/ie3/ie3ogre.ini",
        "--module-dir", "/modules/ie3",
        "--update", "/dumps/update.cia",
        "/dumps/ie3.3ds",
    };
    CHECK(args == expected);

    // Minimal handoff omits empty optional flags
    std::vector<std::string> minimal = build_play_args("clockwork", "ie3.3ds", HandoffOptions{});
    CHECK((minimal == std::vector<std::string>{"clockwork", "--play", "ie3.3ds"}));
}

static bool is_valid_utf8(const std::string &s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t need = 0;
        if (c < 0x80) need = 1;
        else if ((c & 0xE0) == 0xC0) need = 2;
        else if ((c & 0xF0) == 0xE0) need = 3;
        else if ((c & 0xF8) == 0xF0) need = 4;
        else return false;
        if (i + need > s.size()) return false;
        for (size_t k = 1; k < need; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += need;
    }
    return true;
}

static void test_discord_payload_hygiene() {
    discord::ActivityPayload p;
    p.title = "Inazuma Eleven 3 - Team Ogre Attacks!";
    p.subtitle = "Team Ogre Attacks!";
    p.place = "Raimon \"Jr.\" High\\Field\n1";
    p.state_label = "Playing";
    p.started = 1700000000;
    p.pid = 4242;
    p.nonce = 7;

    const std::string json = discord::build_activity_payload(p);
    CHECK(json.find("\"cmd\":\"SET_ACTIVITY\"") != std::string::npos);
    CHECK(json.find("\"pid\":4242") != std::string::npos);
    CHECK(json.find("\"state\":\"Playing\"") != std::string::npos);
    CHECK(json.find("\"large_text\":\"Team Ogre Attacks!\"") != std::string::npos);
    CHECK(json.find("\"start\":1700000000") != std::string::npos);
    CHECK(json.find("\"nonce\":\"7\"") != std::string::npos);
    // Properly escaped quotes, backslashes, and newlines
    CHECK(json.find("Raimon \\\"Jr.\\\" High\\\\Field\\n1") != std::string::npos);
    // Never emit fake party/secrets/join fields (broken Join button)
    CHECK(json.find("\"party\"") == std::string::npos);
    CHECK(json.find("\"secrets\"") == std::string::npos);
    CHECK(json.find("\"join\"") == std::string::npos);

    // UTF-8 safe clipping across 2-byte (é) and 3-byte (イ) boundaries at byte 127
    std::string french(126, 'a');
    french += "é"; // 2 bytes: bytes 126..127 -> must clip back to 126
    std::string clipped_fr = discord::clip_field(french, 127);
    CHECK(clipped_fr.size() == 126);
    CHECK(is_valid_utf8(clipped_fr));

    std::string jp;
    for (int i = 0; i < 60; ++i) jp += "イ"; // 180 bytes of 3-byte UTF-8 chars
    std::string clipped_jp = discord::clip_field(jp, 127);
    CHECK(clipped_jp.size() <= 127 && clipped_jp.size() == 126);
    CHECK(is_valid_utf8(clipped_jp));

    const std::string hs = discord::build_handshake_payload(discord::kDefaultAppId);
    CHECK(hs == std::string("{\"v\":1,\"client_id\":\"") + discord::kDefaultAppId + "\"}");
}

// DS parity (roadmap 7.6): smoothed edges, window size, pixel-perfect scaling and the
// controller's stylus cursor, with the DS games' defaults and the right stick's old default moved.
static void test_display_extras_and_stylus() {
    IniFile ini;
    ini.parse(default_ie3_ini("Inazuma Eleven 3"));
    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.post_aa == "off");
    CHECK(!ini.has("video", "upscaler") && !ini.has("video", "hud_size"));
    CHECK(v.integer_scale == false);
    CHECK(v.window_scale == 2);
    CHECK(v.cursor_stick == "right");
    CHECK(v.cursor_speed == 4);
    CHECK(v.cursor_acceleration == true);
    CHECK(v.rumble == "off");
    CHECK((v.gamepad["touch"] == std::vector<std::string>{"leftstick"}));
    CHECK((v.gamepad["touch_tap"] == std::vector<std::string>{"rightstick"}));
    CHECK(v.gamepad["swap_screens"].empty());
    CHECK((v.keyboard["swap_screens"] == std::vector<std::string>{"F4"}));

    IniFile odd;
    odd.parse("[video]\npost_aa = SMAA\nupscaler = fsr1\ninteger_scale = true\nwindow_scale = 9\n"
              "[gamepad]\ncursor_stick = left\ncursor_speed = 0\ncursor_acceleration = false\n");
    v = load_ie_values(odd, 16.0f / 9.0f, 60.0f);
    CHECK(v.post_aa == "smaa");
    CHECK(v.integer_scale == true);
    CHECK(v.window_scale == 4); // out of range: clamped
    CHECK(v.cursor_stick == "left");
    CHECK(v.cursor_speed == 1);
    CHECK(v.cursor_acceleration == false);
    odd.parse("[video]\npost_aa = msaa\nupscaler = dlss\n[gamepad]\ncursor_stick = middle\n");
    v = load_ie_values(odd, 16.0f / 9.0f, 60.0f);
    CHECK(v.post_aa == "off");
    CHECK(v.cursor_stick == "right");

    // a file from before the stylus: the right stick's click leaves swap_screens for touch_tap
    IniFile old_file;
    old_file.parse("[gamepad]\nswap_screens = rightstick\n");
    v = load_ie_values(old_file, 16.0f / 9.0f, 60.0f);
    CHECK(v.gamepad["swap_screens"].empty());
    CHECK((v.gamepad["touch_tap"] == std::vector<std::string>{"rightstick"}));
    // once touch_tap is in the file, the player's own choice stays
    old_file.parse("[gamepad]\nswap_screens = rightstick\ntouch_tap =\n");
    v = load_ie_values(old_file, 16.0f / 9.0f, 60.0f);
    CHECK((v.gamepad["swap_screens"] == std::vector<std::string>{"rightstick"}));
    CHECK(v.gamepad["touch_tap"].empty());

    IniFile out;
    v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    v.post_aa = "smaa";
    v.integer_scale = true;
    v.window_scale = 3;
    v.cursor_stick = "off";
    v.cursor_speed = 7;
    store_ie_values(out, v);
    IeConfigValues back = load_ie_values(out, 16.0f / 9.0f, 60.0f);
    CHECK(back.post_aa == "smaa");
    CHECK(back.integer_scale == true);
    CHECK(back.window_scale == 3);
    CHECK(back.cursor_stick == "off");
    CHECK(back.cursor_speed == 7);
}

// A file written before the Display page lost choices nobody could tell apart: it loads without a word, each
// choice gets the nearest one left, what the player set by hand stays, and the dead keys go at the first save.
static void test_older_display_choices() {
    IniFile old_file;
    old_file.parse("[video]\nhud_size = 60\ncamera_zoom = 75\nupscaler = fsr1\npost_aa = fxaa\nfilter = sharp\n"
                   "pip_spot = custom\npip_x = 12.5\npip_y = 40\npip_size = 44\nwide_side = right\nvolume_note = kept\n"
                   "[audio]\nvolume = 20\n");
    IeConfigValues v = load_ie_values(old_file, 16.0f / 9.0f, 60.0f);
    CHECK(v.post_aa == "smaa");
    CHECK(v.camera_zoom == 75);
    CHECK(v.pip_spot == "custom" && v.pip_x == 12.5f && v.pip_y == 40.0f && v.pip_size == 44);
    CHECK(v.volume == 20);
    store_ie_values(old_file, v);
    CHECK(!old_file.has("video", "hud_size") && !old_file.has("video", "upscaler"));
    CHECK(old_file.get("video", "volume_note") == "kept"); // an unknown key is not ours to remove
    // the index still finds every line after the two removals
    IniFile again;
    again.parse(old_file.serialize());
    CHECK(again.get("video", "camera_zoom") == "75" && old_file.get("video", "camera_zoom") == "75");
    CHECK(again.get("video", "pip_size") == "44" && old_file.get("video", "pip_size") == "44");
    CHECK(again.get("audio", "volume") == "20" && old_file.get("audio", "volume") == "20");
    old_file.erase("video", "never_there");
    // our own screens left the menu, whatever the file said; the other choices stay
    old_file.parse("[video]\nfilter = lcd\nsmooth_textures = true\nhd_textures = true\ninterface = native\n[game]\nbutton_play = false\n");
    v = load_ie_values(old_file, 16.0f / 9.0f, 60.0f);
    CHECK(v.filter == "lcd" && v.smooth_textures && v.hd_textures && v.screens == "original");
    CHECK(!v.button_play);
    store_ie_values(old_file, v);
    CHECK(!old_file.has("video", "interface"));
    CHECK(old_file.get("video", "filter") == "lcd" && old_file.get("video", "smooth_textures") == "true" &&
          old_file.get("video", "hd_textures") == "true");
    CHECK(old_file.get("game", "button_play") == "false");
}

// The defaults of 2026-12-26: an older file moves once, and what is hidden never stays on.
static void test_defaults_move_once() {
    IniFile ini;
    ini.parse("[video]\nresolution_3d = auto\nshow_fps = false\ninterpolate_3d = true\nfps_cap = 60\n"
              "[game]\nfast_forward_speed = 4\nbutton_play = true\n[ui]\nmatch_stats = true\nspeedrun_timer = true\n");
    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(!v.resolution_3d_auto && v.resolution_3d == 2 && v.show_fps && v.fast_forward_speed == 3);
    CHECK(v.interpolate_3d && v.fps_cap == 60);
    CHECK(!v.button_play && !v.match_stats && !v.speedrun_timer);
    v.resolution_3d_auto = true, v.show_fps = false, v.fast_forward_speed = 4; // chosen since: they stay
    store_ie_values(ini, v);
    v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK(v.resolution_3d_auto && !v.show_fps && v.fast_forward_speed == 4);
}

static void test_daylight_config() {
    IniFile ini;
    ini.parse("[video]\nsky_time = Sunset\nsky_weather = FOG\n[gamepad]\nrumble = Strong\n");
    CHECK(load_ie_values(IniFile{}, 16.0f / 9.0f, 60).sky_time == "game"); // off at the start
    CHECK(!load_ie_values(IniFile{}, 16.0f / 9.0f, 60).sky_seasons);
    CHECK(load_ie_values(IniFile{}, 16.0f / 9.0f, 60).sky_weather == "game");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).sky_time == "evening");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).sky_weather == "fog");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).rumble == "off"); // hidden without the trials
#ifdef _WIN32
    _putenv_s("NTR_TRIALS", "1");
#else
    setenv("NTR_TRIALS", "1", 1);
#endif
    auto v = load_ie_values(ini, 16.0f / 9.0f, 60);
    CHECK(v.sky_time == "evening" && v.sky_weather == "fog" && v.rumble == "strong");
    v.rumble = "light";
    store_ie_values(ini, v);
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).rumble == "light");
    ini.set("gamepad", "rumble", "earthquake");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).rumble == "off");
    v.sky_time = v.sky_weather = "dynamic", v.sky_seasons = true; // the words of the first versions
    store_ie_values(ini, v);
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).sky_time == "cycle");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).sky_weather == "changing" && load_ie_values(ini, 16.0f / 9.0f, 60).sky_seasons);
    CHECK(ini.get("video", "sky_time", "") == "cycle" && ini.get("video", "sky_weather", "") == "changing" && ini.get("video", "sky_seasons", "") == "true");
    v.sky_time = "bogus"; v.sky_weather = "hail";
    store_ie_values(ini, v);
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).sky_time == "game");
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60).sky_weather == "game");
#ifdef _WIN32
    _putenv_s("NTR_TRIALS", "");
#else
    unsetenv("NTR_TRIALS");
#endif
}

// The camera zoom started at 90 until 2026-12-25: an untouched one goes to 100 once, a choice stays.
static void test_older_camera_zoom() {
    const auto zoom = [](const char *text) {
        IniFile ini;
        ini.parse(text);
        return load_ie_values(ini, 16.0f / 9.0f, 60.0f).camera_zoom;
    };
    CHECK(zoom("[video]\ncamera_zoom = 90\n") == 100);
    CHECK(zoom("[video]\ncamera_zoom = 80\n") == 80);
    CHECK(zoom("[video]\ncamera_zoom = 110\n") == 110);
    CHECK(zoom("[video]\n") == 100);

    // A 90 chosen since is kept.
    IniFile ini;
    ini.parse("[video]\ncamera_zoom = 90\n");
    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    v.camera_zoom = 90;
    store_ie_values(ini, v);
    CHECK(load_ie_values(ini, 16.0f / 9.0f, 60.0f).camera_zoom == 90);
}

// The keys of the right hand reach a file from before them once, and only when nothing was changed.
void test_second_keys() {
    const std::string old = "[keyboard]\nA = V\nB = C\nX = X\nY = Z\nL = Q\nR = E\n";
    IniFile ini;
    ini.parse(old);
    IeConfigValues v = load_ie_values(ini, 16.0f / 9.0f, 60.0f);
    CHECK((v.keyboard["A"] == std::vector<std::string>{"V", "J"} && v.keyboard["R"] == std::vector<std::string>{"E", "O"}));
    IniFile taken;
    taken.parse(old + "pause = K\n");
    v = load_ie_values(taken, 16.0f / 9.0f, 60.0f);
    CHECK((v.keyboard["A"] == std::vector<std::string>{"V"} && v.keyboard["R"] == std::vector<std::string>{"E"}));
    IniFile chosen;
    chosen.parse(old + "[gamepad]\nby_label = false\n");
    v = load_ie_values(chosen, 16.0f / 9.0f, 60.0f);
    CHECK((v.keyboard["A"] == std::vector<std::string>{"V"}) && !v.pad_by_label);
}

static void test_phone_settings() {
    const char* existing = std::getenv("NTR_TRIALS");
    const bool had_trials = existing != nullptr;
    const std::string previous = existing ? existing : "";
    auto set_trials = [](const char* value) {
#ifdef _WIN32
        _putenv_s("NTR_TRIALS", value ? value : "");
#else
        if (value) setenv("NTR_TRIALS", value, 1);
        else unsetenv("NTR_TRIALS");
#endif
    };
    set_trials(nullptr);
    IniFile ini;
    ini.parse("[video]\nlayout = hybrid\nphone_screens = side-by-side\n[touch]\ncontrols = on\nopacity = 35\nsize = 140\nautohide = 0\n");
    auto v = load_ie_values(ini, 16.f/9.f, 60.f);
    CHECK(v.layout == "hybrid" && v.phone_screens == "side-by-side");
    CHECK(v.touch_controls == "on" && v.touch_opacity == 35 && v.touch_size == 140 && !v.touch_autohide);
    CHECK(!v.touch_haptic && !v.touch_left_handed); // both off in an ordinary build
    ini.set("touch", "haptic", "true");
    ini.set("touch", "left_handed", "true");
    ini.set("accessibility", "match_markers", "true");
    v = load_ie_values(ini, 16.f/9.f, 60.f);
    CHECK(!v.touch_haptic && !v.touch_left_handed);
    CHECK(v.match_markers); // persisted, renderer separately gates trials

    set_trials("1");
    v = load_ie_values(ini, 16.f/9.f, 60.f);
    CHECK(v.touch_haptic && v.touch_left_handed);
    IniFile out;
    store_ie_values(out, v);
    auto restored = load_ie_values(out, 16.f/9.f, 60.f);
    CHECK(restored.phone_screens == v.phone_screens && restored.touch_controls == v.touch_controls);
    CHECK(restored.touch_opacity == 35 && restored.touch_size == 140 && restored.touch_autohide == 0);
    CHECK(restored.touch_haptic == v.touch_haptic && restored.touch_left_handed == v.touch_left_handed);
    CHECK(restored.match_markers == v.match_markers);
    out.set("video", "phone_screens", "bad");
    out.set("touch", "controls", "bad");
    out.set("touch", "opacity", "200");
    out.set("touch", "size", "10");
    out.set("touch", "autohide", "500");
    restored = load_ie_values(out, 16.f/9.f, 60.f);
    CHECK(restored.phone_screens == "auto" && restored.touch_controls == "auto");
    CHECK(restored.touch_opacity == 100 && restored.touch_size == 50 && restored.touch_autohide == 60);
    set_trials(nullptr);
    restored = load_ie_values(out, 16.f/9.f, 60.f);
    CHECK(!restored.touch_haptic && !restored.touch_left_handed);
    set_trials(had_trials ? previous.c_str() : nullptr);
}

// The names are the launcher's: both read and write the same [video] theme.
static void test_theme() {
    IniFile ini;
    CHECK(load_ie_values(ini, 16.f / 9.f, 60.f).theme == "inazuma");
    IniFile untouched;
    store_ie_values(untouched, load_ie_values(ini, 16.f / 9.f, 60.f));
    CHECK(!untouched.has("video", "theme")); // the choice is hidden: nobody's file gains a line
    for (const char *name : {"inazuma", "arcade", "victory_dark", "victory_light"}) {
        ini.set("video", "theme", name);
        const auto v = load_ie_values(ini, 16.f / 9.f, 60.f);
        CHECK(v.theme == name);
        store_ie_values(ini, v);
        CHECK(ini.get("video", "theme", "") == name);
    }
    const std::pair<const char *, const char *> older[] = {{"orange", "arcade"}, {"flame", "arcade"},
        {"white", "victory_light"}, {"snow", "victory_light"}, {"night", "inazuma"}, {"other", "inazuma"},
        {" Victory_Dark ", "victory_dark"}, {"", "inazuma"}};
    for (const auto &[written, read] : older) CHECK(normalize_theme(written) == read);
    // The console's menus unless asked for, and no line for who never chose.
    CHECK(!load_ie_values(untouched, 16.f / 9.f, 60.f).modern_menus && !untouched.has("video", "game_menus"));
    for (const char *menus : {"modern", "original"}) {
        ini.set("video", "game_menus", menus);
        const auto v = load_ie_values(ini, 16.f / 9.f, 60.f);
        CHECK(v.modern_menus == (std::string(menus) == "modern"));
        store_ie_values(ini, v);
        CHECK(ini.get("video", "game_menus", "") == menus);
    }
}

static void test_damaged_file() {
    using safe_file::State;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("ie_config_damaged_" + std::to_string(std::rand()));
    fs::remove_all(dir); // a failed run's
    fs::create_directories(dir);
    const fs::path file = dir / "ie3ogre.ini", copy = dir / "ie3ogre.ini.bak", aside = dir / "ie3ogre.ini.damaged";
    const auto put = [](const fs::path &to, const std::string &text) { std::ofstream(to, std::ios::binary) << text; };
    IniFile ini;
    CHECK(ini.load_kept(file) == State::Missing && !fs::exists(copy));
    put(file, ""); // never written: nothing to give back
    CHECK(ini.load_kept(file) == State::Good && !fs::exists(aside));
    put(file, "[ui]\nlanguage = fr\n");
    CHECK(ini.load_kept(file) == State::Good && fs::exists(copy) && !fs::exists(aside));
    // what a power cut leaves: the right size and not one byte of it, or nothing at all
    for (const std::string &damaged : {std::string(64, '\0'), std::string()}) {
        put(file, damaged);
        CHECK(ini.load_kept(file) == State::Repaired && ini.get("ui", "language") == "fr" && fs::exists(aside));
        std::string kept;
        CHECK(safe_file::read(aside, kept) && kept == damaged);
        CHECK(ini.load_kept(file) == State::Good && ini.get("ui", "language") == "fr");
    }
    put(file, "[ui]\nlanguage = it\n"), safe_file::keep_copy(file, safe_file::whole_ini);
    put(file, ""), safe_file::keep_copy(file, safe_file::whole_ini); // never the copy of a damaged one
    CHECK(ini.load_kept(file) == State::Repaired && ini.get("ui", "language") == "it");
    fs::remove(file), fs::create_directory(file); // there, but it cannot be read
    CHECK(ini.load_kept(file) == State::Good && ini.get("ui", "language") == "it");
    fs::remove(file); // by the player, to start afresh
    CHECK(ini.load_kept(file) == State::Missing);
    put(file, std::string(64, '\0')), put(copy, std::string(64, '\0'));
    CHECK(ini.load_kept(file) == State::Lost && ini.lines.empty());
    fs::remove_all(dir);
}

int main() {
    test_damaged_file();
    test_theme();
    test_phone_settings();
    test_second_keys();
    test_older_camera_zoom();
    test_older_display_choices();
    test_defaults_and_mapping();
    test_display_extras_and_stylus();
    test_auto_rules_and_widescreen_16_10();
    test_fps_cap_filter_icons_and_pip();
    test_ground_marks_is_a_trial();
    test_soft_shadows_is_a_trial();
    test_language_mapping();
    test_first_language();
    test_preserves_comments_and_unknown_keys();
    test_resolve_config_path();
    test_atomic_save_and_control_propagation();
    test_fast_forward_speed_clamping();
    test_defaults_move_once();
    test_daylight_config();
    test_multi_binding_roundtrip();
    test_handoff_win_quoting_and_cli_args();
    test_discord_payload_hygiene();
    std::printf("test_ie_config: ok\n");
    return 0;
}
