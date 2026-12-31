// The one-time resume file: made whole or not at all, served once, refused when anything changed.
#include "resume_file.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace fs = std::filesystem;
using namespace resume_file;

#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); \
            std::exit(1); \
        } \
    } while (0)

namespace {

std::string g_step; // the step that fails
int g_after = 0;    // after so many times it works
bool fail_at(const char *step) { return g_step == step && g_after-- <= 0; }

std::string hex(const Print &p) {
    std::string s;
    char two[3];
    for (uint8_t b : p) std::snprintf(two, sizeof two, "%02x", b), s += two;
    return s;
}
std::string sha(const std::string &text) {
    Sha256 h;
    h.add(text.data(), text.size());
    return hex(h.done());
}
std::string read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
void put(const fs::path &p, const std::string &bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

} // namespace

int main() {
    CHECK(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(sha(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    for (size_t n = 0; n < 200; n++) { // in pieces as in one go
        const std::string t(n, 'x');
        Sha256 h;
        for (size_t i = 0; i < n; i += 7) h.add(t.data() + i, std::min<size_t>(7, n - i));
        CHECK(hex(h.done()) == sha(t));
    }

    const fs::path root = fs::temp_directory_path() / "ie3_test_resume_file";
    fs::remove_all(root);
    const fs::path saves = root / "game", extra = root / "extdata", file = root / "state" / "ie3.resume";
    fs::create_directories(file.parent_path());
    put(saves / "save" / "a.dat", "one");
    put(saves / "secure.bin", "two");

    std::string why;
    const auto print = [&] {
        Print p{};
        CHECK(print_folders({saves, extra}, p, why));
        return p;
    };
    const Print before = print();
    CHECK(print() == before);
    const auto changes = [&](auto &&change, auto &&back) {
        change();
        CHECK(print() != before);
        back();
        CHECK(print() == before);
    };
    changes([&] { put(saves / "save" / "a.dat", "onE"); }, [&] { put(saves / "save" / "a.dat", "one"); });
    changes([&] { put(saves / "save" / "b.dat", ""); }, [&] { fs::remove(saves / "save" / "b.dat"); });
    changes([&] { fs::rename(saves / "secure.bin", saves / "secure2.bin"); }, [&] { fs::rename(saves / "secure2.bin", saves / "secure.bin"); });
    changes([&] { put(extra / "coins", "1"); }, [&] { fs::remove_all(extra); });
    changes([&] { fs::create_directory(saves / "empty"); }, [&] { fs::remove(saves / "empty"); });
    put(saves / "save" / "history" / "old", "copy"); // what the game never reads
    CHECK(print() == before);
#ifndef _WIN32
    fs::create_symlink(root, saves / "link");
    Print none{};
    CHECK(!print_folders({saves}, none, why));
    fs::remove(saves / "link");
#endif

    Print maker{};
    maker[3] = 7;
    const std::vector<uint8_t> packed(300000, 0x5a);
    const auto make = [&] { return write(file, maker, before, 999, packed, why); };
    const auto empty = [&] { return fs::is_empty(file.parent_path()); };
    CHECK(!take(file, maker, before).there);

    // written, used once
    CHECK(make());
    CHECK(make()); // the newer takes its place
    const std::string whole = read(file);
    Taken t = take(file, maker, before);
    CHECK(t.there && t.good && t.size == 999 && t.packed == packed && empty());
    CHECK(!take(file, maker, before).there);

    // whatever fails while writing, nothing is left to go on from, not even the one before
    for (const char *step : {"open", "write", "sync", "rename", "folder"}) {
        for (int after : {0, 1}) {
            CHECK(make());
            fails = fail_at, g_step = step, g_after = after;
            const bool ok = make();
            fails = nullptr;
            CHECK(ok ? take(file, maker, before).good : !take(file, maker, before).there);
            CHECK(empty());
        }
    }
    // the program is ended while it writes: the half file is never read
    put(fs::path(file) += ".new", whole.substr(0, 1000));
    CHECK(!take(file, maker, before).there && empty());
    // ended while it reads: it does not serve again
    put(fs::path(file) += ".taken", whole);
    CHECK(!take(file, maker, before).there && empty());
    // the one before cannot be removed: nothing new is promised
    CHECK(make());
    fails = fail_at, g_step = "remove", g_after = 0;
    std::string kept = "x";
    CHECK(!write(file, maker, before, 5, packed, kept) || !kept.empty());
    fails = nullptr;
    CHECK(discard(file) && empty());
    // it cannot be used up: refused, not served
    for (const char *step : {"rename", "folder"}) {
        CHECK(make());
        fails = fail_at, g_step = step, g_after = 0;
        t = take(file, maker, before);
        fails = nullptr;
        CHECK(t.there && !t.good && t.packed.empty());
        discard(file);
    }

    // another program, other saves
    Print other = maker;
    other[31] ^= 1;
    CHECK(make());
    t = take(file, other, before);
    CHECK(t.there && !t.good && empty());
    CHECK(make());
    put(saves / "save" / "a.dat", "newer");
    t = take(file, maker, print());
    CHECK(t.there && !t.good && t.packed.empty() && empty());
    put(saves / "save" / "a.dat", "one");

    // cut anywhere, longer, or one byte changed
    for (size_t n : {size_t(0), size_t(7), size_t(159), size_t(160), size_t(161), whole.size() - 1}) {
        put(file, whole.substr(0, n));
        t = take(file, maker, before);
        CHECK(t.there && !t.good && t.packed.empty() && empty());
    }
    put(file, whole + "x");
    CHECK(!take(file, maker, before).good);
    for (size_t at = 0; at < 200; at++) {
        std::string bad = whole;
        bad[at] = char(bad[at] ^ 0x10);
        put(file, bad);
        CHECK(!take(file, maker, before).good && empty());
    }
#ifndef _WIN32
    put(root / "elsewhere", whole);
    fs::create_symlink(root / "elsewhere", file);
    CHECK(!take(file, maker, before).good && empty() && read(root / "elsewhere") == whole);
#endif
    CHECK(print() == before); // the saves never moved
    fs::remove_all(root);
    std::puts("test_resume_file: ok");
    return 0;
}
