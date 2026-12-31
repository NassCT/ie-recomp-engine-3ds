// Standalone Release-active unit tests for the IE3 3DS achievements engine, atomic JSON
// persistence, 6-language localization, secret masking, IE3 runtime hooks, and RL_SESSION
// serialization/transport.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "frontend/achievements.h"
#include "frontend/games.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace frontend::achievements;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

void set_env(const char *name, const char *value) {
#ifdef _WIN32
    (void)_putenv_s(name, value ? value : "");
#else
    if (value) ::setenv(name, value, 1);
    else ::unsetenv(name);
#endif
}

std::string read_text(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

fs::path make_temp_dir(const char *tag) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() / (std::string("ie3_ach_test_") + tag + "_" + std::to_string(stamp));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    CHECK(!ec);
    return dir;
}

void write_text(const fs::path &p, const std::string &text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    CHECK(bool(out));
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    CHECK(bool(out));
}

void test_real_ie3_catalogue_and_six_languages() {
#ifdef CLOCKWORK_SOURCE_DIR
    const fs::path catalogue = fs::path(CLOCKWORK_SOURCE_DIR) / "config" / "ie3_eur" / "achievements" / "achievements.json";
#else
    const fs::path catalogue = fs::path("config") / "ie3_eur" / "achievements" / "achievements.json";
#endif
    AchievementsManager mgr;
    CHECK(mgr.load_definitions(catalogue));
    CHECK(mgr.has_definitions());
    CHECK(mgr.total_count() == 32);
    CHECK(mgr.unlocked_count() == 0);
    CHECK(mgr.total_points() == 585);
    CHECK(mgr.unlocked_points() == 0);

    const std::vector<AchievementDef> defs = mgr.definitions();
    CHECK(defs.size() == 32);
    struct ExpectAch {
        const char *id;
        int points;
        const char *type;
    };
    const ExpectAch kExpected[32] = {
        {"first_launch", 10, ""},
        {"kickoff_story", 15, ""},
        {"first_save", 15, ""},
        {"first_4v4_win", 15, ""},
        {"first_11v11_win", 20, ""},
        {"chapter_02", 15, ""},
        {"chapter_03", 15, ""},
        {"chapter_04", 15, ""},
        {"chapter_05", 20, ""},
        {"chapter_06", 20, ""},
        {"chapter_07", 20, ""},
        {"chapter_08", 20, ""},
        {"chapter_09", 25, ""},
        {"chapter_10", 25, ""},
        {"win_australia", 20, ""},
        {"asia_champions", 25, ""},
        {"win_england", 20, ""},
        {"win_usa", 20, ""},
        {"win_italy", 20, ""},
        {"win_brazil", 25, ""},
        {"story_finished", 25, "win"},
        {"level_25", 15, ""},
        {"level_50", 20, ""},
        {"level_99", 25, ""},
        {"members_30", 15, ""},
        {"members_50", 20, ""},
        {"members_100", 25, ""},
        {"widescreen_match", 15, ""},
        {"second_window_pro", 15, ""},
        {"speed_runner", 10, ""},
        {"photographer", 10, ""},
        {"benchmarker", 10, ""},
    };
    for (size_t i = 0; i < 32; ++i) {
        CHECK(defs[i].id == kExpected[i].id);
        CHECK(defs[i].points == kExpected[i].points);
        CHECK(defs[i].type == kExpected[i].type);
        // Every achievement must have non-empty strings in all 6 languages.
        for (const char *lang : {"en", "fr", "it", "ja", "es", "de"}) {
            CHECK(!defs[i].name(lang).empty());
            CHECK(!defs[i].description(lang).empty());
        }
        // Locale tag prefixes and unknown fallback work cleanly.
        CHECK(defs[i].name("fr-FR") == defs[i].name("fr"));
        CHECK(defs[i].name("ja-JP") == defs[i].name("ja"));
        CHECK(defs[i].name("de-DE") == defs[i].name("de"));
        CHECK(defs[i].name("es-ES") == defs[i].name("es"));
        CHECK(defs[i].name("it-IT") == defs[i].name("it"));
        CHECK(defs[i].name("pt-BR") == defs[i].name("en"));
    }

    // Spot-check canonical localized labels.
    CHECK(defs[0].name("en") == "First Kickoff");
    CHECK(defs[0].name("fr") == "Premier coup d'envoi");
    CHECK(defs[0].name("it") == "Primo calcio d'inizio");
    CHECK(defs[0].name("ja") == "初起動");
    CHECK(defs[0].name("es") == "Primer saque inicial");
    CHECK(defs[0].name("de") == "Erster Anstoß");
    CHECK(defs[20].id == "story_finished" && defs[20].type == "win");
    CHECK(defs[20].name("fr") == "Histoire terminée");
    CHECK(defs[20].name("ja") == "ストーリークリア");
    CHECK(defs[15].id == "asia_champions" && defs[15].name("fr") == "Champions d'Asie");
}

void test_persistence_roundtrip_idempotency_and_popups() {
    const fs::path tmp = make_temp_dir("persist");
#ifdef CLOCKWORK_SOURCE_DIR
    const fs::path catalogue = fs::path(CLOCKWORK_SOURCE_DIR) / "config" / "ie3_eur" / "achievements" / "achievements.json";
#else
    const fs::path catalogue = fs::path("config") / "ie3_eur" / "achievements" / "achievements.json";
#endif
    const fs::path state_path = tmp / "saves" / "ie3ogre" / "achievements.json";

    std::string ts_first;
    {
        AchievementsManager mgr;
        CHECK(mgr.load_definitions(catalogue));
        CHECK(!mgr.load_state(state_path)); // absent on first run -> clean false

        // Unknown ID is rejected.
        CHECK(!mgr.unlock("does_not_exist"));
        CHECK(mgr.unlocked_count() == 0);

        // First unlock succeeds, persists atomically, and queues a popup.
        CHECK(mgr.unlock("first_launch"));
        CHECK(mgr.is_unlocked("first_launch"));
        CHECK(mgr.unlocked_count() == 1);
        CHECK(mgr.unlocked_points() == 10);
        ts_first = mgr.status("first_launch").unlocked_at;
        CHECK(ts_first.size() >= 19);
        CHECK(short_date(ts_first).size() == 10);

        // Atomic write leaves no stray .tmp file.
        CHECK(fs::is_regular_file(state_path));
        fs::path tmp_file = state_path;
        tmp_file += ".tmp";
        CHECK(!fs::exists(tmp_file));

        // Second unlock is strictly idempotent and keeps original timestamp.
        CHECK(!mgr.unlock("first_launch"));
        CHECK(mgr.status("first_launch").unlocked_at == ts_first);

        // Unlock a second achievement and verify FIFO localized popup queue.
        CHECK(mgr.unlock("photographer"));
        PopupEvent p1, p2, p3;
        CHECK(mgr.pop_popup(p1, "fr"));
        CHECK(p1.id == "first_launch");
        CHECK(p1.name == "Premier coup d'envoi");
        CHECK(p1.points == 10);
        CHECK(mgr.pop_popup(p2, "de"));
        CHECK(p2.id == "photographer");
        CHECK(p2.name == "Spiel-Fotograf");
        CHECK(p2.points == 10);
        CHECK(!mgr.pop_popup(p3, "en"));
    }

    // Round-trip reload into a fresh manager restores both unlocks and timestamps.
    {
        AchievementsManager reloaded;
        CHECK(reloaded.load_definitions(catalogue));
        CHECK(reloaded.load_state(state_path));
        CHECK(reloaded.unlocked_count() == 2);
        CHECK(reloaded.unlocked_points() == 20);
        CHECK(reloaded.is_unlocked("first_launch"));
        CHECK(reloaded.is_unlocked("photographer"));
        CHECK(!reloaded.is_unlocked("benchmarker"));
        CHECK(reloaded.status("first_launch").unlocked_at == ts_first);
        CHECK(!reloaded.unlock("first_launch")); // still idempotent after reload
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void test_secret_masking_and_ordering() {
    const fs::path tmp = make_temp_dir("secret");
    const fs::path defs_path = tmp / "achievements.json";
    write_text(defs_path, R"({
  "version": 1,
  "achievements": [
    {
      "id": "visible_one",
      "points": 10,
      "secret": false,
      "name": {"en": "Visible", "fr": "Visible FR"},
      "description": {"en": "Always shown.", "fr": "Toujours visible."}
    },
    {
      "id": "secret_one",
      "points": 25,
      "secret": true,
      "name": {"en": "Hidden Cup", "fr": "Coupe cach\u00e9e"},
      "description": {"en": "Win the secret cup.", "fr": "Gagne la coupe secr\u00e8te."}
    },
    {
      "id": "legacy_hidden",
      "points": 15,
      "hidden": true,
      "title": {"en": "Legacy Hidden"},
      "description": {"en": "Uses hidden alias."}
    }
  ]
})");

    AchievementsManager mgr;
    CHECK(mgr.load_definitions(defs_path));
    CHECK(mgr.total_count() == 3);
    CHECK(mgr.total_points() == 50);

    // Locked secrets must be masked.
    auto view = mgr.snapshot("fr", "Succès secret", "Continue à jouer pour le découvrir.");
    CHECK(view.size() == 3);
    CHECK(view[0].id == "visible_one" && view[0].name == "Visible FR");
    CHECK(view[1].id == "secret_one" && view[1].secret && !view[1].unlocked);
    CHECK(view[1].name == "Succès secret");
    CHECK(view[1].description == "Continue à jouer pour le découvrir.");
    CHECK(view[2].id == "legacy_hidden" && view[2].secret && !view[2].unlocked);
    CHECK(view[2].name == "Succès secret");

    // Unlocking reveals the localized title/description and moves it to the top.
    CHECK(mgr.unlock("secret_one"));
    view = mgr.snapshot("fr", "Succès secret", "Continue à jouer pour le découvrir.");
    CHECK(view[0].id == "secret_one" && view[0].unlocked);
    CHECK(view[0].name == "Coupe cachée");
    CHECK(view[0].description == "Gagne la coupe secrète.");
    CHECK(view[1].id == "visible_one" && !view[1].unlocked);
    CHECK(view[2].id == "legacy_hidden" && !view[2].unlocked && view[2].name == "Succès secret");

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void test_ie3_runtime_hooks() {
    CHECK(is_ie3_title_cro("ina_menu"));
    CHECK(is_ie3_title_cro("ina_menu.cro"));
    CHECK(is_ie3_title_cro("INA_MENU3OGRE"));
    CHECK(!is_ie3_title_cro("ina_main3ogre"));

    CHECK(is_ie3_gameplay_cro("ina_main3ogre"));
    CHECK(is_ie3_gameplay_cro("ina_main3ogre.cro"));
    CHECK(is_ie3_gameplay_cro("ina_main3bomb"));
    CHECK(is_ie3_gameplay_cro("ina_main3spark"));
    CHECK(!is_ie3_gameplay_cro("ina_menu"));

    // Real IE3 cartridge filenames (Team Ogre Attacks!, Bomb Blast, Lightning Bolt) plus legacy aliases.
    CHECK(is_ie3_save_filename("ina3O_save.dat"));
    CHECK(is_ie3_save_filename("ina3B_save.dat"));
    CHECK(is_ie3_save_filename("ina3S_save.dat"));
    CHECK(is_ie3_save_filename("INA3O_SAVE.DAT"));
    CHECK(is_ie3_save_filename("ina3_save.dat"));
    CHECK(is_ie3_save_filename("ina3ogre_save.dat"));
    CHECK(is_ie3_save_filename("INA3BOMB_SAVE.DAT"));
    CHECK(is_ie3_save_filename("ina3spark_save.dat"));
    CHECK(!is_ie3_save_filename("save.dat"));
    CHECK(!is_ie3_save_filename("ina3O_save.bak"));
    CHECK(!is_ie3_save_filename("other.bin"));

    const fs::path tmp = make_temp_dir("hooks");
#ifdef CLOCKWORK_SOURCE_DIR
    const fs::path catalogue = fs::path(CLOCKWORK_SOURCE_DIR) / "config" / "ie3_eur" / "achievements" / "achievements.json";
#else
    const fs::path catalogue = fs::path("config") / "ie3_eur" / "achievements" / "achievements.json";
#endif
    AchievementsManager mgr;
    CHECK(mgr.load_definitions(catalogue));
    mgr.load_state(tmp / "state.json");

    // 1.7.c-29: Boot sequence unloads ina_menu and loads ina_main3ogre BEFORE the title screen appears.
    // Bare ina_main3ogre CRO load unlocks first_launch ONLY — NEVER kickoff_story!
    mgr.on_cro_loaded("STATIC");
    CHECK(mgr.unlocked_count() == 0);
    CHECK(!mgr.story_gameplay_active());
    mgr.on_cro_loaded("ina_menu");
    CHECK(mgr.is_unlocked("first_launch"));
    CHECK(!mgr.is_unlocked("kickoff_story"));
    CHECK(!mgr.story_gameplay_active());

    mgr.on_cro_loaded("ina_main3ogre");
    mgr.on_cro_modules_changed({"ina_main3ogre"});
    CHECK(!mgr.is_unlocked("kickoff_story"));
    CHECK(!mgr.story_gameplay_active());

    // 2D title/menu scenes (bottom_has_3d == false) and < 3 3D scenes (or duplicate serials) must NOT trigger story.
    for (uint64_t serial = 1; serial <= 20; ++serial) {
        CHECK(!mgr.on_scene_3d_state(false, serial));
    }
    CHECK(!mgr.is_unlocked("kickoff_story"));
    CHECK(!mgr.story_gameplay_active());

    CHECK(!mgr.on_scene_3d_state(true, 100));
    CHECK(!mgr.on_scene_3d_state(true, 100)); // duplicate serial does not advance streak
    CHECK(!mgr.on_scene_3d_state(true, 101));
    CHECK(!mgr.is_unlocked("kickoff_story"));
    // A 2D frame resets the streak before 3 consecutive scenes.
    CHECK(!mgr.on_scene_3d_state(false, 102));
    CHECK(!mgr.on_scene_3d_state(true, 103));
    CHECK(!mgr.on_scene_3d_state(true, 104));
    CHECK(!mgr.is_unlocked("kickoff_story"));
    // 3rd distinct consecutive bottom-3D scene confirms active gameplay -> unlocks kickoff_story!
    CHECK(mgr.on_scene_3d_state(true, 105));
    CHECK(mgr.story_gameplay_active());
    CHECK(mgr.is_unlocked("kickoff_story"));

    // Leaving ina_main* (e.g. back to ina_menu / empty) clears live story_gameplay_active flag.
    mgr.on_cro_modules_changed({"ina_menu"});
    CHECK(!mgr.story_gameplay_active());

    // 1.7.c-30: All-zero 65,536-byte pre-allocated save files written during first-boot Chargement...
    // MUST NOT unlock first_save!
    const std::string zeros_64k(65536, '\0');
    for (const char *fname : {"ina3O_save.dat", "ina3B_save.dat", "ina3S_save.dat"}) {
        const fs::path zp = tmp / fname;
        write_text(zp, zeros_64k);
        CHECK(!file_has_nonzero_bytes(zp));
        mgr.on_save_written(zp, 65536);
        CHECK(!mgr.is_unlocked("first_save"));
    }

    // Empty write, missing file, or unrelated non-zero file does not unlock first_save.
    mgr.on_save_written(tmp / "ina3O_save.dat", 0);
    mgr.on_save_written(tmp / "missing_ina3O_save.dat", 4096);
    const fs::path ini_file = tmp / "settings.ini";
    write_text(ini_file, "[video]\nfullscreen = true\n");
    mgr.on_save_written(ini_file, 128);
    CHECK(!mgr.is_unlocked("first_save"));

    // Helper to build a valid 4-CRC32 ina3{O,B,S}_save.dat image.
    auto make_valid_ie3_save = [](uint8_t slot_active, uint8_t chapter, uint32_t wins4, uint16_t wins11,
                                  int32_t story_step, uint8_t team_level = 10, uint8_t roster = 16) {
        using namespace frontend::ie3_save;
        std::vector<uint8_t> buf(kMinSaveSize, 0);
        auto put16 = [&](size_t off, uint16_t v) {
            buf[off] = static_cast<uint8_t>(v & 0xFFu);
            buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        };
        auto put32 = [&](size_t off, uint32_t v) {
            buf[off] = static_cast<uint8_t>(v & 0xFFu);
            buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
            buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
            buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
        };
        std::memcpy(buf.data() + kMagicOffset, kMagicBytes, kMagicSize);
        put32(kSaveCountOffset, 1);
        put32(kSchemaVersionOffset, kExpectedSchemaVersion);
        put32(kRecordOffsetField, kExpectedRecordOffset);
        buf[kSlotActiveOffset] = slot_active;
        buf[kHasExtraOffset] = 1;
        put32(kBattles4v4WonOffset, wins4);
        put16(kMatches11v11WonOffset, wins11);
        put32(kStoryStepOffset, static_cast<uint32_t>(story_step));
        buf[0x051E] = chapter;
        put32(kBodyCrcOffset, crc32(buf.data() + kBodyCrcRangeStart, kBodyCrcRangeSize));
        put32(kPlayFramesOffset, 36000);
        buf[kChapterOffset] = chapter;
        buf[kTeamLevelOffset] = team_level;
        buf[kActivePartyCountOffset] = 11;
        buf[kRosterCountOffset] = roster;
        put32(kPrestigePointsOffset, 500);
        put32(kExtraCrcOffset, crc32(buf.data() + kExtraCrcRangeStart, kExtraCrcRangeSize));
        put32(kSummaryCrcOffset, crc32(buf.data() + kSummaryCrcRangeStart, kSummaryCrcRangeSize));
        put32(kHeaderCrcOffset, crc32(buf.data() + kHeaderCrcRangeStart, kHeaderCrcRangeSize));
        return std::string(reinterpret_cast<const char *>(buf.data()), buf.size());
    };

    // Formatted empty save (slot_active == 0) and corrupt-CRC non-zero save MUST NOT unlock first_save.
    const fs::path empty_slot_save = tmp / "ina3O_save.dat";
    write_text(empty_slot_save, make_valid_ie3_save(0, 1, 0, 0, 10040));
    mgr.on_save_written(empty_slot_save, 65536);
    CHECK(!mgr.is_unlocked("first_save"));

    std::string corrupt_data = make_valid_ie3_save(1, 5, 3, 2, 12000);
    corrupt_data[0x0568] ^= 0x01; // invalidate body CRC32
    write_text(empty_slot_save, corrupt_data);
    mgr.on_save_written(empty_slot_save, corrupt_data.size());
    CHECK(!mgr.is_unlocked("first_save"));
    CHECK(!mgr.is_unlocked("chapter_05"));

    // Valid 4-CRC32 active save DOES unlock first_save + earned battle/chapter achievements.
    // Chapter 2 save with 11v11 counter 0 (story wins do not count there): no 11v11 win yet.
    const fs::path real_save = tmp / "ina3O_save.dat";
    const std::string ch2_data = make_valid_ie3_save(1, 2, 1, 0, 22000, 9, 16);
    write_text(real_save, ch2_data);
    CHECK(file_has_nonzero_bytes(real_save));
    mgr.on_save_written(real_save, ch2_data.size());
    CHECK(mgr.is_unlocked("first_save"));
    CHECK(mgr.is_unlocked("first_4v4_win"));
    CHECK(!mgr.is_unlocked("first_11v11_win"));
    CHECK(!mgr.is_unlocked("win_australia"));
    CHECK(mgr.is_unlocked("chapter_02"));
    CHECK(!mgr.is_unlocked("chapter_03"));

    // Chapter 3 save (after beating Australia, counter still 0 as on a real save): the story
    // win unlocks first_11v11_win and win_australia, not later matches.
    const std::string real_data = make_valid_ie3_save(1, 3, 1, 0, 30200);
    write_text(real_save, real_data);
    mgr.on_save_written(real_save, real_data.size());
    CHECK(mgr.is_unlocked("first_11v11_win"));
    CHECK(mgr.is_unlocked("win_australia"));
    CHECK(!mgr.is_unlocked("asia_champions"));
    CHECK(mgr.is_unlocked("chapter_03"));
    CHECK(!mgr.is_unlocked("chapter_04"));
    CHECK(!mgr.is_unlocked("level_25"));
    CHECK(!mgr.is_unlocked("members_30"));

    // Team level and roster milestones come from the save only, at their exact thresholds.
    const std::string level_data = make_valid_ie3_save(1, 5, 1, 0, 50100, 24, 29);
    write_text(real_save, level_data);
    mgr.on_save_written(real_save, level_data.size());
    CHECK(mgr.is_unlocked("asia_champions"));
    CHECK(!mgr.is_unlocked("win_england"));
    CHECK(!mgr.is_unlocked("level_25"));
    CHECK(!mgr.is_unlocked("members_30"));
    const std::string level_data2 = make_valid_ie3_save(1, 5, 1, 0, 50200, 50, 50);
    write_text(real_save, level_data2);
    mgr.on_save_written(real_save, level_data2.size());
    CHECK(mgr.is_unlocked("level_25"));
    CHECK(mgr.is_unlocked("level_50"));
    CHECK(!mgr.is_unlocked("level_99"));
    CHECK(mgr.is_unlocked("members_30"));
    CHECK(mgr.is_unlocked("members_50"));
    CHECK(!mgr.is_unlocked("members_100"));
    const std::string level_data3 = make_valid_ie3_save(1, 5, 1, 0, 50200, 99, 100);
    write_text(real_save, level_data3);
    mgr.on_save_written(real_save, level_data3.size());
    CHECK(mgr.is_unlocked("level_99"));
    CHECK(mgr.is_unlocked("members_100"));

    // Writing a valid 4-CRC32 save under ina_main3bomb also confirms active story gameplay
    // and unlocks story_finished when chapter > 10.
    {
        AchievementsManager mgr2;
        CHECK(mgr2.load_definitions(catalogue));
        mgr2.load_state(tmp / "state2.json");
        mgr2.on_cro_loaded("ina_main3bomb");
        CHECK(mgr2.is_unlocked("first_launch"));
        CHECK(!mgr2.is_unlocked("kickoff_story"));
        CHECK(!mgr2.story_gameplay_active());
        const fs::path bomb_save = tmp / "ina3B_save.dat";
        const std::string cleared_data = make_valid_ie3_save(1, 11, 4, 2, 20000);
        write_text(bomb_save, cleared_data);
        mgr2.on_save_written(bomb_save, cleared_data.size());
        CHECK(mgr2.is_unlocked("first_save"));
        CHECK(mgr2.is_unlocked("kickoff_story"));
        CHECK(mgr2.is_unlocked("first_4v4_win"));
        CHECK(mgr2.is_unlocked("first_11v11_win"));
        CHECK(mgr2.is_unlocked("chapter_10"));
        for (const char *mid : {"win_australia", "asia_champions", "win_england", "win_usa", "win_italy",
                                "win_brazil"}) {
            CHECK(mgr2.is_unlocked(mid));
        }
        CHECK(mgr2.is_unlocked("story_finished"));
        CHECK(mgr2.story_gameplay_active());
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void test_live_ram_gating_and_chapter_progression() {
    using namespace frontend::ie3_save;
    const fs::path tmp = make_temp_dir("liveram");
#ifdef CLOCKWORK_SOURCE_DIR
    const fs::path catalogue = fs::path(CLOCKWORK_SOURCE_DIR) / "config" / "ie3_eur" / "achievements" / "achievements.json";
#else
    const fs::path catalogue = fs::path("config") / "ie3_eur" / "achievements" / "achievements.json";
#endif
    AchievementsManager mgr;
    CHECK(mgr.load_definitions(catalogue));
    mgr.load_state(tmp / "state.json");
    mgr.on_cro_loaded("ina_main3ogre");
    CHECK(mgr.unlocked_count() == 1); // first_launch only

    // 1) Title screen (scene_id == 1) and Logo (scene_id == 4) MUST NEVER unlock gameplay achievements
    //    even if CGameData/summary fields already contain high chapter/win counts!
    Ie3MemoryState title{};
    title.valid = true;
    title.scene_id = kSceneTitle;
    title.pending_scene_id = 0;
    title.live_chapter = 11;
    title.story_step = 99999;
    title.battles_4v4_won = 10;
    title.matches_11v11_won = 5;
    mgr.on_ie3_memory_state(title);
    CHECK(mgr.unlocked_count() == 1);
    CHECK(!mgr.is_unlocked("kickoff_story"));
    CHECK(!mgr.is_unlocked("first_4v4_win"));
    CHECK(!mgr.is_unlocked("chapter_02"));
    CHECK(!mgr.is_unlocked("story_finished"));
    CHECK(!mgr.story_gameplay_active());

    Ie3MemoryState logo = title;
    logo.scene_id = kSceneLogo;
    mgr.on_ie3_memory_state(logo);
    CHECK(mgr.unlocked_count() == 1);

    // 2) Scene transition (pending_scene_id != 0) MUST NOT unlock gameplay achievements.
    Ie3MemoryState transit = title;
    transit.scene_id = kSceneAdventure;
    transit.pending_scene_id = kScenePlay;
    mgr.on_ie3_memory_state(transit);
    CHECK(mgr.unlocked_count() == 1);

    // 3) Settled Adventure (scene_id == 3, pending == 0) in Prologue: unlocks kickoff_story only.
    Ie3MemoryState adv{};
    adv.valid = true;
    adv.scene_id = kSceneAdventure;
    adv.pending_scene_id = 0;
    adv.live_chapter = 1;
    adv.story_step = 10040;
    mgr.on_ie3_memory_state(adv);
    CHECK(mgr.is_unlocked("kickoff_story"));
    CHECK(mgr.story_gameplay_active());
    CHECK(!mgr.is_unlocked("first_4v4_win"));
    CHECK(!mgr.is_unlocked("chapter_02"));
    CHECK(mgr.unlocked_count() == 2);

    // 4) Chapter 1 after winning first 4v4 battle -> unlocks first_4v4_win.
    adv.story_step = 10400;
    adv.battles_4v4_won = 1;
    mgr.on_ie3_memory_state(adv);
    CHECK(mgr.is_unlocked("first_4v4_win"));
    CHECK(!mgr.is_unlocked("first_11v11_win"));
    CHECK(mgr.unlocked_count() == 3);

    // 5) Winning first 11v11 match and progressing through chapters 2..10.
    adv.matches_11v11_won = 1;
    adv.live_chapter = 2;
    mgr.on_ie3_memory_state(adv);
    CHECK(mgr.is_unlocked("first_11v11_win"));
    CHECK(mgr.is_unlocked("chapter_02"));
    CHECK(!mgr.is_unlocked("chapter_03"));

    // Live chapter changes, one at a time, fire each key story match with its chapter.
    struct ChapterStep {
        uint8_t chapter;
        const char *chapter_id;
        const char *match_id; // newly won key match, or nullptr
    };
    const ChapterStep kSteps[] = {
        {3, "chapter_03", "win_australia"}, {4, "chapter_04", nullptr},       {5, "chapter_05", "asia_champions"},
        {6, "chapter_06", "win_england"},   {7, "chapter_07", nullptr},       {8, "chapter_08", "win_usa"},
        {9, "chapter_09", "win_italy"},     {10, "chapter_10", "win_brazil"},
    };
    for (const ChapterStep &st : kSteps) {
        CHECK(!mgr.is_unlocked(st.chapter_id));
        if (st.match_id) CHECK(!mgr.is_unlocked(st.match_id));
        const int before = mgr.unlocked_count();
        adv.live_chapter = st.chapter;
        adv.story_step = static_cast<int32_t>(st.chapter) * 10000 + 100;
        mgr.on_ie3_memory_state(adv);
        CHECK(mgr.is_unlocked(st.chapter_id));
        if (st.match_id) CHECK(mgr.is_unlocked(st.match_id));
        CHECK(mgr.unlocked_count() == before + (st.match_id ? 2 : 1));
    }
    CHECK(!mgr.is_unlocked("level_25")); // save-only milestones never come from live RAM

    adv.live_chapter = 10;
    mgr.on_ie3_memory_state(adv);
    for (const char *cid : {"chapter_02", "chapter_03", "chapter_04", "chapter_05", "chapter_06",
                            "chapter_07", "chapter_08", "chapter_09", "chapter_10"}) {
        CHECK(mgr.is_unlocked(cid));
    }
    CHECK(!mgr.is_unlocked("story_finished"));

    // 6) Chapter > 10 (Post-game) unlocks story_finished.
    adv.live_chapter = 11;
    mgr.on_ie3_memory_state(adv);
    CHECK(mgr.is_unlocked("story_finished"));

    // 7) Returning to Title clears live story_gameplay_active flag cleanly.
    mgr.on_ie3_memory_state(title);
    CHECK(!mgr.story_gameplay_active());

    // 8) Credits / Endroll (scene_id == 6, pending == 0) unlocks story_finished directly on a fresh manager.
    {
        AchievementsManager mgr_credits;
        CHECK(mgr_credits.load_definitions(catalogue));
        mgr_credits.load_state(tmp / "state_credits.json");
        Ie3MemoryState credits{};
        credits.valid = true;
        credits.scene_id = kSceneEndroll;
        credits.pending_scene_id = 1; // pending -> gated
        mgr_credits.on_ie3_memory_state(credits);
        CHECK(!mgr_credits.is_unlocked("story_finished"));
        credits.pending_scene_id = 0; // settled -> unlocks!
        mgr_credits.on_ie3_memory_state(credits);
        CHECK(mgr_credits.is_unlocked("story_finished"));
    }

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void test_absent_and_malformed_files_are_safe() {
    const fs::path tmp = make_temp_dir("absent");
    AchievementsManager mgr;

    CHECK(!mgr.load_definitions(tmp / "does_not_exist.json"));
    CHECK(!mgr.has_definitions());
    CHECK(mgr.total_count() == 0);
    CHECK(mgr.unlocked_count() == 0);
    CHECK(mgr.snapshot("en", "Secret", "Hidden").empty());
    CHECK(!mgr.unlock("first_launch"));

    const fs::path bad_json = tmp / "broken.json";
    write_text(bad_json, "{not valid json");
    CHECK(!mgr.load_definitions(bad_json));
    CHECK(!mgr.has_definitions());

    // Definitions path discovery locates achievements.json in exe_dir/achievements or parent/achievements.
    const fs::path kit_root = tmp / "kit";
    fs::create_directories(kit_root / "bin");
    fs::create_directories(kit_root / "achievements");
    write_text(kit_root / "achievements" / "achievements.json", "{\"version\":1,\"achievements\":[]}");
    const fs::path found = find_definitions_path(kit_root / "bin", tmp / "empty_data");
    CHECK(found == kit_root / "achievements" / "achievements.json");
    // In the launcher's folder, "achievements" is Inazuma Eleven 2's: ours comes first.
    fs::create_directories(kit_root / "achievements-ie3");
    write_text(kit_root / "achievements-ie3" / "achievements.json", "{\"version\":1,\"achievements\":[]}");
    CHECK(find_definitions_path(kit_root, tmp / "empty_data") == kit_root / "achievements-ie3" / "achievements.json");

    std::error_code ec;
    fs::remove_all(tmp, ec);
}

void test_rl_session_serialization_and_noop() {
    // Wire serialization checks (Recomp Achievements SDK v1).
    const std::string hello = RlSessionClient::encode_hello("ie-recomp--ie3ogre", "Team Ogre Attacks!", "3ds");
    CHECK(hello == "{\"t\":\"hello\",\"sdk\":1,\"console\":\"3ds\",\"memory\":false,\"game\":\"ie-recomp--ie3ogre\",\"version\":\"Team Ogre Attacks!\"}\n");

    const std::string ev = RlSessionClient::encode_event("first_launch", 42, false);
    CHECK(ev == "{\"t\":\"event\",\"name\":\"first_launch\",\"frame\":42}\n");

    const std::string ev_old = RlSessionClient::encode_event("first_save", 0, true);
    CHECK(ev_old == "{\"t\":\"event\",\"name\":\"first_save\",\"earlier\":true,\"frame\":0}\n");

    const std::string pres = RlSessionClient::encode_presence("Story mode \"quoted\"\nline");
    CHECK(pres == "{\"t\":\"presence\",\"text\":\"Story mode \\\"quoted\\\"\\nline\"}\n");

    const std::string save_ld = RlSessionClient::encode_save_loaded(100);
    CHECK(save_ld == "{\"t\":\"save_loaded\",\"frame\":100}\n");

    const std::string cas = RlSessionClient::encode_casual("fast_forward");
    CHECK(cas == "{\"t\":\"casual\",\"reason\":\"fast_forward\"}\n");

    // UTF-8 safe truncation never cuts mid multi-byte codepoint ("é" = 2 bytes, "日" = 3 bytes).
    CHECK(RlSessionClient::utf8_truncate("aéb", 2) == "a");
    CHECK(RlSessionClient::utf8_truncate("aéb", 3) == "aé");
    CHECK(RlSessionClient::utf8_truncate("日本語", 4) == "日");
    CHECK(RlSessionClient::utf8_truncate("日本語", 6) == "日本");

    // Strictly silent no-op when neither RL_SESSION nor RL_ACH_TEST is set.
    set_env("RL_SESSION", nullptr);
    set_env("RL_ACH_TEST", nullptr);
    set_env("RL_ACH_TEST_LOG", nullptr);
    RlSessionClient noop_client;
    noop_client.set_info("ie-recomp--ie3ogre", "0.1.0");
    CHECK(!noop_client.init("3ds"));
    CHECK(!noop_client.active());
    CHECK(!noop_client.connected());
    CHECK(!noop_client.test_mode());
    noop_client.frame();
    noop_client.send_event("first_launch", false);
    noop_client.send_presence("Title screen");
    noop_client.shutdown(0);

#ifndef _WIN32
    // Live POSIX Unix-domain socket round-trip test verifying hello, event, and quiet reply.
    const fs::path sock_dir = make_temp_dir("rlsock");
    const std::string sock_path = (sock_dir / "rl.sock").string();
    const int listen_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(listen_fd >= 0);
    sockaddr_un sa{};
    sa.sun_family = AF_UNIX;
    CHECK(sock_path.size() < sizeof sa.sun_path);
    std::memcpy(sa.sun_path, sock_path.c_str(), sock_path.size() + 1);
    CHECK(::bind(listen_fd, reinterpret_cast<const sockaddr *>(&sa), sizeof sa) == 0);
    CHECK(::listen(listen_fd, 1) == 0);

    std::string received;
    std::thread server([&] {
        const int cfd = ::accept(listen_fd, nullptr, nullptr);
        if (cfd < 0) return;
        const char *quiet_msg = "{\"t\":\"quiet\"}\n";
        (void)!::send(cfd, quiet_msg, std::strlen(quiet_msg), 0);
        char buf[1024];
        for (;;) {
            const ssize_t n = ::recv(cfd, buf, sizeof buf, 0);
            if (n <= 0) break;
            received.append(buf, static_cast<size_t>(n));
        }
        ::close(cfd);
    });

    RlSessionClient client;
    client.set_info("ie-recomp--ie3ogre", "0.1.0");
    client.set_session(sock_path);
    CHECK(client.init("3ds"));
    CHECK(client.active());
    CHECK(client.connected());
    client.send_event("first_launch", false);
    for (int i = 0; i < 40 && !client.quiet_toasts(); ++i) {
        client.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(client.quiet_toasts());
    client.shutdown(100);
    server.join();
    ::close(listen_fd);

    CHECK(received.find("\"t\":\"hello\"") != std::string::npos);
    CHECK(received.find("\"console\":\"3ds\"") != std::string::npos);
    CHECK(received.find("\"t\":\"event\",\"name\":\"first_launch\"") != std::string::npos);

    std::error_code ec;
    fs::remove_all(sock_dir, ec);

    // M3: Non-blocking POSIX TCP round-trip (tcp:<port>:<key>) + closed-port fast return.
    {
        const int tcp_listen = ::socket(AF_INET, SOCK_STREAM, 0);
        CHECK(tcp_listen >= 0);
        sockaddr_in sin{};
        sin.sin_family = AF_INET;
        sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sin.sin_port = 0; // ephemeral port
        CHECK(::bind(tcp_listen, reinterpret_cast<const sockaddr *>(&sin), sizeof sin) == 0);
        socklen_t slen = sizeof sin;
        CHECK(::getsockname(tcp_listen, reinterpret_cast<sockaddr *>(&sin), &slen) == 0);
        const uint16_t port = ntohs(sin.sin_port);
        CHECK(port > 0);
        CHECK(::listen(tcp_listen, 1) == 0);

        std::string tcp_received;
        std::thread tcp_server([&] {
            const int cfd = ::accept(tcp_listen, nullptr, nullptr);
            if (cfd < 0) return;
            const char *quiet_msg = "{\"t\":\"quiet\"}\n";
            (void)!::send(cfd, quiet_msg, std::strlen(quiet_msg), 0);
            char buf[1024];
            for (;;) {
                const ssize_t n = ::recv(cfd, buf, sizeof buf, 0);
                if (n <= 0) break;
                tcp_received.append(buf, static_cast<size_t>(n));
            }
            ::close(cfd);
        });

        RlSessionClient tcp_client;
        tcp_client.set_info("ie-recomp--ie3ogre", "0.1.0");
        tcp_client.set_session("tcp:" + std::to_string(port) + ":secretkey123");
        CHECK(tcp_client.init("3ds"));
        CHECK(tcp_client.connected());
        tcp_client.send_event("first_save", false);
        for (int i = 0; i < 40 && !tcp_client.quiet_toasts(); ++i) {
            tcp_client.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(tcp_client.quiet_toasts());
        tcp_client.shutdown(100);
        tcp_server.join();
        ::close(tcp_listen);

        CHECK(tcp_received.rfind("secretkey123\n", 0) == 0);
        CHECK(tcp_received.find("\"t\":\"hello\"") != std::string::npos);
        CHECK(tcp_received.find("\"t\":\"event\",\"name\":\"first_save\"") != std::string::npos);

        // Now connect to the closed port: non-blocking connect must return false quickly (<< 500 ms)
        // while keeping the client active for background retries.
        const auto t0 = std::chrono::steady_clock::now();
        RlSessionClient dead_client;
        dead_client.set_info("ie-recomp--ie3ogre", "0.1.0");
        dead_client.set_session("tcp:" + std::to_string(port) + ":deadkey");
        CHECK(!dead_client.init("3ds"));
        CHECK(dead_client.active());
        CHECK(!dead_client.connected());
        dead_client.frame();
        dead_client.shutdown(0);
        const auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        CHECK(elapsed_ms < 500);
    }
#endif
}

void test_recomp_tile_slug() {
    using frontend::ie_recomp_tile_slug;
    using frontend::ie_stem;

    // All 6 EU IE3 program IDs map to the 3 canonical Recomp Achievements Hub tile slugs.
    CHECK(std::strcmp(ie_recomp_tile_slug(0x00040000000F7F00ull), "ie3ogre") == 0);  // AXGP
    CHECK(std::strcmp(ie_recomp_tile_slug(0x00040000000F8000ull), "ie3ogre") == 0);  // AXGZ
    CHECK(std::strcmp(ie_recomp_tile_slug(0x00040000000F7B00ull), "ie3bomb") == 0);  // AXBP
    CHECK(std::strcmp(ie_recomp_tile_slug(0x00040000000F7C00ull), "ie3bomb") == 0);  // AXBZ
    CHECK(std::strcmp(ie_recomp_tile_slug(0x00040000000F7D00ull), "ie3spark") == 0); // AXSP
    CHECK(std::strcmp(ie_recomp_tile_slug(0x00040000000F7E00ull), "ie3spark") == 0); // AXSZ
    // GO has its own settings/save stems, but no IE3 achievements catalogue or hub tile.
    CHECK(ie_recomp_tile_slug(0x0004000000112F00ull) == nullptr);
    CHECK(ie_recomp_tile_slug(0x0004000000113000ull) == nullptr);
    CHECK(std::strcmp(ie_stem(0x0004000000112F00ull), "iegolight") == 0);
    CHECK(std::strcmp(ie_stem(0x0004000000113000ull), "iegoshadow") == 0);
    CHECK(ie_recomp_tile_slug(0ull) == nullptr);
    CHECK(ie_recomp_tile_slug(0x0004000000123400ull) == nullptr);

    // ie_stem stays unchanged so local .ini and saves/<stem>/ folders remain separated for ES/IT dumps.
    CHECK(std::strcmp(ie_stem(0x00040000000F7F00ull), "ie3ogre") == 0);
    CHECK(std::strcmp(ie_stem(0x00040000000F8000ull), "ie3ogre-esit") == 0);
    CHECK(std::strcmp(ie_stem(0x00040000000F7B00ull), "ie3bomb") == 0);
    CHECK(std::strcmp(ie_stem(0x00040000000F7C00ull), "ie3bomb-esit") == 0);
    CHECK(std::strcmp(ie_stem(0x00040000000F7D00ull), "ie3spark") == 0);
    CHECK(std::strcmp(ie_stem(0x00040000000F7E00ull), "ie3spark-esit") == 0);
    CHECK(ie_stem(0ull) == nullptr);
}

void test_rl_ach_test_mode() {
    const fs::path tmp = make_temp_dir("rltest");
#ifdef CLOCKWORK_SOURCE_DIR
    const fs::path list_path = fs::path(CLOCKWORK_SOURCE_DIR) / "docs" / "recomp-achievements" / "ie3ogre.json";
    const fs::path catalogue = fs::path(CLOCKWORK_SOURCE_DIR) / "config" / "ie3_eur" / "achievements" / "achievements.json";
#else
    const fs::path list_path = fs::path("docs") / "recomp-achievements" / "ie3ogre.json";
    const fs::path catalogue = fs::path("config") / "ie3_eur" / "achievements" / "achievements.json";
#endif

    // 1. RL_ACH_TEST pointing to real generated SPEC v1 list: known events, earlier events,
    //    unknown event flagged with PROBLEM, save_loaded, casual deduplication, and rich presence.
    {
        const fs::path log_path = tmp / "rl_test_list.log";
        const std::string list_str = list_path.string();
        const std::string log_str = log_path.string();
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", list_str.c_str());
        set_env("RL_ACH_TEST_LOG", log_str.c_str());

        RlSessionClient client;
        client.set_info("ie-recomp--ie3ogre", "0.1.0");
        CHECK(!client.init("3ds"));
        CHECK(client.active());
        CHECK(client.test_mode());
        CHECK(!client.connected());

        client.send_save_loaded();
        client.send_event("first_launch", true);
        client.send_event("story_finished", false);
        client.send_event("unknown_event_id", false);
        client.send_casual("save_state");
        client.send_casual("save_state"); // deduplicated
        client.send_casual("debug");
        client.send_presence("Chapter 2 · Inazuma Town");
        client.send_presence("Chapter 2 · Inazuma Town"); // deduplicated
        std::string long_utf8(254, 'a');
        long_utf8 += "\xC3\xA9"; // 2-byte 'é' spanning byte 255 boundary
        client.send_presence(long_utf8);
        client.shutdown(0);
        CHECK(!client.test_mode());
        CHECK(!client.active());

        const std::string log = read_text(log_path);
        CHECK(log.find("Test Mode: no launcher") != std::string::npos);
        CHECK(log.find("console \"3ds\"") != std::string::npos);
        CHECK(log.find("List: 32 achievements, memory rules running: 0, leaderboards: 0") != std::string::npos);
        CHECK(log.find("Save loaded: unlocks in the next few seconds count as Casual") != std::string::npos);
        CHECK(log.find("Unlocked #1 \"First Kickoff\" from event \"first_launch\" (already had it: kept, never Ranked)") !=
              std::string::npos);
        CHECK(log.find("Unlocked #21 \"Story Complete\" from event \"story_finished\"\n") != std::string::npos);
        CHECK(log.find("PROBLEM: event \"unknown_event_id\" isn't on your list") != std::string::npos);
        const size_t first_casual = log.find("From now on unlocks count as Casual (save_state)");
        CHECK(first_casual != std::string::npos);
        CHECK(log.find("From now on unlocks count as Casual (save_state)", first_casual + 1) == std::string::npos);
        CHECK(log.find("From now on unlocks count as Casual (debug)") != std::string::npos);
        const size_t first_presence = log.find("Now playing: Chapter 2 · Inazuma Town");
        CHECK(first_presence != std::string::npos);
        CHECK(log.find("Now playing: Chapter 2 · Inazuma Town", first_presence + 1) == std::string::npos);
        CHECK(log.find("Now playing: " + std::string(254, 'a') + "\n") != std::string::npos);
        CHECK(log.find("Test Mode: game closed") != std::string::npos);
    }

    // 2. End-to-end through AchievementsManager with RL_ACH_TEST active (prior unlock + live unlock).
    {
        const fs::path log_path = tmp / "rl_test_mgr.log";
        const fs::path state_path = tmp / "mgr_state.json";
        const std::string list_str = list_path.string();
        const std::string log_str = log_path.string();
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", list_str.c_str());
        set_env("RL_ACH_TEST_LOG", log_str.c_str());

        AchievementsManager mgr;
        CHECK(mgr.load_definitions(catalogue));
        mgr.load_state(state_path);
        CHECK(mgr.unlock("first_launch")); // pre-existing before init_rl_session
        mgr.set_rl_info("ie-recomp--ie3ogre", "0.1.0");
        CHECK(!mgr.init_rl_session());
        CHECK(mgr.rl_test_mode());
        mgr.notify_rl_save_loaded();
        CHECK(mgr.unlock("first_save"));
        mgr.notify_rl_casual("save_state");
        mgr.set_rl_presence("Title screen");
        mgr.shutdown();

        const std::string log = read_text(log_path);
        CHECK(log.find("Unlocked #1 \"First Kickoff\" from event \"first_launch\" (already had it: kept, never Ranked)") !=
              std::string::npos);
        CHECK(log.find("Unlocked #3 \"First Save\" from event \"first_save\"\n") != std::string::npos);
        CHECK(log.find("Save loaded: unlocks in the next few seconds count as Casual") != std::string::npos);
        CHECK(log.find("From now on unlocks count as Casual (save_state)") != std::string::npos);
        CHECK(log.find("Now playing: Title screen") != std::string::npos);
        CHECK(log.find("PROBLEM:") == std::string::npos);
    }

    // 3. RL_ACH_TEST=1 logs raw events with no PROBLEM; bad list path flags PROBLEM; RL_ACH_TEST=0 stays idle.
    {
        const fs::path log_path = tmp / "rl_test_raw.log";
        const std::string log_str = log_path.string();
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", "1");
        set_env("RL_ACH_TEST_LOG", log_str.c_str());
        RlSessionClient client;
        CHECK(!client.init("3ds"));
        CHECK(client.test_mode());
        client.send_event("first_save", false);
        client.shutdown(0);
        const std::string log = read_text(log_path);
        CHECK(log.find("Event \"first_save\"") != std::string::npos);
        CHECK(log.find("PROBLEM:") == std::string::npos);
    }
    {
        const fs::path log_path = tmp / "rl_test_bad.log";
        const std::string bad_list = (tmp / "does_not_exist.json").string();
        const std::string log_str = log_path.string();
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", bad_list.c_str());
        set_env("RL_ACH_TEST_LOG", log_str.c_str());
        RlSessionClient client;
        CHECK(!client.init("3ds"));
        CHECK(client.test_mode());
        client.shutdown(0);
        const std::string log = read_text(log_path);
        CHECK(log.find("PROBLEM: could not read the list") != std::string::npos);
    }
    {
        set_env("RL_SESSION", nullptr);
        set_env("RL_ACH_TEST", "0");
        set_env("RL_ACH_TEST_LOG", nullptr);
        RlSessionClient client;
        CHECK(!client.init("3ds"));
        CHECK(!client.test_mode());
        CHECK(!client.active());
        client.shutdown(0);
    }

    set_env("RL_ACH_TEST", nullptr);
    set_env("RL_ACH_TEST_LOG", nullptr);
    std::error_code ec;
    fs::remove_all(tmp, ec);
}

} // namespace

int main() {
    test_real_ie3_catalogue_and_six_languages();
    test_persistence_roundtrip_idempotency_and_popups();
    test_secret_masking_and_ordering();
    test_ie3_runtime_hooks();
    test_live_ram_gating_and_chapter_progression();
    test_absent_and_malformed_files_are_safe();
    test_rl_session_serialization_and_noop();
    test_recomp_tile_slug();
    test_rl_ach_test_mode();
    std::printf("test_achievements: all checks passed\n");
    return 0;
}
