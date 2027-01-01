// Inazuma Eleven 3 (3DS, all 6 EU editions) save binary parser, 4-CRC32 validator,
// hybrid EU/Shift-JIS text decoder, and live ina_main3ogre RAM window decoder.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "ie3_save.h"
#include "game/european_letters.h"

#include <cstring>
#include <fstream>
#include <vector>

namespace frontend::ie3_save {

namespace {

uint16_t read_u16le(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32le(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

int32_t read_i32le(const uint8_t *p) {
    return static_cast<int32_t>(read_u32le(p));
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

using game::kEuCharsetHigh;

const uint32_t *crc32_table() {
    static const struct Table {
        uint32_t entries[256]{};
        Table() {
            for (uint32_t i = 0; i < 256; ++i) {
                uint32_t c = i;
                for (int k = 0; k < 8; ++k) {
                    c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
                }
                entries[i] = c;
            }
        }
    } kTable;
    return kTable.entries;
}

std::string trim_ascii(std::string s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    if (start == 0 && end == s.size()) return s;
    return s.substr(start, end - start);
}

std::string to_lower_ascii(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c));
    }
    return out;
}

} // namespace

uint32_t crc32(const uint8_t *data, size_t size) {
    if (!data || size == 0) return 0u;
    const uint32_t *table = crc32_table();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

std::string decode_ie3_text(const uint8_t *bytes, size_t max_len) {
    if (!bytes || max_len == 0) return {};
    std::string out;
    out.reserve(max_len);

    size_t i = 0;
    while (i < max_len) {
        const uint8_t b = bytes[i];
        if (b == 0x00) break;

        if (b == 0x7B) {
            // Verified in EU code.bin: 0x7B ('{') encodes German sharp s ('ß').
            out += "\xC3\x9F";
            ++i;
            continue;
        }
        if (b >= 0x20 && b <= 0x7E) {
            out.push_back(static_cast<char>(b));
            ++i;
            continue;
        }
        if (b >= 0xA1 && b <= 0xDF) {
            if (const char *utf8 = kEuCharsetHigh[b - 0xA1]) {
                out += utf8;
            }
            ++i;
            continue;
        }
        if (((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) && i + 1 < max_len) {
            const uint8_t b2 = bytes[i + 1];
            if (b2 == 0x00) break;
            if (b == 0x81) {
                switch (b2) {
                case 0x40: out.push_back(' '); break;
                case 0x41: case 0x43: out.push_back(','); break;
                case 0x42: case 0x44: out.push_back('.'); break;
                case 0x45: out += "\xC2\xB7"; break; // middle dot ·
                case 0x46: out.push_back(':'); break;
                case 0x47: out.push_back(';'); break;
                case 0x48: out.push_back('?'); break;
                case 0x49: out.push_back('!'); break;
                case 0x51: out.push_back('_'); break;
                case 0x5B: out += "\xE3\x83\xBC"; break; // katakana prolonged sound mark ー
                case 0x5C: out += "\xE2\x80\x94"; break; // em dash —
                case 0x5D: case 0x7C: out.push_back('-'); break;
                case 0x5E: out.push_back('/'); break;
                case 0x5F: out.push_back('\\'); break;
                case 0x60: out.push_back('~'); break;
                case 0x63: out += "\xE2\x80\xA6"; break; // ellipsis …
                case 0x65: case 0x66: out.push_back('\''); break;
                case 0x67: case 0x68: out.push_back('"'); break;
                case 0x69: out.push_back('('); break;
                case 0x6A: out.push_back(')'); break;
                case 0x6D: out.push_back('['); break;
                case 0x6E: out.push_back(']'); break;
                case 0x6F: out.push_back('{'); break;
                case 0x70: out.push_back('}'); break;
                case 0x75: out += "\xE3\x80\x8C"; break; // 「
                case 0x76: out += "\xE3\x80\x8D"; break; // 」
                case 0x7B: out.push_back('+'); break;
                case 0x7E: out += "\xC3\x97"; break; // ×
                case 0x81: out.push_back('='); break;
                case 0x8B: out += "\xC2\xB0"; break; // °
                case 0x93: out.push_back('%'); break;
                case 0x94: out.push_back('#'); break;
                case 0x95: out.push_back('&'); break;
                case 0x96: out.push_back('*'); break;
                case 0x97: out.push_back('@'); break;
                default: break;
                }
            } else if (b == 0x82) {
                if (b2 >= 0x4F && b2 <= 0x58) {
                    out.push_back(static_cast<char>('0' + (b2 - 0x4F)));
                } else if (b2 >= 0x60 && b2 <= 0x79) {
                    out.push_back(static_cast<char>('A' + (b2 - 0x60)));
                } else if (b2 >= 0x81 && b2 <= 0x9A) {
                    out.push_back(static_cast<char>('a' + (b2 - 0x81)));
                } else if (b2 >= 0x9F && b2 <= 0xF1) {
                    append_utf8(out, 0x3041u + static_cast<uint32_t>(b2 - 0x9Fu));
                }
            } else if (b == 0x83) {
                if (b2 >= 0x40 && b2 <= 0x7E) {
                    append_utf8(out, 0x30A1u + static_cast<uint32_t>(b2 - 0x40u));
                } else if (b2 >= 0x80 && b2 <= 0x96) {
                    append_utf8(out, 0x30E0u + static_cast<uint32_t>(b2 - 0x80u));
                }
            }
            i += 2;
            continue;
        }
        // Skip control bytes or unrecognized single bytes safely without producing invalid UTF-8.
        ++i;
    }

    return trim_ascii(std::move(out));
}

SaveData parse(const uint8_t *data, size_t size) {
    SaveData out{};
    if (!data || size < kMinSaveSize) return out;
    if (std::memcmp(data + kMagicOffset, kMagicBytes, kMagicSize) != 0) return out;

    out.save_count = read_u32le(data + kSaveCountOffset);
    out.schema_version = read_u32le(data + kSchemaVersionOffset);
    out.record_offset = read_u32le(data + kRecordOffsetField);
    out.slot_active = data[kSlotActiveOffset];
    out.has_extra = data[kHasExtraOffset];

    if (out.schema_version != kExpectedSchemaVersion || out.record_offset != kExpectedRecordOffset) {
        return out;
    }

    const uint32_t stored_header_crc = read_u32le(data + kHeaderCrcOffset);
    out.header_crc_ok = (stored_header_crc == crc32(data + kHeaderCrcRangeStart, kHeaderCrcRangeSize));
    if (!out.header_crc_ok) return out;

    if (out.slot_active == 0) {
        // Formatted empty slot (header valid, no saved progress).
        out.valid = true;
        return out;
    }
    if (out.slot_active != 1) {
        // Corrupt or unrecognized slot state.
        return out;
    }

    const uint32_t stored_summary_crc = read_u32le(data + kSummaryCrcOffset);
    const uint32_t stored_body_crc = read_u32le(data + kBodyCrcOffset);
    out.summary_crc_ok = (stored_summary_crc == crc32(data + kSummaryCrcRangeStart, kSummaryCrcRangeSize));
    out.body_crc_ok = (stored_body_crc == crc32(data + kBodyCrcRangeStart, kBodyCrcRangeSize));
    if (out.has_extra != 0) {
        const uint32_t stored_extra_crc = read_u32le(data + kExtraCrcOffset);
        out.extra_crc_ok = (stored_extra_crc == crc32(data + kExtraCrcRangeStart, kExtraCrcRangeSize));
    } else {
        out.extra_crc_ok = true;
    }

    if (!out.summary_crc_ok || !out.body_crc_ok || !out.extra_crc_ok) {
        return out;
    }

    out.valid = true;
    out.play_frames = read_u32le(data + kPlayFramesOffset);
    out.chapter = data[kChapterOffset];
    out.team_level = data[kTeamLevelOffset];
    out.active_party_count = data[kActivePartyCountOffset];
    out.roster_count = data[kRosterCountOffset];
    out.prestige_points = read_u32le(data + kPrestigePointsOffset);
    out.player_name = decode_ie3_text(data + kPlayerNameOffset, kPlayerNameMaxLen);
    out.team_name = decode_ie3_text(data + kTeamNameOffset, kTeamNameMaxLen);
    out.battles_4v4_won = read_u32le(data + kBattles4v4WonOffset);
    out.matches_11v11_won = read_u16le(data + kMatches11v11WonOffset);
    out.location_name = decode_ie3_text(data + kLocationNameOffset, kLocationNameMaxLen);
    out.story_step = read_i32le(data + kStoryStepOffset);
    return out;
}

SaveData parse_file(const std::filesystem::path &path) {
    if (path.empty()) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    in.seekg(0, std::ios::end);
    const std::streamoff sz = in.tellg();
    if (sz < static_cast<std::streamoff>(kMinSaveSize) || sz > 4 * 1024 * 1024) return {};
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    in.read(reinterpret_cast<char *>(buf.data()), sz);
    if (!in.good() && !in.eof()) return {};
    return parse(buf.data(), buf.size());
}

Ie3MemoryState parse_memory_window(const uint8_t *base_08b1e000, size_t size) {
    Ie3MemoryState st{};
    if (!base_08b1e000 || size < kMinMemoryWindowSize) return st;

    st.valid = true;
    st.scene_id = base_08b1e000[kVaSceneId - kVaDataBase];
    st.pending_scene_id = base_08b1e000[kVaPendingSceneId - kVaDataBase];
    // Their marks go a few frames before their mode does.
    if (st.scene_id == kScenePlay && (st.pending_scene_id == kSceneTitle || base_08b1e000[kVaLinkPlusPlayers - kVaDataBase] ||
                                      base_08b1e000[kVaLinkPlusItems - kVaDataBase]))
        st.scene_id = kSceneTitle;
    st.live_chapter = base_08b1e000[kVaLiveChapter - kVaDataBase];
    st.story_step = read_i32le(base_08b1e000 + (kVaStoryStep - kVaDataBase));
    st.battles_4v4_won = read_u32le(base_08b1e000 + (kVaBattles4v4Won - kVaDataBase));
    st.matches_11v11_won = read_u16le(base_08b1e000 + (kVaMatches11v11Won - kVaDataBase));
    const uint16_t match_flags = read_u16le(base_08b1e000 + (kVaMatchFlags - kVaDataBase));
    st.is_4v4 = (match_flags & kMatchFlag4v4Bit) != 0;
    st.second_half_scene = read_u16le(base_08b1e000 + (kVaMatchSecondHalf - kVaDataBase)) == 1;
    st.match_clock = read_u32le(base_08b1e000 + (kVaMatchClock - kVaDataBase));
    st.home_score = base_08b1e000[kVaHomeScore - kVaDataBase];
    st.away_score = base_08b1e000[kVaAwayScore - kVaDataBase];
    st.location_name = decode_ie3_text(base_08b1e000 + (kVaLocationName - kVaDataBase), kVaLocationNameMaxLen);
    st.opponent_team_name = decode_ie3_text(base_08b1e000 + (kVaOpponentName - kVaDataBase), kVaOpponentNameMaxLen);
    return st;
}

bool is_ina_main3ogre_loaded(const std::vector<std::string> &loaded_modules) {
    for (const std::string &mod : loaded_modules) {
        std::string s = to_lower_ascii(mod);
        if (s.size() > 4 && s.compare(s.size() - 4, 4, ".cro") == 0) {
            s.resize(s.size() - 4);
        }
        if (s == "ina_main3ogre") return true;
    }
    return false;
}

} // namespace frontend::ie3_save
