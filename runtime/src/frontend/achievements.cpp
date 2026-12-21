// IE3 3DS local achievements engine, atomic JSON persistence, and optional RecompLauncher
// RL_SESSION channel client (Recomp Achievements SDK v1).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "achievements.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#endif

namespace frontend::achievements {

namespace {

// ---- Minimal self-contained JSON value / parser / writer ----

struct JVal {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;

    bool is_object() const { return kind == Kind::Object; }
    bool is_array() const { return kind == Kind::Array; }
    bool is_string() const { return kind == Kind::String; }
    bool is_number() const { return kind == Kind::Number; }
    bool is_bool() const { return kind == Kind::Bool; }

    const JVal *find(const char *key) const {
        if (kind != Kind::Object) return nullptr;
        for (const auto &kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    std::string as_string(const std::string &fallback = "") const {
        return kind == Kind::String ? s : fallback;
    }
    bool as_bool(bool fallback = false) const { return kind == Kind::Bool ? b : fallback; }
    int as_int(int fallback = 0) const {
        if (kind != Kind::Number || !std::isfinite(n)) return fallback;
        return static_cast<int>(std::llround(n));
    }
};

std::string json_escape(const std::string &text) {
    std::string out;
    out.reserve(text.size() + 8);
    out.push_back('"');
    for (unsigned char c : text) {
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
                std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

void append_utf8(std::string &out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonParser {
public:
    explicit JsonParser(const std::string &src) : src_(src) {}

    bool parse(JVal &out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return pos_ == src_.size();
    }

private:
    static constexpr int kMaxDepth = 64;

    void skip_ws() {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool parse_hex4(uint32_t &out) {
        if (pos_ + 4 > src_.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = src_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    bool parse_string(std::string &out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            const unsigned char ch = static_cast<unsigned char>(src_[pos_++]);
            if (ch == '"') return true;
            if (ch < 0x20) return false;
            if (ch != '\\') {
                out.push_back(static_cast<char>(ch));
                continue;
            }
            if (pos_ >= src_.size()) return false;
            const char esc = src_[pos_++];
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
                uint32_t cp = 0;
                if (!parse_hex4(cp)) return false;
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (pos_ + 2 > src_.size() || src_[pos_] != '\\' || src_[pos_ + 1] != 'u') return false;
                    pos_ += 2;
                    uint32_t lo = 0;
                    if (!parse_hex4(lo) || lo < 0xDC00u || lo > 0xDFFFu) return false;
                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                }
                append_utf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    bool parse_number(double &out) {
        const size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size()) return false;
        if (src_[pos_] == '0') {
            ++pos_;
        } else if (src_[pos_] >= '1' && src_[pos_] <= '9') {
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        } else {
            return false;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        const std::string tok = src_.substr(start, pos_ - start);
        char *end = nullptr;
        out = std::strtod(tok.c_str(), &end);
        return end == tok.c_str() + tok.size() && std::isfinite(out);
    }

    bool parse_value(JVal &out, int depth) {
        if (depth > kMaxDepth) return false;
        skip_ws();
        if (pos_ >= src_.size()) return false;
        const char c = src_[pos_];
        if (c == '{') {
            ++pos_;
            out = JVal{};
            out.kind = JVal::Kind::Object;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            for (;;) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (pos_ >= src_.size() || src_[pos_] != ':') return false;
                ++pos_;
                JVal val;
                if (!parse_value(val, depth + 1)) return false;
                out.obj.emplace_back(std::move(key), std::move(val));
                skip_ws();
                if (pos_ >= src_.size()) return false;
                if (src_[pos_] == '}') {
                    ++pos_;
                    return true;
                }
                if (src_[pos_] != ',') return false;
                ++pos_;
            }
        }
        if (c == '[') {
            ++pos_;
            out = JVal{};
            out.kind = JVal::Kind::Array;
            skip_ws();
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            for (;;) {
                JVal elem;
                if (!parse_value(elem, depth + 1)) return false;
                out.arr.push_back(std::move(elem));
                skip_ws();
                if (pos_ >= src_.size()) return false;
                if (src_[pos_] == ']') {
                    ++pos_;
                    return true;
                }
                if (src_[pos_] != ',') return false;
                ++pos_;
            }
        }
        if (c == '"') {
            out = JVal{};
            out.kind = JVal::Kind::String;
            return parse_string(out.s);
        }
        if (c == 't' && src_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = JVal{};
            out.kind = JVal::Kind::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && src_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = JVal{};
            out.kind = JVal::Kind::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && src_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out = JVal{};
            out.kind = JVal::Kind::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            out = JVal{};
            out.kind = JVal::Kind::Number;
            return parse_number(out.n);
        }
        return false;
    }

    const std::string &src_;
    size_t pos_ = 0;
};

bool parse_json(const std::string &text, JVal &out) {
    JsonParser p(text);
    return p.parse(out);
}

std::filesystem::path utf8_path(const std::string &utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

bool read_file_text(const std::filesystem::path &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff sz = in.tellg();
    if (sz < 0 || sz > 4 * 1024 * 1024) return false;
    in.seekg(0, std::ios::beg);
    out.assign(static_cast<size_t>(sz), '\0');
    if (sz > 0) in.read(out.data(), sz);
    return in.good() || in.eof();
}

std::string localized_field(const JVal *node, const char *lang) {
    if (!node) return {};
    if (node->is_string()) return node->s;
    if (const JVal *v = node->find(lang)) return v->as_string();
    return {};
}

std::string to_lower_ascii(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c));
    }
    return out;
}

bool is_leap(int64_t year) { return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0; }

int64_t leap_years_before(int64_t year) {
    const int64_t y = year - 1;
    return y / 4 - y / 100 + y / 400;
}

int64_t days_since_epoch(int64_t year, int month, int day) {
    static const int kDaysBeforeMonth[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int64_t days = (year - 1970) * 365 + leap_years_before(year) - leap_years_before(1970);
    days += kDaysBeforeMonth[month - 1] + (month > 2 && is_leap(year) ? 1 : 0);
    return days + day - 1;
}

#ifdef _WIN32
HANDLE to_handle(intptr_t conn) { return reinterpret_cast<HANDLE>(conn); }
intptr_t from_handle(HANDLE h) { return h == INVALID_HANDLE_VALUE ? -1 : reinterpret_cast<intptr_t>(h); }
#else
void disable_sigpipe(int fd) {
#ifdef SO_NOSIGPIPE
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#else
    (void)fd;
#endif
}

bool set_nonblocking(int fd) {
    const int flags = ::fcntl(fd, F_GETFL);
    if (flags < 0) return false;
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

uint64_t steady_now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool connect_nonblocking(int fd, const sockaddr *sa, socklen_t sa_len, int timeout_ms) {
    if (!set_nonblocking(fd)) return false;
    if (::connect(fd, sa, sa_len) == 0) return true;
    if (errno != EINPROGRESS && errno != EAGAIN && errno != EWOULDBLOCK) return false;

    const uint64_t deadline = steady_now_ms() + static_cast<uint64_t>(std::max(1, timeout_ms));
    for (;;) {
        const uint64_t now = steady_now_ms();
        if (now >= deadline) return false;
        const int rem = static_cast<int>(std::min<uint64_t>(deadline - now, 1000));
        pollfd pfd{fd, POLLOUT, 0};
        const int rc = ::poll(&pfd, 1, rem);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (rc == 0) return false;
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return false;
        int err = 0;
        socklen_t err_len = sizeof err;
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &err_len) != 0 || err != 0) return false;
        return true;
    }
}

bool send_all_bounded(int fd, const char *data, size_t len, int timeout_ms) {
    const uint64_t deadline = steady_now_ms() + static_cast<uint64_t>(std::max(1, timeout_ms));
    size_t off = 0;
    while (off < len) {
        const ssize_t w = ::send(fd, data + off, len - off, MSG_NOSIGNAL);
        if (w > 0) {
            off += static_cast<size_t>(w);
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            const uint64_t now = steady_now_ms();
            if (now >= deadline) return false;
            const int rem = static_cast<int>(std::min<uint64_t>(deadline - now, 1000));
            pollfd pfd{fd, POLLOUT, 0};
            const int rc = ::poll(&pfd, 1, rem);
            if (rc <= 0) {
                if (rc < 0 && errno == EINTR) continue;
                return false;
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return false;
            continue;
        }
        return false;
    }
    return true;
}

int open_tcp_channel(const std::string &spec, bool wait) {
    const size_t colon = spec.find(':');
    if (colon == std::string::npos || colon == 0) return -1;
    const std::string port_str = spec.substr(0, colon);
    for (char c : port_str) {
        if (c < '0' || c > '9') return -1;
    }
    const long port = std::strtol(port_str.c_str(), nullptr, 10);
    if (port <= 0 || port > 65535) return -1;

    const std::string key = spec.substr(colon + 1);
    if (key.empty() || key.size() > 128 || key.find('\n') != std::string::npos || key.find('\r') != std::string::npos) {
        return -1;
    }

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    disable_sigpipe(fd);

    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(static_cast<uint16_t>(port));
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int timeout_ms = wait ? 150 : 25;
    if (!connect_nonblocking(fd, reinterpret_cast<const sockaddr *>(&sa), sizeof sa, timeout_ms)) {
        ::close(fd);
        return -1;
    }

    const std::string handshake = key + "\n";
    if (!send_all_bounded(fd, handshake.data(), handshake.size(), timeout_ms)) {
        ::close(fd);
        return -1;
    }

    return fd;
}
#endif

} // namespace

// ---- AchievementDef localization ----

const std::string &AchievementDef::name(const std::string &lang) const {
    const std::string *pick = &name_en;
    if (lang.rfind("fr", 0) == 0) pick = &name_fr;
    else if (lang.rfind("it", 0) == 0) pick = &name_it;
    else if (lang.rfind("ja", 0) == 0) pick = &name_ja;
    else if (lang.rfind("es", 0) == 0) pick = &name_es;
    else if (lang.rfind("de", 0) == 0) pick = &name_de;
    return pick->empty() ? name_en : *pick;
}

const std::string &AchievementDef::description(const std::string &lang) const {
    const std::string *pick = &desc_en;
    if (lang.rfind("fr", 0) == 0) pick = &desc_fr;
    else if (lang.rfind("it", 0) == 0) pick = &desc_it;
    else if (lang.rfind("ja", 0) == 0) pick = &desc_ja;
    else if (lang.rfind("es", 0) == 0) pick = &desc_es;
    else if (lang.rfind("de", 0) == 0) pick = &desc_de;
    return pick->empty() ? desc_en : *pick;
}

// ---- Pure runtime hook helpers ----

bool is_ie3_title_cro(const std::string &module_name) {
    std::string s = to_lower_ascii(module_name);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".cro") == 0) s.resize(s.size() - 4);
    return s == "ina_menu" || s.rfind("ina_menu_", 0) == 0 || s.rfind("ina_menu3", 0) == 0;
}

bool is_ie3_gameplay_cro(const std::string &module_name) {
    std::string s = to_lower_ascii(module_name);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".cro") == 0) s.resize(s.size() - 4);
    return s.rfind("ina_main", 0) == 0;
}

bool is_ie3_save_filename(const std::string &filename) {
    const std::string s = to_lower_ascii(filename);
    constexpr const char *kPrefix = "ina3";
    constexpr const char *kSuffix = "_save.dat";
    constexpr size_t kMinLen = 4 + 9; // "ina3" + "_save.dat"
    if (s.size() < kMinLen) return false;
    return s.compare(0, 4, kPrefix) == 0 && s.compare(s.size() - 9, 9, kSuffix) == 0;
}

bool file_has_nonzero_bytes(const std::filesystem::path &path) {
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    char buf[4096];
    while (in) {
        in.read(buf, sizeof buf);
        const std::streamsize got = in.gcount();
        for (std::streamsize i = 0; i < got; ++i) {
            if (buf[i] != 0) return true;
        }
    }
    return false;
}

std::string local_timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    const int64_t local_seconds = days_since_epoch(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday) * 86400 +
                                  local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec;
    const int64_t offset_minutes = (local_seconds - static_cast<int64_t>(now)) / 60;
    const int64_t magnitude = offset_minutes < 0 ? -offset_minutes : offset_minutes;

    char date[32];
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &local);
    char zone[16];
    std::snprintf(zone, sizeof zone, "%c%02d:%02d", offset_minutes < 0 ? '-' : '+',
                  static_cast<int>(magnitude / 60 % 100), static_cast<int>(magnitude % 60));
    return std::string(date) + zone;
}

std::string short_date(const std::string &iso_timestamp) {
    if (iso_timestamp.size() >= 10) return iso_timestamp.substr(0, 10);
    return iso_timestamp;
}

std::filesystem::path find_definitions_path(const std::filesystem::path &exe_dir,
                                            const std::filesystem::path &data_dir) {
    std::vector<std::filesystem::path> candidates;
    if (!exe_dir.empty()) {
        candidates.push_back(exe_dir / "achievements" / "achievements.json");
        if (exe_dir.has_parent_path()) {
            candidates.push_back(exe_dir.parent_path() / "achievements" / "achievements.json");
        }
    }
    if (!data_dir.empty()) {
        candidates.push_back(data_dir / "achievements" / "achievements.json");
    }
    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    if (!ec && !cwd.empty()) {
        candidates.push_back(cwd / "achievements" / "achievements.json");
        candidates.push_back(cwd / "config" / "ie3_eur" / "achievements" / "achievements.json");
    }
    for (const auto &p : candidates) {
        ec.clear();
        if (std::filesystem::is_regular_file(p, ec) && !ec) return p;
    }
    return {};
}

// ---- RlSessionClient ----

RlSessionClient::~RlSessionClient() { shutdown(0); }

uint64_t RlSessionClient::now_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string RlSessionClient::utf8_truncate(const std::string &text, size_t max_bytes) {
    if (text.size() <= max_bytes) return text;
    size_t len = max_bytes;
    while (len > 0 && (static_cast<unsigned char>(text[len]) & 0xC0u) == 0x80u) --len;
    return text.substr(0, len);
}

std::string RlSessionClient::encode_hello(const std::string &game_id, const std::string &version,
                                          const std::string &console) {
    std::ostringstream out;
    out << "{\"t\":\"hello\",\"sdk\":" << kSdkVersion << ",\"console\":" << json_escape(console)
        << ",\"memory\":false";
    if (!game_id.empty()) out << ",\"game\":" << json_escape(game_id);
    if (!version.empty()) out << ",\"version\":" << json_escape(version);
    out << "}\n";
    return out.str();
}

std::string RlSessionClient::encode_event(const std::string &name, uint64_t frame, bool earlier) {
    std::ostringstream out;
    out << "{\"t\":\"event\",\"name\":" << json_escape(name);
    if (earlier) out << ",\"earlier\":true";
    out << ",\"frame\":" << frame << "}\n";
    return out.str();
}

std::string RlSessionClient::encode_presence(const std::string &text) {
    return std::string("{\"t\":\"presence\",\"text\":") + json_escape(utf8_truncate(text, kMaxPresenceBytes)) +
           "}\n";
}

std::string RlSessionClient::encode_save_loaded(uint64_t frame) {
    std::ostringstream out;
    out << "{\"t\":\"save_loaded\",\"frame\":" << frame << "}\n";
    return out.str();
}

std::string RlSessionClient::encode_casual(const std::string &reason) {
    return std::string("{\"t\":\"casual\",\"reason\":") + json_escape(reason) + "}\n";
}

void RlSessionClient::set_info(const std::string &game_id, const std::string &version) {
    std::lock_guard lk(mutex_);
    game_ = game_id;
    version_ = version;
}

void RlSessionClient::set_session(const std::string &session) {
    std::lock_guard lk(mutex_);
    session_ = session;
}

uint64_t RlSessionClient::frame_count() const {
    std::lock_guard lk(mutex_);
    return frame_;
}

intptr_t RlSessionClient::open_conn(const std::string &addr, bool wait) const {
    if (addr.empty()) return kNoConn;
#ifdef _WIN32
    std::string path = addr.rfind("\\\\.\\pipe\\", 0) == 0 ? addr : ("\\\\.\\pipe\\" + addr);
    HANDLE h = INVALID_HANDLE_VALUE;
    const int attempts = wait ? 2 : 1;
    for (int i = 0; i < attempts; ++i) {
        h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY || !wait) break;
        if (!WaitNamedPipeA(path.c_str(), 100)) break;
    }
    if (h != INVALID_HANDLE_VALUE) {
        DWORD mode = PIPE_READMODE_BYTE | PIPE_NOWAIT;
        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
    }
    return from_handle(h);
#else
    if (addr.rfind("tcp:", 0) == 0) return open_tcp_channel(addr.substr(4), wait);
    sockaddr_un sa{};
    if (addr.size() >= sizeof sa.sun_path) return kNoConn;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return kNoConn;
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    disable_sigpipe(fd);
    sa.sun_family = AF_UNIX;
    std::memcpy(sa.sun_path, addr.c_str(), addr.size() + 1);
    const int timeout_ms = wait ? 150 : 25;
    if (!connect_nonblocking(fd, reinterpret_cast<const sockaddr *>(&sa), sizeof sa, timeout_ms)) {
        ::close(fd);
        return kNoConn;
    }
    return fd;
#endif
}

void RlSessionClient::close_conn_locked() {
    if (conn_ != kNoConn) {
#ifdef _WIN32
        CloseHandle(to_handle(conn_));
#else
        ::close(static_cast<int>(conn_));
#endif
        conn_ = kNoConn;
        retry_at_ = now_ms() + kRetryMs;
    }
    connected_.store(false, std::memory_order_release);
    qoff_ = 0;
    inbuf_.clear();
}

long RlSessionClient::write_some_locked(const char *data, size_t len) const {
    if (conn_ == kNoConn) return -1;
#ifdef _WIN32
    DWORD written = 0;
    if (!WriteFile(to_handle(conn_), data, static_cast<DWORD>(len), &written, nullptr)) {
        return GetLastError() == ERROR_PIPE_BUSY ? 0 : -1;
    }
    return static_cast<long>(written);
#else
    const ssize_t w = ::send(static_cast<int>(conn_), data, len, MSG_NOSIGNAL);
    if (w >= 0) return static_cast<long>(w);
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
#endif
}

int RlSessionClient::read_some_locked(char *buf, size_t cap) const {
    if (conn_ == kNoConn) return -1;
#ifdef _WIN32
    DWORD avail = 0;
    if (!PeekNamedPipe(to_handle(conn_), nullptr, 0, nullptr, &avail, nullptr)) return -1;
    if (avail == 0) return 0;
    if (avail > static_cast<DWORD>(cap)) avail = static_cast<DWORD>(cap);
    DWORD got = 0;
    if (!ReadFile(to_handle(conn_), buf, avail, &got, nullptr) || got == 0) return -1;
    return static_cast<int>(got);
#else
    const ssize_t r = ::recv(static_cast<int>(conn_), buf, cap, 0);
    if (r > 0) return static_cast<int>(r);
    if (r == 0) return -1;
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
#endif
}

void RlSessionClient::enqueue_locked(std::string line, bool front) {
    if (front) {
        if (!queue_.empty() && queue_.front().rfind("{\"t\":\"hello\"", 0) == 0) return;
        if (queue_.size() >= kQueueMax) queue_.pop_back();
        queue_.push_front(std::move(line));
        qoff_ = 0;
        return;
    }
    if (queue_.size() >= kQueueMax) return;
    queue_.push_back(std::move(line));
}

void RlSessionClient::reconnect_locked() {
    if (addr_.empty() || conn_ != kNoConn) return;
    const uint64_t now = now_ms();
    if (now < retry_at_) return;
    retry_at_ = now + kRetryMs;
    conn_ = open_conn(addr_, false);
    if (conn_ == kNoConn) return;
    connected_.store(true, std::memory_order_release);
    qoff_ = 0;
    inbuf_.clear();
    last_presence_.clear();
    enqueue_locked(encode_hello(game_, version_, console_), true);
}

void RlSessionClient::flush_locked() {
    reconnect_locked();
    while (conn_ != kNoConn && !queue_.empty()) {
        const std::string &line = queue_.front();
        const long w = write_some_locked(line.data() + qoff_, line.size() - qoff_);
        if (w < 0) {
            close_conn_locked();
            return;
        }
        qoff_ += static_cast<size_t>(w);
        if (qoff_ < line.size()) return;
        queue_.pop_front();
        qoff_ = 0;
    }
}

void RlSessionClient::handle_line_locked(const std::string &line) {
    JVal msg;
    if (!parse_json(line, msg) || !msg.is_object()) return;
    const JVal *t = msg.find("t");
    if (!t || !t->is_string()) return;
    if (t->s == "quiet") {
        quiet_toasts_.store(true, std::memory_order_release);
    } else if (t->s == "list") {
        send_line_locked("{\"t\":\"list_ok\",\"rules\":0,\"boards\":0,\"presence\":false}\n", false);
    }
}

void RlSessionClient::pump_locked() {
    if (conn_ == kNoConn) return;
    char chunk[2048];
    for (;;) {
        const int r = read_some_locked(chunk, sizeof chunk);
        if (r < 0) {
            close_conn_locked();
            return;
        }
        if (r == 0) return;
        if (inbuf_.size() + static_cast<size_t>(r) > kMaxLine) {
            inbuf_.clear();
            continue;
        }
        inbuf_.append(chunk, static_cast<size_t>(r));
        for (;;) {
            const size_t nl = inbuf_.find('\n');
            if (nl == std::string::npos) break;
            std::string line = inbuf_.substr(0, nl);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            inbuf_.erase(0, nl + 1);
            if (!line.empty()) handle_line_locked(line);
        }
    }
}

void RlSessionClient::test_say_locked(const std::string &line) {
    std::fprintf(stderr, "[Recomp Achievements] %s\n", line.c_str());
    if (test_log_.is_open()) {
        test_log_ << line << '\n';
        test_log_.flush();
    }
}

void RlSessionClient::test_print_event_locked(const std::string &name, bool earlier) {
    const char *had = earlier ? " (already had it: kept, never Ranked)" : "";
    if (test_has_list_) {
        const TestEntry *match = nullptr;
        for (const TestEntry &entry : test_entries_) {
            if (entry.event == name) {
                match = &entry;
                break;
            }
        }
        if (match) {
            test_say_locked("Unlocked #" + std::to_string(match->id) + " \"" + match->title + "\" from event \"" +
                            name + "\"" + had);
        } else {
            test_say_locked("PROBLEM: event \"" + name + "\" isn't on your list, so it unlocks nothing. Check the spelling.");
        }
    } else {
        test_say_locked("Event \"" + name + "\"" + had);
    }
}

bool RlSessionClient::start_test_mode_locked() {
    const char *path = std::getenv("RL_ACH_TEST");
    if (!path || !*path || std::strcmp(path, "0") == 0) return false;

    const char *log_env = std::getenv("RL_ACH_TEST_LOG");
    const std::string log_path = (log_env && *log_env) ? std::string(log_env) : std::string("rl_achievements_test.log");
    test_log_.open(utf8_path(log_path), std::ios::binary | std::ios::trunc);
    test_mode_.store(true, std::memory_order_release);
    active_.store(true, std::memory_order_release);
    test_has_list_ = false;
    test_entries_.clear();

    test_say_locked("Test Mode: no launcher, every unlock is written here (console \"" + console_ + "\", no memory reader)");
    if (std::strcmp(path, "1") != 0) {
        std::string text;
        JVal doc;
        if (!read_file_text(utf8_path(path), text) || !parse_json(text, doc) || !doc.is_object()) {
            test_say_locked(std::string("PROBLEM: could not read the list at ") + path + " (unreadable or invalid JSON)");
        } else {
            test_has_list_ = true;
            size_t ach_count = 0;
            if (const JVal *list = doc.find("achievements"); list && list->is_array()) {
                ach_count = list->arr.size();
                for (const JVal &item : list->arr) {
                    if (!item.is_object()) continue;
                    TestEntry entry;
                    if (const JVal *id = item.find("id")) entry.id = static_cast<uint32_t>(std::max(0, id->as_int(0)));
                    if (const JVal *title = item.find("title")) entry.title = title->as_string();
                    if (const JVal *ev = item.find("event")) entry.event = ev->as_string();
                    test_entries_.push_back(std::move(entry));
                }
            }
            size_t boards = 0;
            if (const JVal *lb = doc.find("leaderboards"); lb && lb->is_array()) boards = lb->arr.size();
            test_say_locked("List: " + std::to_string(ach_count) +
                            " achievements, memory rules running: 0, leaderboards: " + std::to_string(boards));
        }
    }
    return true;
}

void RlSessionClient::send_line_locked(std::string line, bool keep) {
    if (addr_.empty()) return;
    if (keep || conn_ != kNoConn) enqueue_locked(std::move(line), false);
    flush_locked();
}

bool RlSessionClient::init(const std::string &console) {
    std::lock_guard lk(mutex_);
    if (ready_) return conn_ != kNoConn;

    ready_ = true;
    console_ = console.empty() ? std::string("3ds") : console;
    frame_ = 0;
    qoff_ = 0;
    retry_at_ = 0;
    queue_.clear();
    inbuf_.clear();
    last_presence_.clear();
    casual_reasons_.clear();
    if (test_log_.is_open()) test_log_.close();
    test_has_list_ = false;
    test_entries_.clear();
    quiet_toasts_.store(false, std::memory_order_release);
    connected_.store(false, std::memory_order_release);
    test_mode_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);

    std::string session = session_;
    if (session.empty()) {
        const char *env = std::getenv("RL_SESSION");
        if (env && *env) session = env;
    }
    if (session.empty()) {
        start_test_mode_locked();
        return false;
    }

    addr_ = session;
    active_.store(true, std::memory_order_release);
    conn_ = open_conn(addr_, true);
    if (conn_ == kNoConn) {
        retry_at_ = now_ms() + kRetryMs;
        return false;
    }
    connected_.store(true, std::memory_order_release);
    enqueue_locked(encode_hello(game_, version_, console_), true);
    flush_locked();
    return conn_ != kNoConn;
}

void RlSessionClient::frame() {
    std::lock_guard lk(mutex_);
    if (!ready_) return;
    ++frame_;
    if (addr_.empty()) return;
    pump_locked();
    flush_locked();
}

void RlSessionClient::send_event(const std::string &name, bool earlier) {
    if (name.empty()) return;
    std::lock_guard lk(mutex_);
    if (!ready_) return;
    if (test_mode_.load(std::memory_order_acquire)) {
        test_print_event_locked(name, earlier);
        return;
    }
    if (addr_.empty()) return;
    send_line_locked(encode_event(name, frame_, earlier), true);
}

void RlSessionClient::send_presence(const std::string &text) {
    std::lock_guard lk(mutex_);
    if (!ready_) return;
    const bool in_test = test_mode_.load(std::memory_order_acquire);
    if (!in_test && addr_.empty()) return;
    const std::string clipped = utf8_truncate(text, kMaxPresenceBytes);
    if (clipped == last_presence_) return;
    last_presence_ = clipped;
    if (in_test) {
        test_say_locked("Now playing: " + last_presence_);
        return;
    }
    send_line_locked(encode_presence(last_presence_), false);
}

void RlSessionClient::send_save_loaded() {
    std::lock_guard lk(mutex_);
    if (!ready_) return;
    if (test_mode_.load(std::memory_order_acquire)) {
        test_say_locked("Save loaded: unlocks in the next few seconds count as Casual");
        return;
    }
    if (addr_.empty()) return;
    send_line_locked(encode_save_loaded(frame_), true);
}

void RlSessionClient::send_casual(const std::string &reason) {
    if (reason.empty()) return;
    std::lock_guard lk(mutex_);
    if (!ready_) return;
    const bool in_test = test_mode_.load(std::memory_order_acquire);
    if (!in_test && addr_.empty()) return;
    if (!casual_reasons_.insert(reason).second) return;
    if (in_test) {
        test_say_locked("From now on unlocks count as Casual (" + reason + ")");
        return;
    }
    send_line_locked(encode_casual(reason), true);
}

void RlSessionClient::shutdown(uint64_t drain_ms) {
    std::unique_lock lk(mutex_);
    if (!ready_) return;
    const uint64_t until = now_ms() + drain_ms;
    while (!addr_.empty() && !queue_.empty()) {
        flush_locked();
        if (queue_.empty() || conn_ == kNoConn || now_ms() >= until) break;
        lk.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        lk.lock();
    }
    close_conn_locked();
    queue_.clear();
    addr_.clear();
    session_.clear();
    last_presence_.clear();
    casual_reasons_.clear();
    retry_at_ = 0;
    frame_ = 0;
    if (test_mode_.load(std::memory_order_acquire)) {
        test_say_locked("Test Mode: game closed");
    }
    if (test_log_.is_open()) test_log_.close();
    test_has_list_ = false;
    test_entries_.clear();
    test_mode_.store(false, std::memory_order_release);
    quiet_toasts_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);
    ready_ = false;
}

// ---- AchievementsManager ----

AchievementsManager::~AchievementsManager() { shutdown(); }

bool AchievementsManager::load_definitions(const std::filesystem::path &path) {
    std::lock_guard lk(mutex_);
    defs_.clear();
    if (path.empty()) return false;
    std::string text;
    if (!read_file_text(path, text)) return false;
    JVal doc;
    if (!parse_json(text, doc) || !doc.is_object()) return false;
    const JVal *list = doc.find("achievements");
    if (!list || !list->is_array()) return false;

    for (const JVal &item : list->arr) {
        if (!item.is_object()) continue;
        AchievementDef def;
        if (const JVal *id = item.find("id")) def.id = id->as_string();
        if (def.id.empty()) continue;
        const bool dup = std::any_of(defs_.begin(), defs_.end(), [&](const AchievementDef &o) { return o.id == def.id; });
        if (dup) continue;
        if (const JVal *tp = item.find("type")) def.type = tp->as_string();

        const JVal *name = item.find("name");
        if (!name) name = item.find("title");
        const JVal *desc = item.find("description");

        def.name_en = localized_field(name, "en");
        def.name_fr = localized_field(name, "fr");
        def.name_it = localized_field(name, "it");
        def.name_ja = localized_field(name, "ja");
        def.name_es = localized_field(name, "es");
        def.name_de = localized_field(name, "de");
        if (def.name_en.empty()) def.name_en = !def.name_fr.empty() ? def.name_fr : def.id;

        def.desc_en = localized_field(desc, "en");
        def.desc_fr = localized_field(desc, "fr");
        def.desc_it = localized_field(desc, "it");
        def.desc_ja = localized_field(desc, "ja");
        def.desc_es = localized_field(desc, "es");
        def.desc_de = localized_field(desc, "de");
        if (def.desc_en.empty()) def.desc_en = def.desc_fr;

        if (const JVal *pts = item.find("points")) def.points = std::max(0, pts->as_int(0));
        if (const JVal *sec = item.find("secret")) def.secret = sec->as_bool(false);
        else if (const JVal *hid = item.find("hidden")) def.secret = hid->as_bool(false);

        defs_.push_back(std::move(def));
    }
    return true;
}

bool AchievementsManager::load_state(const std::filesystem::path &state_path) {
    std::lock_guard lk(mutex_);
    state_path_ = state_path;
    state_.clear();
    if (state_path.empty()) return false;
    std::string text;
    if (!read_file_text(state_path, text)) return false;
    JVal doc;
    if (!parse_json(text, doc) || !doc.is_object()) return false;
    const JVal *list = doc.find("achievements");
    if (!list || !list->is_array()) return false;

    for (const JVal &item : list->arr) {
        if (!item.is_object()) continue;
        const JVal *id = item.find("id");
        if (!id || !id->is_string() || id->s.empty()) continue;
        AchievementStatus st;
        if (const JVal *u = item.find("unlocked")) st.unlocked = u->as_bool(false);
        if (const JVal *at = item.find("unlocked_at")) st.unlocked_at = at->as_string();
        auto it = std::find_if(state_.begin(), state_.end(), [&](const auto &e) { return e.first == id->s; });
        if (it == state_.end()) state_.emplace_back(id->s, std::move(st));
        else if (st.unlocked) it->second = std::move(st);
    }
    return true;
}

const AchievementStatus *AchievementsManager::find_status_locked(const std::string &id) const {
    auto it = std::find_if(state_.begin(), state_.end(), [&](const auto &e) { return e.first == id; });
    return it == state_.end() ? nullptr : &it->second;
}

bool AchievementsManager::save_state_locked() const {
    if (state_path_.empty()) return true;

    std::vector<std::pair<std::string, AchievementStatus>> ordered;
    ordered.reserve(defs_.size() + state_.size());
    for (const AchievementDef &d : defs_) {
        const AchievementStatus *st = find_status_locked(d.id);
        ordered.emplace_back(d.id, st ? *st : AchievementStatus{});
    }
    // Preserve unlocked entries that may belong to newer or custom catalogues.
    for (const auto &[id, st] : state_) {
        const bool known = std::any_of(defs_.begin(), defs_.end(), [&](const AchievementDef &d) { return d.id == id; });
        if (!known && st.unlocked) ordered.emplace_back(id, st);
    }

    std::ostringstream out;
    out << "{\n  \"version\": 1,\n  \"achievements\": [";
    for (size_t i = 0; i < ordered.size(); ++i) {
        const auto &[id, st] = ordered[i];
        if (i > 0) out << ',';
        out << "\n    {\"id\": " << json_escape(id) << ", \"unlocked\": " << (st.unlocked ? "true" : "false")
            << ", \"unlocked_at\": ";
        if (st.unlocked && !st.unlocked_at.empty()) out << json_escape(st.unlocked_at);
        else out << "null";
        out << "}";
    }
    if (!ordered.empty()) out << '\n';
    out << "  ]\n}\n";
    const std::string payload = out.str();

    std::error_code ec;
    if (state_path_.has_parent_path()) std::filesystem::create_directories(state_path_.parent_path(), ec);
    std::filesystem::path tmp = state_path_;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        f.flush();
        if (!f.good()) {
            f.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }

    ec.clear();
    std::filesystem::rename(tmp, state_path_, ec);
#ifdef _WIN32
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(state_path_, rm_ec);
        ec.clear();
        std::filesystem::rename(tmp, state_path_, ec);
    }
#endif
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        return false;
    }
    return true;
}

bool AchievementsManager::save_state() const {
    std::lock_guard lk(mutex_);
    return save_state_locked();
}

void AchievementsManager::clear() {
    std::lock_guard lk(mutex_);
    defs_.clear();
    state_.clear();
    state_path_.clear();
    pending_popups_.clear();
    gameplay_cro_loaded_ = false;
    story_active_ = false;
    last_scene_serial_ = 0;
    consecutive_3d_scenes_ = 0;
}

bool AchievementsManager::unlock(const std::string &id) {
    if (id.empty()) return false;
    bool newly_unlocked = false;
    {
        std::lock_guard lk(mutex_);
        if (defs_.empty()) return false;
        const bool known = std::any_of(defs_.begin(), defs_.end(), [&](const AchievementDef &d) { return d.id == id; });
        if (!known) return false;
        auto it = std::find_if(state_.begin(), state_.end(), [&](const auto &e) { return e.first == id; });
        if (it != state_.end() && it->second.unlocked) return false;
        AchievementStatus st;
        st.unlocked = true;
        st.unlocked_at = local_timestamp();
        if (it == state_.end()) state_.emplace_back(id, std::move(st));
        else it->second = std::move(st);
        save_state_locked();
        pending_popups_.push_back(id);
        newly_unlocked = true;
    }
    if (newly_unlocked) rl_.send_event(id, false);
    return newly_unlocked;
}

void AchievementsManager::on_cro_loaded(const std::string &module_name) {
    if (is_ie3_title_cro(module_name)) {
        unlock("first_launch");
    } else if (is_ie3_gameplay_cro(module_name)) {
        {
            std::lock_guard lk(mutex_);
            gameplay_cro_loaded_ = true;
            consecutive_3d_scenes_ = 0;
        }
        // IE3 unloads ina_menu and loads ina_main3ogre BEFORE showing the title screen (1.7.c-29),
        // so bare ina_main* load only confirms boot, never Story mode entry.
        unlock("first_launch");
    }
}

void AchievementsManager::on_cro_modules_changed(const std::vector<std::string> &loaded_modules) {
    const bool has_main = std::any_of(loaded_modules.begin(), loaded_modules.end(),
                                      [](const std::string &m) { return is_ie3_gameplay_cro(m); });
    std::lock_guard lk(mutex_);
    if (!has_main) {
        gameplay_cro_loaded_ = false;
        story_active_ = false;
        consecutive_3d_scenes_ = 0;
    } else {
        gameplay_cro_loaded_ = true;
    }
}

bool AchievementsManager::on_scene_3d_state(bool bottom_has_3d, uint64_t scene_serial) {
    bool newly_entered = false;
    bool active = false;
    {
        std::lock_guard lk(mutex_);
        if (!gameplay_cro_loaded_) return false;
        if (story_active_) return true;
        if (scene_serial != 0 && scene_serial == last_scene_serial_) return false;
        last_scene_serial_ = scene_serial;
        if (bottom_has_3d) {
            if (++consecutive_3d_scenes_ >= kStory3dScenesRequired) {
                story_active_ = true;
                newly_entered = true;
            }
        } else {
            consecutive_3d_scenes_ = 0;
        }
        active = story_active_;
    }
    if (newly_entered) unlock("kickoff_story");
    return active;
}

void AchievementsManager::unlock_story_progress(uint8_t chapter, uint32_t battles_4v4_won, uint16_t matches_11v11_won) {
    if (battles_4v4_won >= 1) unlock("first_4v4_win");
    // The 11v11 win counter (save 0x1050) only counts matches outside the story: it stays 0 after
    // the story wins over Australia, Qatar and Korea. Chapter 3 is reached only by beating Australia.
    if (matches_11v11_won >= 1 || chapter >= 3) unlock("first_11v11_win");
    static constexpr const char *kChapterIds[9] = {
        "chapter_02", "chapter_03", "chapter_04", "chapter_05", "chapter_06",
        "chapter_07", "chapter_08", "chapter_09", "chapter_10",
    };
    for (uint8_t ch = 2; ch <= 10; ++ch) {
        if (chapter >= ch) unlock(kChapterIds[ch - 2]);
    }
    // Key story matches: each one closes a chapter, so reaching the next chapter proves the win.
    for (const StoryMatchMilestone &m : kStoryMatchMilestones) {
        if (chapter >= m.chapter_after_win) unlock(m.id);
    }
    if (chapter > 10) unlock("story_finished");
}

void AchievementsManager::unlock_save_progress(uint8_t team_level, uint8_t roster_count) {
    for (const SaveMilestone &m : kTeamLevelMilestones) {
        if (team_level >= m.threshold) unlock(m.id);
    }
    for (const SaveMilestone &m : kRosterMilestones) {
        if (roster_count >= m.threshold) unlock(m.id);
    }
}

void AchievementsManager::on_ie3_memory_state(const ie3_save::Ie3MemoryState &st) {
    if (!st.valid) return;
    if (st.scene_id == ie3_save::kSceneTitle || st.scene_id == ie3_save::kSceneLogo) {
        std::lock_guard lk(mutex_);
        story_active_ = false;
        consecutive_3d_scenes_ = 0;
        return;
    }
    if (st.pending_scene_id != 0) return;

    if (st.scene_id == ie3_save::kSceneAdventure) {
        if (st.live_chapter >= 1 && st.story_step >= ie3_save::kMinActiveStoryStep) {
            {
                std::lock_guard lk(mutex_);
                story_active_ = true;
            }
            unlock("kickoff_story");
        }
        unlock_story_progress(st.live_chapter, st.battles_4v4_won, st.matches_11v11_won);
    } else if (st.scene_id == ie3_save::kSceneEndroll) {
        unlock("story_finished");
    } else if (st.scene_id == ie3_save::kScenePlay) {
        std::lock_guard lk(mutex_);
        story_active_ = true;
    }
}

bool AchievementsManager::story_gameplay_active() const {
    std::lock_guard lk(mutex_);
    return story_active_;
}

void AchievementsManager::on_save_written(const std::filesystem::path &path, uint64_t bytes_written) {
    if (bytes_written == 0) return;
    if (!is_ie3_save_filename(path.filename().string())) return;
    const ie3_save::SaveData save = ie3_save::parse_file(path);
    if (!save.is_active()) return;

    unlock("first_save");
    {
        std::lock_guard lk(mutex_);
        if (gameplay_cro_loaded_) story_active_ = true;
    }
    unlock("kickoff_story");
    unlock_story_progress(save.chapter, save.battles_4v4_won, save.matches_11v11_won);
    unlock_save_progress(save.team_level, save.roster_count);
}

bool AchievementsManager::has_definitions() const {
    std::lock_guard lk(mutex_);
    return !defs_.empty();
}

bool AchievementsManager::is_unlocked(const std::string &id) const {
    std::lock_guard lk(mutex_);
    const AchievementStatus *st = find_status_locked(id);
    return st && st->unlocked;
}

AchievementStatus AchievementsManager::status(const std::string &id) const {
    std::lock_guard lk(mutex_);
    const AchievementStatus *st = find_status_locked(id);
    return st ? *st : AchievementStatus{};
}

int AchievementsManager::unlocked_count() const {
    std::lock_guard lk(mutex_);
    int n = 0;
    for (const AchievementDef &d : defs_) {
        const AchievementStatus *st = find_status_locked(d.id);
        if (st && st->unlocked) ++n;
    }
    return n;
}

int AchievementsManager::total_count() const {
    std::lock_guard lk(mutex_);
    return static_cast<int>(defs_.size());
}

int AchievementsManager::unlocked_points() const {
    std::lock_guard lk(mutex_);
    int pts = 0;
    for (const AchievementDef &d : defs_) {
        const AchievementStatus *st = find_status_locked(d.id);
        if (st && st->unlocked) pts += d.points;
    }
    return pts;
}

int AchievementsManager::total_points() const {
    std::lock_guard lk(mutex_);
    int pts = 0;
    for (const AchievementDef &d : defs_) pts += d.points;
    return pts;
}

std::vector<AchievementDef> AchievementsManager::definitions() const {
    std::lock_guard lk(mutex_);
    return defs_;
}

std::vector<AchievementView> AchievementsManager::snapshot(const std::string &lang, const std::string &secret_title,
                                                           const std::string &secret_desc) const {
    std::lock_guard lk(mutex_);
    std::vector<AchievementView> out;
    out.reserve(defs_.size());
    for (const AchievementDef &d : defs_) {
        const AchievementStatus *st = find_status_locked(d.id);
        const bool unlocked = st && st->unlocked;
        const bool masked = d.secret && !unlocked;
        AchievementView v;
        v.id = d.id;
        v.name = masked ? secret_title : d.name(lang);
        v.description = masked ? secret_desc : d.description(lang);
        v.points = d.points;
        v.secret = d.secret;
        v.unlocked = unlocked;
        v.unlocked_at = unlocked ? st->unlocked_at : std::string();
        out.push_back(std::move(v));
    }
    std::stable_sort(out.begin(), out.end(), [](const AchievementView &a, const AchievementView &b) {
        if (a.unlocked != b.unlocked) return a.unlocked;
        return a.unlocked && a.unlocked_at > b.unlocked_at;
    });
    return out;
}

bool AchievementsManager::pop_popup(PopupEvent &out, const std::string &lang) {
    std::lock_guard lk(mutex_);
    while (!pending_popups_.empty()) {
        std::string id = std::move(pending_popups_.front());
        pending_popups_.pop_front();
        auto it = std::find_if(defs_.begin(), defs_.end(), [&](const AchievementDef &d) { return d.id == id; });
        if (it == defs_.end()) continue;
        out.id = it->id;
        out.name = it->name(lang);
        out.description = it->description(lang);
        out.points = it->points;
        return true;
    }
    return false;
}

void AchievementsManager::set_rl_info(const std::string &game_id, const std::string &version) {
    rl_.set_info(game_id, version);
}

bool AchievementsManager::init_rl_session(const std::string &explicit_session) {
    if (!explicit_session.empty()) rl_.set_session(explicit_session);
    const bool connected = rl_.init("3ds");
    if (rl_.active()) {
        std::vector<std::string> prior;
        {
            std::lock_guard lk(mutex_);
            for (const AchievementDef &d : defs_) {
                const AchievementStatus *st = find_status_locked(d.id);
                if (st && st->unlocked) prior.push_back(d.id);
            }
        }
        for (const std::string &id : prior) rl_.send_event(id, true);
    }
    return connected;
}

void AchievementsManager::tick_rl_session() { rl_.frame(); }

void AchievementsManager::set_rl_presence(const std::string &text) { rl_.send_presence(text); }

void AchievementsManager::notify_rl_save_loaded() { rl_.send_save_loaded(); }

void AchievementsManager::notify_rl_casual(const std::string &reason) { rl_.send_casual(reason); }

bool AchievementsManager::rl_quiet_toasts() const { return rl_.quiet_toasts(); }

bool AchievementsManager::rl_test_mode() const { return rl_.test_mode(); }

void AchievementsManager::shutdown() { rl_.shutdown(150); }

AchievementsManager &manager() {
    static AchievementsManager instance;
    return instance;
}

} // namespace frontend::achievements
