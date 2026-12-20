// Level-5 archives: B123 (IE3's archive_op.fa) read and patched on a synthetic archive built here
// (no game data), and the ARC0 patcher refusing a B123 archive.
#include "level5.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c);                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

namespace {

void put32(std::vector<uint8_t> &v, size_t at, uint32_t x) { std::memcpy(v.data() + at, &x, 4); }
void put16(std::vector<uint8_t> &v, size_t at, uint16_t x) { std::memcpy(v.data() + at, &x, 2); }

struct Synthetic {
    std::vector<uint8_t> bytes;
    uint32_t data_off;
};

// Two directories: the root (one file, "top.bin") and "logic/data/" (two files), names and data
// laid out like the cartridge's archive_op.fa. File offsets are relative to the data start and the
// file table is not in path order (the entries point anywhere in the data).
Synthetic make_b123() {
    std::vector<uint8_t> names;
    auto name = [&](const std::string &s) {
        uint32_t at = uint32_t(names.size());
        names.insert(names.end(), s.begin(), s.end());
        names.push_back(0);
        return at;
    };
    names.push_back(0);
    uint32_t root_name = 0; // "" (the empty string at 0)
    uint32_t root_files = uint32_t(names.size());
    uint32_t top = name("top.bin") - root_files;
    uint32_t dir_name = name("logic/data/");
    uint32_t dir_files = uint32_t(names.size());
    uint32_t unit = name("unitbase.dat") - dir_files, item = name("item.dat") - dir_files;
    while (names.size() % 4) names.push_back(0);

    const std::string d_top = "TOP-FILE", d_unit = "Mark Evans\0\0\0\0Nathan", d_item = "ITEMS!";
    std::vector<uint8_t> data;
    auto blob = [&](const std::string &s) {
        uint32_t at = uint32_t(data.size());
        data.insert(data.end(), s.begin(), s.end());
        while (data.size() % 4) data.push_back(0xEE);
        return at;
    };
    uint32_t o_item = blob(d_item), o_top = blob(d_top), o_unit = blob(d_unit);

    const uint32_t dirs_off = 0x48, hashes_off = dirs_off + 2 * 24, files_off = hashes_off + 4,
                   names_off = files_off + 3 * 16, data_off = uint32_t((names_off + names.size() + 15) & ~size_t(15));
    std::vector<uint8_t> a(data_off + data.size(), 0);
    std::memcpy(a.data(), "B123", 4);
    put32(a, 0x04, dirs_off), put32(a, 0x08, hashes_off), put32(a, 0x0C, files_off);
    put32(a, 0x10, names_off), put32(a, 0x14, data_off);
    put16(a, 0x18, 2), put16(a, 0x1A, 1), put32(a, 0x1C, 3), put32(a, 0x20, data_off - 0x48);
    // directories: hash, file count, child count, files' names, first file, first child, own name
    put32(a, dirs_off + 0, 0x1111), put16(a, dirs_off + 4, 1), put32(a, dirs_off + 8, root_files);
    put32(a, dirs_off + 12, 0), put32(a, dirs_off + 20, root_name);
    put32(a, dirs_off + 24, 0x2222), put16(a, dirs_off + 28, 2), put32(a, dirs_off + 32, dir_files);
    put32(a, dirs_off + 36, 1), put32(a, dirs_off + 44, dir_name);
    // files: hash, name, offset, size
    auto file = [&](int i, uint32_t nm, uint32_t off, size_t size) {
        put32(a, files_off + i * 16 + 4, nm), put32(a, files_off + i * 16 + 8, off);
        put32(a, files_off + i * 16 + 12, uint32_t(size));
    };
    file(0, top, o_top, d_top.size());
    file(1, item, o_item, d_item.size());
    file(2, unit, o_unit, d_unit.size());
    std::memcpy(a.data() + names_off, names.data(), names.size());
    std::memcpy(a.data() + data_off, data.data(), data.size());
    return {a, data_off};
}

level5::Reader reader(const std::vector<uint8_t> &v) {
    return [&v](uint64_t at, void *out, uint64_t n) {
        if (at > v.size() || n > v.size() - at) return false;
        std::memcpy(out, v.data() + at, size_t(n));
        return true;
    };
}

// the archive the RomFS overlay would serve
std::vector<uint8_t> assemble(const std::vector<level5::Piece> &pieces, const std::vector<uint8_t> &original) {
    std::vector<uint8_t> out;
    for (const level5::Piece &p : pieces) {
        if (!p.bytes.empty()) {
            CHECK(p.bytes.size() == p.size);
            out.insert(out.end(), p.bytes.begin(), p.bytes.end());
        } else if (p.original_offset != ~0ull) {
            CHECK(p.original_offset + p.size <= original.size());
            out.insert(out.end(), original.begin() + long(p.original_offset),
                       original.begin() + long(p.original_offset + p.size));
        } else {
            std::ifstream f(p.file, std::ios::binary);
            std::vector<uint8_t> b(p.size);
            f.read(reinterpret_cast<char *>(b.data()), std::streamsize(b.size()));
            CHECK(uint64_t(f.gcount()) == p.size);
            out.insert(out.end(), b.begin(), b.end());
        }
    }
    return out;
}

std::string contents(const std::vector<uint8_t> &arc, const level5::Arc0::File &f) {
    return std::string(arc.begin() + long(f.offset), arc.begin() + long(f.offset + f.size));
}

void test_read_b123() {
    Synthetic s = make_b123();
    auto arc = level5::read_archive(reader(s.bytes), s.bytes.size());
    CHECK(arc.has_value());
    if (!arc) return;
    CHECK(arc->kind == level5::Arc0::Kind::B123);
    CHECK(arc->files.size() == 3);
    CHECK(arc->files.count("top.bin") && arc->files.count("logic/data/unitbase.dat") &&
          arc->files.count("logic/data/item.dat"));
    CHECK(contents(s.bytes, arc->files["top.bin"]) == "TOP-FILE");
    CHECK(contents(s.bytes, arc->files["logic/data/item.dat"]) == "ITEMS!");
    CHECK(arc->files["logic/data/unitbase.dat"].entry == 2);
    // read_arc0 doesn't take it, and isn't confused by it
    CHECK(!level5::read_arc0(reader(s.bytes), s.bytes.size()).has_value());
}

void test_patch_b123() {
    Synthetic s = make_b123();
    auto arc = level5::read_b123(reader(s.bytes), s.bytes.size());
    CHECK(arc.has_value());
    if (!arc) return;

    fs::path dir = fs::temp_directory_path() / "ie3_test_level5";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string modded = "Mark Modded\0\0\0Nathan, longer than before";
    fs::path host = dir / "unitbase.dat";
    {
        std::ofstream f(host, std::ios::binary);
        f.write(modded.data(), std::streamsize(modded.size()));
    }
    std::map<std::string, std::pair<std::string, uint64_t>> repl = {
        {"logic/data/unitbase.dat", {host.string(), modded.size()}},
        {"not/in/it.dat", {host.string(), modded.size()}}, // ignored
    };
    std::vector<level5::Piece> pieces = level5::patch(*arc, repl);
    CHECK(!pieces.empty());
    CHECK(level5::arc0_patch(*arc, repl).empty()); // the ARC0 layout would break it
    std::vector<uint8_t> out = assemble(pieces, s.bytes);

    // everything before the new file is the original archive, but for the one file entry
    CHECK(out.size() > s.bytes.size());
    size_t entry = 0x48 + 2 * 24 + 4 + 2 * 16;
    for (size_t i = 0; i < s.bytes.size(); i++)
        if (i < entry + 8 || i >= entry + 16) CHECK(out[i] == s.bytes[i]);

    auto again = level5::read_archive(reader(out), out.size());
    CHECK(again.has_value() && again->kind == level5::Arc0::Kind::B123);
    if (!again) return;
    CHECK(again->files.size() == 3);
    const auto &u = again->files["logic/data/unitbase.dat"];
    CHECK(u.size == modded.size());
    CHECK((u.offset - s.data_off) % 16 == 0);
    CHECK(u.offset >= s.bytes.size());
    CHECK(contents(out, u) == modded);
    CHECK(contents(out, again->files["top.bin"]) == "TOP-FILE");
    CHECK(contents(out, again->files["logic/data/item.dat"]) == "ITEMS!");

    // nothing to replace: no pieces (the caller leaves the archive alone)
    CHECK(level5::patch(*arc, {{"not/in/it.dat", {host.string(), 4}}}).empty());
    fs::remove_all(dir, ec);
}

void test_bad_b123() {
    Synthetic s = make_b123();
    std::vector<uint8_t> bad = s.bytes;
    put32(bad, 0x0C, 0x40); // files before the directories
    CHECK(!level5::read_archive(reader(bad), bad.size()).has_value());
    bad = s.bytes;
    put32(bad, 0x1C, 1000); // more files than the table holds
    CHECK(!level5::read_archive(reader(bad), bad.size()).has_value());
    bad = s.bytes;
    put32(bad, 0x14, uint32_t(bad.size() + 1)); // data past the end
    CHECK(!level5::read_archive(reader(bad), bad.size()).has_value());
    // a file past the end of the data is left out
    bad = s.bytes;
    put32(bad, 0x48 + 2 * 24 + 4 + 16 + 12, 0x10000);
    auto arc = level5::read_archive(reader(bad), bad.size());
    CHECK(arc.has_value() && arc->files.size() == 2 && !arc->files.count("logic/data/item.dat"));
    std::vector<uint8_t> tiny = {'B', '1', '2', '3'};
    CHECK(!level5::read_archive(reader(tiny), tiny.size()).has_value());
}

} // namespace

int main() {
    test_read_b123();
    test_patch_b123();
    test_bad_b123();
    if (failures) {
        std::fprintf(stderr, "test_level5: %d check(s) did not pass\n", failures);
        return 1;
    }
    std::printf("test_level5: ok\n");
    return 0;
}
