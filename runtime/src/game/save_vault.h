// The player's Inazuma Eleven 3 save on disk: our own file (.iesave, save_file.h) and, next to it, the
// file a 3DS holds, kept as an export so that the launcher, the save editors and any emulator go on
// working with it. The same rules as the DS games' (runtime/game/save_vault.h of the DS engine).
//
//   save/ina3O_save.dat              the export, byte for byte what the console would hold
//   save/ina3O_save.iesave           the save
//   save/ina3O_save.iesave.part      only between the two writes of one commit: the checksum of the new
//                                    one and the fingerprint of the .dat it is about to replace
//   save/history/ina3O_save.dat/     the last complete saves (.iesave) and what was set aside
//
// Which one the game gets (open). Only the contents count, never the dates. The two normally hold the
// same thing. When they do not, the .dat was changed or replaced since the last save (the launcher's
// editor, an import, a copy put back, an older kit, a file copied by the player), or it is all there is
// (every save made before this format): it is taken and our file follows. Two cases go the other way:
//   - a commit cut between the two writes: the .part names our file, and the .dat is still, byte for
//     byte, the one that commit was replacing. If anything touched it since, it is taken;
//   - a .dat that is cut or that the game could not read, while our file is right.
// A .dat that was removed is a game that was removed: a new game, the old file kept in the history. A
// .dat that is there but cannot be read (locked by another program) is never taken for that.
//
// Nothing is deleted without a copy: what is not used is set aside in the history folder (the last 20
// files of each kind).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "save_file.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace game {

class SaveVault {
public:
    explicit SaveVault(std::filesystem::path console, std::string engine = {});

    enum class Source {
        None,     // no save: a new game
        Ours,     // our file (and the .dat says the same)
        Import,   // the .dat, new to us
        Finished, // our file, after a commit that was cut before the .dat was written
        Repaired, // our file or the history, in place of a .dat or a file that is damaged
    };
    struct Opened {
        Source source = Source::None;
        Image image;                    // empty for Source::None
        std::vector<std::string> notes; // for the log, in plain English
        bool lost = false;              // a new game because the save is damaged and has no good copy
    };
    // Reads the save and puts the two files in step again.
    Opened open();

    // The save when its two files say the same and nothing is left to finish or repair. Never writes.
    bool look(Image &image);

    // Writes a complete save. True when our file is safely written; `error` is set when that or the
    // export did not work. A .dat that another program put there since is kept in the history first
    // (`notes`, for the log); as long as it cannot be kept, nothing is written.
    bool commit(const Image &image, const SaveInfo &info, std::string &error, std::vector<std::string> *notes = nullptr);

    // A copy of the save just written in the history: `name` without its extension; only the `keep`
    // newest copies stay. Returns the names of the copies, oldest first.
    std::vector<std::string> keep_copy(const std::string &name, size_t keep, std::string &error);

    // The game deletes its save: our file goes to the history, then the files go.
    void removed(std::vector<std::string> &notes);

    const std::filesystem::path &console_path() const { return console_; }
    const std::filesystem::path &file_path() const { return ours_; }
    std::filesystem::path history_dir() const;

    // a name in the save folder that is ours, which the game must not see
    static bool companion(const std::string &name);

private:
    bool write_ours(const Image &image, const SaveInfo &info, std::string &error);
    bool write_console(const Image &image, std::string &error);
    std::string console_print();
    // false: the file is there and could not be kept
    bool set_aside(const std::filesystem::path &file, const char *why, std::vector<std::string> &notes);
    bool newest_copy(Image &image, std::string &name) const;

    std::filesystem::path console_, ours_, part_;
    std::string engine_;
    std::string print_; // the .dat as it was last read or written here (console_print)
};

const char *source_name(SaveVault::Source source);

} // namespace game
