// The project's own save for Inazuma Eleven 3 (runtime/src/game): every image comes back byte for byte,
// the fields have names, a damaged or newer file is seen, and the two files on the disk always give the
// game the right save, wherever a write was cut.
//
//   test_save_file <empty folder> [local saves...]    the saves given are only read
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "frontend/ie3_save.h"
#include "game/save_file.h"
#include "game/save_vault.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

namespace fs = std::filesystem;
using namespace game;
using Source = SaveVault::Source;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

void store32(uint8_t *p, uint32_t v) {
    for (int k = 0; k < 4; k++) p[k] = uint8_t(v >> (8 * k));
}

void seal_image(Image &d) {
    const auto crc = [&](size_t at, size_t from, size_t to) {
        store32(&d[at], frontend::ie3_save::crc32(&d[from], to - from));
    };
    if (d[0x25]) crc(0x94, 0x5A68, 0xFC70);
    crc(0x44, 0xC8, 0x5A68);
    crc(0x40, 0x44, 0xC8);
    crc(0x00, 0x04, 0x40);
}

// a save of made-up content
Image save_with(uint32_t prestige) {
    Image d(kImageSize, 0);
    std::memcpy(&d[4], "INAZUMA_ELEVEN3", 16);
    d[0x24] = d[0x25] = 1;
    store32(&d[0x4C], 0x5A68 - 0x40);
    d[0xC8 + 16] = 3;                      // items
    std::memcpy(&d[0x4C8], "Stra{e\0ld", 9); // 0x7B is the German sharp s, and an older name's end
    store32(&d[0x4E8], prestige);
    d[0x11F8 + 0x6C + 4] = 7; // the second player
    d[0x11F8 + 0x6C + 0x4A] = 12;
    store32(&d[0x54B4], 20150);
    store32(&d[0x54A0 + 4 * 25], 9); // another script variable
    d[0x0A14] = 0x5A;                // a byte with no name
    d[0x6000] = 1;                   // in the extra block
    seal_image(d);
    return d;
}

Image round_trip(const Image &image) {
    const Decoded back = decode(encode(image, {"2026-12-23T00:00:00Z", "game", "test"}));
    CHECK(back.status == DecodeStatus::Ok);
    return back.image;
}

void images_come_back(int argc, char **argv) {
    std::mt19937 random(3);
    CHECK(round_trip(Image(kImageSize, 0)) == Image(kImageSize, 0));
    // the first files called the player's school "join_level"
    Image pupil = save_with(5);
    pupil[0x11F8 + 0x6C + 0x4B] = 33;
    std::string old = encode(pupil, {});
    int renamed = 0;
    for (size_t at = 0; (at = old.find("\"school\"", at)) != std::string::npos; renamed++) old.replace(at, 8, "\"join_level\"");
    CHECK(renamed > 0 && decode(old).status == DecodeStatus::Ok && decode(old).image == pupil);
    CHECK(round_trip(Image(kImageSize, 0xFF)) == Image(kImageSize, 0xFF));
    for (int n = 0; n < 40; n++) {
        Image d = save_with(uint32_t(n));
        for (int k = 0; k < 400; k++) d[random() % d.size()] = uint8_t(random());
        if (n & 1) { // still a save: its fields hold anything
            const Image good = save_with(1);
            std::copy(good.begin(), good.begin() + 0x50, d.begin());
        }
        CHECK(round_trip(d) == d);
    }
    Image noise(kImageSize);
    for (uint8_t &b : noise) b = uint8_t(random());
    const Image good = save_with(1);
    std::copy(good.begin(), good.begin() + 0x50, noise.begin());
    CHECK(has_layout(noise) && round_trip(noise) == noise);

    for (int k = 2; k < argc; k++) {
        std::ifstream in(argv[k], std::ios::binary);
        const Image d((std::istreambuf_iterator<char>(in)), {});
        CHECK(d.size() == kImageSize && has_layout(d) && image_usable(d) && round_trip(d) == d);
    }
    if (argc > 2) std::printf("%d local saves read\n", argc - 2);
}

void fields_have_names() {
    const Image d = save_with(4321);
    CHECK(image_usable(d) && !image_blank(d));
    const std::string text = encode(d, {});
    const auto has = [&](const char *what) { return text.find(what) != std::string::npos; };
    CHECK(has("\"layout\": \"ie3\"") && has("\"prestige\": 4321") && has("\"items\": {\"16\": 3}"));
    CHECK(has("\"name\": \"Stra\xC3\x9F" "e\"") && has("\"step\": 20150") && has("\"variables\": {\"25\": 9}"));
    CHECK(has("\"slot\": 1") && has("\"level\": 12") && has("{\"at\": \"0x0A14\""));
    CHECK(has("\"in\": \"lists\"") && !has("wrong_checksums"));

    // changed on purpose: refused as it is, right once sealed
    std::string edited = text;
    edited.replace(edited.find("\"prestige\": 4321"), 16, "\"prestige\": 1234");
    CHECK(decode(edited).status == DecodeStatus::Damaged);
    std::string error;
    const Decoded sealed = decode(seal(edited, error));
    CHECK(sealed.status == DecodeStatus::Ok && sealed.image == save_with(1234));

    // a wrong checksum of the game is kept as it is
    Image wrong = d;
    wrong[0x2000] ^= 1;
    CHECK(!image_usable(wrong) && round_trip(wrong) == wrong);
    CHECK(encode(wrong, {}).find("wrong_checksums") != std::string::npos);
}

void wrong_files() {
    const std::string text = encode(save_with(5), {});
    for (const size_t n : {size_t(0), size_t(1), text.size() / 2, text.size() - 3}) {
        CHECK(decode(text.substr(0, n)).status == DecodeStatus::Damaged);
    }
    const auto changed = [&](const char *from, const char *to) {
        std::string t = text;
        const size_t at = t.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) t.replace(at, std::strlen(from), to);
        return decode(t).status;
    };
    CHECK(changed("\"version\": 1", "\"version\": 9") == DecodeStatus::Newer);
    CHECK(changed("ie-recomp-save", "another") == DecodeStatus::Damaged);
    CHECK(changed("\"level\": 12", "\"level\": 256") == DecodeStatus::Damaged);
    CHECK(changed("\"level\": 12", "\"level\": -1") == DecodeStatus::Damaged);
    CHECK(changed("\"level\": 12", "\"level\": 1.5") == DecodeStatus::Damaged);
    CHECK(changed("\"level\": 12", "\"levels\": 12") == DecodeStatus::Damaged);
    CHECK(changed("\"slot\": 1", "\"slot\": 100") == DecodeStatus::Damaged);
    CHECK(changed("\"16\": 3", "\"1024\": 3") == DecodeStatus::Damaged);
    CHECK(changed("0x0A14", "0xFFFFF") == DecodeStatus::Damaged);
}

// --- the files on the disk ---

void put(const fs::path &path, const std::string &bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}
void put(const fs::path &path, const Image &image) { put(path, std::string(image.begin(), image.end())); }

std::string get(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
Image image_of(const fs::path &path) {
    const std::string s = get(path);
    return Image(s.begin(), s.end());
}

fs::path operator+(const fs::path &path, const char *suffix) {
    fs::path out = path;
    out += suffix;
    return out;
}

// the note of a commit: the CRC32 of the new save, the FNV-1a 64 and the size of the .dat replaced
std::string note_of(const Image &image, const Image *replaced) {
    std::string print = "none";
    if (replaced) {
        uint64_t hash = 0xcbf29ce484222325u;
        for (const uint8_t b : *replaced) hash = (hash ^ b) * 0x100000001b3u;
        char text[48];
        std::snprintf(text, sizeof text, "%016llx-%zu", static_cast<unsigned long long>(hash), replaced->size());
        print = text;
    }
    return std::to_string(image_checksum(image)) + " " + print;
}

struct Folder {
    fs::path dat, ours, part, history;
    Folder(const fs::path &base, const char *name) {
        const fs::path save = base / name / "save";
        fs::remove_all(save);
        fs::create_directories(save);
        dat = save / "ina3O_save.dat";
        ours = save / "ina3O_save.iesave";
        part = save / "ina3O_save.iesave.part";
        history = save / "history" / "ina3O_save.dat";
    }
    SaveVault::Opened open() const { return SaveVault(dat).open(); }
    bool commit(const Image &image) const {
        std::string error;
        const bool ok = SaveVault(dat).commit(image, {"2026-12-23T00:00:00Z", "game", ""}, error);
        return ok && error.empty();
    }
    bool kept(const std::string &why, const std::string &bytes) const {
        std::error_code ec;
        for (const auto &e : fs::directory_iterator(history, ec)) {
            if (e.path().filename().string().rfind(why, 0) == 0 && get(e.path()) == bytes) return true;
        }
        return false;
    }
    // the two files hold `image`, and a second start changes nothing
    void settled(const Image &image) const {
        CHECK(image_of(dat) == image && decode(get(ours)).image == image && !fs::exists(part));
        const std::string before = get(ours);
        const SaveVault::Opened again = open();
        CHECK(again.source == Source::Ours && again.image == image && again.notes.empty());
        CHECK(get(ours) == before);
    }
};

void everyday(const fs::path &base) {
    Folder f(base, "everyday");
    CHECK(f.open().source == Source::None && !fs::exists(f.ours) && !fs::exists(f.dat));
    CHECK(f.commit(save_with(10)) && f.commit(save_with(20)));
    f.settled(save_with(20));

    Folder old(base, "before-this-format");
    put(old.dat, save_with(30));
    CHECK(old.open().source == Source::Import);
    CHECK(decode(get(old.ours)).info.saved_by == "import");
    old.settled(save_with(30));

    // the launcher's editor, a copy put back: the .dat wins, ours is kept
    const std::string before = get(old.ours);
    put(old.dat, save_with(31));
    CHECK(old.open().source == Source::Import && old.kept("replaced", before));
    old.settled(save_with(31));

    const std::string last = get(old.ours);
    fs::remove(old.dat);
    CHECK(old.open().source == Source::None && !fs::exists(old.ours) && old.kept("removed", last));

    // the game's own delete
    std::vector<std::string> notes;
    const std::string mine = get(f.ours);
    SaveVault(f.dat).removed(notes);
    CHECK(!fs::exists(f.dat) && !fs::exists(f.ours) && f.kept("removed", mine));
}

void cut_writes(const fs::path &base) {
    const Image before = save_with(60), after = save_with(61), chosen = save_with(62);
    const std::string note = note_of(after, &before), ours_after = encode(after, {});
    {
        Folder f(base, "cut-note");
        CHECK(f.commit(before));
        put(f.part, note);
        CHECK(f.open().image == before);
        f.settled(before);
    }
    {
        Folder f(base, "cut-half");
        CHECK(f.commit(before));
        put(f.part, note);
        put(f.ours + ".tmp", ours_after.substr(0, ours_after.size() / 2));
        CHECK(f.open().image == before && f.commit(after));
        f.settled(after);
    }
    {
        Folder f(base, "cut-before-dat");
        CHECK(f.commit(before));
        put(f.part, note);
        put(f.ours, ours_after);
        CHECK(f.open().source == Source::Finished);
        f.settled(after);
    }
    {
        Folder f(base, "cut-first");
        put(f.part, note_of(after, nullptr));
        put(f.ours, ours_after);
        CHECK(f.open().image == after);
        f.settled(after);
    }
    {
        Folder f(base, "cut-then-changed"); // the player's choice since then wins
        CHECK(f.commit(before));
        put(f.part, note);
        put(f.ours, ours_after);
        put(f.dat, chosen);
        CHECK(f.open().source == Source::Import && f.kept("replaced", ours_after));
        f.settled(chosen);
    }
}

void damaged(const fs::path &base) {
    const Image image = save_with(70);
    const std::string dat(image.begin(), image.end());
    {
        Folder f(base, "ours-cut");
        CHECK(f.commit(image));
        const std::string half = get(f.ours).substr(0, 500);
        put(f.ours, half);
        CHECK(f.open().image == image && f.kept("damaged", half));
        f.settled(image);
    }
    for (const size_t n : {size_t(0), size_t(100), kImageSize - 1}) {
        Folder f(base, "dat-cut");
        CHECK(f.commit(image));
        put(f.dat, dat.substr(0, n));
        CHECK(f.open().source == Source::Repaired && f.kept("damaged", dat.substr(0, n)));
        f.settled(image);
    }
    {
        Folder f(base, "changed"); // another .dat came while the game ran, and the disk has no room to keep it yet
        SaveVault v(f.dat);
        std::string error;
        CHECK(v.commit(image, {}, error));
        const Image other = save_with(77);
        put(f.dat, other);
        put(f.dat.parent_path() / "history", std::string("x")); // no copy can be kept
        for (int n = 0; n < 2; n++) CHECK(!v.commit(save_with(78), {}, error) && !error.empty());
        CHECK(get(f.dat) == std::string(other.begin(), other.end()));
        fs::remove(f.dat.parent_path() / "history");
        CHECK(v.commit(save_with(78), {}, error) && f.kept("replaced", std::string(other.begin(), other.end())));
        f.settled(save_with(78));
    }
    {
        Folder f(base, "lost"); // cut, and nothing else: a new game, which the player is told
        put(f.dat, dat.substr(0, 100));
        const SaveVault::Opened o = f.open();
        CHECK(o.source == Source::None && o.lost && f.kept("damaged", dat.substr(0, 100)));
    }
    Image wrong = image;
    wrong[0x2000] ^= 1;
    {
        Folder f(base, "dat-wrong");
        CHECK(f.commit(image));
        put(f.dat, wrong);
        CHECK(f.open().image == image);
        f.settled(image);
    }
    {
        Folder f(base, "zeros"); // a power cut: the size is right and nothing was written
        CHECK(f.commit(image));
        put(f.dat, Image(kImageSize, 0));
        CHECK(f.open().source == Source::Repaired && f.kept("damaged", std::string(kImageSize, '\0')));
        f.settled(image);
        SaveVault v(f.dat); // and our file with it
        std::string error;
        v.keep_copy("20261222-100000", 3, error);
        put(f.dat, Image(kImageSize, 0));
        put(f.ours, std::string(500, '\0'));
        CHECK(f.open().image == image);
        f.settled(image);
    }
    {
        Folder f(base, "zeros-alone"); // a game that was never saved
        put(f.dat, Image(kImageSize, 0));
        CHECK(f.open().source == Source::Import);
        f.settled(Image(kImageSize, 0));
    }
    {
        Folder f(base, "both");
        SaveVault v(f.dat);
        std::string error;
        CHECK(f.commit(save_with(71)));
        v.keep_copy("20261222-100000", 3, error);
        CHECK(f.commit(save_with(72)));
        v.keep_copy("20261222-100000-2", 3, error);
        put(f.dat, dat.substr(0, 10));
        put(f.ours, "{");
        const SaveVault::Opened o = f.open();
        CHECK(o.source == Source::Repaired && o.image == save_with(72));
        f.settled(save_with(72));
    }
    {
        Folder f(base, "only-wrong"); // nothing better: the game says what is wrong, as on a 3DS
        put(f.dat, wrong);
        CHECK(f.open().image == wrong);
    }
}

void history(const fs::path &base) {
    Folder f(base, "history");
    SaveVault v(f.dat);
    std::string error;
    put(f.history / "replaced-20261221-090000.iesave", "kept");
    std::vector<std::string> copies;
    for (int k = 1; k <= 11; k++) {
        CHECK(f.commit(save_with(uint32_t(100 + k))));
        copies = v.keep_copy("20261222-100000-" + std::to_string(k), 3, error);
    }
    CHECK(error.empty());
    CHECK((copies == std::vector<std::string>{"20261222-100000-9.iesave", "20261222-100000-10.iesave",
                                              "20261222-100000-11.iesave"}));
    CHECK(decode(get(f.history / copies.back())).image == save_with(111));
    CHECK(fs::exists(f.history / "replaced-20261221-090000.iesave"));

    Folder many(base, "many");
    for (uint32_t k = 0; k < 30; k++) {
        put(many.dat, save_with(200 + k));
        CHECK(many.open().image == save_with(200 + k));
    }
    size_t kept = 0;
    for (const auto &e : fs::directory_iterator(many.history)) kept += e.is_regular_file();
    CHECK(kept == 20);
    CHECK(SaveVault::companion("history") && SaveVault::companion("ina3O_save.iesave.part"));
    CHECK(!SaveVault::companion("ina3O_save.dat"));
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const fs::path base = argv[1];
    images_come_back(argc, argv);
    fields_have_names();
    wrong_files();
    everyday(base);
    cut_writes(base);
    damaged(base);
    history(base);
    std::error_code ec;
    fs::remove_all(base, ec);
    if (!failures) std::printf("ok\n");
    return failures != 0;
}
