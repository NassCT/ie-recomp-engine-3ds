// Standalone Release-active unit tests for IE3 Discord Rich Presence (3DS-60 / 3DS-31):
// - Always-on Discord RPC policy: verifies discord.cpp/discord.h contain no disable option and no
//   fake party/secrets/join fields;
// - Real IE3 CRO module lifecycle integration (ina_menu -> ina_main3ogre -> ina_menu via cro.cpp);
// - Full 4-language (EN/FR/IT/JA) localized place & state payloads via ui::L(...);
// - UTF-8 safe field clipping and JSON escaping hygiene.

#include "frontend/discord.h"
#include "frontend/ui/ui_lang.h"
#include "game_code.h"
#include "hle/cro.h"
#include "memory.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace cro {
void reset_for_test();
} // namespace cro

namespace game_code {
const RecompModule *cro_modules() { return nullptr; }
size_t cro_module_count() { return 0; }
} // namespace game_code

namespace {

bool is_valid_utf8(const std::string &s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t need = 0;
        if (c < 0x80) need = 0;
        else if ((c & 0xE0) == 0xC0) need = 1;
        else if ((c & 0xF0) == 0xE0) need = 2;
        else if ((c & 0xF8) == 0xF0) need = 3;
        else return false;
        if (i + need >= s.size()) return false;
        for (size_t k = 1; k <= need; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += need + 1;
    }
    return true;
}

std::string read_file_text(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    CHECK(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Strips // and /* */ comments while preserving string literals.
std::string strip_c_comments(const std::string &src) {
    std::string out;
    out.reserve(src.size());
    const size_t n = src.size();
    size_t i = 0;
    while (i < n) {
        if (src[i] == '"') {
            out.push_back(src[i++]);
            while (i < n) {
                out.push_back(src[i]);
                if (src[i] == '\\' && i + 1 < n) {
                    out.push_back(src[i + 1]);
                    i += 2;
                    continue;
                }
                if (src[i] == '"') {
                    ++i;
                    break;
                }
                ++i;
            }
        } else if (src[i] == '\'' && i + 1 < n) {
            out.push_back(src[i++]);
            while (i < n) {
                out.push_back(src[i]);
                if (src[i] == '\\' && i + 1 < n) {
                    out.push_back(src[i + 1]);
                    i += 2;
                    continue;
                }
                if (src[i] == '\'') {
                    ++i;
                    break;
                }
                ++i;
            }
        } else if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') ++i;
        } else if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            if (i + 1 < n) i += 2;
        } else {
            out.push_back(src[i++]);
        }
    }
    return out;
}

void build_minimal_cro_image(uint32_t buf, const char *magic, const char *mod_name) {
    constexpr uint32_t CRO_SIZE = 0x1000u;
    std::memset(mem::ptr(buf), 0, CRO_SIZE);
    std::memcpy(mem::ptr(buf + 0x080), magic, 4);
    mem::write32(buf + 0x0B0, 0x200); // CODE_OFFSET
    mem::write32(buf + 0x0B4, 0x100); // CODE_SIZE
    mem::write32(buf + 0x0C0, 0x300); // MODULE_NAME
    std::memcpy(mem::ptr(buf + 0x300), mod_name, std::strlen(mod_name) + 1);
    mem::write32(buf + 0x0C8, 0x340); // SEGMENT_TABLE (1 CODE segment)
    mem::write32(buf + 0x0CC, 1);
    mem::write32(buf + 0x340, 0x200);
    mem::write32(buf + 0x344, 0x100);
    mem::write32(buf + 0x348, 0);
}

} // namespace

static void test_cro_module_key_mapping_and_four_languages() {
    using namespace frontend;

    // Empty / non-IE3 modules never invent a fake place.
    CHECK(discord::place_key_for_cro_modules({}) == nullptr);
    CHECK(discord::place_key_for_cro_modules({"static"}) == nullptr);
    CHECK(discord::place_key_for_cro_modules({"other_mod", "helper"}) == nullptr);

    // IE3 menu module -> "Title screen".
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_menu"}), "Title screen") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"INA_MENU"}), "Title screen") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_menu3ogre"}), "Title screen") == 0);

    // IE3 main modules stay "Title screen" until real gameplay starts (1.7.c-29: IE3 unloads
    // ina_menu and loads ina_main3ogre BEFORE the title screen is even shown!).
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3ogre"}), "Title screen") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3bomb"}), "Title screen") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3spark"}), "Title screen") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"INA_MAIN3OGRE"}), "Title screen") == 0);

    // Once active gameplay is confirmed (bottom 3D / real save), ina_main* -> "Story mode".
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3ogre"}, true), "Story mode") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3bomb"}, true), "Story mode") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3spark"}, true), "Story mode") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"INA_MAIN3OGRE"}, true), "Story mode") == 0);

    // ina_menu remains "Title screen" even if gameplay_active is passed as true.
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_menu"}, true), "Title screen") == 0);

    // Overlap precedence: ina_main* wins over ina_menu once gameplay is active.
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_menu", "ina_main3ogre"}, false), "Title screen") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_menu", "ina_main3ogre"}, true), "Story mode") == 0);
    CHECK(std::strcmp(discord::place_key_for_cro_modules({"ina_main3ogre", "ina_menu"}, true), "Story mode") == 0);

    // Verify all 6 UI languages (EN, FR, IT, JA, ES, DE) for both CRO states and Playing/Paused states.
    struct LangExpect {
        const char *code;
        const char *title_screen;
        const char *story_mode;
        const char *playing;
        const char *paused;
    };
    const LangExpect langs[] = {
        {"en", "Title screen", "Story mode", "Playing", "Paused"},
        {"fr", "Écran titre", "En mode histoire", "En jeu", "En pause"},
        {"it", "Schermata del titolo", "In modalità storia", "In gioco", "In pausa"},
        {"ja", "タイトル画面", "ストーリーモード", "プレイ中", "一時停止中"},
        {"es", "Pantalla de título", "Modo historia", "Jugando", "En pausa"},
        {"de", "Titelbildschirm", "Story-Modus", "Im Spiel", "Pausiert"},
    };

    for (const LangExpect &le : langs) {
        ui::set_language_code(le.code);
        CHECK(discord::place_for_cro_modules({}).empty());
        CHECK(discord::place_for_cro_modules({"static"}).empty());
        CHECK(discord::place_for_cro_modules({"ina_menu"}) == le.title_screen);
        CHECK(discord::place_for_cro_modules({"ina_main3ogre"}, false) == le.title_screen);
        CHECK(discord::place_for_cro_modules({"ina_main3ogre"}, true) == le.story_mode);

        const std::string title_json = discord::build_localized_activity(
            "Inazuma Eleven 3 - Team Ogre Attacks!", "Team Ogre Attacks!",
            discord::place_for_cro_modules({"ina_main3ogre"}, false), false, 1700000100, 1234, 1);
        CHECK(is_valid_utf8(title_json));
        CHECK(title_json.find(std::string("\"details\":\"Inazuma Eleven 3 - Team Ogre Attacks! · ") +
                              le.title_screen + "\"") != std::string::npos);
        CHECK(title_json.find(std::string("\"state\":\"") + le.playing + "\"") != std::string::npos);
        CHECK(title_json.find("\"party\"") == std::string::npos);
        CHECK(title_json.find("\"secrets\"") == std::string::npos);
        CHECK(title_json.find("\"join\"") == std::string::npos);
        CHECK(title_json.find("\"buttons\"") == std::string::npos);

        const std::string story_paused_json = discord::build_localized_activity(
            "Inazuma Eleven 3 - Team Ogre Attacks!", "Team Ogre Attacks!",
            discord::place_for_cro_modules({"ina_main3ogre"}, true), true, 1700000100, 1234, 2);
        CHECK(is_valid_utf8(story_paused_json));
        CHECK(story_paused_json.find(std::string("\"details\":\"Inazuma Eleven 3 - Team Ogre Attacks! · ") +
                                     le.story_mode + "\"") != std::string::npos);
        CHECK(story_paused_json.find(std::string("\"state\":\"") + le.paused + "\"") != std::string::npos);
        CHECK(story_paused_json.find("\"party\"") == std::string::npos);
        CHECK(story_paused_json.find("\"secrets\"") == std::string::npos);
        CHECK(story_paused_json.find("\"join\"") == std::string::npos);
    }

    ui::set_language_code("en");
}

static void test_live_cro_lifecycle_drives_ie3_presence() {
    using namespace frontend;
    cro::reset_for_test();

    constexpr uint32_t CRS_BUF = 0x08700000u;
    constexpr uint32_t MENU_BUF = 0x08710000u;
    constexpr uint32_t MENU_RUN = 0x08720000u;
    constexpr uint32_t MAIN_BUF = 0x08730000u;
    constexpr uint32_t MAIN_RUN = 0x08740000u;
    constexpr uint32_t CRO_SIZE = 0x1000u;

    for (uint32_t p : {CRS_BUF, MENU_BUF, MAIN_BUF}) mem::commit(p, mem::PAGE);

    uint64_t g0 = cro::module_generation();
    CHECK(cro::loaded_modules().empty());

    // 1) Static CRS initializes: dynamic module list remains empty -> no fake place.
    build_minimal_cro_image(CRS_BUF, "CRS0", "static");
    CHECK(cro::initialize(CRS_BUF, CRO_SIZE, CRS_BUF) == 0);
    uint64_t g1 = cro::module_generation();
    CHECK(g1 > g0);
    CHECK(cro::loaded_modules().empty());
    ui::set_language_code("fr");
    CHECK(discord::place_for_cro_modules(cro::loaded_modules()).empty());

    // 2) IE3 loads ina_menu (auto_link=false) + explicit LinkCRO -> "Écran titre".
    build_minimal_cro_image(MENU_BUF, "CRO0", "ina_menu");
    uint32_t fixed = 0;
    CHECK(cro::load(MENU_BUF, MENU_RUN, CRO_SIZE, 0, 0, 0, 0, false, 1, &fixed) == 0);
    uint64_t g2 = cro::module_generation();
    CHECK(g2 > g1);
    CHECK(cro::link(MENU_RUN) == 0);
    uint64_t g3 = cro::module_generation();
    CHECK(g3 > g2);
    CHECK(cro::loaded_modules() == std::vector<std::string>{"ina_menu"});
    CHECK(discord::place_for_cro_modules(cro::loaded_modules()) == "Écran titre");

    // 3) Unlink ina_menu -> no active dynamic module; re-link -> back to "Écran titre".
    CHECK(cro::unlink(MENU_RUN) == 0);
    uint64_t g4 = cro::module_generation();
    CHECK(g4 > g3);
    CHECK(cro::loaded_modules().empty());
    CHECK(discord::place_for_cro_modules(cro::loaded_modules()).empty());
    CHECK(cro::link(MENU_RUN) == 0);
    CHECK(discord::place_for_cro_modules(cro::loaded_modules()) == "Écran titre");

    // 4) Unload ina_menu, load ina_main3ogre + LinkCRO: stays "Écran titre" on the title screen
    //    (1.7.c-29) and switches to "En mode histoire" once active gameplay is confirmed.
    CHECK(cro::unload(MENU_RUN) == 0);
    CHECK(cro::loaded_modules().empty());
    build_minimal_cro_image(MAIN_BUF, "CRO0", "ina_main3ogre");
    CHECK(cro::load(MAIN_BUF, MAIN_RUN, CRO_SIZE, 0, 0, 0, 0, false, 1, &fixed) == 0);
    CHECK(cro::link(MAIN_RUN) == 0);
    CHECK(cro::loaded_modules() == std::vector<std::string>{"ina_main3ogre"});
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), false) == "Écran titre");
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), true) == "En mode histoire");

    // Switching language to Japanese, Spanish, or German updates the place immediately.
    ui::set_language_code("ja");
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), false) == "タイトル画面");
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), true) == "ストーリーモード");
    ui::set_language_code("es");
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), true) == "Modo historia");
    ui::set_language_code("de");
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), true) == "Story-Modus");

    // 5) Unload ina_main3ogre -> empty place again.
    CHECK(cro::unload(MAIN_RUN) == 0);
    CHECK(cro::loaded_modules().empty());
    CHECK(discord::place_for_cro_modules(cro::loaded_modules(), true).empty());

    cro::reset_for_test();
    for (uint32_t p : {CRS_BUF, MENU_BUF, MAIN_BUF}) mem::decommit(p, mem::PAGE);
    ui::set_language_code("en");
}

static void test_pre_start_mutations_are_safe() {
    using namespace frontend;
    // Before discord::start() is called, mutators must be safe no-ops without crashing.
    discord::set_paused(true);
    discord::set_place("Title screen");
    discord::refresh_language();
    discord::set_place("");
    discord::set_paused(false);
}

static void test_source_policy_always_on_and_no_party_secrets() {
#ifdef CLOCKWORK_SOURCE_DIR
    const std::filesystem::path root(CLOCKWORK_SOURCE_DIR);
    const std::string discord_cpp = strip_c_comments(read_file_text(root / "runtime/src/frontend/discord.cpp"));
    const std::string discord_h = strip_c_comments(read_file_text(root / "runtime/src/frontend/discord.h"));
    const std::string sdl_cpp = strip_c_comments(read_file_text(root / "runtime/src/frontend/sdl.cpp"));

    // No disable option or toggle anywhere in discord.cpp / discord.h (AGENTS.md § 6).
    for (const char *forbidden :
         {"discord_presence", "discord_enabled", "disable_discord", "set_enabled", "NTR_NO_DISCORD",
          "enabled = false"}) {
        CHECK(discord_cpp.find(forbidden) == std::string::npos);
        CHECK(discord_h.find(forbidden) == std::string::npos);
    }

    // No fake party / secrets / join fields anywhere in discord.cpp / discord.h (3DS-31).
    for (const char *forbidden : {"\"party\"", "\"secrets\"", "\"join\"", "secrets.join"}) {
        CHECK(discord_cpp.find(forbidden) == std::string::npos);
        CHECK(discord_h.find(forbidden) == std::string::npos);
    }

    // All IE3 Discord presence labels go through ui::L(...) for 4-language coverage.
    CHECK(discord_cpp.find("ui::L(\"Story mode\")") != std::string::npos);
    CHECK(discord_cpp.find("ui::L(\"Title screen\")") != std::string::npos);
    CHECK(discord_cpp.find("ui::L(\"Playing\")") != std::string::npos);
    CHECK(discord_cpp.find("ui::L(\"Paused\")") != std::string::npos);

    // sdl.cpp starts Discord unconditionally and drives discord::set_place from cro::loaded_modules().
    CHECK(sdl_cpp.find("discord::start(") != std::string::npos);
    CHECK(sdl_cpp.find("discord::set_place(") != std::string::npos);
    CHECK(sdl_cpp.find("cro::loaded_modules()") != std::string::npos);
    CHECK(sdl_cpp.find("cro::module_generation()") != std::string::npos);
#endif
}

static void test_rich_ie3_rpc_six_languages_and_live_ram() {
    using namespace frontend;
    using namespace frontend::ie3_save;

    const std::vector<std::string> main_mods = {"ina_main3ogre"};

    struct RichLangExpect {
        const char *code;
        const char *title_screen;
        const char *prologue_loc;
        const char *chapter1_loc;
        const char *battle4_opp;
        const char *battle4_plain;
        const char *match_opp;
        const char *match_plain;
        const char *post_game;
        const char *credits;
        const char *story_mode;
    };
    const RichLangExpect langs[] = {
        {"en", "Title screen", "Prologue · Future - Street", "Chapter 1 · Shopping Area",
         "4v4 Battle vs Runners (1-0)", "4v4 Battle (1-0)", "Match vs Inazuma Japan (2-1)", "Match (2-1)",
         "Post-game", "Credits", "Story mode"},
        {"fr", "Écran titre", "Prologue · Future - Street", "Chapitre 1 · Shopping Area",
         "Défi 4v4 contre Runners (1-0)", "Défi 4v4 (1-0)", "Match contre Inazuma Japan (2-1)", "Match (2-1)",
         "Après-jeu", "Générique", "En mode histoire"},
        {"it", "Schermata del titolo", "Prologo · Future - Street", "Capitolo 1 · Shopping Area",
         "Sfida 4v4 contro Runners (1-0)", "Sfida 4v4 (1-0)", "Partita contro Inazuma Japan (2-1)", "Partita (2-1)",
         "Post-storia", "Titoli di coda", "In modalità storia"},
        {"ja", "タイトル画面", "プロローグ · Future - Street", "第1章 · Shopping Area",
         "4対4バトル vs Runners（1-0）", "4対4バトル（1-0）", "試合 vs Inazuma Japan（2-1）", "試合（2-1）",
         "クリア後", "スタッフロール", "ストーリーモード"},
        {"es", "Pantalla de título", "Prólogo · Future - Street", "Capítulo 1 · Shopping Area",
         "Duelo 4v4 contra Runners (1-0)", "Duelo 4v4 (1-0)", "Partido contra Inazuma Japan (2-1)", "Partido (2-1)",
         "Posjuego", "Créditos", "Modo historia"},
        {"de", "Titelbildschirm", "Prolog · Future - Street", "Kapitel 1 · Shopping Area",
         "4v4-Duell gegen Runners (1-0)", "4v4-Duell (1-0)", "Spiel gegen Inazuma Japan (2-1)", "Spiel (2-1)",
         "Post-Game", "Abspann", "Story-Modus"},
    };

    Ie3MemoryState st_title{};
    st_title.valid = true;
    st_title.scene_id = kSceneTitle;

    Ie3MemoryState st_logo = st_title;
    st_logo.scene_id = kSceneLogo;

    Ie3MemoryState st_prologue{};
    st_prologue.valid = true;
    st_prologue.scene_id = kSceneAdventure;
    st_prologue.live_chapter = 1;
    st_prologue.story_step = 10040;
    st_prologue.location_name = "Future - Street";

    Ie3MemoryState st_ch1{};
    st_ch1.valid = true;
    st_ch1.scene_id = kSceneAdventure;
    st_ch1.live_chapter = 1;
    st_ch1.story_step = 10400;
    st_ch1.location_name = "Shopping Area";

    Ie3MemoryState st_4v4{};
    st_4v4.valid = true;
    st_4v4.scene_id = kScenePlay;
    st_4v4.is_4v4 = true;
    st_4v4.opponent_team_name = "Runners";
    st_4v4.home_score = 1;
    st_4v4.away_score = 0;

    Ie3MemoryState st_4v4_no_opp = st_4v4;
    st_4v4_no_opp.opponent_team_name.clear();

    Ie3MemoryState st_match{};
    st_match.valid = true;
    st_match.scene_id = kScenePlay;
    st_match.is_4v4 = false;
    st_match.opponent_team_name = "Inazuma Japan";
    st_match.home_score = 2;
    st_match.away_score = 1;

    Ie3MemoryState st_match_no_opp = st_match;
    st_match_no_opp.opponent_team_name.clear();

    Ie3MemoryState st_post{};
    st_post.valid = true;
    st_post.scene_id = kSceneAdventure;
    st_post.live_chapter = 11;
    st_post.story_step = 20000;

    Ie3MemoryState st_credits{};
    st_credits.valid = true;
    st_credits.scene_id = kSceneEndroll;

    Ie3MemoryState st_adv_fallback{};
    st_adv_fallback.valid = true;
    st_adv_fallback.scene_id = kSceneAdventure;
    st_adv_fallback.live_chapter = 0;

    Ie3MemoryState st_invalid{};

    for (const RichLangExpect &le : langs) {
        ui::set_language_code(le.code);
        CHECK(discord::place_for_ie3_state(st_title, main_mods, true) == le.title_screen);
        CHECK(discord::place_for_ie3_state(st_logo, main_mods, true) == le.title_screen);
        CHECK(discord::place_for_ie3_state(st_prologue, main_mods, true) == le.prologue_loc);
        CHECK(discord::place_for_ie3_state(st_ch1, main_mods, true) == le.chapter1_loc);
        CHECK(discord::place_for_ie3_state(st_4v4, main_mods, true) == le.battle4_opp);
        CHECK(discord::place_for_ie3_state(st_4v4_no_opp, main_mods, true) == le.battle4_plain);
        CHECK(discord::place_for_ie3_state(st_match, main_mods, true) == le.match_opp);
        CHECK(discord::place_for_ie3_state(st_match_no_opp, main_mods, true) == le.match_plain);
        CHECK(discord::place_for_ie3_state(st_post, main_mods, true) == le.post_game);
        CHECK(discord::place_for_ie3_state(st_credits, main_mods, true) == le.credits);
        CHECK(discord::place_for_ie3_state(st_adv_fallback, main_mods, true) == le.story_mode);
        // Invalid / scene 0 falls back cleanly to CRO heuristic
        CHECK(discord::place_for_ie3_state(st_invalid, main_mods, false) == le.title_screen);
        CHECK(discord::place_for_ie3_state(st_invalid, main_mods, true) == le.story_mode);

        // Canonical English RL_SESSION presence stays English regardless of UI language.
        CHECK(discord::english_place_for_ie3_state(st_ch1, main_mods, true) == "Chapter 1 · Shopping Area");
        CHECK(discord::english_place_for_ie3_state(st_4v4, main_mods, true) == "4v4 Battle vs Runners (1-0)");
        CHECK(discord::english_place_for_ie3_state(st_match, main_mods, true) == "Match vs Inazuma Japan (2-1)");
        CHECK(discord::english_place_for_ie3_state(st_credits, main_mods, true) == "Credits");

        // Full SET_ACTIVITY JSON payload stays valid UTF-8 and free of fake party/secrets/join.
        const std::string json = discord::build_localized_activity(
            "Inazuma Eleven 3 - Team Ogre Attacks!", "Team Ogre Attacks!",
            discord::place_for_ie3_state(st_match, main_mods, true), false, 1700000200, 4242, 7);
        CHECK(is_valid_utf8(json));
        CHECK(json.find(le.match_opp) != std::string::npos);
        CHECK(json.find("\"party\"") == std::string::npos);
        CHECK(json.find("\"secrets\"") == std::string::npos);
        CHECK(json.find("\"join\"") == std::string::npos);
    }

    // Live guarded guest RAM reading via read_live_ie3_memory_state():
    // 1) Before committing pages (or without ina_main3ogre loaded): returns valid=false without faulting.
    CHECK(!discord::read_live_ie3_memory_state({}).valid);
    CHECK(!discord::read_live_ie3_memory_state({"ina_menu"}).valid);
    CHECK(!discord::read_live_ie3_memory_state({"ina_main3ogre"}).valid);

    // 2) Commit ina_main3ogre .data/.bss range [0x08B1E000, 0x08B43000) and populate live fields.
    constexpr uint32_t kRamSize = (kVaBssGuardEnd - kVaDataBase) + mem::PAGE;
    mem::commit(kVaDataBase, kRamSize);
    std::memset(mem::ptr(kVaDataBase), 0, kRamSize);
    *mem::ptr(kVaSceneId) = kSceneAdventure;
    *mem::ptr(kVaPendingSceneId) = 0;
    *mem::ptr(kVaLiveChapter) = 1;
    mem::write32(kVaStoryStep, 10400);
    mem::write32(kVaBattles4v4Won, 1);
    std::memcpy(mem::ptr(kVaLocationName), "Shopping Area", 14);

    const Ie3MemoryState live = discord::read_live_ie3_memory_state({"ina_main3ogre"});
    CHECK(live.valid);
    CHECK(live.scene_id == kSceneAdventure);
    CHECK(live.live_chapter == 1);
    CHECK(live.story_step == 10400);
    CHECK(live.battles_4v4_won == 1);
    CHECK(live.location_name == "Shopping Area");
    ui::set_language_code("fr");
    CHECK(discord::place_for_ie3_state(live, main_mods, true) == "Chapitre 1 · Shopping Area");

    mem::decommit(kVaDataBase, kRamSize);
    ui::set_language_code("en");
}

int main() {
    mem::init();
    test_cro_module_key_mapping_and_four_languages();
    test_live_cro_lifecycle_drives_ie3_presence();
    test_rich_ie3_rpc_six_languages_and_live_ram();
    test_pre_start_mutations_are_safe();
    test_source_policy_always_on_and_no_party_secrets();
    std::printf("test_discord_rpc: all checks passed\n");
    return 0;
}
