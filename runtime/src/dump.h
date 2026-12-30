#pragma once
// Reads the player's own decrypted dump (.3ds/.cci, .cxi or .cia): exheader, decompressed .code,
// and the RomFS, which the game's file system code reads as one image. With an update (its own
// decrypted .cia or .cxi), the code is the update's, and the update's RomFS is a second one: the
// game mounts both, reading files from the update's first (the update ships only what changed).

#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <mutex>
#include <optional>
#include <vector>

#include "level5.h"

class Dump {
public:
    // `update`: empty for none
    Dump(const std::filesystem::path &path, const std::filesystem::path &update = {});
    ~Dump();

    const std::vector<uint8_t> &exheader() const { return exheader_; }
    const std::vector<uint8_t> &code() const { return code_; }
    // the cartridge's SMDH (0x36C0 bytes), empty when it has none
    const std::vector<uint8_t> &icon() const { return icon_; }
    uint64_t program_id() const { return program_id_; } // the game's, also with an update

    // the update's RomFS (NCCH content type 5): empty without one
    bool has_update() const { return update_ != nullptr; }
    uint64_t update_romfs_size() const;
    uint64_t read_update_romfs(uint64_t offset, void *out, uint64_t size);

    // the RomFS as the game sees it (IVFC level 3: header, tables, file data), with mods applied
    uint64_t romfs_size() const { return romfs_size_; }
    // returns bytes read (short at the end)
    uint64_t read_romfs(uint64_t offset, void *out, uint64_t size);

    // Mods. A replaced file's table entry points past the end of the original RomFS, where reads
    // come from its pieces; the dump itself is never changed.
    //
    // a file in the original RomFS ("yw2_a.fa"): where its data is, and its size
    struct RomfsFile {
        uint64_t offset, size;
    };
    std::optional<RomfsFile> romfs_file(const std::string &path);
    // the file as the game reads it with read_romfs, a mod's one included
    std::optional<RomfsFile> current_file(const std::string &path);
    // replaces a RomFS file with `pieces` (level5::Piece::original_offset: within the original
    // file); false if the game has no such file
    bool replace_romfs_file(const std::string &path, std::vector<level5::Piece> pieces);
    // replaces RomFS files with the same-named files under `dir` (a LayeredFS-style romfs/ folder,
    // as fan translations ship); files the game doesn't have are skipped. Returns how many.
    int apply_romfs_mod(const std::filesystem::path &dir);
    // every RomFS file, by path
    std::vector<std::string> romfs_paths();

private:
    struct Update; // the update's file and RomFS
    std::unique_ptr<Update> update_;
    std::unique_ptr<std::istream> file_;
    std::mutex read_lock_;
    std::vector<uint8_t> exheader_, code_, icon_;
    uint64_t program_id_ = 0;
    uint64_t file_size_ = 0;
    uint64_t romfs_offset_ = 0, romfs_size_ = 0;
    // mods: the RomFS's file table (patched) and index, and what replaced files read as
    uint64_t original_size_ = 0, file_meta_offset_ = 0, file_data_offset_ = 0;
    std::vector<uint8_t> file_meta_;
    std::map<std::string, uint32_t> file_index_; // path -> entry in file_meta_
    struct Replacement {
        uint64_t start, size; // in the RomFS
        std::vector<level5::Piece> pieces; // original_offset already in the RomFS
        std::map<std::string, std::unique_ptr<std::ifstream>> open; // host files, opened on first read
    };
    std::deque<Replacement> replacements_; // (not a vector: MSVC would copy them to grow it)
    bool index_romfs(); // fills the above; false if the RomFS tables don't read
    void read_replacement(Replacement &r, uint64_t at, uint8_t *dst, uint64_t n);

    void read_at(uint64_t offset, void *out, uint64_t size);
};

// validates a 0x60-byte RomFS IVFC header and computes level 3 offset and clamped size; false if malformed
bool parse_ivfc_level3(const uint8_t ivfc[0x60], uint64_t romfs_total, uint64_t &level3_off, uint64_t &level3_size);

// the program id of a dump, read from its header without loading it; nullopt if it isn't a
// readable, decrypted, executable .3ds/.cci, .cxi/.ncch or .cia. An update's is its own (0004000E...: see update_of)
std::optional<uint64_t> peek_program_id(const std::filesystem::path &path);
// a dump's SMDH (its name and icons), read without loading it; empty if it has none or can't be read
std::vector<uint8_t> peek_smdh(const std::filesystem::path &path);

// updates: the game an update's program id updates (0004000E... -> 00040000...); nullopt if it isn't one
inline std::optional<uint64_t> update_of(uint64_t id) {
    if ((id >> 32) != 0x0004000E) return std::nullopt;
    return (id & 0xFFFFFFFFull) | (uint64_t(0x00040000) << 32);
}

Dump &dump();
bool has_dump();
// The SMDH's large icon (48 x 48) as RGBA bytes, row by row; empty when the SMDH is too short.
std::vector<uint8_t> smdh_large_icon_rgba(const std::vector<uint8_t> &smdh);
void open_dump(const std::filesystem::path &path, const std::filesystem::path &update = {});
#if defined(__ANDROID__) || defined(IE3_TEST_ANDROID_FD)
// Only the internal Android host accepts a verified, already-open cartridge FD.
// A duplicate is retained for route/peek and the game reader; no pathname is opened.
bool set_android_cartridge_fd(int fd);
const char *android_cartridge_source();
#endif
