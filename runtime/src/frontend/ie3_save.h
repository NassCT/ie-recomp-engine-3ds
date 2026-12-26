#pragma once
// Inazuma Eleven 3 (3DS, all 6 EU editions) save binary parser, 4-CRC32 validator,
// hybrid EU/Shift-JIS text decoder, and live ina_main3ogre RAM state definitions.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace frontend::ie3_save {

// ---- ina3{O,B,S}_save.dat verified binary layout (bit-identical across all 6 EU editions) ----

inline constexpr size_t kMinSaveSize = 0x10000; // 65,536 bytes

inline constexpr size_t kHeaderCrcOffset = 0x0000;
inline constexpr size_t kHeaderCrcRangeStart = 0x0004;
inline constexpr size_t kHeaderCrcRangeSize = 0x003C; // 60 B: 0x0004..0x0040

inline constexpr size_t kMagicOffset = 0x0004;
inline constexpr size_t kMagicSize = 16; // "INAZUMA_ELEVEN3\0"
inline constexpr char kMagicBytes[16] = "INAZUMA_ELEVEN3";

inline constexpr size_t kSaveCountOffset = 0x0014;
inline constexpr size_t kSchemaVersionOffset = 0x0018;
inline constexpr uint32_t kExpectedSchemaVersion = 0x24;
inline constexpr size_t kRecordOffsetField = 0x001C;
inline constexpr uint32_t kExpectedRecordOffset = 0x40;
inline constexpr size_t kSlotActiveOffset = 0x0024;
inline constexpr size_t kHasExtraOffset = 0x0025;

inline constexpr size_t kSummaryCrcOffset = 0x0040;
inline constexpr size_t kSummaryCrcRangeStart = 0x0044;
inline constexpr size_t kSummaryCrcRangeSize = 0x0084; // 132 B: 0x0044..0x00C8

inline constexpr size_t kBodyCrcOffset = 0x0044;
inline constexpr size_t kBodyCrcRangeStart = 0x00C8;
inline constexpr size_t kBodyCrcRangeSize = 0x59A0; // 22,944 B: 0x00C8..0x5A68

inline constexpr size_t kExtraCrcOffset = 0x0094;
inline constexpr size_t kExtraCrcRangeStart = 0x5A68;
inline constexpr size_t kExtraCrcRangeSize = 0xA208; // 41,480 B: 0x5A68..0xFC70

inline constexpr size_t kPlayFramesOffset = 0x0050;
inline constexpr size_t kChapterOffset = 0x0054;
inline constexpr size_t kTeamLevelOffset = 0x0055;
inline constexpr size_t kActivePartyCountOffset = 0x0056;
inline constexpr size_t kRosterCountOffset = 0x0057;
inline constexpr size_t kPrestigePointsOffset = 0x0058;
inline constexpr size_t kPlayerNameOffset = 0x005C;
inline constexpr size_t kPlayerNameMaxLen = 24;
inline constexpr size_t kTeamNameOffset = 0x0074;
inline constexpr size_t kTeamNameMaxLen = 23;
inline constexpr size_t kBattles4v4WonOffset = 0x0568;
inline constexpr size_t kMatches11v11WonOffset = 0x0608;
inline constexpr size_t kLocationNameOffset = 0x4D8C;
inline constexpr size_t kLocationNameMaxLen = 64;
inline constexpr size_t kStoryStepOffset = 0x54B4;

// ---- ina_main3ogre.cro fixed guest RAM addresses (identical across all 6 EU editions) ----

inline constexpr uint32_t kVaDataBase = 0x08B1E000u;
inline constexpr uint32_t kVaBssBase = 0x08B21F7Cu;
inline constexpr uint32_t kVaBssGuardEnd = 0x08B42000u;

inline constexpr uint32_t kVaSceneId = 0x08B1E465u;
inline constexpr uint32_t kVaPendingSceneId = 0x08B1E466u;
inline constexpr uint32_t kVaStoryStep = 0x08B2E018u;
inline constexpr uint32_t kVaLocationName = 0x08B37F08u;
inline constexpr size_t kVaLocationNameMaxLen = 64;
// The live score of an 11v11 match. (0x08B3D6DD/DE, in the match's logic object, lag: they miss goals, so a
// 6-5 read as 6-4.) A 4v4 battle keeps its score elsewhere: both pairs stay 0-0 there.
inline constexpr uint32_t kVaHomeScore = 0x08B40AE8u;
inline constexpr uint32_t kVaAwayScore = 0x08B40AE9u;
inline constexpr uint32_t kVaOpponentName = 0x08B3D730u;
inline constexpr size_t kVaOpponentNameMaxLen = 23;
inline constexpr uint32_t kVaMatchFlags = 0x08B3D9B2u;
inline constexpr uint16_t kMatchFlag4v4Bit = 0x4000u;
// u16 of the match's setup: 1 while a match plays its second half as a scene of its own, after a story scene at
// half-time (Unicorn, step 71200); 0 for any other match.
inline constexpr uint32_t kVaMatchSecondHalf = 0x08B3D9B0u;
// The match clock (u32, ie3_match_memory.h): from 0 in each half.
inline constexpr uint32_t kVaMatchClock = 0x08B40A60u;
// The lists of « Link + » (game/link_plus.h) run in the mode of the matches: no match, still the title screen's menus.
inline constexpr uint32_t kVaLinkPlusPlayers = 0x08B40AD7u;
inline constexpr uint32_t kVaLinkPlusItems = 0x08B40AD8u;
inline constexpr uint32_t kVaLiveChapter = 0x08B40F66u;
inline constexpr uint32_t kVaBattles4v4Won = 0x08B40FB0u;
inline constexpr uint32_t kVaMatches11v11Won = 0x08B41050u;

inline constexpr size_t kMinMemoryWindowSize =
    static_cast<size_t>(kVaMatches11v11Won - kVaDataBase + sizeof(uint16_t));

// IE3 scene manager IDs at kVaSceneId (0x08B1E465).
inline constexpr uint8_t kSceneTitle = 1;
inline constexpr uint8_t kScenePlay = 2; // 11v11 match or 4v4 battle
inline constexpr uint8_t kSceneAdventure = 3;
inline constexpr uint8_t kSceneLogo = 4;
inline constexpr uint8_t kSceneCard = 5;
inline constexpr uint8_t kSceneEndroll = 6; // Credits
inline constexpr uint8_t kSceneWifiSetting = 7;
inline constexpr uint8_t kSceneWifiDownload = 8;
inline constexpr uint8_t kSceneBinder = 9;

inline constexpr int32_t kPrologueStepMax = 10100;
inline constexpr int32_t kMinActiveStoryStep = 10000;

struct SaveData {
    bool valid = false; // Header structure valid, plus all active-slot CRCs valid when slot_active == 1.
    bool header_crc_ok = false;
    bool summary_crc_ok = false;
    bool body_crc_ok = false;
    bool extra_crc_ok = false;

    uint32_t save_count = 0;
    uint32_t schema_version = 0;
    uint32_t record_offset = 0;
    uint8_t slot_active = 0; // 0 = empty, 1 = active, 2 = corrupt
    uint8_t has_extra = 0;

    // Populated only when valid && slot_active == 1:
    uint32_t play_frames = 0;
    uint8_t chapter = 0; // 1..10, >10 = Story Clear / Post-Game
    uint8_t team_level = 0;
    uint8_t active_party_count = 0;
    uint8_t roster_count = 0;
    uint32_t prestige_points = 0;
    std::string player_name;
    std::string team_name;
    uint32_t battles_4v4_won = 0;
    uint16_t matches_11v11_won = 0;
    std::string location_name;
    int32_t story_step = 0;

    bool is_active() const { return valid && slot_active == 1; }
    bool is_empty() const { return valid && slot_active == 0; }
    bool is_story_cleared() const { return is_active() && chapter > 10; }
};

struct Ie3MemoryState {
    bool valid = false;
    uint8_t scene_id = 0;
    uint8_t pending_scene_id = 0;
    uint8_t live_chapter = 0;
    int32_t story_step = 0;
    uint32_t battles_4v4_won = 0;
    uint16_t matches_11v11_won = 0;
    bool is_4v4 = false;
    bool second_half_scene = false; // kVaMatchSecondHalf
    uint32_t match_clock = 0;       // kVaMatchClock
    uint8_t home_score = 0;
    uint8_t away_score = 0;
    std::string location_name;
    std::string opponent_team_name;
};

// Standard IEEE 802.3 CRC32 (poly 0xEDB88320, init 0xFFFFFFFF, final XOR 0xFFFFFFFF).
uint32_t crc32(const uint8_t *data, size_t size);

// Decodes an IE3 EU/Shift-JIS fixed-width byte buffer into valid UTF-8 (trimmed).
std::string decode_ie3_text(const uint8_t *bytes, size_t max_len);

// Validates and parses an in-memory ina3{O,B,S}_save.dat image.
SaveData parse(const uint8_t *data, size_t size);

// Reads, validates, and parses an ina3{O,B,S}_save.dat file from disk.
SaveData parse_file(const std::filesystem::path &path);

// Decodes a contiguous guest RAM window starting at 0x08B1E000 (size >= kMinMemoryWindowSize).
Ie3MemoryState parse_memory_window(const uint8_t *base_08b1e000, size_t size);

// Returns true if ina_main3ogre (with or without .cro suffix, case-insensitive) is loaded.
bool is_ina_main3ogre_loaded(const std::vector<std::string> &loaded_modules);

} // namespace frontend::ie3_save
