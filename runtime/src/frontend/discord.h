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

// Returns the byte length of the valid UTF-8 codepoint starting at `i`, or 0 if invalid/truncated.
inline size_t utf8_char_len(const std::string &s, size_t i) {
    if (i >= s.size()) return 0;
    const unsigned char b0 = static_cast<unsigned char>(s[i]);
    if (b0 < 0x80u) return 1;
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (i + 1 >= s.size()) return 0;
        const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        return (b1 & 0xC0u) == 0x80u ? 2 : 0;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (i + 2 >= s.size()) return 0;
        const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        const unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return 0;
        if (b0 == 0xE0u && b1 < 0xA0u) return 0; // overlong
        if (b0 == 0xEDu && b1 >= 0xA0u) return 0; // UTF-16 surrogate
        return 3;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (i + 3 >= s.size()) return 0;
        const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        const unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        const unsigned char b3 = static_cast<unsigned char>(s[i + 3]);
        if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return 0;
        if (b0 == 0xF0u && b1 < 0x90u) return 0; // overlong
        if (b0 == 0xF4u && b1 >= 0x90u) return 0; // > U+10FFFF
        return 4;
    }
    return 0;
}

// Clips a UTF-8 string to at most `max_bytes` on a valid UTF-8 codepoint boundary.
inline std::string clip_field(std::string text, size_t max_bytes = 127) {
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t len = utf8_char_len(text, pos);
        if (len == 0 || pos + len > max_bytes) break;
        pos += len;
    }
    text.resize(pos);
    return text;
}

namespace detail {

inline void skip_json_ws(const std::string &s, size_t &i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

inline void append_utf8_bmp(std::string &out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(char(cp));
    } else if (cp < 0x800u) {
        out.push_back(char(0xC0u | (cp >> 6)));
        out.push_back(char(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0xD800u || cp > 0xDFFFu) {
        out.push_back(char(0xE0u | (cp >> 12)));
        out.push_back(char(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(char(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back('?');
    }
}

inline bool parse_json_string(const std::string &s, size_t &i, std::string &out) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        const char c = s[i++];
        if (c == '"') return true;
        if (c == '\\') {
            if (i >= s.size()) return false;
            const char esc = s[i++];
            switch (esc) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                if (i + 4 > s.size()) return false;
                uint32_t cp = 0;
                for (int k = 0; k < 4; ++k) {
                    const char h = s[i++];
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= uint32_t(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= uint32_t(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= uint32_t(h - 'A' + 10);
                    else return false;
                }
                append_utf8_bmp(out, cp);
                break;
            }
            default:
                return false;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

inline bool skip_json_value(const std::string &s, size_t &i) {
    skip_json_ws(s, i);
    if (i >= s.size()) return false;
    if (s[i] == '"') {
        std::string dummy;
        return parse_json_string(s, i, dummy);
    }
    if (s[i] == '{' || s[i] == '[') {
        const char open = s[i++];
        const char close = (open == '{') ? '}' : ']';
        int depth = 1;
        while (i < s.size() && depth > 0) {
            if (s[i] == '"') {
                std::string dummy;
                if (!parse_json_string(s, i, dummy)) return false;
            } else if (s[i] == open) {
                ++depth;
                ++i;
            } else if (s[i] == close) {
                --depth;
                ++i;
            } else {
                ++i;
            }
        }
        return depth == 0;
    }
    const size_t start = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
           s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') {
        ++i;
    }
    return i > start;
}

inline bool json_find_top_field(const std::string &json, const char *key, size_t &val_pos) {
    size_t i = 0;
    skip_json_ws(json, i);
    if (i >= json.size() || json[i] != '{') return false;
    ++i;
    for (;;) {
        skip_json_ws(json, i);
        if (i >= json.size() || json[i] == '}') return false;
        std::string field;
        if (!parse_json_string(json, i, field)) return false;
        skip_json_ws(json, i);
        if (i >= json.size() || json[i] != ':') return false;
        ++i;
        skip_json_ws(json, i);
        if (field == key) {
            val_pos = i;
            return true;
        }
        if (!skip_json_value(json, i)) return false;
        skip_json_ws(json, i);
        if (i >= json.size() || json[i] != ',') return false;
        ++i;
    }
}

} // namespace detail

inline bool json_get_string_field(const std::string &json, const char *key, std::string &out) {
    size_t pos = 0;
    return detail::json_find_top_field(json, key, pos) && detail::parse_json_string(json, pos, out);
}

inline bool json_get_int_field(const std::string &json, const char *key, int64_t &out) {
    size_t pos = 0;
    if (!detail::json_find_top_field(json, key, pos)) return false;
    bool neg = false;
    if (pos < json.size() && json[pos] == '-') {
        neg = true;
        ++pos;
    }
    if (pos >= json.size() || json[pos] < '0' || json[pos] > '9') return false;
    uint64_t val = 0;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
        const uint64_t d = uint64_t(json[pos++] - '0');
        if (val > (uint64_t(INT64_MAX) - d) / 10u) return false;
        val = val * 10u + d;
    }
    if (pos < json.size()) {
        const char c = json[pos];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != ',' && c != '}' && c != ']') return false;
    }
    out = neg ? -int64_t(val) : int64_t(val);
    return true;
}

inline bool json_get_object_field(const std::string &json, const char *key, std::string &out) {
    size_t start = 0;
    if (!detail::json_find_top_field(json, key, start) || start >= json.size() || json[start] != '{') return false;
    size_t end = start;
    if (!detail::skip_json_value(json, end)) return false;
    out = json.substr(start, end - start);
    return true;
}

// Returns true iff `body` is a top-level Discord IPC object with evt == "READY".
inline bool is_ready_event(const std::string &body) {
    std::string evt;
    return json_get_string_field(body, "evt", evt) && evt == "READY";
}

// Parses a top-level Discord IPC evt == "ERROR" frame into a sanitized code and message
// without exposing any full payload or user data.
inline bool parse_error_event(const std::string &body, int64_t &code, std::string &message) {
    std::string evt;
    if (!json_get_string_field(body, "evt", evt) || evt != "ERROR") return false;
    code = 0;
    message.clear();
    std::string data;
    if (json_get_object_field(body, "data", data)) {
        json_get_int_field(data, "code", code);
        json_get_string_field(data, "message", message);
    }
    std::string clean;
    clean.reserve(message.size() < 120 ? message.size() : 120);
    for (unsigned char c : message) {
        if (clean.size() >= 120) break;
        clean.push_back(c >= 0x20u && c != 0x7Fu ? char(c) : ' ');
    }
    message = clip_field(std::move(clean), 120);
    return true;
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
    constexpr size_t kMaxFieldBytes = 127;
    const std::string sep = " \xC2\xB7 "; // " · "
    std::string details = clip_field(p.title.empty() ? std::string("Inazuma Eleven 3") : p.title, kMaxFieldBytes);
    if (!p.place.empty() && details.size() + sep.size() < kMaxFieldBytes) {
        const size_t rem = kMaxFieldBytes - details.size() - sep.size();
        const std::string clipped_place = clip_field(p.place, rem);
        if (!clipped_place.empty()) {
            details += sep;
            details += clipped_place;
        }
    }
    const std::string state = clip_field(p.state_label.empty() ? std::string("Playing") : p.state_label, kMaxFieldBytes);
    const std::string large_text = clip_field(p.subtitle.empty() ? std::string("IE Recomp") : p.subtitle, kMaxFieldBytes);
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
// location, 4v4 Battle / Match + opponent + score, Title screen, Wi-Fi, Binder, Credits), falling
// back cleanly to CRO-module heuristics when ina_main3ogre is absent or scene_id == 0.
std::string place_for_ie3_state(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                                bool gameplay_active = false);

// Builds the canonical English place string for RL_SESSION presence.
std::string english_place_for_ie3_state(const ie3_save::Ie3MemoryState &st, const std::vector<std::string> &modules,
                                        bool gameplay_active = false);

// Builds a localized SET_ACTIVITY JSON payload using ui::L("Paused") / ui::L("Playing").
std::string build_localized_activity(const std::string &title, const std::string &subtitle, const std::string &place,
                                     bool paused, int64_t started, unsigned long pid, uint64_t nonce);

void start(const std::string &game_title, const std::string &edition_subtitle);
void shutdown();
void set_paused(bool paused);
void set_place(const std::string &place);
void refresh_language();

} // namespace frontend::discord
