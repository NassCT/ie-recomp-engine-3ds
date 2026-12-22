// Speedrun timer with splits (speedrun.h), the DS engine's speedrun.cpp with the 3DS's frame rate.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "speedrun.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

#include "json_value.h"

namespace frontend::speedrun {

namespace fs = std::filesystem;
using json::JVal;
using json::json_escape;

namespace {

int64_t to_ms(int64_t frames) { return int64_t(std::llround(double(frames) * 1000.0 / kFramesPerSecond)); }

// LiveSplit's TimeSpan text: "00:12:34.5670000".
std::string lss_time(int64_t frames) {
    const int64_t ms = to_ms(frames);
    char text[40];
    std::snprintf(text, sizeof text, "%02lld:%02lld:%02lld.%03lld0000", (long long)(ms / 3600000),
                  (long long)(ms / 60000 % 60), (long long)(ms / 1000 % 60), (long long)(ms % 1000));
    return text;
}

std::string xml_escape(const std::string &text) {
    std::string out;
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out.push_back(c);
        }
    }
    return out;
}

std::string number(int64_t n) { return std::to_string(n); }

// {"name": ..., "key": ..., "time": ..., "frames": ...}
std::string split_json(const Split &s, const std::string &extra = "") {
    return "{\"name\": " + json_escape(s.name) + ", \"key\": " + json_escape(s.key) +
           ", \"time\": " + json_escape(format(s.frames)) + ", \"frames\": " + number(s.frames) + extra + "}";
}

std::string splits_json(const std::vector<Split> &splits, const char *indent) {
    if (splits.empty()) return "[]";
    std::string out = "[\n";
    for (size_t i = 0; i < splits.size(); ++i) {
        out += indent;
        out += "  " + split_json(splits[i]) + (i + 1 < splits.size() ? ",\n" : "\n");
    }
    return out + indent + "]";
}

int64_t as_frames(const JVal *v, int64_t fallback) {
    if (!v || !v->is_number() || !std::isfinite(v->n)) return fallback;
    return int64_t(std::llround(v->n));
}

std::string as_text(const JVal *v) { return v ? v->as_string() : std::string(); }

std::vector<Split> splits_from(const JVal *list) {
    std::vector<Split> out;
    if (!list || !list->is_array()) return out;
    for (const JVal &item : list->arr) {
        Split s;
        s.name = as_text(item.find("name"));
        s.key = as_text(item.find("key"));
        s.frames = as_frames(item.find("frames"), -1);
        if (s.key.empty() || s.frames < 0) continue;
        if (s.name.empty()) s.name = s.key;
        out.push_back(std::move(s));
    }
    return out;
}

// True when `run` beats `pb`: further (more splits), or as far in less time.
bool better(const std::vector<Split> &run, const std::vector<Split> &pb) {
    if (run.empty()) return false;
    if (run.size() != pb.size()) return run.size() > pb.size();
    return run.back().frames < pb.back().frames;
}

// The whole file to a temporary name, then renamed over the old one.
bool write_whole(const fs::path &path, const std::string &text, std::string &error) {
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    fs::path temp = path;
    temp += ".tmp";
    {
        std::ofstream f(temp, std::ios::binary | std::ios::trunc);
        if (!f) {
            error = "cannot write " + temp.string();
            return false;
        }
        f.write(text.data(), std::streamsize(text.size()));
        f.close();
        if (!f) {
            error = "cannot write " + temp.string();
            fs::remove(temp, ec);
            return false;
        }
    }
    fs::rename(temp, path, ec);
    if (ec) {
        error = "cannot replace " + path.string() + ": " + ec.message();
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

} // namespace

std::string format(int64_t frames, bool sign) {
    const bool negative = frames < 0;
    const int64_t ms = to_ms(negative ? -frames : frames);
    const long long h = ms / 3600000, m = ms / 60000 % 60, s = ms / 1000 % 60, rest = ms % 1000;
    char text[48];
    const char *prefix = negative ? "-" : (sign ? "+" : "");
    if (h > 0) std::snprintf(text, sizeof text, "%s%lld:%02lld:%02lld.%03lld", prefix, h, m, s, rest);
    else std::snprintf(text, sizeof text, "%s%lld:%02lld.%03lld", prefix, m, s, rest);
    return text;
}

std::string ascii_key(const std::string &utf8) {
    // Latin-1 letters U+00C0..U+00FF without their accents (two bytes in UTF-8: C3 80..BF).
    static const char kFold[] = "aaaaaaaceeeeiiiidnooooo*ouuuuyts" // U+00C0..U+00DF
                                "aaaaaaaceeeeiiiidnooooo/ouuuuyty"; // U+00E0..U+00FF
    std::string out;
    for (size_t i = 0; i < utf8.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        char k = 0;
        if (c < 0x80) {
            k = char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        } else if (c == 0xC3 && i + 1 < utf8.size()) {
            const unsigned char d = static_cast<unsigned char>(utf8[++i]);
            if (d >= 0x80 && d <= 0xBF) k = kFold[d - 0x80];
        }
        const bool keep = (k >= 'a' && k <= 'z') || (k >= '0' && k <= '9') || k == ' ' || k == '-' || k == '.';
        if (!keep) continue;
        if (k == ' ' && (out.empty() || out.back() == ' ')) continue;
        out.push_back(k);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void Timer::start() {
    if (running_) finish();
    running_ = true;
    started_ = true;
    frames_ = 0;
    run_.clear();
    gold_.clear();
    assist_reasons_.clear();
    counted_attempt_ = false;
}

bool Timer::finish() {
    if (!running_) return false;
    running_ = false;
    if (assisted() || !better(run_, pb_)) return false;
    pb_ = run_;
    return true;
}

void Timer::reset() {
    finish();
    frames_ = 0;
    run_.clear();
    gold_.clear();
    assist_reasons_.clear();
    started_ = false;
}

bool Timer::split(const std::string &name, const std::string &key) {
    if (!running_) return false;
    for (const Split &s : run_) {
        if (s.key == key) return false;
    }
    if (!counted_attempt_) { // an attempt counts once it reaches its first split
        ++attempts_;
        counted_attempt_ = true;
    }
    const int64_t segment = frames_ - (run_.empty() ? 0 : run_.back().frames);
    run_.push_back({name, key, frames_});
    segment_names_[key] = name;
    bool gold = false;
    if (!assisted()) { // an assisted run's segments prove nothing
        auto it = best_segments_.find(key);
        gold = it != best_segments_.end() && segment < it->second;
        if (it == best_segments_.end() || segment < it->second) best_segments_[key] = segment;
    }
    gold_.push_back(gold);
    return true;
}

void Timer::assist(const std::string &reason) {
    if (!running_ || reason.empty()) return;
    if (std::find(assist_reasons_.begin(), assist_reasons_.end(), reason) == assist_reasons_.end())
        assist_reasons_.push_back(reason);
}

int64_t Timer::best_segment(const std::string &key) const {
    auto it = best_segments_.find(key);
    return it == best_segments_.end() ? 0 : it->second;
}

bool Timer::delta(size_t index, int64_t &out) const {
    if (index >= run_.size() || index >= pb_.size() || pb_[index].key != run_[index].key) return false;
    out = run_[index].frames - pb_[index].frames;
    return true;
}

SplitColour Timer::colour(size_t index) const {
    if (index >= run_.size()) return SplitColour::None;
    if (index < gold_.size() && gold_[index] && !assisted()) return SplitColour::Gold;
    int64_t d = 0;
    if (!delta(index, d)) return SplitColour::None;
    int64_t before = 0;
    const bool has_before = index > 0 && delta(index - 1, before);
    const bool gaining = has_before ? d < before : d < 0;
    if (d < 0) return gaining ? SplitColour::AheadGaining : SplitColour::AheadLosing;
    return gaining ? SplitColour::BehindGaining : SplitColour::BehindLosing;
}

bool Timer::live_delta(int64_t &out) const {
    const size_t next = run_.size();
    if (!running_ || next >= pb_.size()) return false;
    for (size_t i = 0; i < next; ++i) {
        if (pb_[i].key != run_[i].key) return false;
    }
    out = frames_ - pb_[next].frames;
    return true;
}

std::string Timer::next_split_name() const {
    const size_t next = run_.size();
    return next < pb_.size() ? pb_[next].name : "";
}

std::string Timer::to_json(const std::string &game, const std::string &category) const {
    std::string x = "{\n";
    x += "  \"format\": \"ie-recomp-splits\",\n  \"version\": 1,\n";
    x += "  \"game\": " + json_escape(game) + ",\n";
    x += "  \"category\": " + json_escape(category) + ",\n";
    x += "  \"timing\": \"game time (3DS frames, 59.831 a second)\",\n";
    x += "  \"attempts\": " + std::to_string(attempts_) + ",\n";
    // LiveSplit's "segments": the personal best's split times, with the best segment of each.
    x += "  \"segments\": [";
    for (size_t i = 0; i < pb_.size(); ++i) {
        const int64_t best = best_segment(pb_[i].key);
        const std::string extra =
            best ? ", \"best_segment\": " + json_escape(format(best)) + ", \"best_segment_frames\": " + number(best)
                 : ", \"best_segment\": null, \"best_segment_frames\": null";
        x += (i ? ",\n    " : "\n    ") + split_json(pb_[i], extra);
    }
    x += pb_.empty() ? "],\n" : "\n  ],\n";
    x += "  \"best_segments\": [";
    bool first = true;
    for (const auto &[key, frames] : best_segments_) {
        auto name = segment_names_.find(key);
        x += (first ? "\n    " : ",\n    ") + split_json({name == segment_names_.end() ? key : name->second, key, frames});
        first = false;
    }
    x += best_segments_.empty() ? "]" : "\n  ]";
    if (started_) {
        x += ",\n  \"last_run\": {\"time\": " + json_escape(format(frames_)) + ", \"frames\": " + number(frames_) +
             ", \"assisted\": " + (assisted() ? "true" : "false") + ", \"assisted_by\": [";
        for (size_t i = 0; i < assist_reasons_.size(); ++i) x += (i ? ", " : "") + json_escape(assist_reasons_[i]);
        x += "],\n    \"splits\": " + splits_json(run_, "    ") + "}";
    }
    x += "\n}\n";
    return x;
}

bool Timer::from_json(const std::string &text) {
    JVal doc;
    if (!json::parse_json(text, doc) || !doc.is_object()) return false;
    const JVal *attempts = doc.find("attempts");
    attempts_ = attempts ? attempts->as_int(0) : 0;
    pb_ = splits_from(doc.find("segments"));
    best_segments_.clear();
    segment_names_.clear();
    if (const JVal *bests = doc.find("best_segments"); bests && bests->is_array()) {
        for (const JVal &item : bests->arr) {
            const std::string key = as_text(item.find("key"));
            const int64_t frames = as_frames(item.find("frames"), 0);
            if (key.empty() || frames <= 0) continue;
            best_segments_[key] = frames;
            const std::string name = as_text(item.find("name"));
            segment_names_[key] = name.empty() ? key : name;
        }
    }
    for (const Split &s : pb_) segment_names_.emplace(s.key, s.name);
    return true;
}

bool Timer::load(const fs::path &path, std::string &error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return true; // no file yet: nothing recorded
    std::stringstream text;
    text << f.rdbuf();
    if (!from_json(text.str())) {
        error = path.string() + ": not a splits file";
        return false;
    }
    return true;
}

bool Timer::save(const fs::path &path, const std::string &game, const std::string &category, std::string &error) const {
    if (!write_whole(path, to_json(game, category), error)) return false;
    fs::path lss_path = path;
    lss_path.replace_extension(".lss");
    return write_whole(lss_path, to_lss(game, category), error);
}

std::string Timer::to_lss(const std::string &game, const std::string &category) const {
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Run version=\"1.7.0\">\n";
    x += "  <GameIcon />\n  <GameName>" + xml_escape(game) + "</GameName>\n";
    x += "  <CategoryName>" + xml_escape(category) + "</CategoryName>\n";
    x += "  <Metadata>\n    <Run id=\"\" />\n    <Platform usesEmulator=\"False\">Nintendo 3DS</Platform>\n"
         "    <Region />\n    <Variables />\n  </Metadata>\n";
    x += "  <Offset>00:00:00</Offset>\n  <AttemptCount>" + std::to_string(attempts_) + "</AttemptCount>\n";
    x += "  <AttemptHistory />\n  <Segments>\n";
    for (const Split &s : pb_) {
        x += "    <Segment>\n      <Name>" + xml_escape(s.name) + "</Name>\n      <Icon />\n";
        x += "      <SplitTimes>\n        <SplitTime name=\"Personal Best\">\n          <GameTime>" + lss_time(s.frames) +
             "</GameTime>\n        </SplitTime>\n      </SplitTimes>\n";
        const int64_t best = best_segment(s.key);
        if (best) x += "      <BestSegmentTime>\n        <GameTime>" + lss_time(best) + "</GameTime>\n      </BestSegmentTime>\n";
        else x += "      <BestSegmentTime />\n";
        x += "      <SegmentHistory />\n    </Segment>\n";
    }
    x += "  </Segments>\n  <AutoSplitterSettings />\n</Run>\n";
    return x;
}

} // namespace frontend::speedrun
