// The project's own save file (.iesave) for Inazuma Eleven 3: see save_file.h.
//
// Copyright (c) 2026 NassCT. The same format and code as runtime/game/save_file.cpp of IE Recomp's DS
// engine (MIT), for the save of the 3DS game.
// SPDX-License-Identifier: MIT
#include "save_file.h"

#include "frontend/ie3_save.h"
#include "frontend/json_value.h"
#include "layout_tables.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <set>
#include <string_view>

namespace game {

namespace {

using Json = frontend::json::JVal;

const Json &get(const Json &object, const char *key) {
    static const Json missing;
    const Json *found = object.find(key);
    return found ? *found : missing;
}

// where the game keeps its checksums (docs/IE3-SAVE.md)
constexpr uint32_t kHeaderCrc = 0x00, kHeaderEnd = 0x40;
constexpr uint32_t kSummaryCrc = 0x40, kSummaryEnd = 0xC8;
constexpr uint32_t kDataCrc = 0x44, kDataEnd = 0x5A68;
constexpr uint32_t kDataSize = 0x4C;
constexpr uint32_t kExtraCrc = 0x94, kExtraEnd = 0xFC70;
constexpr uint32_t kUsed = 0x24, kHasExtra = 0x25;
constexpr char kMagic[16] = "INAZUMA_ELEVEN3";

constexpr size_t kLineWidth = 110;   // of the file's text
constexpr size_t kUnreadChunk = 48; // bytes a line of "unread" holds at most
constexpr size_t kZeroGap = 8;       // that many 0 in a row are left out of "unread"
constexpr size_t kFillRun = 32;      // that many equal bytes in a row are written as a fill

using Covered = std::bitset<kImageSize>;

uint32_t load32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

const Field *find_field(const Field *fields, size_t count, std::string_view path) {
    for (size_t k = 0; k < count; k++) {
        if (path == fields[k].path) return &fields[k];
    }
    return nullptr;
}

size_t element_size(Type type) { // of a scalar, a count or a word; 0 for the others
    switch (type) {
    case Type::U8:
    case Type::I8:
    case Type::Text:
    case Type::Counts: return 1;
    case Type::U16:
    case Type::I16: return 2;
    case Type::U32:
    case Type::I32:
    case Type::Words: return 4;
    case Type::Flags:
    case Type::Record: break;
    }
    return 0;
}

size_t field_size(const Field &f) {
    if (f.type == Type::Record) return size_t(f.count) * f.record->size;
    if (f.type == Type::Flags) return f.count / 8;
    return f.count * element_size(f.type);
}

std::string hex_number(uint32_t v, int digits) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%0*X", digits, unsigned(v));
    return text;
}

std::string hex_bytes(const uint8_t *p, size_t n) {
    static const char *const kDigits = "0123456789abcdef";
    std::string out;
    out.reserve(n * 2);
    for (size_t k = 0; k < n; k++) {
        out.push_back(kDigits[p[k] >> 4]);
        out.push_back(kDigits[p[k] & 15]);
    }
    return out;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parse_hex_bytes(const std::string &text, std::vector<uint8_t> &out) {
    if (text.size() % 2) return false;
    for (size_t k = 0; k < text.size(); k += 2) {
        const int hi = hex_digit(text[k]), lo = hex_digit(text[k + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(uint8_t(hi << 4 | lo));
    }
    return true;
}

bool parse_hex_number(const Json &value, uint32_t& out) {
    const std::string &text = value.as_string();
    if (text.size() < 3 || text.size() > 10 || text[0] != '0' || text[1] != 'x') return false;
    out = 0;
    for (size_t k = 2; k < text.size(); k++) {
        const int d = hex_digit(text[k]);
        if (d < 0) return false;
        out = out << 4 | uint32_t(d);
    }
    return true;
}

// A whole number in [lo, hi].
bool whole(const Json &value, double lo, double hi, int64_t& out) {
    if (!value.is_number()) return false;
    const double n = value.n;
    if (!(n >= lo && n <= hi)) return false;
    out = int64_t(n);
    return double(out) == n;
}

// An index written as an object's key: "12".
bool parse_index(const std::string &text, uint32_t count, uint32_t& out) {
    if (text.empty() || text.size() > 6 || (text.size() > 1 && text[0] == '0')) return false;
    out = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        out = out * 10 + uint32_t(c - '0');
    }
    return out < count;
}

// --- text -----------------------------------------------------------------------------

// The game's one-byte letters in UTF-8, by byte; empty: not a letter (0x7B is the German sharp s).
const std::array<std::string, 256> &letters() {
    static const std::array<std::string, 256> table = [] {
        std::array<std::string, 256> t;
        t[0x20] = " ";
        for (int c = 0x21; c < 0xE0; c++) {
            if (c >= 0x7F && c < 0xA1) continue;
            const uint8_t byte = uint8_t(c);
            t[size_t(c)] = frontend::ie3_save::decode_ie3_text(&byte, 1);
        }
        return t;
    }();
    return table;
}

// "Raimon", or {"text", "bytes"} when the text has anything but one-byte letters (Japanese ones). What
// an older, longer text left after the 0 is not part of it (it goes under "unread"): `length` is the
// letters'.
Json text_value(const uint8_t *p, size_t n, size_t &length) {
    std::string text;
    bool all = true;
    for (length = 0; length < n && p[length]; length++) {
        const std::string &letter = letters()[p[length]];
        all = all && !letter.empty();
        text += letter;
    }
    if (all) return Json::of(text);
    Json both = Json::object();
    both.set("text", Json::of(frontend::ie3_save::decode_ie3_text(p, length)));
    both.set("bytes", Json::of(hex_bytes(p, length)));
    return both;
}

bool write_text(const Json &value, uint8_t *p, size_t n) {
    std::vector<uint8_t> bytes;
    if (value.is_object()) {
        if (!get(value, "bytes").is_string() || !parse_hex_bytes(get(value, "bytes").as_string(), bytes)) return false;
    } else {
        if (!value.is_string()) return false;
        const std::string text = value.as_string();
        for (size_t k = 0; k < text.size();) {
            size_t length = 0;
            for (size_t c = 0; c < letters().size() && !length; c++) {
                const std::string &letter = letters()[c];
                if (letter.empty() || text.compare(k, letter.size(), letter) != 0) continue;
                bytes.push_back(uint8_t(c));
                length = letter.size();
            }
            if (!length) return false;
            k += length;
        }
    }
    if (bytes.size() > n) return false;
    std::copy(bytes.begin(), bytes.end(), p);
    if (bytes.size() < n) p[bytes.size()] = 0;
    return true;
}

// --- one field ------------------------------------------------------------------------

uint32_t load(const uint8_t *p, size_t size) {
    uint32_t v = 0;
    for (size_t k = 0; k < size; k++) v |= uint32_t(p[k]) << (8 * k);
    return v;
}

void store(uint8_t *p, size_t size, uint32_t v) {
    for (size_t k = 0; k < size; k++) p[k] = uint8_t(v >> (8 * k));
}

double scalar(const uint8_t *p, Type type) {
    const uint32_t v = load(p, element_size(type));
    switch (type) {
        case Type::I8: return int8_t(v);
        case Type::I16: return int16_t(v);
        case Type::I32: return int32_t(v);
        default: return v;
    }
}

bool write_scalar(const Json &value, Type type, uint8_t *p) {
    const size_t size = element_size(type);
    const double span = double(uint64_t(1) << (8 * size));
    const bool is_signed = type == Type::I8 || type == Type::I16 || type == Type::I32;
    int64_t n = 0;
    if (!whole(value, is_signed ? -span / 2 : 0, is_signed ? span / 2 - 1 : span - 1, n)) return false;
    store(p, size, uint32_t(n));
    return true;
}

bool is_list(Type type) { return type == Type::Counts || type == Type::Words; }

bool any_covered(const Covered &covered, size_t at, size_t size) {
    for (size_t k = at; k < at + size; k++) {
        if (covered[k]) return true;
    }
    return false;
}

void cover(Covered &covered, size_t at, size_t size) {
    for (size_t k = at; k < at + size; k++) covered.set(k);
}

Json read_record(const Image &image, const Record &record, size_t at, Covered &covered, bool& any);

// The value of a field at `at` in the image; its bytes are marked as covered.
Json read_field(const Image &image, const Field &f, size_t at, Covered &covered) {
    const uint8_t *p = image.data() + at;
    const size_t size = field_size(f);
    switch (f.type) {
        case Type::Text: {
            size_t length = 0;
            Json text = text_value(p, size, length);
            cover(covered, at, std::min(size, length + 1));
            return text;
        }
        case Type::Flags: {
            cover(covered, at, size);
            Json bits = Json::array();
            for (uint32_t k = 0; k < f.count; k++) {
                if (p[k / 8] >> (k & 7) & 1) bits.push(Json::of(double(k)));
            }
            return bits;
        }
        case Type::Counts:
        case Type::Words: {
            const size_t each = element_size(f.type);
            Json list = Json::object();
            for (uint32_t k = 0; k < f.count; k++) {
                if (any_covered(covered, at + k * each, each)) continue;
                cover(covered, at + k * each, each);
                const uint32_t v = load(p + k * each, each);
                if (v) list.set(std::to_string(k), Json::of(double(v)));
            }
            return list;
        }
        case Type::Record: {
            bool any = false;
            if (f.count == 1) return read_record(image, *f.record, at, covered, any);
            Json list = Json::array();
            for (uint32_t k = 0; k < f.count; k++) {
                any = false;
                Json one = read_record(image, *f.record, at + k * f.record->size, covered, any);
                if (!any) continue;
                Json entry = Json::object();
                entry.set("slot", Json::of(double(k)));
                for (const auto &[name, value] : one.obj) entry.set(name, value);
                list.push(std::move(entry));
            }
            return list;
        }
        default: {
            cover(covered, at, size);
            const size_t each = element_size(f.type);
            if (f.count == 1) return Json::of(scalar(p, f.type));
            Json list = Json::array();
            for (uint32_t k = 0; k < f.count; k++) list.push(Json::of(scalar(p + k * each, f.type)));
            return list;
        }
    }
}

Json read_record(const Image &image, const Record &record, size_t at, Covered &covered, bool& any) {
    Json out = Json::object();
    for (size_t k = 0; k < record.field_count; k++) {
        const Field &f = record.fields[k];
        out.set(f.path, read_field(image, f, at + f.at, covered));
        const uint8_t *p = image.data() + at + f.at;
        any = any || std::any_of(p, p + field_size(f), [](uint8_t b) { return b != 0; });
    }
    return out;
}

bool write_record(const Json &value, const Record &record, Image &image, size_t at, bool slotted, std::string &error);

bool write_field(const Json &value, const Field &f, Image &image, size_t at, std::string &error) {
    uint8_t *p = image.data() + at;
    const auto bad = [&] {
        if (error.empty()) error = std::string("wrong value for ") + f.path;
        return false;
    };
    switch (f.type) {
        case Type::Text: return write_text(value, p, f.count) || bad();
        case Type::Flags: {
            if (!value.is_array()) return bad();
            std::fill(p, p + f.count / 8, uint8_t(0));
            for (const Json &bit : value.arr) {
                int64_t k = 0;
                if (!whole(bit, 0, double(f.count) - 1, k)) return bad();
                p[k / 8] |= uint8_t(1 << (k & 7));
            }
            return true;
        }
        case Type::Counts:
        case Type::Words: {
            if (!value.is_object()) return bad();
            const size_t each = element_size(f.type);
            for (const auto &[key, v] : value.obj) {
                uint32_t k = 0;
                if (!parse_index(key, f.count, k)) return bad();
                if (!write_scalar(v, f.type == Type::Counts ? Type::U8 : Type::U32, p + k * each)) return bad();
            }
            return true;
        }
        case Type::Record: {
            if (f.count == 1) return write_record(value, *f.record, image, at, false, error) || bad();
            if (!value.is_array()) return bad();
            std::set<int64_t> seen;
            for (const Json &entry : value.arr) {
                int64_t slot = 0;
                if (!whole(get(entry, "slot"), 0, double(f.count) - 1, slot) || !seen.insert(slot).second) return bad();
                if (!write_record(entry, *f.record, image, at + size_t(slot) * f.record->size, true, error)) return bad();
            }
            return true;
        }
        default: {
            const size_t each = element_size(f.type);
            if (f.count == 1) return write_scalar(value, f.type, p) || bad();
            if (!value.is_array() || value.arr.size() != f.count) return bad();
            for (uint32_t k = 0; k < f.count; k++) {
                if (!write_scalar(value.arr[k], f.type, p + k * each)) return bad();
            }
            return true;
        }
    }
}

bool write_record(const Json &value, const Record &record, Image &image, size_t at, bool slotted, std::string &error) {
    if (!value.is_object()) return false;
    for (const auto &[name, member] : value.obj) {
        if (slotted && name == "slot") continue;
        // "join_level": what the first files called the player's school (until 2026-12-24)
        const bool old_name = name == "join_level" && std::strcmp(record.name, "player") == 0;
        const Field *f = find_field(record.fields, record.field_count, old_name ? "school" : name);
        if (!f) {
            error = std::string("unknown field ") + record.name + "." + name;
            return false;
        }
        if (!write_field(member, *f, image, at + f->at, error)) return false;
    }
    return true;
}

// --- the state: fields in nested objects, "profile.money" -> state.profile.money ----------

void set_path(Json &root, const std::string &path, Json value) {
    const size_t dot = path.find('.');
    if (dot == std::string::npos) {
        root.set(path, std::move(value));
        return;
    }
    const std::string head = path.substr(0, dot);
    Json group = get(root, head.c_str()).is_object() ? get(root, head.c_str()) : Json::object();
    set_path(group, path.substr(dot + 1), std::move(value));
    root.set(head, std::move(group));
}

bool write_state(const Json &node, const std::string &prefix, Image &image,
                 std::string &error) {
    for (const auto &[name, value] : node.obj) {
        const std::string path = prefix + name;
        // The lists that skip what a field covers come after those fields in the layout, and only
        // hold the other elements: the order here does not matter.
        if (const Field *f = find_field(kFields, std::size(kFields), path)) {
            if (!write_field(value, *f, image, f->at, error)) return false;
            continue;
        }
        const std::string inside = path + ".";
        bool group = false;
        for (size_t k = 0; k < std::size(kFields) && !group; k++) {
            group = std::strncmp(kFields[k].path, inside.c_str(), inside.size()) == 0;
        }
        if (!group || !value.is_object()) {
            error = "unknown field " + path;
            return false;
        }
        if (!write_state(value, inside, image, error)) return false;
    }
    return true;
}

// --- what no field covers ---------------------------------------------------------------

const char *block_name(size_t at) {
    for (const Block &b : kBlocks) {
        if (at >= b.at && at < b.at + b.size) return b.name;
    }
    return "";
}

Json unread_list(const Image &image, const Covered &covered, bool named) {
    Json list = Json::array();
    const auto entry = [&](size_t at) {
        Json e = Json::object();
        e.set("at", Json::of(hex_number(uint32_t(at), 4)));
        if (named) e.set("in", Json::of(block_name(at)));
        return e;
    };
    size_t k = 0;
    while (k < image.size()) {
        if (covered[k] || image[k] == 0) {
            k++;
            continue;
        }
        size_t same = k;
        while (same < image.size() && !covered[same] && image[same] == image[k]) same++;
        if (same - k >= kFillRun) {
            Json e = entry(k);
            e.set("fill", Json::of(double(image[k])));
            e.set("count", Json::of(double(same - k)));
            list.push(std::move(e));
            k = same;
            continue;
        }
        size_t end = k, zeros = 0; // [k, end): up to the last byte that is not 0
        for (size_t j = k; j < image.size() && !covered[j] && j - k < kUnreadChunk && zeros < kZeroGap; j++) {
            if (image[j]) {
                end = j + 1;
                zeros = 0;
            } else {
                zeros++;
            }
        }
        Json e = entry(k);
        e.set("bytes", Json::of(hex_bytes(image.data() + k, end - k)));
        list.push(std::move(e));
        k = end;
    }
    return list;
}

bool write_unread(const Json &list, Image &image, std::string &error) {
    if (!list.is_array()) {
        error = "no list of unread bytes";
        return false;
    }
    for (const Json &e : list.arr) {
        uint32_t at = 0;
        std::vector<uint8_t> bytes;
        int64_t fill = 0, count = 0;
        bool ok = parse_hex_number(get(e, "at"), at);
        if (get(e, "bytes").is_string()) ok = ok && parse_hex_bytes(get(e, "bytes").as_string(), bytes);
        else if (whole(get(e, "fill"), 0, 255, fill) && whole(get(e, "count"), 1, double(kImageSize), count)) {
            bytes.assign(size_t(count), uint8_t(fill));
        } else {
            ok = false;
        }
        if (!ok || at > image.size() || bytes.size() > image.size() - at) {
            error = "wrong unread bytes at " + get(e, "at").as_string();
            return false;
        }
        std::copy(bytes.begin(), bytes.end(), image.begin() + at);
    }
    return true;
}

// --- the game's checksums ---------------------------------------------------------------

struct Checksum {
    const char *name;
    uint32_t at, start, end;
};

// in the order they are computed: a later one covers the ones before
std::vector<Checksum> checksums(const Image &image) {
    std::vector<Checksum> list = {{"data", kDataCrc, kSummaryEnd, kDataEnd},
                                  {"summary", kSummaryCrc, kSummaryCrc + 4, kSummaryEnd},
                                  {"header", kHeaderCrc, kHeaderCrc + 4, kHeaderEnd}};
    if (image[kHasExtra]) list.insert(list.begin(), {"extra", kExtraCrc, kDataEnd, kExtraEnd});
    return list;
}

uint32_t compute(const Image &image, const Checksum &c) {
    return frontend::ie3_save::crc32(image.data() + c.start, c.end - c.start);
}

// --- the file's text --------------------------------------------------------------------

std::string write_compact(const Json &v) {
    std::string out;
    switch (v.kind) {
    case Json::Kind::Null: return "null";
    case Json::Kind::Bool: return v.b ? "true" : "false";
    case Json::Kind::Number: return std::to_string(int64_t(v.n)); // whole numbers only, in this file
    case Json::Kind::String: return frontend::json::json_escape(v.s);
    case Json::Kind::Array:
        for (const Json &e : v.arr) out += (out.empty() ? "[" : ",") + write_compact(e);
        return out.empty() ? "[]" : out + "]";
    case Json::Kind::Object:
        for (const auto &[name, e] : v.obj) {
            out += (out.empty() ? "{" : ",") + frontend::json::json_escape(name) + ":" + write_compact(e);
        }
        return out.empty() ? "{}" : out + "}";
    }
    return out;
}

std::string one_line(const Json &value) {
    const std::string compact = write_compact(value);
    std::string out;
    bool quoted = false;
    for (size_t k = 0; k < compact.size(); k++) {
        const char c = compact[k];
        out.push_back(c);
        if (c == '\\' && quoted && k + 1 < compact.size()) out.push_back(compact[++k]);
        else if (c == '"') quoted = !quoted;
        else if (!quoted && (c == ',' || c == ':')) out.push_back(' ');
    }
    return out;
}

// Indented JSON where what fits on a line stays on one, and long lists of numbers are packed.
void write_pretty(const Json &value, size_t indent, std::string &out) {
    const std::string line = one_line(value);
    const bool open = value.is_object() && indent == 0;
    if (!open && indent + line.size() <= kLineWidth) {
        out += line;
        return;
    }
    const std::string pad(indent + 2, ' '), end_pad(indent, ' ');
    if (value.is_array()) {
        const bool plain = std::none_of(value.arr.begin(), value.arr.end(),
                                        [](const Json &v) { return v.is_object() || v.is_array(); });
        out += "[\n" + pad;
        size_t column = pad.size();
        for (size_t k = 0; k < value.arr.size(); k++) {
            std::string item;
            write_pretty(value.arr[k], indent + 2, item);
            if (k) {
                out.push_back(',');
                if (!plain || column + item.size() + 2 > kLineWidth) {
                    out += "\n" + pad;
                    column = pad.size();
                } else {
                    out.push_back(' ');
                    column += 2;
                }
            }
            out += item;
            column += item.size();
        }
        out += "\n" + end_pad + "]";
        return;
    }
    if (value.is_object()) {
        out += "{\n";
        for (size_t k = 0; k < value.obj.size(); k++) {
            const auto &[name, member] = value.obj[k];
            out += pad + frontend::json::json_escape(name) + ": ";
            write_pretty(member, indent + 2, out);
            out += k + 1 < value.obj.size() ? ",\n" : "\n";
        }
        out += end_pad + "}";
        return;
    }
    out += line;
}

// The image a document describes, its own checksum not looked at.
bool compose(const Json &root, bool keep_wrong, Image &image, std::string &error) {
    image.assign(kImageSize, 0);
    if (!write_unread(get(root, "unread"), image, error)) return false;
    const std::string id = get(root, "layout").as_string();
    if (id == "none") return true;
    if (id != "ie3") {
        error = "unknown layout " + id;
        return false;
    }
    if (!get(root, "state").is_object()) {
        error = "no state";
        return false;
    }
    if (!write_state(get(root, "state"), "", image, error)) return false;
    const Json &wrong = get(root, "wrong_checksums");
    for (const Checksum &c : checksums(image)) {
        uint32_t value = compute(image, c);
        if (keep_wrong && get(wrong, c.name).is_string() && !parse_hex_number(get(wrong, c.name), value)) {
            error = std::string("wrong checksum of ") + c.name;
            return false;
        }
        store(&image[c.at], 4, value);
    }
    return true;
}

DecodeStatus open_document(const std::string &text, Json &root, std::string &error) {
    if (!frontend::json::parse_json(text, root)) {
        error = "not whole (JSON expected)";
        return DecodeStatus::Damaged;
    }
    if (get(root, "format").as_string() != "ie-recomp-save") {
        error = "not a save of IE Recomp";
        return DecodeStatus::Damaged;
    }
    int64_t version = 0;
    if (!whole(get(root, "version"), 1, 1e6, version)) {
        error = "no version";
        return DecodeStatus::Damaged;
    }
    if (version > kFormatVersion) {
        error = "version " + std::to_string(version) + " is newer than this engine's (" + std::to_string(kFormatVersion) + ")";
        return DecodeStatus::Newer;
    }
    return DecodeStatus::Ok;
}

SaveInfo document_info(const Json &root) {
    return {get(root, "saved_at").as_string(), get(root, "saved_by").as_string(), get(root, "engine").as_string()};
}

} // namespace

uint32_t image_checksum(const Image &image) { return frontend::ie3_save::crc32(image.data(), image.size()); }

bool has_layout(const Image &image) {
    return image.size() == kImageSize && image[kUsed] != 0 && std::memcmp(&image[4], kMagic, sizeof kMagic) == 0 &&
           load32(&image[kDataSize]) == kDataEnd - kSummaryCrc;
}

bool image_blank(const Image &image) {
    if (image.size() != kImageSize) return false;
    const auto zero_from = [&](size_t at) {
        return std::all_of(image.begin() + std::ptrdiff_t(at), image.end(), [](uint8_t b) { return b == 0; });
    };
    return zero_from(0) || (std::memcmp(&image[4], kMagic, sizeof kMagic) == 0 && image[kUsed] == 0 && zero_from(kHeaderEnd));
}

bool image_usable(const Image &image) {
    if (image_blank(image)) return true;
    if (!has_layout(image)) return false;
    const std::vector<Checksum> all = checksums(image);
    return std::all_of(all.begin(), all.end(),
                       [&](const Checksum &c) { return load32(&image[c.at]) == compute(image, c); });
}

std::string encode(const Image &image, const SaveInfo &info) {
    Json root = Json::object();
    root.set("format", Json::of("ie-recomp-save"));
    root.set("version", Json::of(double(kFormatVersion)));
    const bool named = has_layout(image);
    root.set("layout", Json::of(named ? "ie3" : "none"));
    if (!info.saved_at.empty()) root.set("saved_at", Json::of(info.saved_at));
    if (!info.saved_by.empty()) root.set("saved_by", Json::of(info.saved_by));
    if (!info.engine.empty()) root.set("engine", Json::of(info.engine));
    root.set("checksum", Json::of(hex_number(image_checksum(image), 8)));

    Covered covered;
    if (named) {
        Json wrong = Json::object();
        for (const Checksum &c : checksums(image)) {
            const uint32_t stored = load32(&image[c.at]);
            if (stored != compute(image, c)) wrong.set(c.name, Json::of(hex_number(stored, 8)));
            cover(covered, c.at, 4);
        }
        if (!wrong.obj.empty()) root.set("wrong_checksums", wrong);
        Json state = Json::object();
        for (const Field &f : kFields) {
            Json value = read_field(image, f, f.at, covered);
            if (is_list(f.type) && value.obj.empty()) continue;
            set_path(state, f.path, std::move(value));
        }
        root.set("state", state);
    }
    root.set("unread", unread_list(image, covered, named));
    std::string out;
    write_pretty(root, 0, out);
    out.push_back('\n');
    return out;
}

Decoded decode(const std::string &text) {
    Decoded out;
    Json root;
    out.status = open_document(text, root, out.error);
    if (out.status != DecodeStatus::Ok) return out;
    out.status = DecodeStatus::Damaged;
    if (!compose(root, true, out.image, out.error)) {
        out.image.clear();
        return out;
    }
    out.info = document_info(root);
    uint32_t stated = 0;
    if (!parse_hex_number(get(root, "checksum"), stated) || stated != image_checksum(out.image)) {
        out.error = "the content does not match its checksum: changed outside the game";
        return out;
    }
    out.status = DecodeStatus::Ok;
    return out;
}

std::string seal(const std::string &text, std::string &error) {
    Json root;
    if (open_document(text, root, error) != DecodeStatus::Ok) return {};
    Image image;
    if (!compose(root, false, image, error)) return {};
    return encode(image, document_info(root));
}

} // namespace game
