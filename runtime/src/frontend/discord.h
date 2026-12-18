#pragma once
// Always-on Discord Rich Presence over the local Discord IPC pipe/socket (no external SDK).
#include "ie3_save.h"

#include <cstdint>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace frontend::discord {

inline constexpr const char *kDefaultAppId = "1579259552942260304";
inline constexpr const char *kLogoUrl = "https://raw.githubusercontent.com/NassCT/ie-recomp/main/assets/discord/logo.png";

inline std::string json_escape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 8);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(char(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

// Clips a UTF-8 string to at most `max_bytes` without slicing through a multi-byte character.
inline std::string clip_field(std::string text, size_t max_bytes = 127) {
    if (text.size() <= max_bytes) return text;
    size_t n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0u) == 0x80u) --n;
    text.resize(n);
    return text;
}

// Maps loaded 3DS dynamic CRO module names plus whether 3D gameplay / Story mode has been
// entered to a localizable English ui::L(...) key for Inazuma Eleven 3, or nullptr when no
// recognized IE3 scene module is active.
//   - ina_main* + gameplay_active == true  -> "Story mode"
//   - ina_main* + gameplay_active == false -> "Title screen" (IE3 loads ina_main3ogre before the title screen, 1.7.c-29)
//   - ina_menu / ina_menu_* / ina_menu3*   -> "Title screen"
inline const char *place_key_for_cro_modules(const std::vector<std::string> &modules, bool gameplay_active = false) {
    auto ascii_lower = [](unsigned char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : char(c); };
    auto starts_with_ci = [&](const std::string &s, const char *prefix) {
        size_t i = 0;
        for (; prefix[i] != '\0'; ++i) {
            if (i >= s.size() || ascii_lower(static_cast<unsigned char>(s[i])) != prefix[i]) return false;
        }
        return true;
    };
    auto equals_ci = [&](const std::string &s, const char *target) {
        size_t i = 0;
        for (; target[i] != '\0'; ++i) {
            if (i >= s.size() || ascii_lower(static_cast<unsigned char>(s[i])) != target[i]) return false;
        }
        return i == s.size();
    };

    bool has_main = false;
    bool has_menu = false;
    for (const std::string &name : modules) {
        if (starts_with_ci(name, "ina_main")) has_main = true;
        else if (equals_ci(name, "ina_menu") || starts_with_ci(name, "ina_menu_") || starts_with_ci(name, "ina_menu3"))
            has_menu = true;
    }
    if (has_main) return gameplay_active ? "Story mode" : "Title screen";
    return has_menu ? "Title screen" : nullptr;
}

struct ActivityPayload {
    std::string title;
    std::string subtitle;
    std::string place;
    std::string state_label;
    int64_t started = 0;
    unsigned long pid = 0;
    uint64_t nonce = 0;
};

inline std::string build_handshake_payload(const std::string &app_id) {
    return "{\"v\":1,\"client_id\":" + json_escape(app_id) + "}";
}

// Builds a clean SET_ACTIVITY JSON payload without fake party/secrets/join fields.
inline std::string build_activity_payload(const ActivityPayload &p) {
    std::string details = p.title.empty() ? std::string("Inazuma Eleven 3") : p.title;
    if (!p.place.empty()) {
        std::string combined = details + " · " + p.place;
        if (combined.size() <= 127) details = std::move(combined);
    }
    details = clip_field(std::move(details));
    const std::string state = clip_field(p.state_label.empty() ? std::string("Playing") : p.state_label);
    const std::string large_text = clip_field(p.subtitle.empty() ? std::string("IE Recomp") : p.subtitle);
    std::ostringstream out;
    out << "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" << p.pid << ",\"activity\":{"
        << "\"details\":" << json_escape(details)
        << ",\"state\":" << json_escape(state)
        << ",\"assets\":{\"large_image\":" << json_escape(kLogoUrl)
        << ",\"large_text\":" << json_escape(large_text) << "}"
        << ",\"timestamps\":{\"start\":" << p.started << "}"
        << "}},\"nonce\":" << json_escape(std::to_string(p.nonce)) << "}";
    return out.str();
}

// Translates the active IE3 CRO module state into the current UI language (or empty string).
std::string place_for_cro_modules(const std::vector<std::string> &modules, bool gameplay_active = false);

// Safely reads live ina_main3ogre guest RAM state when ina_main3ogre is loaded and its
// .data/.bss pages (0x08B1E000..0x08B42000) are committed; returns valid=false otherwise.
ie3_save::Ie3MemoryState read_live_ie3_memory_state(const std::vector<std::string> &loaded_modules);

// Builds a rich localized place string from live IE3 RAM state (Chapter/Prologue/Post-game +
// location, 4v4 Battle / Match + opponent + score, Title screen, Credits), falling back cleanly
// to CRO-module heuristics when ina_main3ogre is absent or scene_id == 0.
std::string place_for_ie3_state(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                                bool gameplay_active = false);

// Builds the canonical English place string for RL_SESSION presence.
std::string english_place_for_ie3_state(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                                        bool gameplay_active = false);

// Builds a localized SET_ACTIVITY JSON payload using ui::L("Paused") / ui::L("Playing").
std::string build_localized_activity(const std::string &title, const std::string &subtitle, const std::string &place,
                                     bool paused, int64_t started, unsigned long pid, uint64_t nonce);

void start(const std::string &game_title, const std::string &edition_subtitle);
void set_paused(bool paused);
void set_place(const std::string &place);
void refresh_language();

} // namespace frontend::discord
