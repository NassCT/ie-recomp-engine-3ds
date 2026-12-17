// Standalone Release-active unit tests for the IE3 3DS achievements engine, atomic JSON
// persistence, 6-language localization, secret masking, IE3 runtime hooks, and RL_SESSION
// serialization/transport.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "frontend/achievements.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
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
    CHECK(mgr.total_count() == 8);
    CHECK(mgr.unlocked_count() == 0);
    CHECK(mgr.total_points() == 100);
    CHECK(mgr.unlocked_points() == 0);

    const std::vector<AchievementDef> defs = mgr.definitions();
    CHECK(defs.size() == 8);
    const char *const kExpectedIds[8] = {
        "first_launch",
        "kickoff_story",
        "first_save",
        "widescreen_match",
        "second_window_pro",
        "speed_runner",
        "photographer",
        "benchmarker",
    };
    for (size_t i = 0; i < 8; ++i) {
        CHECK(defs[i].id == kExpectedIds[i]);
        CHECK(defs[i].points > 0);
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

    CHECK(is_ie3_save_filename("ina3_save.dat"));
    CHECK(is_ie3_save_filename("ina3ogre_save.dat"));
    CHECK(is_ie3_save_filename("INA3BOMB_SAVE.DAT"));
    CHECK(is_ie3_save_filename("ina3spark_save.dat"));
    CHECK(!is_ie3_save_filename("save.dat"));
    CHECK(!is_ie3_save_filename("ina3_save.bak"));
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

    mgr.on_cro_loaded("STATIC");
    CHECK(mgr.unlocked_count() == 0);
    mgr.on_cro_loaded("ina_menu");
    CHECK(mgr.is_unlocked("first_launch"));
    CHECK(!mgr.is_unlocked("kickoff_story"));
    mgr.on_cro_loaded("ina_main3ogre");
    CHECK(mgr.is_unlocked("kickoff_story"));

    // Empty write or unrelated file does not unlock first_save.
    mgr.on_save_written(tmp / "ina3ogre_save.dat", 0);
    mgr.on_save_written(tmp / "settings.ini", 128);
    CHECK(!mgr.is_unlocked("first_save"));
    mgr.on_save_written(tmp / "ina3ogre_save.dat", 4096);
    CHECK(mgr.is_unlocked("first_save"));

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

    // Strictly silent no-op when RL_SESSION is unset/empty.
    RlSessionClient noop_client;
    noop_client.set_info("ie-recomp--ie3ogre", "0.1.0");
    if (!std::getenv("RL_SESSION") || !*std::getenv("RL_SESSION")) {
        CHECK(!noop_client.init("3ds"));
        CHECK(!noop_client.active());
        CHECK(!noop_client.connected());
        noop_client.frame();
        noop_client.send_event("first_launch", false);
        noop_client.send_presence("Title screen");
        noop_client.shutdown(0);
    }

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
#endif
}

} // namespace

int main() {
    test_real_ie3_catalogue_and_six_languages();
    test_persistence_roundtrip_idempotency_and_popups();
    test_secret_masking_and_ordering();
    test_ie3_runtime_hooks();
    test_absent_and_malformed_files_are_safe();
    test_rl_session_serialization_and_noop();
    std::printf("test_achievements: all checks passed\n");
    return 0;
}
