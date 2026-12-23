// A minimal self-contained JSON value and parser (and a string writer), shared by the achievements
// engine and the mods' options (settings.json).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace frontend::json {

struct JVal {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;

    // Declared here, defaulted after the struct: implicit ones make Clang (libstdc++ and libc++)
    // instantiate std::pair<std::string, JVal> while JVal is still incomplete, and the files that
    // use JVal::find then fail to compile.
    JVal() = default;
    JVal(const JVal &);
    JVal(JVal &&) noexcept;
    JVal &operator=(const JVal &);
    JVal &operator=(JVal &&) noexcept;
    ~JVal();

    bool is_object() const { return kind == Kind::Object; }
    bool is_array() const { return kind == Kind::Array; }
    bool is_string() const { return kind == Kind::String; }
    bool is_number() const { return kind == Kind::Number; }
    bool is_bool() const { return kind == Kind::Bool; }

    // building a document
    static JVal object() { return of_kind(Kind::Object); }
    static JVal array() { return of_kind(Kind::Array); }
    static JVal of(bool v) {
        JVal j = of_kind(Kind::Bool);
        j.b = v;
        return j;
    }
    static JVal of(double v) {
        JVal j = of_kind(Kind::Number);
        j.n = v;
        return j;
    }
    static JVal of(std::string v) {
        JVal j = of_kind(Kind::String);
        j.s = std::move(v);
        return j;
    }
    static JVal of(const char *v) { return of(std::string(v)); }
    void push(JVal v) { arr.push_back(std::move(v)); }
    // replaces the member of that name, or adds one at the end
    void set(const std::string &key, JVal v);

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

private:
    static JVal of_kind(Kind k);
};

inline JVal::JVal(const JVal &) = default;
inline JVal::JVal(JVal &&) noexcept = default;
inline JVal &JVal::operator=(const JVal &) = default;
inline JVal &JVal::operator=(JVal &&) noexcept = default;
inline JVal::~JVal() = default;

inline JVal JVal::of_kind(Kind k) {
    JVal j;
    j.kind = k;
    return j;
}

inline void JVal::set(const std::string &key, JVal v) {
    for (auto &[name, member] : obj) {
        if (name != key) continue;
        member = std::move(v);
        return;
    }
    obj.emplace_back(key, std::move(v));
}

inline std::string json_escape(const std::string &text) {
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

inline void append_utf8(std::string &out, uint32_t cp) {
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

inline bool parse_json(const std::string &text, JVal &out) {
    JsonParser p(text);
    return p.parse(out);
}

} // namespace frontend::json
