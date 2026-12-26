// Standalone Release-active unit tests for the IE3 3DS save parser, 4-CRC32 validator,
// hybrid EU/Shift-JIS text decoder, and ina_main3ogre live RAM window decoder.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "frontend/ie3_save.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace frontend::ie3_save;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

void write_u16le(std::vector<uint8_t> &buf, size_t off, uint16_t v) {
    buf[off + 0] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void write_u32le(std::vector<uint8_t> &buf, size_t off, uint32_t v) {
    buf[off + 0] = static_cast<uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

void write_bytes(std::vector<uint8_t> &buf, size_t off, size_t max_len, const std::vector<uint8_t> &src) {
    const size_t n = src.size() < max_len ? src.size() : max_len;
    if (n > 0) std::memcpy(buf.data() + off, src.data(), n);
    if (n < max_len) buf[off + n] = 0;
}

bool is_valid_utf8(const std::string &s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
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

struct SyntheticSaveSpec {
    uint32_t save_count = 3;
    uint8_t slot_active = 1;
    uint8_t has_extra = 1;
    uint32_t play_frames = 625808;
    uint8_t chapter = 4;
    uint8_t team_level = 19;
    uint8_t active_party_count = 11;
    uint8_t roster_count = 22;
    uint32_t prestige_points = 4321;
    std::vector<uint8_t> player_bytes = {'M', 'a', 'r', 'k'};
    std::vector<uint8_t> team_bytes = {'I', 'n', 'a', 'z', 'u', 'm', 'a'};
    uint32_t battles_4v4_won = 5;
    uint16_t matches_11v11_won = 2;
    std::vector<uint8_t> loc_bytes = {'S', 'h', 'o', 'p', 'p', 'i', 'n', 'g', ' ', 'A', 'r', 'e', 'a'};
    int32_t story_step = 10400;
};

std::vector<uint8_t> build_synthetic_save(const SyntheticSaveSpec &spec) {
    std::vector<uint8_t> buf(kMinSaveSize, 0);
    std::memcpy(buf.data() + kMagicOffset, kMagicBytes, kMagicSize);
    write_u32le(buf, kSaveCountOffset, spec.save_count);
    write_u32le(buf, kSchemaVersionOffset, kExpectedSchemaVersion);
    write_u32le(buf, kRecordOffsetField, kExpectedRecordOffset);
    buf[kSlotActiveOffset] = spec.slot_active;
    buf[kHasExtraOffset] = spec.has_extra;

    // Populate body & extra regions before computing CRCs.
    write_u32le(buf, kBattles4v4WonOffset, spec.battles_4v4_won);
    write_u16le(buf, kMatches11v11WonOffset, spec.matches_11v11_won);
    write_bytes(buf, kLocationNameOffset, kLocationNameMaxLen, spec.loc_bytes);
    write_u32le(buf, kStoryStepOffset, static_cast<uint32_t>(spec.story_step));
    buf[0x051E] = spec.chapter;
    buf[kExtraCrcRangeStart] = 0x42;
    buf[kExtraCrcRangeStart + kExtraCrcRangeSize - 1] = 0x99;

    // Summary payload (0x0044..0x00C8) embeds body_crc32 at 0x0044 and extra_crc32 at 0x0094.
    const uint32_t body_crc = crc32(buf.data() + kBodyCrcRangeStart, kBodyCrcRangeSize);
    const uint32_t extra_crc = crc32(buf.data() + kExtraCrcRangeStart, kExtraCrcRangeSize);
    write_u32le(buf, kBodyCrcOffset, body_crc);
    write_u32le(buf, kPlayFramesOffset, spec.play_frames);
    buf[kChapterOffset] = spec.chapter;
    buf[kTeamLevelOffset] = spec.team_level;
    buf[kActivePartyCountOffset] = spec.active_party_count;
    buf[kRosterCountOffset] = spec.roster_count;
    write_u32le(buf, kPrestigePointsOffset, spec.prestige_points);
    write_bytes(buf, kPlayerNameOffset, kPlayerNameMaxLen, spec.player_bytes);
    write_bytes(buf, kTeamNameOffset, kTeamNameMaxLen, spec.team_bytes);
    if (spec.has_extra != 0) {
        write_u32le(buf, kExtraCrcOffset, extra_crc);
    }

    const uint32_t summary_crc = crc32(buf.data() + kSummaryCrcRangeStart, kSummaryCrcRangeSize);
    write_u32le(buf, kSummaryCrcOffset, summary_crc);

    const uint32_t header_crc = crc32(buf.data() + kHeaderCrcRangeStart, kHeaderCrcRangeSize);
    write_u32le(buf, kHeaderCrcOffset, header_crc);
    return buf;
}

void test_crc32_known_vector() {
    const uint8_t vec[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(crc32(vec, sizeof vec) == 0xCBF43926u);
    CHECK(crc32(nullptr, 0) == 0u);
}

void test_text_decoder_eu_sjis_and_german_eszett() {
    // 0x7B ('{') -> German 'ß'
    const uint8_t de_str[] = {'F', 'u', 0x7B, 'b', 'a', 'l', 'l', 's', 't', 'r', 'a', 0x7B, 'e', 0x00};
    CHECK(decode_ie3_text(de_str, sizeof de_str) == "Fußballstraße");

    // EU_CHARSET_HIGH (0xA1..0xDF): French/Spanish/Italian/German accented chars + skip 0xB0.
    // 0xBA = é, 0xB9 = è, 0xB1 = à, 0xB8 = ç, 0xB6 = œ, 0xCE = €, 0xC2 = ñ, 0xDF = ¡, 0xA5 = ¿, 0xB0 = None
    const uint8_t eu_str[] = {
        0xDF, 'C', 'a', 'f', 0xBA, ' ', 'c', 0xB6, 'u', 'r', ' ', 0xB8, 'a', ' ',
        0xC2, 'o', ' ', 0xB0, 0xCE, 0xA5, 0x00,
    };
    const std::string decoded_eu = decode_ie3_text(eu_str, sizeof eu_str);
    CHECK(is_valid_utf8(decoded_eu));
    CHECK(decoded_eu == "¡Café cœur ça ño €¿");

    // Shift-JIS punctuation: apostrophe 0x81 0x66, parens 0x81 0x69/0x6A, slash 0x81 0x5E,
    // space 0x81 0x40, middle dot 0x81 0x45, prolonged mark 0x81 0x5B, minus 0x81 0x7C.
    const uint8_t sjis_punct[] = {
        'M', 'a', 'r', 'k', 0x81, 0x66, 's', 0x81, 0x40,
        0x81, 0x69, 'A', 0x81, 0x5E, 'B', 0x81, 0x6A,
        0x81, 0x45, 0x81, 0x5B, 0x81, 0x7C, 0x00,
    };
    const std::string decoded_sjis = decode_ie3_text(sjis_punct, sizeof sjis_punct);
    CHECK(is_valid_utf8(decoded_sjis));
    CHECK(decoded_sjis == "Mark's (A/B)·ー-");

    // Fullwidth ASCII (0x82 0x4F..9A): "A1z"
    const uint8_t fw_ascii[] = {0x82, 0x60, 0x82, 0x50, 0x82, 0x9A, 0x00};
    CHECK(decode_ie3_text(fw_ascii, sizeof fw_ascii) == "A1z");

    // Unknown SJIS 2-byte sequence and dangling lead byte produce valid UTF-8 with zero garbage.
    const uint8_t weird[] = {'O', 'K', 0x89, 0x99, 0x01, 0x7F, '!', 0xE0};
    const std::string decoded_weird = decode_ie3_text(weird, sizeof weird);
    CHECK(is_valid_utf8(decoded_weird));
    CHECK(decoded_weird == "OK!");
}

void test_save_parser_valid_and_4crc32_rejections() {
    SyntheticSaveSpec spec;
    spec.player_bytes = {'L', 0xBA, 'o'};                  // "Léo"
    spec.team_bytes = {'F', 'u', 0x7B, 'b', 'a', 'l', 'l'}; // "Fußball"
    spec.loc_bytes = {'M', 'a', 'r', 'k', 0x81, 0x66, 's', ' ', 'H', 'o', 'u', 's', 'e'}; // "Mark's House"

    const std::vector<uint8_t> valid_buf = build_synthetic_save(spec);
    const SaveData parsed = parse(valid_buf.data(), valid_buf.size());
    CHECK(parsed.valid);
    CHECK(parsed.is_active());
    CHECK(!parsed.is_empty());
    CHECK(!parsed.is_story_cleared());
    CHECK(parsed.header_crc_ok && parsed.summary_crc_ok && parsed.body_crc_ok && parsed.extra_crc_ok);
    CHECK(parsed.save_count == 3);
    CHECK(parsed.schema_version == 0x24);
    CHECK(parsed.record_offset == 0x40);
    CHECK(parsed.slot_active == 1);
    CHECK(parsed.has_extra == 1);
    CHECK(parsed.play_frames == 625808);
    CHECK(parsed.chapter == 4);
    CHECK(parsed.team_level == 19);
    CHECK(parsed.active_party_count == 11);
    CHECK(parsed.roster_count == 22);
    CHECK(parsed.prestige_points == 4321);
    CHECK(parsed.player_name == "Léo");
    CHECK(parsed.team_name == "Fußball");
    CHECK(parsed.battles_4v4_won == 5);
    CHECK(parsed.matches_11v11_won == 2);
    CHECK(parsed.location_name == "Mark's House");
    CHECK(parsed.story_step == 10400);

    // 1) Corrupt header CRC (flip byte in 0x0004..0x0040)
    {
        std::vector<uint8_t> bad = valid_buf;
        bad[0x0014] ^= 0x01;
        const SaveData s = parse(bad.data(), bad.size());
        CHECK(!s.valid);
        CHECK(!s.header_crc_ok);
        CHECK(!s.is_active());
    }

    // 2) Corrupt summary CRC (flip byte in 0x0044..0x00C8)
    {
        std::vector<uint8_t> bad = valid_buf;
        bad[kPlayFramesOffset] ^= 0x80;
        const SaveData s = parse(bad.data(), bad.size());
        CHECK(!s.valid);
        CHECK(s.header_crc_ok);
        CHECK(!s.summary_crc_ok);
    }

    // 3) Corrupt body CRC (flip byte in 0x00C8..0x5A68)
    {
        std::vector<uint8_t> bad = valid_buf;
        bad[kBattles4v4WonOffset] ^= 0x01;
        const SaveData s = parse(bad.data(), bad.size());
        CHECK(!s.valid);
        CHECK(s.header_crc_ok && s.summary_crc_ok);
        CHECK(!s.body_crc_ok);
    }

    // 4) Corrupt extra CRC when has_extra != 0 (flip byte in 0x5A68..0xFC70)
    {
        std::vector<uint8_t> bad = valid_buf;
        bad[kExtraCrcRangeStart + 100] ^= 0xFF;
        const SaveData s = parse(bad.data(), bad.size());
        CHECK(!s.valid);
        CHECK(s.header_crc_ok && s.summary_crc_ok && s.body_crc_ok);
        CHECK(!s.extra_crc_ok);
    }

    // 5) has_extra == 0 skips extra CRC validation and succeeds cleanly
    {
        SyntheticSaveSpec no_extra = spec;
        no_extra.has_extra = 0;
        no_extra.chapter = 11; // Story Clear / Post-Game
        const std::vector<uint8_t> buf = build_synthetic_save(no_extra);
        const SaveData s = parse(buf.data(), buf.size());
        CHECK(s.valid && s.is_active() && s.is_story_cleared());
        CHECK(s.extra_crc_ok);
        CHECK(s.chapter == 11);
    }

    // 6) slot_active == 0 (empty formatted slot): valid header, not active, no gameplay fields
    {
        SyntheticSaveSpec empty_spec = spec;
        empty_spec.slot_active = 0;
        const std::vector<uint8_t> buf = build_synthetic_save(empty_spec);
        const SaveData s = parse(buf.data(), buf.size());
        CHECK(s.valid);
        CHECK(s.is_empty());
        CHECK(!s.is_active());
        CHECK(s.chapter == 0);
        CHECK(s.battles_4v4_won == 0);
        CHECK(s.player_name.empty());
    }

    // 7) slot_active == 2 (corrupt slot): rejected
    {
        SyntheticSaveSpec corrupt_spec = spec;
        corrupt_spec.slot_active = 2;
        const std::vector<uint8_t> buf = build_synthetic_save(corrupt_spec);
        const SaveData s = parse(buf.data(), buf.size());
        CHECK(!s.valid);
        CHECK(!s.is_active());
    }

    // 8) All-zero 64 KiB file and truncated buffer: rejected
    {
        const std::vector<uint8_t> zeros(kMinSaveSize, 0);
        CHECK(!parse(zeros.data(), zeros.size()).valid);
        CHECK(!parse(valid_buf.data(), kMinSaveSize - 1).valid);
        CHECK(!parse(nullptr, 0).valid);
    }

    // 9) Disk round-trip via parse_file()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const fs::path tmp = fs::temp_directory_path() / ("ie3_save_test_" + std::to_string(stamp) + ".dat");
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            CHECK(bool(out));
            out.write(reinterpret_cast<const char *>(valid_buf.data()), static_cast<std::streamsize>(valid_buf.size()));
            CHECK(bool(out));
        }
        const SaveData disk = parse_file(tmp);
        CHECK(disk.is_active());
        CHECK(disk.chapter == 4 && disk.player_name == "Léo" && disk.location_name == "Mark's House");
        std::error_code ec;
        fs::remove(tmp, ec);
    }
}

void test_memory_window_decoder_and_module_match() {
    CHECK(is_ina_main3ogre_loaded({"ina_main3ogre"}));
    CHECK(is_ina_main3ogre_loaded({"INA_MAIN3OGRE.CRO"}));
    CHECK(is_ina_main3ogre_loaded({"ina_menu", "ina_main3ogre"}));
    CHECK(!is_ina_main3ogre_loaded({}));
    CHECK(!is_ina_main3ogre_loaded({"ina_menu"}));
    CHECK(!is_ina_main3ogre_loaded({"ina_main3bomb"}));

    // Too small window returns valid=false
    std::vector<uint8_t> tiny(64, 0);
    CHECK(!parse_memory_window(tiny.data(), tiny.size()).valid);

    // Full RAM window starting at 0x08B1E000
    std::vector<uint8_t> ram(0x25000, 0);
    ram[kVaSceneId - kVaDataBase] = kScenePlay;
    ram[kVaPendingSceneId - kVaDataBase] = 0;
    ram[kVaLiveChapter - kVaDataBase] = 3;
    write_u32le(ram, kVaStoryStep - kVaDataBase, 10500);
    write_u32le(ram, kVaBattles4v4Won - kVaDataBase, 7);
    write_u16le(ram, kVaMatches11v11Won - kVaDataBase, 2);
    write_u16le(ram, kVaMatchFlags - kVaDataBase, 0x73A1); // bit 0x4000 set -> 4v4
    ram[kVaHomeScore - kVaDataBase] = 1;
    ram[kVaAwayScore - kVaDataBase] = 0;
    const std::vector<uint8_t> loc = {'R', 'a', 'i', 'm', 'o', 'n', ' ', 'G', 'a', 't', 'e'};
    const std::vector<uint8_t> opp = {'R', 'u', 'n', 'n', 'e', 'r', 's'};
    write_bytes(ram, kVaLocationName - kVaDataBase, kVaLocationNameMaxLen, loc);
    write_bytes(ram, kVaOpponentName - kVaDataBase, kVaOpponentNameMaxLen, opp);

    const Ie3MemoryState st4 = parse_memory_window(ram.data(), ram.size());
    CHECK(st4.valid);
    CHECK(st4.scene_id == kScenePlay);
    CHECK(st4.pending_scene_id == 0);
    CHECK(st4.live_chapter == 3);
    CHECK(st4.story_step == 10500);
    CHECK(st4.battles_4v4_won == 7);
    CHECK(st4.matches_11v11_won == 2);
    CHECK(st4.is_4v4);
    CHECK(st4.home_score == 1 && st4.away_score == 0);
    CHECK(st4.location_name == "Raimon Gate");
    CHECK(st4.opponent_team_name == "Runners");

    // Clear 0x4000 bit -> 11v11 match
    write_u16le(ram, kVaMatchFlags - kVaDataBase, 0x0023);
    const Ie3MemoryState st11 = parse_memory_window(ram.data(), ram.size());
    CHECK(st11.valid && !st11.is_4v4);

    // The lists of "Link + " run in the matches' mode without being one
    for (const uint32_t list : {kVaLinkPlusPlayers, kVaLinkPlusItems}) {
        ram[list - kVaDataBase] = 1;
        CHECK(parse_memory_window(ram.data(), ram.size()).scene_id == kSceneTitle);
        ram[list - kVaDataBase] = 0;
    }
    CHECK(parse_memory_window(ram.data(), ram.size()).scene_id == kScenePlay);
}

} // namespace

int main() {
    test_crc32_known_vector();
    test_text_decoder_eu_sjis_and_german_eszett();
    test_save_parser_valid_and_4crc32_rejections();
    test_memory_window_decoder_and_module_match();
    std::printf("test_ie3_save: all checks passed\n");
    return 0;
}
