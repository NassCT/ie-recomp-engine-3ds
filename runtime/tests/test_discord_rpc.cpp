// Standalone Release-active unit tests for IE3 Discord Rich Presence (3DS-60 / 3DS-31):
// - Always-on Discord RPC policy: verifies discord.cpp/discord.h contain no disable option and no
//   fake party/secrets/join fields;
// - Real IE3 CRO module lifecycle integration (ina_menu -> ina_main3ogre -> ina_menu via cro.cpp);
// - Full 6-language (EN/FR/IT/JA/ES/DE) localized place & state payloads via ui::L(...);
// - UTF-8 safe field clipping, >127 B details+place truncation, JSON escaping, and IPC event parsing;
// - Mock Unix domain socket IPC lifecycle (handshake, READY, PING/PONG, ERROR, CLOSE backoff, shutdown).

#include "frontend/discord.h"
#include "frontend/ui/ui_lang.h"
#include "game_code.h"
#include "hle/cro.h"
#include "memory.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#include <sys/un.h>
#include <unistd.h>
#endif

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

static void test_cro_module_key_mapping_and_six_languages() {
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
    // Before discord::start() is called, mutators and shutdown must be safe no-ops without crashing.
    discord::set_paused(true);
    discord::set_place("Title screen");
    discord::refresh_language();
    discord::set_place("");
    discord::set_paused(false);
    discord::set_paused(false); // extra unpause must not underflow or crash
    discord::shutdown();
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

    // All IE3 Discord presence labels go through ui::L(...) for 6-language coverage.
    CHECK(discord_cpp.find("ui::L(\"Story mode\")") != std::string::npos);
    CHECK(discord_cpp.find("ui::L(\"Title screen\")") != std::string::npos);
    CHECK(discord_cpp.find("ui::L(\"Playing\")") != std::string::npos);
    CHECK(discord_cpp.find("ui::L(\"Paused\")") != std::string::npos);

    // sdl.cpp starts Discord unconditionally, shuts it down cleanly, and drives place from cro::loaded_modules().
    CHECK(sdl_cpp.find("discord::start(") != std::string::npos);
    CHECK(sdl_cpp.find("discord::shutdown()") != std::string::npos);
    CHECK(sdl_cpp.find("discord::set_place(") != std::string::npos);
    CHECK(sdl_cpp.find("cro::loaded_modules()") != std::string::npos);
    CHECK(sdl_cpp.find("cro::module_generation()") != std::string::npos);
#endif
}

static void test_json_escape_and_ipc_event_parsing() {
    using namespace frontend::discord;

    CHECK(json_escape("hello") == "\"hello\"");
    CHECK(json_escape("a\"b\\c\bd\fe\nf\rg\th") == "\"a\\\"b\\\\c\\bd\\fe\\nf\\rg\\th\"");
    CHECK(json_escape(std::string("\x01\x1f", 2)) == "\"\\u0001\\u001f\"");
    CHECK(json_escape("試合") == "\"試合\"");

    // is_ready_event must inspect top-level evt == "READY", never a raw substring match.
    CHECK(!is_ready_event("{\"cmd\":\"DISPATCH\",\"data\":{\"user\":{\"username\":\"READY\"}},\"evt\":\"OTHER\"}"));
    CHECK(!is_ready_event("{\"cmd\":\"SET_ACTIVITY\",\"data\":{\"message\":\"not \\\"READY\\\"\"},\"evt\":\"ERROR\"}"));
    CHECK(!is_ready_event("{\"nested\":{\"evt\":\"READY\"}}"));
    CHECK(is_ready_event("{\"cmd\":\"DISPATCH\",\"data\":{\"v\":1,\"user\":{\"username\":\"x\"}},\"evt\":\"READY\",\"nonce\":null}"));
    CHECK(is_ready_event("{\"evt\": \"READY\"}"));

    // parse_error_event extracts code + sanitized message without exposing full payload/user data.
    int64_t code = 0;
    std::string msg;
    CHECK(!parse_error_event("{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{\"v\":1}}", code, msg));
    CHECK(parse_error_event(
        "{\"cmd\":\"SET_ACTIVITY\",\"data\":{\"code\":4000,\"message\":\"Bad\\nID\"},\"evt\":\"ERROR\",\"nonce\":\"1\"}",
        code, msg));
    CHECK(code == 4000);
    CHECK(msg == "Bad ID");
    CHECK(is_valid_utf8(msg));

    const std::string long_err = "{\"evt\":\"ERROR\",\"data\":{\"code\":5000,\"message\":\"" + std::string(200, 'x') + "\"}}";
    CHECK(parse_error_event(long_err, code, msg));
    CHECK(code == 5000);
    CHECK(msg.size() == 120);

    // json_get_int_field must reject non-delimiter trailing characters (e.g. floats or junk).
    int64_t val = 0;
    CHECK(json_get_int_field("{\"code\":4000}", "code", val) && val == 4000);
    CHECK(json_get_int_field("{\"code\":-12, \"x\":1}", "code", val) && val == -12);
    CHECK(!json_get_int_field("{\"code\":4000.5}", "code", val));
    CHECK(!json_get_int_field("{\"code\":4000abc}", "code", val));
}

static void test_clip_field_and_activity_truncation() {
    using namespace frontend::discord;

    // 3-byte Japanese characters: 127 bytes holds 42 chars (126 bytes), never splits the 43rd char.
    std::string jp_long;
    for (int i = 0; i < 60; ++i) jp_long += "章"; // 3 bytes each
    const std::string jp_clipped = clip_field(jp_long, 127);
    CHECK(jp_clipped.size() == 126);
    CHECK(is_valid_utf8(jp_clipped));

    // 4-byte emoji boundary handling.
    const std::string emoji_mix = "ab\xF0\x9F\x9A\x80"; // 2 + 4 = 6 bytes
    CHECK(clip_field(emoji_mix, 5) == "ab");
    CHECK(clip_field(emoji_mix, 6) == emoji_mix);
    CHECK(is_valid_utf8(clip_field(emoji_mix, 4)));

    // Invalid/truncated UTF-8 sequences stop cleanly at the last valid codepoint boundary.
    CHECK(clip_field(std::string("ok\xE3\x81", 4), 127) == "ok");
    CHECK(clip_field(std::string("ok\x80tail", 7), 127) == "ok");
    CHECK(clip_field(std::string("ok\xC0\xAF", 4), 127) == "ok"); // overlong 2-byte
    CHECK(clip_field(std::string("ok\xED\xA0\x80", 5), 127) == "ok"); // UTF-16 surrogate
    CHECK(clip_field(std::string("ok\xF4\x90\x80\x80", 6), 127) == "ok"); // > U+10FFFF
    CHECK(clip_field("abc", 0).empty());

    // Long place must be clipped to fit within 127 bytes rather than dropped completely.
    ActivityPayload p{};
    p.title = "Inazuma Eleven 3 - Team Ogre Attacks!"; // 37 B
    p.subtitle = "Team Ogre Attacks!";
    p.place = std::string(120, 'Z');
    p.state_label = "Playing";
    p.started = 1700000000;
    p.pid = 99;
    p.nonce = 1;
    std::string payload = build_activity_payload(p);
    std::string details;
    std::string args;
    std::string activity;
    CHECK(json_get_object_field(payload, "args", args));
    CHECK(json_get_object_field(args, "activity", activity));
    CHECK(json_get_string_field(activity, "details", details));
    CHECK(details.size() == 127);
    CHECK(details.find("Inazuma Eleven 3 - Team Ogre Attacks! \xC2\xB7 ZZZZ") == 0);
    CHECK(is_valid_utf8(details));

    // Long Japanese place preserves valid UTF-8 and fits <= 127 B.
    p.place.clear();
    for (int i = 0; i < 60; ++i) p.place += "章";
    payload = build_activity_payload(p);
    CHECK(json_get_object_field(payload, "args", args));
    CHECK(json_get_object_field(args, "activity", activity));
    CHECK(json_get_string_field(activity, "details", details));
    CHECK(details.size() <= 127);
    CHECK(details.find("Inazuma Eleven 3 - Team Ogre Attacks! \xC2\xB7 章") == 0);
    CHECK(is_valid_utf8(details));

    // Title filling 127 bytes omits separator and place cleanly.
    p.title = std::string(130, 'T');
    p.place = "Shopping Area";
    payload = build_activity_payload(p);
    CHECK(json_get_object_field(payload, "args", args));
    CHECK(json_get_object_field(args, "activity", activity));
    CHECK(json_get_string_field(activity, "details", details));
    CHECK(details == std::string(127, 'T'));
}

static void test_rich_ie3_rpc_six_languages_and_live_ram() {
    using namespace frontend;
    using namespace frontend::ie3_save;

    const std::vector<std::string> main_mods = {"ina_main3ogre"};

    struct RichLangExpect {
        const char *code;
        const char *title_screen;
        const char *wifi_settings;
        const char *wifi_downloads;
        const char *binder;
        const char *prologue_loc;
        const char *chapter1_loc;
        const char *battle4_opp;
        const char *battle4_plain;
        const char *match_opp;
        const char *match_plain;
        const char *match_opp_noscore;
        const char *match_plain_noscore;
        const char *post_game;
        const char *credits;
        const char *story_mode;
    };
    const RichLangExpect langs[] = {
        {"en", "Title screen", "Wi-Fi Settings", "Downloads", "Binder",
         "Prologue · Future - Street", "Chapter 1 · Shopping Area",
         "4v4 Battle vs Runners", "4v4 Battle",
         "Match vs Inazuma Japan (2-1)", "Match (2-1)",
         "Match vs Inazuma Japan", "Match",
         "Post-game", "Credits", "Story mode"},
        {"fr", "Écran titre", "Paramètres Wi-Fi", "Téléchargement", "Classeur",
         "Prologue · Future - Street", "Chapitre 1 · Shopping Area",
         "Défi 4v4 contre Runners", "Défi 4v4",
         "Match contre Inazuma Japan (2-1)", "Match (2-1)",
         "Match contre Inazuma Japan", "Match",
         "Après-jeu", "Générique", "En mode histoire"},
        {"it", "Schermata del titolo", "Impostazioni Wi-Fi", "Download", "Raccoglitore",
         "Prologo · Future - Street", "Capitolo 1 · Shopping Area",
         "Sfida 4v4 contro Runners", "Sfida 4v4",
         "Partita contro Inazuma Japan (2-1)", "Partita (2-1)",
         "Partita contro Inazuma Japan", "Partita",
         "Post-storia", "Titoli di coda", "In modalità storia"},
        {"ja", "タイトル画面", "Wi-Fi設定", "ダウンロード", "バインダー",
         "プロローグ · Future - Street", "第1章 · Shopping Area",
         "4対4バトル vs Runners", "4対4バトル",
         "試合 vs Inazuma Japan（2-1）", "試合（2-1）",
         "試合 vs Inazuma Japan", "試合",
         "クリア後", "スタッフロール", "ストーリーモード"},
        {"es", "Pantalla de título", "Ajustes Wi-Fi", "Descargas", "Archivador",
         "Prólogo · Future - Street", "Capítulo 1 · Shopping Area",
         "Duelo 4v4 contra Runners", "Duelo 4v4",
         "Partido contra Inazuma Japan (2-1)", "Partido (2-1)",
         "Partido contra Inazuma Japan", "Partido",
         "Posjuego", "Créditos", "Modo historia"},
        {"de", "Titelbildschirm", "Wi-Fi-Einstellungen", "Downloads", "Sammelalbum",
         "Prolog · Future - Street", "Kapitel 1 · Shopping Area",
         "4v4-Duell gegen Runners", "4v4-Duell",
         "Spiel gegen Inazuma Japan (2-1)", "Spiel (2-1)",
         "Spiel gegen Inazuma Japan", "Spiel",
         "Post-Game", "Abspann", "Story-Modus"},
    };

    Ie3MemoryState st_title{};
    st_title.valid = true;
    st_title.scene_id = kSceneTitle;

    Ie3MemoryState st_logo = st_title;
    st_logo.scene_id = kSceneLogo;

    Ie3MemoryState st_wifi_cfg = st_title;
    st_wifi_cfg.scene_id = kSceneWifiSetting;

    Ie3MemoryState st_wifi_dl = st_title;
    st_wifi_dl.scene_id = kSceneWifiDownload;

    Ie3MemoryState st_binder = st_title;
    st_binder.scene_id = kSceneBinder;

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

    // 4v4 battles always omit score even if home/away carry 0-0 or stale values.
    Ie3MemoryState st_4v4{};
    st_4v4.valid = true;
    st_4v4.scene_id = kScenePlay;
    st_4v4.is_4v4 = true;
    st_4v4.opponent_team_name = "Runners";
    st_4v4.home_score = 0;
    st_4v4.away_score = 0;

    Ie3MemoryState st_4v4_no_opp = st_4v4;
    st_4v4_no_opp.opponent_team_name.clear();

    Ie3MemoryState st_4v4_unknown_opp = st_4v4;
    st_4v4_unknown_opp.opponent_team_name = "???";

    Ie3MemoryState st_match{};
    st_match.valid = true;
    st_match.scene_id = kScenePlay;
    st_match.is_4v4 = false;
    st_match.opponent_team_name = "Inazuma Japan";
    st_match.home_score = 2;
    st_match.away_score = 1;

    Ie3MemoryState st_match_no_opp = st_match;
    st_match_no_opp.opponent_team_name.clear();

    Ie3MemoryState st_match_unknown_opp = st_match;
    st_match_unknown_opp.opponent_team_name = " ??? ";

    Ie3MemoryState st_match_bad_score = st_match;
    st_match_bad_score.home_score = 100;
    st_match_bad_score.away_score = 1;

    Ie3MemoryState st_match_bad_score_unknown = st_match_unknown_opp;
    st_match_bad_score_unknown.home_score = 2;
    st_match_bad_score_unknown.away_score = 255;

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
        CHECK(discord::place_for_ie3_state(st_wifi_cfg, main_mods, true) == le.wifi_settings);
        CHECK(discord::place_for_ie3_state(st_wifi_dl, main_mods, true) == le.wifi_downloads);
        CHECK(discord::place_for_ie3_state(st_binder, main_mods, true) == le.binder);
        CHECK(discord::place_for_ie3_state(st_prologue, main_mods, true) == le.prologue_loc);
        CHECK(discord::place_for_ie3_state(st_ch1, main_mods, true) == le.chapter1_loc);
        CHECK(discord::place_for_ie3_state(st_4v4, main_mods, true) == le.battle4_opp);
        CHECK(discord::place_for_ie3_state(st_4v4_no_opp, main_mods, true) == le.battle4_plain);
        CHECK(discord::place_for_ie3_state(st_4v4_unknown_opp, main_mods, true) == le.battle4_plain);
        CHECK(discord::place_for_ie3_state(st_match, main_mods, true) == le.match_opp);
        CHECK(discord::place_for_ie3_state(st_match_no_opp, main_mods, true) == le.match_plain);
        CHECK(discord::place_for_ie3_state(st_match_unknown_opp, main_mods, true) == le.match_plain);
        CHECK(discord::place_for_ie3_state(st_match_bad_score, main_mods, true) == le.match_opp_noscore);
        CHECK(discord::place_for_ie3_state(st_match_bad_score_unknown, main_mods, true) == le.match_plain_noscore);
        CHECK(discord::place_for_ie3_state(st_post, main_mods, true) == le.post_game);
        CHECK(discord::place_for_ie3_state(st_credits, main_mods, true) == le.credits);
        CHECK(discord::place_for_ie3_state(st_adv_fallback, main_mods, true) == le.story_mode);
        // Invalid / scene 0 falls back cleanly to CRO heuristic
        CHECK(discord::place_for_ie3_state(st_invalid, main_mods, false) == le.title_screen);
        CHECK(discord::place_for_ie3_state(st_invalid, main_mods, true) == le.story_mode);

        // Canonical English RL_SESSION presence stays English regardless of UI language.
        CHECK(discord::english_place_for_ie3_state(st_ch1, main_mods, true) == "Chapter 1 · Shopping Area");
        CHECK(discord::english_place_for_ie3_state(st_4v4, main_mods, true) == "4v4 Battle vs Runners");
        CHECK(discord::english_place_for_ie3_state(st_4v4_unknown_opp, main_mods, true) == "4v4 Battle");
        CHECK(discord::english_place_for_ie3_state(st_match, main_mods, true) == "Match vs Inazuma Japan (2-1)");
        CHECK(discord::english_place_for_ie3_state(st_match_bad_score, main_mods, true) == "Match vs Inazuma Japan");
        CHECK(discord::english_place_for_ie3_state(st_wifi_cfg, main_mods, true) == "Wi-Fi Settings");
        CHECK(discord::english_place_for_ie3_state(st_wifi_dl, main_mods, true) == "Downloads");
        CHECK(discord::english_place_for_ie3_state(st_binder, main_mods, true) == "Binder");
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

#ifndef _WIN32
namespace {

bool wait_fd_readable(int fd, int timeout_ms) {
    pollfd pfd{fd, POLLIN, 0};
    int r = 0;
    do {
        r = ::poll(&pfd, 1, timeout_ms);
    } while (r < 0 && errno == EINTR);
    return r > 0 && (pfd.revents & (POLLIN | POLLHUP));
}

bool send_ipc_frame(int fd, uint32_t op, const std::string &body) {
    uint8_t hdr[8];
    for (int i = 0; i < 4; ++i) hdr[i] = uint8_t(op >> (8 * i));
    const uint32_t sz = uint32_t(body.size());
    for (int i = 0; i < 4; ++i) hdr[4 + i] = uint8_t(sz >> (8 * i));
    const ssize_t h = ::send(fd, hdr, sizeof hdr, MSG_NOSIGNAL);
    if (h != sizeof hdr) return false;
    if (body.empty()) return true;
    return ::send(fd, body.data(), body.size(), MSG_NOSIGNAL) == ssize_t(body.size());
}

bool recv_exact(int fd, void *buf, size_t n, int timeout_ms) {
    auto *p = static_cast<uint8_t *>(buf);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (n > 0) {
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
                             deadline - std::chrono::steady_clock::now())
                             .count();
        if (rem <= 0 || !wait_fd_readable(fd, int(rem))) return false;
        const ssize_t got = ::recv(fd, p, n, 0);
        if (got <= 0) return false;
        p += got;
        n -= size_t(got);
    }
    return true;
}

bool recv_ipc_frame(int fd, uint32_t &op, std::string &body, int timeout_ms = 2500) {
    uint8_t hdr[8];
    if (!recv_exact(fd, hdr, sizeof hdr, timeout_ms)) return false;
    op = uint32_t(hdr[0]) | (uint32_t(hdr[1]) << 8) | (uint32_t(hdr[2]) << 16) | (uint32_t(hdr[3]) << 24);
    const uint32_t sz =
        uint32_t(hdr[4]) | (uint32_t(hdr[5]) << 8) | (uint32_t(hdr[6]) << 16) | (uint32_t(hdr[7]) << 24);
    body.assign(sz, '\0');
    return sz == 0 || recv_exact(fd, body.data(), sz, timeout_ms);
}

struct ScopedEnv {
    const char *name;
    bool had;
    std::string old_val;
    ScopedEnv(const char *n, const char *new_val) : name(n), had(false) {
        if (const char *v = std::getenv(n)) {
            had = true;
            old_val = v;
        }
        if (new_val) setenv(n, new_val, 1);
        else unsetenv(n);
    }
    ~ScopedEnv() {
        if (had) setenv(name, old_val.c_str(), 1);
        else unsetenv(name);
    }
};

struct MockIpcServer {
    std::string dir;
    std::string sock_path;
    int listen_fd = -1;

    MockIpcServer() {
        char tmpl[] = "/tmp/ie3_drpc_XXXXXX";
        char *made = mkdtemp(tmpl);
        CHECK(made != nullptr);
        dir = made;
        sock_path = dir + "/discord-ipc-0";
        listen_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        CHECK(listen_fd >= 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        CHECK(sock_path.size() < sizeof addr.sun_path);
        std::memcpy(addr.sun_path, sock_path.c_str(), sock_path.size() + 1);
        CHECK(::bind(listen_fd, reinterpret_cast<const sockaddr *>(&addr), sizeof addr) == 0);
        CHECK(::listen(listen_fd, 4) == 0);
    }

    ~MockIpcServer() {
        if (listen_fd >= 0) ::close(listen_fd);
        ::unlink(sock_path.c_str());
        ::rmdir(dir.c_str());
    }

    int accept_client(int timeout_ms) {
        if (!wait_fd_readable(listen_fd, timeout_ms)) return -1;
        return ::accept(listen_fd, nullptr, nullptr);
    }
};

} // namespace

static void test_mock_unix_ipc_lifecycle() {
    using namespace frontend;

    MockIpcServer srv;
    ScopedEnv env_xdg("XDG_RUNTIME_DIR", srv.dir.c_str());
    ScopedEnv env_tmp("TMPDIR", nullptr);
    ScopedEnv env_t1("TMP", nullptr);
    ScopedEnv env_t2("TEMP", nullptr);

    // Scenario A: handshake, decoy READY ignored, real READY accepted, SET_ACTIVITY, PING/PONG,
    // ERROR frame handled, refcounted pause mutations, and clean shutdown.
    {
        discord::start("Inazuma Eleven 3 - Team Ogre Attacks!", "Team Ogre Attacks!");
        const int cfd = srv.accept_client(2500);
        CHECK(cfd >= 0);

        uint32_t op = 0;
        std::string body;
        CHECK(recv_ipc_frame(cfd, op, body));
        CHECK(op == 0); // kHandshake
        CHECK(body.find("\"v\":1") != std::string::npos);
        CHECK(body.find("\"client_id\"") != std::string::npos);

        // Decoy frame containing "READY" inside a username must not trigger connected state.
        CHECK(send_ipc_frame(cfd, 1,
                             "{\"cmd\":\"DISPATCH\",\"data\":{\"user\":{\"username\":\"READY\"}},\"evt\":\"OTHER\"}"));
        // Wait briefly and ensure client has not emitted SET_ACTIVITY yet.
        CHECK(!wait_fd_readable(cfd, 150));

        // Real READY reply.
        CHECK(send_ipc_frame(cfd, 1, "{\"cmd\":\"DISPATCH\",\"data\":{\"v\":1},\"evt\":\"READY\",\"nonce\":null}"));
        CHECK(recv_ipc_frame(cfd, op, body));
        CHECK(op == 1); // kFrame
        CHECK(body.find("\"SET_ACTIVITY\"") != std::string::npos);

        // PING must be answered with PONG carrying the same payload.
        CHECK(send_ipc_frame(cfd, 3, "ping-123"));
        CHECK(recv_ipc_frame(cfd, op, body, 3000));
        CHECK(op == 4); // kPong
        CHECK(body == "ping-123");

        // ERROR frame must be handled cleanly without crashing or dropping the session.
        CHECK(send_ipc_frame(
            cfd, 1, "{\"cmd\":\"SET_ACTIVITY\",\"data\":{\"code\":4000,\"message\":\"Bad request\"},\"evt\":\"ERROR\"}"));
        CHECK(send_ipc_frame(cfd, 3, "after-err"));
        CHECK(recv_ipc_frame(cfd, op, body, 3000));
        CHECK(op == 4); // kPong
        CHECK(body == "after-err");

        discord::set_paused(true);
        discord::set_paused(true);
        discord::set_paused(false);
        discord::set_paused(false);
        discord::set_paused(false); // extra unpause clamped safely

        const auto t0 = std::chrono::steady_clock::now();
        discord::shutdown();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        CHECK(ms < 2000);
        // Verify server observes EOF after shutdown closes the socket.
        char ch = 0;
        CHECK(wait_fd_readable(cfd, 1000));
        CHECK(::recv(cfd, &ch, 1, 0) == 0);
        ::close(cfd);
    }

    // Scenario B: CLOSE during handshake triggers backoff (no tight reconnect loop) and clean shutdown.
    {
        discord::start("Inazuma Eleven 3 - Team Ogre Attacks!", "Team Ogre Attacks!");
        const int cfd = srv.accept_client(2500);
        CHECK(cfd >= 0);

        uint32_t op = 0;
        std::string body;
        CHECK(recv_ipc_frame(cfd, op, body));
        CHECK(op == 0);
        CHECK(send_ipc_frame(cfd, 2, "{}")); // kClose
        // Wait for EOF on the closed socket, then verify no immediate reconnect arrives.
        char ch = 0;
        CHECK(wait_fd_readable(cfd, 1000));
        CHECK(::recv(cfd, &ch, 1, 0) == 0);
        ::close(cfd);

        CHECK(srv.accept_client(400) == -1);
        discord::shutdown();
    }

    // Scenario C: shutdown() aborts handshake wait immediately instead of blocking for 3s.
    {
        discord::start("Inazuma Eleven 3 - Team Ogre Attacks!", "Team Ogre Attacks!");
        const int cfd = srv.accept_client(2500);
        CHECK(cfd >= 0);

        uint32_t op = 0;
        std::string body;
        CHECK(recv_ipc_frame(cfd, op, body));
        CHECK(op == 0);

        const auto t0 = std::chrono::steady_clock::now();
        discord::shutdown();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        CHECK(ms < 1000);
        ::close(cfd);
    }
}
#endif

int main() {
    mem::init();
    test_cro_module_key_mapping_and_six_languages();
    test_live_cro_lifecycle_drives_ie3_presence();
    test_json_escape_and_ipc_event_parsing();
    test_clip_field_and_activity_truncation();
    test_rich_ie3_rpc_six_languages_and_live_ram();
    test_pre_start_mutations_are_safe();
    test_source_policy_always_on_and_no_party_secrets();
#ifndef _WIN32
    test_mock_unix_ipc_lifecycle();
#endif
    std::printf("test_discord_rpc: all checks passed\n");
    return 0;
}
