#pragma once
// IE3 3DS local achievements engine, atomic JSON persistence, and optional RecompLauncher
// RL_SESSION channel client (Recomp Achievements SDK v1, line-framed JSON).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "ie3_save.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace frontend::achievements {

struct AchievementDef {
    std::string id;
    std::string type; // e.g. "win" for story_finished
    std::string name_en, name_fr, name_it, name_ja, name_es, name_de;
    std::string desc_en, desc_fr, desc_it, desc_ja, desc_es, desc_de;
    int points = 0;
    bool secret = false;

    const std::string &name(const std::string &lang) const;
    const std::string &description(const std::string &lang) const;
};

struct AchievementStatus {
    bool unlocked = false;
    std::string unlocked_at; // ISO 8601 local time with UTC offset
};

struct AchievementView {
    std::string id;
    std::string name;        // masked if secret && !unlocked
    std::string description; // masked if secret && !unlocked
    int points = 0;
    bool secret = false;
    bool unlocked = false;
    std::string unlocked_at;
};

// IE3 story matches that end a chapter (FFI: Asian qualifiers, then Liocott). The chapter that
// follows can only be reached by winning the match (Argentina, which ends chapter 6, is a scripted loss).
struct StoryMatchMilestone {
    const char *id;
    uint8_t chapter_after_win;
};
inline constexpr StoryMatchMilestone kStoryMatchMilestones[] = {
    {"win_australia", 3},  // Asian qualifiers, first match (end of chapter 2)
    {"asia_champions", 5}, // Asian final against Korea (end of chapter 4)
    {"win_england", 6},    // first world tournament match (end of chapter 5)
    {"win_usa", 8},        // world tournament (end of chapter 7)
    {"win_italy", 9},      // world tournament (end of chapter 8)
    {"win_brazil", 10},    // semi-final (end of chapter 9)
};

// Save-file milestones (team level = mean level of the story squad; roster = recruited players, max 100).
struct SaveMilestone {
    const char *id;
    uint8_t threshold;
};
inline constexpr SaveMilestone kTeamLevelMilestones[] = {
    {"level_25", 25},
    {"level_50", 50},
    {"level_99", 99},
};
inline constexpr SaveMilestone kRosterMilestones[] = {
    {"members_30", 30},
    {"members_50", 50},
    {"members_100", 100},
};

struct PopupEvent {
    std::string id;
    std::string name;
    std::string description;
    int points = 0;
};

// Pure helpers for IE3 runtime hooks and formatting.
bool is_ie3_title_cro(const std::string &module_name);
bool is_ie3_gameplay_cro(const std::string &module_name);
bool is_ie3_save_filename(const std::string &filename);
bool file_has_nonzero_bytes(const std::filesystem::path &path);
std::string local_timestamp();
std::string short_date(const std::string &iso_timestamp);
std::filesystem::path find_definitions_path(const std::filesystem::path &exe_dir,
                                            const std::filesystem::path &data_dir);

// Optional RecompLauncher RL_SESSION client (SDK v1) with local RL_ACH_TEST test mode.
// Strictly silent no-op when neither RL_SESSION nor RL_ACH_TEST is set.
class RlSessionClient {
public:
    static constexpr int kSdkVersion = 1;
    static constexpr size_t kQueueMax = 512;
    static constexpr uint64_t kRetryMs = 2000;
    static constexpr size_t kMaxLine = 65536;
    static constexpr size_t kMaxPresenceBytes = 255;

    RlSessionClient() = default;
    ~RlSessionClient();
    RlSessionClient(const RlSessionClient &) = delete;
    RlSessionClient &operator=(const RlSessionClient &) = delete;

    // Pure wire-format serializers (compact JSON followed by '\n').
    static std::string utf8_truncate(const std::string &text, size_t max_bytes);
    static std::string encode_hello(const std::string &game_id, const std::string &version,
                                    const std::string &console = "3ds");
    static std::string encode_event(const std::string &name, uint64_t frame, bool earlier = false);
    static std::string encode_presence(const std::string &text);
    static std::string encode_save_loaded(uint64_t frame);
    static std::string encode_casual(const std::string &reason);

    void set_info(const std::string &game_id, const std::string &version);
    void set_session(const std::string &session);

    // Starts the channel (or Test Mode when RL_ACH_TEST is set and no session is present).
    // Returns true when connected to a launcher right away, false otherwise.
    bool init(const std::string &console = "3ds");
    void frame();
    void send_event(const std::string &name, bool earlier = false);
    void send_presence(const std::string &text);
    void send_save_loaded();
    void send_casual(const std::string &reason);
    void shutdown(uint64_t drain_ms = 150);

    bool active() const { return active_.load(std::memory_order_acquire); }
    bool connected() const { return connected_.load(std::memory_order_acquire); }
    bool quiet_toasts() const { return quiet_toasts_.load(std::memory_order_acquire); }
    bool test_mode() const { return test_mode_.load(std::memory_order_acquire); }
    uint64_t frame_count() const;

private:
    static constexpr intptr_t kNoConn = -1;

    struct TestEntry {
        uint32_t id = 0;
        std::string title;
        std::string event;
    };

    static uint64_t now_ms();

    bool start_test_mode_locked();
    void test_say_locked(const std::string &line);
    void test_print_event_locked(const std::string &name, bool earlier);

    intptr_t open_conn(const std::string &addr, bool wait) const;
    void close_conn_locked();
    long write_some_locked(const char *data, size_t len) const;
    int read_some_locked(char *buf, size_t cap) const;
    void enqueue_locked(std::string line, bool front);
    void reconnect_locked();
    void flush_locked();
    void pump_locked();
    void handle_line_locked(const std::string &line);
    void send_line_locked(std::string line, bool keep);

    mutable std::mutex mutex_;
    bool ready_ = false;
    intptr_t conn_ = kNoConn;
    std::string session_;
    std::string addr_;
    std::string game_;
    std::string version_;
    std::string console_ = "3ds";
    std::string inbuf_;
    std::string last_presence_;
    std::deque<std::string> queue_;
    size_t qoff_ = 0;
    uint64_t retry_at_ = 0;
    uint64_t frame_ = 0;
    std::set<std::string> casual_reasons_;

    bool test_has_list_ = false;
    std::vector<TestEntry> test_entries_;
    std::ofstream test_log_;

    std::atomic<bool> active_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> quiet_toasts_{false};
    std::atomic<bool> test_mode_{false};
};

// Thread-safe achievements manager supporting localized definitions, atomic JSON persistence,
// popup queuing, and optional RL_SESSION event forwarding.
class AchievementsManager {
public:
    static constexpr int kStory3dScenesRequired = 3;

    AchievementsManager() = default;
    ~AchievementsManager();
    AchievementsManager(const AchievementsManager &) = delete;
    AchievementsManager &operator=(const AchievementsManager &) = delete;

    // Loads achievements/achievements.json. Returns false cleanly when absent or invalid JSON.
    bool load_definitions(const std::filesystem::path &path);
    // Loads <data>/saves/<stem>/achievements.json (no-op if absent).
    bool load_state(const std::filesystem::path &state_path);
    // Atomically writes state (.tmp -> rename), preserving unknown previously unlocked entries.
    bool save_state() const;
    // Resets definitions, state, and pending popups.
    void clear();

    // Unlocks achievement `id`. Returns true only on the first unlock (idempotent thereafter).
    bool unlock(const std::string &id);

    // Verified IE3 runtime hooks.
    void on_cro_loaded(const std::string &module_name);
    void on_cro_modules_changed(const std::vector<std::string> &loaded_modules);
    // Feeds PICA bottom-screen 3D status for a rendered scene; confirms Story mode and unlocks
    // `kickoff_story` only once genuine bottom-screen 3D gameplay runs under ina_main* (1.7.c-29).
    bool on_scene_3d_state(bool bottom_has_3d, uint64_t scene_serial);
    // Feeds live ina_main3ogre guest RAM state (~10 Hz): strictly gated against Title/Logo/transitions,
    // unlocking story, match, chapter, and completion achievements when settled in Adventure or Credits.
    void on_ie3_memory_state(const ie3_save::Ie3MemoryState &st);
    bool story_gameplay_active() const;
    void on_save_written(const std::filesystem::path &path, uint64_t bytes_written);

    bool has_definitions() const;
    bool is_unlocked(const std::string &id) const;
    AchievementStatus status(const std::string &id) const;
    int unlocked_count() const;
    int total_count() const;
    int unlocked_points() const;
    int total_points() const;
    std::vector<AchievementDef> definitions() const;

    // Sorted view (unlocked newest-first, then locked in catalogue order) with secret masking.
    std::vector<AchievementView> snapshot(const std::string &lang, const std::string &secret_title,
                                          const std::string &secret_desc) const;

    // Pops the next pending unlock popup, localized to `lang`. Returns false when queue is empty.
    bool pop_popup(PopupEvent &out, const std::string &lang);

    // RecompLauncher RL_SESSION / RL_ACH_TEST integration.
    void set_rl_info(const std::string &game_id, const std::string &version);
    bool init_rl_session(const std::string &explicit_session = "");
    void tick_rl_session();
    void set_rl_presence(const std::string &text);
    void notify_rl_save_loaded();
    void notify_rl_casual(const std::string &reason);
    bool rl_quiet_toasts() const;
    bool rl_test_mode() const;
    void shutdown();

private:
    void unlock_story_progress(uint8_t chapter, uint32_t battles_4v4_won, uint16_t matches_11v11_won);
    void unlock_save_progress(uint8_t team_level, uint8_t roster_count);
    bool save_state_locked() const;
    const AchievementStatus *find_status_locked(const std::string &id) const;

    mutable std::mutex mutex_;
    std::vector<AchievementDef> defs_;
    std::vector<std::pair<std::string, AchievementStatus>> state_;
    std::filesystem::path state_path_;
    std::deque<std::string> pending_popups_;
    bool gameplay_cro_loaded_ = false;
    bool story_active_ = false;
    uint64_t last_scene_serial_ = 0;
    int consecutive_3d_scenes_ = 0;
    RlSessionClient rl_;
};

AchievementsManager &manager();

} // namespace frontend::achievements
