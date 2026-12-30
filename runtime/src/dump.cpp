#include "dump.h"
#include "cartridge_fd.h"

#include "log.h"
#include "platform.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>

namespace {
constexpr uint64_t MEDIA_UNIT = 0x200;
std::unique_ptr<Dump> instance;
#if defined(__ANDROID__) || defined(IE3_TEST_ANDROID_FD)
std::shared_ptr<cartridge_fd::Document> android_document;
#endif

// Desktop file readers keep their existing ifstream behavior. The private
// Android source marker is never a filename or a URI supplied by the player.
std::unique_ptr<std::istream> open_cartridge_input(const std::filesystem::path &path) {
#if defined(__ANDROID__) || defined(IE3_TEST_ANDROID_FD)
    if (path == cartridge_fd::source) {
        if (!android_document) return {};
        return std::make_unique<cartridge_fd::Stream>(android_document);
    }
#endif
    auto file = std::make_unique<std::ifstream>(path, std::ios::binary);
    if (!*file) return {};
    return file;
}

uint32_t u32(const uint8_t *p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

// Backwards LZ77 used on ExeFS .code (same as tools/ctrx/src/lz.rs)
std::vector<uint8_t> blz_decompress(const std::vector<uint8_t> &in) {
    size_t len = in.size();
    if (len < 8) fatal(".code is too short to be compressed");
    uint32_t info = u32(&in[len - 8]), extra = u32(&in[len - 4]);
    size_t footer = info >> 24, region = info & 0xFFFFFF;
    constexpr size_t MAX_CODE_BYTES = 64u * 1024u * 1024u;
    if (footer < 8 || footer > len || region > len) fatal(".code compression footer is invalid");
    if (extra > MAX_CODE_BYTES || len > MAX_CODE_BYTES - extra) fatal(".code decompressed size exceeds limit");
    std::vector<uint8_t> out(len + extra);
    std::memcpy(out.data(), in.data(), len);
    size_t src = len - footer, stop = len - region, dst = out.size();
    while (src > stop) {
        uint8_t control = in[--src];
        for (int i = 0; i < 8 && src > stop; i++, control <<= 1) {
            if (control & 0x80) {
                if (src < stop + 2) fatal(".code: truncated back-reference");
                src -= 2;
                size_t pair = in[src] | (in[src + 1] << 8);
                size_t count = ((pair >> 12) & 0xF) + 3, offset = (pair & 0xFFF) + 2;
                if (dst < count) fatal(".code: output underflow");
                for (size_t j = 0; j < count; j++) {
                    if (dst + offset >= out.size()) fatal(".code: back-reference past end");
                    out[dst - 1] = out[dst + offset];
                    dst--;
                }
            } else {
                if (dst == 0) fatal(".code: output underflow");
                out[--dst] = in[--src];
            }
        }
    }
    return out;
}

// where the game's NCCH starts: a .3ds/.cci's first partition, a .cxi's start, or a .cia's first
// content; nullopt (and why) if there's none to read
std::optional<uint64_t> find_ncch(std::istream &f, std::string *why, uint64_t *partition_end = nullptr) {
    uint8_t header[0x200];
    f.clear();
    if (!f.seekg(0) || !f.read(reinterpret_cast<char *>(header), sizeof header)) return std::nullopt;
    if (std::memcmp(header + 0x100, "NCSD", 4) == 0) {
        uint64_t off = uint64_t(u32(header + 0x120)) * MEDIA_UNIT;
        uint64_t sz = uint64_t(u32(header + 0x124)) * MEDIA_UNIT;
        if (partition_end) *partition_end = off + sz;
        return off;
    }
    if (std::memcmp(header + 0x100, "NCCH", 4) == 0) return 0;
    // CIA: header, certificates, ticket, TMD and contents, each 64-byte aligned
    if (u32(header) != 0x2020) return std::nullopt;
    auto align = [](uint64_t x) { return (x + 63) & ~uint64_t(63); };
    uint64_t certs = align(0x2020), ticket = certs + align(u32(header + 8)), tmd = ticket + align(u32(header + 12));
    uint64_t contents = tmd + align(u32(header + 16));
    // the TMD's first content record says whether it's still encrypted (eShop/CDN copies are)
    uint8_t sig[4];
    if (!f.seekg(std::streamoff(tmd)) || !f.read(reinterpret_cast<char *>(sig), 4)) return std::nullopt;
    uint32_t sig_type = uint32_t(sig[0]) << 24 | sig[1] << 16 | sig[2] << 8 | sig[3];
    uint64_t sig_size = sig_type == 0x10003 ? 0x23C : sig_type == 0x10004 ? 0x13C : sig_type == 0x10005 ? 0x7C : 0;
    if (!sig_size) return std::nullopt;
    uint8_t record[16];
    if (!f.seekg(std::streamoff(tmd + 4 + sig_size + 0xC4 + 64 * 0x24)) || !f.read(reinterpret_cast<char *>(record), 16))
        return std::nullopt;
    if (record[7] & 1) { // content type: encrypted
        if (why) *why = "this .cia is encrypted; decrypt it with GodMode9 (Decrypt file) first";
        return std::nullopt;
    }
    return contents;
}

// An NCCH's program id, exheader, decompressed .code and RomFS (IVFC level 3) location
struct Ncch {
    uint64_t program_id = 0;
    uint64_t file_size = 0;
    std::vector<uint8_t> exheader, code, icon;
    uint64_t romfs_offset = 0, romfs_size = 0;
};

Ncch read_ncch(std::istream &file, const std::filesystem::path &path) {
    file.clear();
    file.seekg(0, std::ios::end);
    std::streampos end_pos = file.tellg();
    if (end_pos <= 0) fatal("%s is empty or unreadable", path.string().c_str());
    const uint64_t file_size = uint64_t(end_pos);
    auto read_at = [&](uint64_t offset, void *out, uint64_t size) {
        if (offset > file_size || size > file_size - offset)
            fatal("%s is truncated (read at %#llx)", path.string().c_str(), (unsigned long long)offset);
        file.clear();
        file.seekg(std::streamoff(offset));
        file.read(static_cast<char *>(out), std::streamsize(size));
        if (uint64_t(file.gcount()) != size)
            fatal("%s is truncated (read at %#llx)", path.string().c_str(), (unsigned long long)offset);
    };
    std::string why;
    uint64_t partition_end = 0;
    auto at = find_ncch(file, &why, &partition_end);
    if (!at) fatal("%s: %s", path.string().c_str(), why.empty() ? "not a .3ds/.cci, .cxi or .cia dump" : why.c_str());
    if (partition_end > file_size)
        fatal("%s is truncated (partition 0 extends past end of file)", path.string().c_str());
    uint64_t ncch = *at;
    uint8_t h[0x200];
    read_at(ncch, h, sizeof h);
    if (std::memcmp(h + 0x100, "NCCH", 4) != 0) fatal("%s has no NCCH partition", path.string().c_str());
    if (!(h[0x18F] & 0x4)) fatal("%s is encrypted; decrypt it with GodMode9 first", path.string().c_str());
    if (!(h[0x18D] & 0x2))
        fatal("%s isn't the game's program (an e-manual or other content?); use its .0 content", path.string().c_str());
    Ncch n;
    n.file_size = file_size;
    std::memcpy(&n.program_id, h + 0x118, 8);

    n.exheader.resize(0x400);
    read_at(ncch + 0x200, n.exheader.data(), 0x400);

    // ExeFS: find .code
    uint64_t exefs = ncch + uint64_t(u32(h + 0x1A0)) * MEDIA_UNIT;
    uint64_t exefs_size = uint64_t(u32(h + 0x1A4)) * MEDIA_UNIT;
    if (exefs_size < 0x200 || exefs > file_size || exefs_size > file_size - exefs)
        fatal("%s is truncated (ExeFS extends past end of file)", path.string().c_str());
    uint8_t exefs_header[0x200];
    read_at(exefs, exefs_header, sizeof exefs_header);
    for (int i = 0; i < 10; i++) {
        const uint8_t *e = exefs_header + i * 16;
        // the SMDH ("icon"): the game's name and icons, used for the window icon
        if (std::strncmp(reinterpret_cast<const char *>(e), "icon", 8) == 0) {
            const uint64_t off = uint64_t(u32(e + 8)), size = uint64_t(u32(e + 12));
            if (size >= 0x36C0 && 0x200 + off <= exefs_size && size <= exefs_size - (0x200 + off)) {
                n.icon.resize(0x36C0);
                read_at(exefs + 0x200 + off, n.icon.data(), n.icon.size());
                if (std::memcmp(n.icon.data(), "SMDH", 4) != 0) n.icon.clear();
            }
            continue;
        }
        if (std::strncmp(reinterpret_cast<const char *>(e), ".code", 8) != 0) continue;
        uint64_t code_off = uint64_t(u32(e + 8));
        uint64_t code_size = uint64_t(u32(e + 12));
        constexpr uint64_t MAX_CODE_BYTES = 64ull * 1024u * 1024u;
        if (code_size > MAX_CODE_BYTES || 0x200 + code_off > exefs_size || code_size > exefs_size - (0x200 + code_off))
            fatal("%s has an invalid .code range", path.string().c_str());
        std::vector<uint8_t> packed(static_cast<size_t>(code_size));
        read_at(exefs + 0x200 + code_off, packed.data(), packed.size());
        bool compressed = n.exheader[0xD] & 1;
        n.code = compressed ? blz_decompress(packed) : std::move(packed);
    }
    if (n.code.empty()) fatal("%s has no .code", path.string().c_str());

    // RomFS: skip the IVFC header to level 3, which is what the game reads
    uint64_t romfs = ncch + uint64_t(u32(h + 0x1B0)) * MEDIA_UNIT;
    uint64_t romfs_total = uint64_t(u32(h + 0x1B4)) * MEDIA_UNIT;
    if (!romfs_total) return n;
    if (romfs > file_size || romfs_total > file_size - romfs)
        fatal("%s is truncated (RomFS extends past end of file)", path.string().c_str());
    if (romfs_total < 0x60)
        fatal("%s's RomFS header is truncated", path.string().c_str());
    uint8_t ivfc[0x60];
    read_at(romfs, ivfc, sizeof ivfc);
    uint64_t level3 = 0, level3_size = 0;
    if (!parse_ivfc_level3(ivfc, romfs_total, level3, level3_size))
        fatal("%s's RomFS IVFC header is invalid", path.string().c_str());
    n.romfs_offset = romfs + level3;
    n.romfs_size = level3_size;
    if (n.romfs_offset > file_size || n.romfs_size > file_size - n.romfs_offset)
        fatal("%s is truncated (RomFS level 3 extends past end of file)", path.string().c_str());
    return n;
}
} // namespace

bool parse_ivfc_level3(const uint8_t ivfc[0x60], uint64_t romfs_total, uint64_t &level3_off, uint64_t &level3_size) {
    if (!ivfc || romfs_total < 0x60 || std::memcmp(ivfc, "IVFC", 4) != 0) return false;
    uint32_t block_shift = u32(ivfc + 0x4C);
    if (block_shift >= 32) return false; // strictly < 64 and keeps block <= 2 GiB
    uint64_t master_hash = u32(ivfc + 0x08);
    uint64_t block = uint64_t(1) << block_shift;
    uint64_t hdr_end = 0x60ull + master_hash;
    uint64_t level3 = ((hdr_end + block - 1) / block) * block;
    if (romfs_total < level3) return false;
    uint64_t declared_size = 0;
    std::memcpy(&declared_size, ivfc + 0x44, 8);
    level3_off = level3;
    level3_size = std::min(declared_size, romfs_total - level3);
    return true;
}

struct Dump::Update {
    std::ifstream file;
    std::mutex lock;
    uint64_t romfs_offset = 0, romfs_size = 0;
};

#if defined(__ANDROID__) || defined(IE3_TEST_ANDROID_FD)
bool set_android_cartridge_fd(int fd) {
    android_document = cartridge_fd::Document::duplicate(fd);
    return bool(android_document);
}

const char *android_cartridge_source() { return cartridge_fd::source; }
#endif

std::optional<uint64_t> peek_program_id(const std::filesystem::path &path) {
    auto input = open_cartridge_input(path);
    if (!input) return std::nullopt;
    std::istream &f = *input;
    auto ncch = find_ncch(f, nullptr);
    if (!ncch) return std::nullopt;
    uint8_t h[0x200];
    f.clear();
    if (!f.seekg(std::streamoff(*ncch)) || !f.read(reinterpret_cast<char *>(h), sizeof h)) return std::nullopt;
    if (std::memcmp(h + 0x100, "NCCH", 4) != 0 || !(h[0x18F] & 0x4)) return std::nullopt;
    // not executable: a title's other contents (its e-manual, a download play child) share its program id
    if (!(h[0x18D] & 0x2)) return std::nullopt;
    uint64_t id;
    std::memcpy(&id, h + 0x118, 8);
    return id;
}

std::vector<uint8_t> peek_smdh(const std::filesystem::path &path) {
    auto input = open_cartridge_input(path);
    if (!input) return {};
    std::istream &f = *input;
    auto ncch = find_ncch(f, nullptr);
    if (!ncch) return {};
    auto read_at = [&](uint64_t offset, void *out, size_t size) {
        f.clear();
        return bool(f.seekg(std::streamoff(offset))) && bool(f.read(static_cast<char *>(out), std::streamsize(size)));
    };
    uint8_t h[0x200];
    if (!read_at(*ncch, h, sizeof h) || std::memcmp(h + 0x100, "NCCH", 4) != 0 || !(h[0x18F] & 0x4)) return {};
    const uint64_t exefs = *ncch + uint64_t(u32(h + 0x1A0)) * MEDIA_UNIT;
    const uint64_t exefs_size = uint64_t(u32(h + 0x1A4)) * MEDIA_UNIT;
    uint8_t exefs_header[0x200];
    if (exefs_size < 0x200 || !read_at(exefs, exefs_header, sizeof exefs_header)) return {};
    for (int i = 0; i < 10; i++) {
        const uint8_t *e = exefs_header + i * 16;
        if (std::strncmp(reinterpret_cast<const char *>(e), "icon", 8) != 0) continue;
        const uint64_t off = uint64_t(u32(e + 8)), size = uint64_t(u32(e + 12));
        if (size < 0x36C0 || 0x200 + off > exefs_size || size > exefs_size - (0x200 + off)) return {};
        std::vector<uint8_t> smdh(0x36C0);
        if (!read_at(exefs + 0x200 + off, smdh.data(), smdh.size()) || std::memcmp(smdh.data(), "SMDH", 4) != 0) return {};
        return smdh;
    }
    return {};
}

Dump::Dump(const std::filesystem::path &path, const std::filesystem::path &update) : file_(open_cartridge_input(path)) {
    if (!file_) fatal("could not open the game dump %s", path.string().c_str());
    Ncch game = read_ncch(*file_, path);
    if (!game.romfs_size) fatal("dump has no RomFS");
    program_id_ = game.program_id;
    file_size_ = game.file_size;
    exheader_ = std::move(game.exheader), code_ = std::move(game.code);
    icon_ = std::move(game.icon);
    romfs_offset_ = game.romfs_offset, romfs_size_ = game.romfs_size;
    LOG("dump: program %016llx, .code %#zx bytes, RomFS %.1f MiB", (unsigned long long)program_id_, code_.size(),
        double(romfs_size_) / (1 << 20));

    if (update.empty()) return;
    update_ = std::make_unique<Update>();
    update_->file.open(update, std::ios::binary);
    if (!update_->file) fatal("could not open the update %s", update.string().c_str());
    Ncch u = read_ncch(update_->file, update);
    if (update_of(u.program_id) != program_id_)
        fatal("%s is the update of %016llx, not of this game (%016llx)", update.string().c_str(),
              (unsigned long long)u.program_id, (unsigned long long)program_id_);
    exheader_ = std::move(u.exheader), code_ = std::move(u.code); // the update's code runs
    update_->romfs_offset = u.romfs_offset, update_->romfs_size = u.romfs_size;
    LOG("dump: update %016llx, .code %#zx bytes, RomFS %.1f MiB", (unsigned long long)u.program_id, code_.size(),
        double(u.romfs_size) / (1 << 20));
}

Dump::~Dump() = default;

uint64_t Dump::update_romfs_size() const { return update_ ? update_->romfs_size : 0; }

uint64_t Dump::read_update_romfs(uint64_t offset, void *out, uint64_t size) {
    if (!update_ || offset >= update_->romfs_size) return 0;
    size = std::min(size, update_->romfs_size - offset);
    std::lock_guard lk(update_->lock);
    std::ifstream &f = update_->file;
    f.clear();
    f.seekg(std::streamoff(update_->romfs_offset + offset));
    f.read(static_cast<char *>(out), std::streamsize(size));
    return uint64_t(f.gcount());
}

void Dump::read_at(uint64_t offset, void *out, uint64_t size) {
    if (offset > file_size_ || size > file_size_ - offset)
        fatal("dump is truncated (read at %#llx)", (unsigned long long)offset);
    file_->clear();
    file_->seekg(std::streamoff(offset));
    file_->read(static_cast<char *>(out), std::streamsize(size));
    if (uint64_t(file_->gcount()) != size) fatal("dump is truncated (read at %#llx)", (unsigned long long)offset);
}

uint64_t Dump::read_romfs(uint64_t offset, void *out, uint64_t size) {
    if (offset >= romfs_size_) return 0;
    size = std::min(size, romfs_size_ - offset);
    std::lock_guard lk(read_lock_);
    if (replacements_.empty()) { // the common case: just the dump
        read_at(romfs_offset_ + offset, out, size);
        return size;
    }
    // in pieces: the patched file table, the dump, or replaced files (zeros between them)
    auto *dst = static_cast<uint8_t *>(out);
    uint64_t at = offset, end = offset + size;
    const uint64_t meta_end = file_meta_offset_ + file_meta_.size();
    while (at < end) {
        uint64_t n;
        if (at >= file_meta_offset_ && at < meta_end) {
            n = std::min(end, meta_end) - at;
            std::memcpy(dst, file_meta_.data() + (at - file_meta_offset_), n);
        } else if (at < original_size_) {
            uint64_t stop = std::min(end, original_size_);
            if (at < file_meta_offset_) stop = std::min(stop, file_meta_offset_);
            n = stop - at;
            read_at(romfs_offset_ + at, dst, n);
        } else {
            n = end - at;
            Replacement *in = nullptr;
            for (Replacement &r : replacements_) {
                if (at >= r.start && at < r.start + r.size) {
                    in = &r;
                    break;
                }
                if (r.start > at) n = std::min(n, r.start - at); // padding up to the next one
            }
            if (in) {
                n = std::min(n, in->start + in->size - at);
                read_replacement(*in, at - in->start, dst, n);
            } else {
                std::memset(dst, 0, n);
            }
        }
        dst += n, at += n;
    }
    return size;
}

void Dump::read_replacement(Replacement &r, uint64_t at, uint8_t *dst, uint64_t n) {
    uint64_t piece_start = 0;
    for (level5::Piece &p : r.pieces) {
        if (n == 0) break;
        if (at >= piece_start + p.size) {
            piece_start += p.size;
            continue;
        }
        uint64_t from = at - piece_start, len = std::min(n, p.size - from);
        if (!p.bytes.empty()) {
            std::memcpy(dst, p.bytes.data() + from, len);
        } else if (p.original_offset != ~0ull) {
            read_at(romfs_offset_ + p.original_offset + from, dst, len);
        } else {
            auto &f = r.open[p.file];
            if (!f) f = std::make_unique<std::ifstream>(p.file, std::ios::binary);
            f->clear();
            f->seekg(std::streamoff(from));
            if (!f->read(reinterpret_cast<char *>(dst), std::streamsize(len))) std::memset(dst, 0, len);
        }
        dst += len, at += len, n -= len;
        piece_start += p.size;
    }
    if (n) std::memset(dst, 0, n);
}

bool Dump::index_romfs() {
    if (!file_index_.empty()) return true;
    uint8_t h[0x28];
    if (romfs_size_ < sizeof h) return false;
    read_at(romfs_offset_, h, sizeof h);
    uint32_t dir_meta_off = u32(h + 0x0C), dir_meta_size = u32(h + 0x10);
    uint32_t file_meta_off = u32(h + 0x1C), file_meta_size = u32(h + 0x20);
    uint32_t file_data_off = u32(h + 0x24);
    constexpr uint64_t MAX_META_BYTES = 64ull * 1024u * 1024u;
    if (uint64_t(dir_meta_off) + dir_meta_size > romfs_size_ || dir_meta_size > MAX_META_BYTES ||
        uint64_t(file_meta_off) + file_meta_size > romfs_size_ || file_meta_size > MAX_META_BYTES ||
        uint64_t(file_data_off) > romfs_size_)
        return false;
    std::vector<uint8_t> dirs(dir_meta_size);
    file_meta_.resize(file_meta_size);
    read_at(romfs_offset_ + dir_meta_off, dirs.data(), dirs.size());
    read_at(romfs_offset_ + file_meta_off, file_meta_.data(), file_meta_.size());
    file_meta_offset_ = file_meta_off;
    file_data_offset_ = file_data_off;
    original_size_ = romfs_size_;

    constexpr uint32_t NONE = 0xFFFFFFFF;
    auto name = [](const std::vector<uint8_t> &t, uint32_t at, uint32_t len) {
        std::string s; // UTF-16 names; the games' are ASCII
        for (uint32_t i = 0; i + 1 < len && at + i + 1 < t.size(); i += 2) {
            uint16_t c = uint16_t(t[at + i] | (t[at + i + 1] << 8));
            s += c < 0x80 ? char(c) : '?';
        }
        return s;
    };
    const size_t max_files = file_meta_.size() / 0x20 + 1;
    const size_t max_dirs = dirs.size() / 0x18 + 1;
    std::vector<std::pair<uint32_t, std::string>> todo{{0, ""}};
    for (size_t guard = 0; !todo.empty() && guard < 100000; guard++) {
        auto [d, prefix] = todo.back();
        todo.pop_back();
        if (size_t(d) + 0x18 > dirs.size()) continue;
        size_t fg = 0;
        for (uint32_t f = u32(&dirs[d + 0x0C]); f != NONE && size_t(f) + 0x20 <= file_meta_.size() && fg < max_files;
             f = u32(&file_meta_[f + 0x04]), fg++)
            file_index_[prefix + name(file_meta_, f + 0x20, u32(&file_meta_[f + 0x1C]))] = f;
        size_t dg = 0;
        for (uint32_t c = u32(&dirs[d + 0x08]); c != NONE && size_t(c) + 0x18 <= dirs.size() && dg < max_dirs;
             c = u32(&dirs[c + 0x04]), dg++)
            todo.push_back({c, prefix + name(dirs, c + 0x18, u32(&dirs[c + 0x14])) + "/"});
    }
    return !file_index_.empty();
}

std::optional<Dump::RomfsFile> Dump::romfs_file(const std::string &path) {
    std::lock_guard lk(read_lock_);
    if (!index_romfs()) return std::nullopt;
    auto it = file_index_.find(path);
    if (it == file_index_.end()) return std::nullopt;
    uint64_t data, size;
    std::memcpy(&data, &file_meta_[it->second + 0x08], 8);
    std::memcpy(&size, &file_meta_[it->second + 0x10], 8);
    if (file_data_offset_ > original_size_ || data > original_size_ - file_data_offset_ ||
        size > original_size_ - file_data_offset_ - data)
        return std::nullopt; // out of range or replaced already
    return RomfsFile{file_data_offset_ + data, size};
}

std::optional<Dump::RomfsFile> Dump::current_file(const std::string &path) {
    std::lock_guard lk(read_lock_);
    if (!index_romfs()) return std::nullopt;
    const auto it = file_index_.find(path);
    if (it == file_index_.end()) return std::nullopt;
    RomfsFile f{};
    std::memcpy(&f.offset, &file_meta_[it->second + 0x08], 8);
    std::memcpy(&f.size, &file_meta_[it->second + 0x10], 8);
    f.offset += file_data_offset_;
    if (f.offset < file_data_offset_ || f.offset > romfs_size_ || f.size > romfs_size_ - f.offset) return std::nullopt;
    return f;
}

std::vector<std::string> Dump::romfs_paths() {
    std::lock_guard lk(read_lock_);
    index_romfs();
    std::vector<std::string> out;
    for (auto &[path, entry] : file_index_) out.push_back(path);
    return out;
}

bool Dump::replace_romfs_file(const std::string &path, std::vector<level5::Piece> pieces) {
    std::lock_guard lk(read_lock_);
    if (!index_romfs()) return false;
    auto it = file_index_.find(path);
    if (it == file_index_.end()) return false;
    uint64_t data, size = 0;
    std::memcpy(&data, &file_meta_[it->second + 0x08], 8);
    uint64_t original = file_data_offset_ + data; // the file as the dump has it
    for (level5::Piece &p : pieces) {
        if (p.bytes.empty() && p.original_offset != ~0ull) p.original_offset += original;
        size += p.size;
    }
    uint64_t start = (romfs_size_ + 15) & ~uint64_t(15);
    uint64_t data_off = start - file_data_offset_;
    std::memcpy(&file_meta_[it->second + 0x08], &data_off, 8);
    std::memcpy(&file_meta_[it->second + 0x10], &size, 8);
    replacements_.push_back({start, size, std::move(pieces), {}});
    romfs_size_ = start + size;
    return true;
}

int Dump::apply_romfs_mod(const std::filesystem::path &dir) {
    int replaced = 0, skipped = 0;
    std::error_code ec;
    for (auto &e : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string rel = std::filesystem::relative(e.path(), dir, ec).generic_string();
        uint64_t size = e.file_size(ec);
        if (replace_romfs_file(rel, {level5::Piece{size, {}, ~0ull, e.path().string()}})) replaced++;
        else if (skipped++ < 10) LOG("mods: %s isn't a RomFS file; looking for it inside the archives", rel.c_str());
    }
    return replaced;
}

Dump &dump() { return *instance; }
bool has_dump() { return instance != nullptr; }

void open_dump(const std::filesystem::path &path, const std::filesystem::path &update) {
    instance = std::make_unique<Dump>(path, update);
}

std::vector<uint8_t> smdh_large_icon_rgba(const std::vector<uint8_t> &smdh) {
    // 48 x 48 RGB565 at 0x24C0, in 8 x 8 tiles whose pixels follow the Morton (Z) order
    constexpr size_t kOff = 0x24C0, kSide = 48;
    if (smdh.size() < kOff + kSide * kSide * 2) return {};
    std::vector<uint8_t> rgba(kSide * kSide * 4);
    size_t i = 0;
    for (size_t ty = 0; ty < kSide; ty += 8)
        for (size_t tx = 0; tx < kSide; tx += 8)
            for (unsigned k = 0; k < 64; k++, i++) {
                unsigned x = 0, y = 0;
                for (unsigned b = 0; b < 3; b++) {
                    x |= ((k >> (2 * b)) & 1u) << b;
                    y |= ((k >> (2 * b + 1)) & 1u) << b;
                }
                const unsigned c = unsigned(smdh[kOff + i * 2]) | (unsigned(smdh[kOff + i * 2 + 1]) << 8);
                uint8_t *o = &rgba[((ty + y) * kSide + tx + x) * 4];
                const unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, bl = c & 31;
                o[0] = uint8_t((r << 3) | (r >> 2));
                o[1] = uint8_t((g << 2) | (g >> 4));
                o[2] = uint8_t((bl << 3) | (bl >> 2));
                o[3] = 255;
            }
    return rgba;
}
