#pragma once
// Pure PC-comfort helpers for Fast-Forward state/pacing and F12 PNG screenshot naming/path safety.
// SDL-independent so standalone unit tests exercise them directly.

#include "ie_config.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace frontend {

// Fast-forward controller combining hold (R2 / Tab) and toggle (F2) with pause, focus,
// and benchmark guards, plus presentation-skip pacing.
struct FastForwardState {
    int speed = kFastForwardDefault; // clamped to [2, 10]
    bool toggled = false;
    bool held = false;
    bool paused = false;
    bool focused = true;
    bool benchmark_running = false;

    void set_speed(int s) { speed = clamp_fast_forward_speed(s); }
    int clamped_speed() const { return clamp_fast_forward_speed(speed); }

    void toggle() { toggled = !toggled; }
    void set_held(bool h) { held = h; }
    void set_paused(bool p) { paused = p; }
    void set_focused(bool f) { focused = f; }
    void set_benchmark_running(bool b) { benchmark_running = b; }

    bool active() const {
        if (paused || benchmark_running) return false;
        return toggled || (focused && held);
    }

    int effective_kernel_speed() const { return active() ? clamped_speed() : 1; }

    std::string hud_badge() const {
        if (!active()) return {};
        return ">> \xC3\x97" + std::to_string(clamped_speed());
    }

    // Skips intermediate presents while fast-forwarding so the main thread does not stall
    // on VSync, while guaranteeing a visible refresh at least every 50 ms (~20 Hz).
    bool should_skip_present(uint64_t &present_counter, uint64_t elapsed_since_last_present_ns,
                             bool capture_pending = false) const {
        if (!active() || capture_pending) return false;
        const int sp = clamped_speed();
        return (++present_counter % uint64_t(sp) != 0) && (elapsed_since_last_present_ns < 50'000'000ull);
    }
};

// Sanitizes a game/file stem for safe screenshot filenames (ASCII letters, digits, '-' and '_').
// Strips traversal segments, directory separators, and control characters; falls back to "ie3".
inline std::string sanitize_screenshot_stem(const std::string &raw) {
    std::string out;
    out.reserve(raw.size());
    bool last_sep = false;
    for (unsigned char c : raw) {
        if (std::isalnum(c)) {
            out.push_back(char(std::tolower(c)));
            last_sep = false;
        } else if ((c == '-' || c == '_') && !out.empty() && !last_sep) {
            out.push_back(char(c));
            last_sep = true;
        }
    }
    while (!out.empty() && (out.back() == '-' || out.back() == '_')) out.pop_back();
    if (out.empty()) return "ie3";
    if (out.size() > 48) out.resize(48);
    return out;
}

// Sanitizes a timestamp token for screenshot filenames (digits and '-' only).
inline std::string sanitize_screenshot_stamp(const std::string &raw) {
    std::string out;
    out.reserve(raw.size());
    bool has_digit = false;
    for (unsigned char c : raw) {
        if (std::isdigit(c)) {
            out.push_back(char(c));
            has_digit = true;
        } else if (c == '-') {
            out.push_back('-');
        }
    }
    return has_digit ? out : "00000000-000000";
}

// Rejects empty screenshot directories or paths containing control characters / NUL.
inline bool is_safe_screenshot_dir(const std::filesystem::path &dir) {
    if (dir.empty()) return false;
    const std::string s = dir.string();
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    return true;
}

// Formats a clean PNG screenshot filename (never contains directory separators or "..").
inline std::string make_screenshot_filename(const std::string &raw_stem, const std::string &raw_stamp,
                                            int collision_index = 0, const std::string &raw_suffix = "") {
    std::string name = sanitize_screenshot_stem(raw_stem) + "-" + sanitize_screenshot_stamp(raw_stamp);
    if (collision_index >= 2) name += "-" + std::to_string(collision_index);
    if (!raw_suffix.empty()) {
        std::string clean_suf;
        for (unsigned char c : raw_suffix) {
            if (std::isalnum(c) || c == '-' || c == '_') clean_suf.push_back(char(std::tolower(c)));
        }
        if (!clean_suf.empty()) name += clean_suf;
    }
    name += ".png";
    return name;
}

// Picks a unique base collision index inside `dir` so none of the requested suffixes overwrite
// an existing screenshot file. Returns the chosen base name (without suffix or ".png").
inline std::string resolve_unique_screenshot_base(const std::filesystem::path &dir, const std::string &raw_stem,
                                                  const std::string &raw_stamp,
                                                  const std::vector<std::string> &suffixes = {""}) {
    const std::string clean_stem = sanitize_screenshot_stem(raw_stem);
    const std::string clean_stamp = sanitize_screenshot_stamp(raw_stamp);
    std::error_code ec;
    for (int n = 1; n < 10000; ++n) {
        const int idx = (n == 1) ? 0 : n;
        bool exists = false;
        for (const std::string &suf : suffixes) {
            const std::filesystem::path cand = dir / make_screenshot_filename(clean_stem, clean_stamp, idx, suf);
            if (std::filesystem::exists(cand, ec)) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            return (idx >= 2) ? (clean_stem + "-" + clean_stamp + "-" + std::to_string(idx))
                              : (clean_stem + "-" + clean_stamp);
        }
    }
    return clean_stem + "-" + clean_stamp;
}

} // namespace frontend
