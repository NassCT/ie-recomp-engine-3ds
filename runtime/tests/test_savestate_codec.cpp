// Standalone unit tests for the savestate coders (runtime/src/savestate_codec.h): the LZ coder of
// the files, the XOR deltas of rewind, and the page deltas of guest memory; and for the order of the
// files being written (state_writes.h).
#include "savestate_codec.h"
#include "state_io.h"
#include "state_writes.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using namespace savestate::codec;

namespace {

std::vector<uint8_t> sample(size_t n, uint32_t seed, int kind) {
    std::mt19937 rng(seed);
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; i++) {
        switch (kind) {
        case 0: v[i] = 0; break;                                   // zeros (unused guest memory)
        case 1: v[i] = uint8_t(rng()); break;                      // noise (compressed assets)
        case 2: v[i] = uint8_t((i % 64) < 8 ? rng() : i * 7); break; // structured, with repeats
        default: v[i] = uint8_t(i / 4096); break;                  // runs
        }
    }
    return v;
}

void test_lz_round_trips() {
    for (int kind = 0; kind < 4; kind++) {
        for (size_t n : {size_t(0), size_t(1), size_t(11), size_t(12), size_t(13), size_t(4096), size_t(70000),
                         size_t(1) << 20}) {
            const std::vector<uint8_t> in = sample(n, uint32_t(n * 31 + kind), kind);
            const std::vector<uint8_t> packed = lz_compress(in);
            std::vector<uint8_t> out;
            CHECK(lz_decompress(packed, out, in.size()));
            CHECK(out == in);
            if (kind == 0 && n >= 4096) CHECK(packed.size() * 50 < n); // zero pages cost almost nothing
        }
    }
    // a damaged stream is refused, never read past its end
    std::vector<uint8_t> in = sample(50000, 7, 2), out;
    std::vector<uint8_t> packed = lz_compress(in);
    packed.resize(packed.size() / 2);
    CHECK(!lz_decompress(packed, out, in.size()));
    std::vector<uint8_t> junk(64, 0xFF);
    CHECK(!lz_decompress(junk, out, 1000));
}

void test_xor_deltas() {
    std::mt19937 rng(42);
    for (int round = 0; round < 50; round++) {
        std::vector<uint8_t> prev = sample(1000 + rng() % 70000, rng(), 2);
        std::vector<uint8_t> next = prev;
        // a few changes, and sometimes another size (the audio buffers at the end of a state)
        for (int k = 0; k < 20; k++) next[rng() % next.size()] ^= uint8_t(1 + rng() % 255);
        if (round % 3 == 1) next.resize(next.size() + rng() % 5000, 0x5A);
        if (round % 3 == 2) next.resize(next.size() / 2);
        const std::vector<uint8_t> delta = xor_delta(prev, next);
        CHECK(undo_delta(delta, next) == prev);
        if (round % 3 == 0) CHECK(delta.size() < prev.size() / 4); // unchanged memory is almost free
    }
}

void test_part_deltas() {
    std::mt19937 rng(11);
    for (int round = 0; round < 60; round++) {
        // parts of any size, empty ones too; some change, one of them in size
        std::vector<std::vector<uint8_t>> a(1 + rng() % 30);
        for (auto &part : a) part = rng() % 4 ? sample(rng() % 20000, rng(), 2) : std::vector<uint8_t>();
        std::vector<std::vector<uint8_t>> b = a;
        b[rng() % b.size()] = sample(rng() % 9000, rng(), 2);
        if (round % 5 == 4) b.push_back(sample(300, rng(), 2)); // not the same number of parts
        const auto join = [](const std::vector<std::vector<uint8_t>> &all, std::vector<size_t> &starts) {
            std::vector<uint8_t> out;
            for (const auto &part : all) starts.push_back(out.size()), out.insert(out.end(), part.begin(), part.end());
            return out;
        };
        std::vector<size_t> prev_parts, next_parts, back_parts;
        const std::vector<uint8_t> prev = join(a, prev_parts), next = join(b, next_parts);
        const std::vector<uint8_t> delta = parts_delta(prev, prev_parts, next, next_parts);
        CHECK(undo_parts(delta, next, &back_parts) == prev);
        CHECK(back_parts == (round % 5 == 4 ? std::vector<size_t>{0} : prev_parts));
        size_t largest = 0;
        for (const auto &part : a) largest = std::max(largest, part.size());
        if (round % 5 != 4) CHECK(delta.size() < largest * 2 + 4 + a.size() * 64); // the others cost next to nothing
    }
}

void test_page_deltas() {
    std::mt19937 rng(9);
    for (int round = 0; round < 200; round++) {
        std::vector<uint8_t> old_page = sample(PAGE, rng(), round % 4), new_page = old_page;
        const int changes = round % 5 == 0 ? int(PAGE) : int(rng() % 40);
        for (int k = 0; k < changes; k++) new_page[rng() % PAGE] = uint8_t(rng());
        PageDelta delta;
        delta.changed(123, old_page.data(), new_page.data());
        CHECK(delta.pages.size() == 1 && delta.pages[0] == 123);
        const uint32_t length = get32(delta.data.data());
        CHECK(length + 4 == delta.data.size());
        if (changes < 10) CHECK(delta.data.size() < 512); // a few bytes changed take a few bytes
        std::vector<uint8_t> page = new_page;
        apply_page_runs(page.data(), delta.data.data() + 4, length);
        CHECK(page == old_page);
    }
    PageDelta d;
    std::vector<uint8_t> page = sample(PAGE, 1, 1);
    d.removed(7, page.data());
    CHECK(d.pages[0] == (7u | PageDelta::REMOVED) && d.data.size() == PAGE);
}

void test_state_io() {
    std::vector<uint8_t> buf;
    {
        state::Io out(buf, false);
        uint32_t a = 0x12345678;
        bool f = true;
        std::string s = "Chapter 2";
        std::vector<uint16_t> v = {1, 2, 3};
        std::map<uint32_t, uint32_t> m = {{1, 2}, {3, 4}};
        out.section("TEST");
        out.value(a);
        out.flag(f);
        out.string(s);
        out.vector(v);
        out.map(m);
        CHECK(out.ok());
    }
    state::Io in(buf, true);
    uint32_t a = 0;
    bool f = false;
    std::string s;
    std::vector<uint16_t> v;
    std::map<uint32_t, uint32_t> m;
    in.section("TEST");
    in.value(a);
    in.flag(f);
    in.string(s);
    in.vector(v);
    in.map(m);
    CHECK(in.ok() && a == 0x12345678 && f && s == "Chapter 2" && v.size() == 3 && v[2] == 3 && m.at(3) == 4);
    uint32_t more = 0;
    in.value(more); // past the end: refused
    CHECK(!in.ok());
    std::vector<uint8_t> other(buf);
    other[0] = 'X';
    state::Io wrong(other, true);
    wrong.section("TEST");
    CHECK(!wrong.ok());
}

// The writes of a slot end in any order: the file is the last save's, two are never written at once,
// and a load finds the last one.
void test_slot_writes() {
    savestate::SlotWrites writes;
    writes.wait(7); // nothing under way
    CHECK(writes.wait_all(std::chrono::seconds(0)));

    const uint64_t first = writes.begin(1), second = writes.begin(1);
    int file = 0;
    writes.end(1, second, [&] { file = 2; });
    writes.end(1, first, [&] { file = 1; }); // late: the slot has a newer state
    CHECK(file == 2);

    // The game closes while a slot is written: it waits for it, but not for ever.
    const uint64_t closing = writes.begin(3);
    CHECK(!writes.wait_all(std::chrono::milliseconds(1)));
    std::atomic<bool> written{false};
    std::thread late([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        writes.end(3, closing, [&] { written = true; });
    });
    CHECK(writes.wait_all(std::chrono::seconds(20)) && written);
    late.join();

    std::atomic<int> writing{0};
    std::vector<std::thread> threads;
    for (int n = 0; n < 200; n++) {
        const uint64_t order = writes.begin(1);
        threads.emplace_back([&, n, order] {
            std::this_thread::sleep_for(std::chrono::microseconds((n * 7919) % 500));
            writes.end(1, order, [&] {
                CHECK(writing.fetch_add(1) == 0);
                file = n;
                writing.fetch_sub(1);
            });
        });
        if (n % 20 == 19) {
            writes.wait(1);
            CHECK(file == n);
        }
    }
    for (std::thread &t : threads) t.join();
}

} // namespace

int main() {
    test_lz_round_trips();
    test_xor_deltas();
    test_part_deltas();
    test_page_deltas();
    test_state_io();
    test_slot_writes();
    std::printf("test_savestate_codec: all checks passed\n");
    return 0;
}
