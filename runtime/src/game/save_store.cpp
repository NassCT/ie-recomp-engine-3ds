// See save_store.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "save_store.h"

#include "frontend/ie3_save.h"
#include "hle/fs.h"
#include "log.h"
#include "save_vault.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string_view>

namespace game {
namespace {

std::tm utc_now() {
    const std::time_t when = std::time(nullptr);
    std::tm t{};
#ifdef _WIN32
    gmtime_s(&t, &when);
#else
    gmtime_r(&when, &t);
#endif
    return t;
}

std::string time_text(const char *format) {
    const std::tm t = utc_now();
    char text[40];
    std::strftime(text, sizeof text, format, &t);
    return text;
}

size_t history_keep() {
    const char *env = std::getenv("NTR_SAVE_HISTORY");
    if (!env || !*env) return 3;
    const long n = std::strtol(env, nullptr, 10);
    return n < 0 ? 0 : n > 1000 ? 1000 : size_t(n);
}

class Store : public hle::fs::SaveStore {
public:
    explicit Store(std::string engine) : engine_(std::move(engine)) {}

    // ina3O_save.dat, ina3B_save.dat, ina3S_save.dat
    bool owns(const std::filesystem::path &path) const override {
        const std::u8string name = path.filename().u8string();
        return name == u8"ina3O_save.dat" || name == u8"ina3B_save.dat" || name == u8"ina3S_save.dat";
    }

    bool open(const std::filesystem::path &path, std::vector<uint8_t> &bytes) override {
        std::lock_guard lk(lock_);
        SaveVault::Opened opened = vault(path).open();
        for (const std::string &note : opened.notes) LOG("[save] %s", note.c_str());
        // The game opens its save several times: only what changes is worth a line.
        if (opened.source != SaveVault::Source::Ours && opened.source != SaveVault::Source::None) {
            LOG("[save] %s: %s", path.filename().string().c_str(), source_name(opened.source));
        }
        if (opened.lost) { // the game opens it several times: said once
            if (!lost_told_) news_ = SaveNews::Lost;
            lost_told_ = true;
        } else if (opened.source == SaveVault::Source::Repaired) news_ = SaveNews::Repaired;
        keep_summary(opened.image);
        if (opened.image.size() != kImageSize) return false;
        bytes = std::move(opened.image);
        return true;
    }

    bool look(const std::filesystem::path &path, std::vector<uint8_t> &bytes) override {
        std::lock_guard lk(lock_);
        if (!vault(path).look(bytes)) return false;
        keep_summary(bytes);
        return true;
    }

    bool commit(const std::filesystem::path &path, const std::vector<uint8_t> &bytes) override {
        std::lock_guard lk(lock_);
        SaveVault &v = vault(path);
        std::string error;
        std::vector<std::string> notes;
        const bool ok = v.commit(bytes, {time_text("%Y-%m-%dT%H:%M:%SZ"), "game", engine_}, error, &notes);
        for (const std::string &note : notes) LOG("[save] %s", note.c_str());
        if (!error.empty()) LOG("[save] %s", error.c_str());
        disk_.failed = !ok;
        if (ok) keep_summary(bytes);
        if (!ok || image_blank(bytes)) return ok;
        // "20261222-143005", with a number when two saves share a second
        const std::string stamp = time_text("%Y%m%d-%H%M%S");
        same_second_ = stamp == last_stamp_ ? same_second_ + 1 : 1;
        last_stamp_ = stamp;
        error.clear();
        v.keep_copy(same_second_ > 1 ? stamp + "-" + std::to_string(same_second_) : stamp, history_keep(), error);
        if (!error.empty()) LOG("[save] history: %s", error.c_str());
        return true;
    }

    void removed(const std::filesystem::path &path) override {
        std::lock_guard lk(lock_);
        std::vector<std::string> notes;
        vault(path).removed(notes);
        disk_ = {};
        for (const std::string &note : notes) LOG("[save] %s", note.c_str());
    }

    SaveOnDisk on_disk() {
        std::lock_guard lk(lock_);
        return disk_;
    }

    SaveNews take_news() { return news_.exchange(SaveNews::None); }

    bool hidden(const std::string &name) const override { return SaveVault::companion(name); }

private:
    SaveVault &vault(const std::filesystem::path &path) {
        return vaults_.try_emplace(path, path, engine_).first->second;
    }

    void keep_summary(const std::vector<uint8_t> &image) {
        disk_.known = true;
        std::memset(disk_.summary, 0, sizeof disk_.summary);
        if (image.size() == kImageSize && !image_blank(image) && frontend::ie3_save::parse(image.data(), image.size()).is_active())
            std::memcpy(disk_.summary, image.data() + frontend::ie3_save::kSummaryCrcOffset, sizeof disk_.summary);
    }

    std::mutex lock_;
    SaveOnDisk disk_;
    std::atomic<SaveNews> news_{SaveNews::None};
    bool lost_told_ = false;
    std::map<std::filesystem::path, SaveVault> vaults_;
    std::string engine_, last_stamp_;
    int same_second_ = 1;
};

} // namespace

namespace {
Store *store = nullptr; // never freed: a guest thread may still save while the process ends
}

SaveNews take_save_news() { return store ? store->take_news() : SaveNews::None; }
SaveOnDisk save_on_disk() { return store ? store->on_disk() : SaveOnDisk{}; }

void install_save_store(const std::string &engine) {
    const char *format = std::getenv("NTR_SAVE_FORMAT");
    if (format && (std::string_view(format) == "console" || std::string_view(format) == "chip")) {
        LOG("[save] the console's file alone (NTR_SAVE_FORMAT)");
        return;
    }
    if (!store) store = new Store(engine);
    hle::fs::set_save_store(store);
}

int check_save(const std::filesystem::path &path) {
    if (!Store({}).owns(path)) return 2;
    const SaveVault::Opened opened = SaveVault(path).open();
    for (const std::string &note : opened.notes) LOG("[save] %s", note.c_str());
    // Read again from the disk: what could not be written is not repaired.
    const SaveVault::Opened again = SaveVault(path).open();
    if (again.source == SaveVault::Source::Ours && image_usable(again.image)) return 0;
    return image_usable(opened.image) ? 3 : 1;
}

} // namespace game
