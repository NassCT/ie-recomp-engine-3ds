#pragma once
// The pure coders of savestates (savestate.cpp): the LZ coder of the files, the XOR deltas of
// rewind, and the page deltas of guest memory. Header-only, so unit tests can check them alone.
//
// Copyright (c) 2026 NassCT. The XOR deltas are the DS engine's (ie-recomp-engine, MIT).
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace savestate::codec {

constexpr uint32_t PAGE = 0x1000;

inline void put32(uint8_t *at, uint32_t v) { std::memcpy(at, &v, 4); }
inline void put64(uint8_t *at, uint64_t v) { std::memcpy(at, &v, 8); }
inline uint32_t get32(const uint8_t *at) {
    uint32_t v;
    std::memcpy(&v, at, 4);
    return v;
}
inline uint64_t get64(const uint8_t *at) {
    uint64_t v;
    std::memcpy(&v, at, 8);
    return v;
}

class Fnv1a {
public:
    void bytes(const void *data, size_t n) {
        const uint8_t *p = static_cast<const uint8_t *>(data);
        for (size_t i = 0; i < n; i++) value_ = (value_ ^ p[i]) * 0x100000001B3ull;
    }
    void u64(uint64_t v) { bytes(&v, sizeof v); }
    uint64_t value() const { return value_; }

private:
    uint64_t value_ = 0xCBF29CE484222325ull;
};

// a faster hash of a whole payload (8 bytes at a time)
inline uint64_t payload_hash(const std::vector<uint8_t> &data) {
    uint64_t h = 0xCBF29CE484222325ull;
    size_t i = 0;
    for (; i + 8 <= data.size(); i += 8) {
        uint64_t w;
        std::memcpy(&w, data.data() + i, 8);
        h = (h ^ w) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    for (; i < data.size(); i++) h = (h ^ data[i]) * 0x100000001B3ull;
    return h;
}

// ---- the LZ coder of savestate files ----
//
// The LZ4 block format: a token (literal count << 4 | match length - 4), longer counts in extra
// bytes of 255, the literals, then a 2-byte offset back into what was already written.

inline void lz_count(std::vector<uint8_t> &out, size_t n) {
    for (; n >= 255; n -= 255) out.push_back(255);
    out.push_back(uint8_t(n));
}

inline std::vector<uint8_t> lz_compress(const std::vector<uint8_t> &in) {
    std::vector<uint8_t> out;
    out.reserve(in.size() / 4 + 64);
    constexpr int HASH_BITS = 16;
    std::vector<uint32_t> table(size_t(1) << HASH_BITS, 0);
    const size_t n = in.size();
    const uint8_t *p = in.data();
    auto hash = [&](size_t i) {
        uint32_t v;
        std::memcpy(&v, p + i, 4);
        return (v * 2654435761u) >> (32 - HASH_BITS);
    };
    size_t anchor = 0, i = 0;
    const size_t limit = n >= 12 ? n - 12 : 0; // the last bytes are always literals
    while (i < limit) {
        const uint32_t h = hash(i);
        const size_t cand = table[h];
        table[h] = uint32_t(i);
        if (cand < i && i - cand <= 0xFFFF && std::memcmp(p + cand, p + i, 4) == 0) {
            size_t len = 4;
            while (i + len < n - 5 && p[cand + len] == p[i + len]) len++;
            const size_t lit = i - anchor;
            const size_t ml = len - 4;
            out.push_back(uint8_t((std::min<size_t>(lit, 15) << 4) | std::min<size_t>(ml, 15)));
            if (lit >= 15) lz_count(out, lit - 15);
            out.insert(out.end(), p + anchor, p + i);
            const uint16_t off = uint16_t(i - cand);
            out.push_back(uint8_t(off));
            out.push_back(uint8_t(off >> 8));
            if (ml >= 15) lz_count(out, ml - 15);
            i += len;
            anchor = i;
            if (i < limit) table[hash(i - 2)] = uint32_t(i - 2);
        } else {
            i++;
        }
    }
    const size_t lit = n - anchor;
    out.push_back(uint8_t(std::min<size_t>(lit, 15) << 4));
    if (lit >= 15) lz_count(out, lit - 15);
    out.insert(out.end(), p + anchor, p + n);
    return out;
}

inline bool lz_decompress(const std::vector<uint8_t> &in, std::vector<uint8_t> &out, size_t size) {
    out.resize(size);
    size_t ip = 0, op = 0;
    auto count = [&](size_t base, size_t &value) {
        value = base;
        if (base != 15) return true;
        for (;;) {
            if (ip >= in.size()) return false;
            uint8_t b = in[ip++];
            value += b;
            if (b != 255) return true;
        }
    };
    while (ip < in.size()) {
        const uint8_t token = in[ip++];
        size_t lit;
        if (!count(token >> 4, lit) || lit > in.size() - ip || lit > size - op) return false;
        std::memcpy(out.data() + op, in.data() + ip, lit);
        ip += lit, op += lit;
        if (ip == in.size()) break; // the last sequence has no match
        if (in.size() - ip < 2) return false;
        const size_t off = size_t(in[ip]) | (size_t(in[ip + 1]) << 8);
        ip += 2;
        size_t ml;
        if (!count(token & 15, ml)) return false;
        ml += 4;
        if (!off || off > op || ml > size - op) return false;
        for (size_t k = 0; k < ml; k++, op++) out[op] = out[op - off]; // may overlap
    }
    return op == size;
}

// ---- rewind deltas ----

// Bytes of a state, in the vector they live in: the delta of a part needs no copy of it.
using Bytes = std::span<const uint8_t>;

inline uint64_t load_word(Bytes buf, size_t offset) {
    uint64_t w = 0;
    if (offset < buf.size()) std::memcpy(&w, buf.data() + offset, std::min<size_t>(8, buf.size() - offset));
    return w;
}

// Delta turning `next` back into `prev`: u64 size of prev, then records (u32 equal words, u32
// changed words, the changed words as prev XOR next), covering ceil(prev size / 8) words.
inline std::vector<uint8_t> xor_delta(Bytes prev, Bytes next) {
    std::vector<uint8_t> out(8);
    put64(out.data(), prev.size());
    const size_t total = (prev.size() + 7) / 8;
    const size_t common = std::min(prev.size(), next.size()) / 8; // whole words in both
    auto differs = [&](size_t w) {
        if (w < common) return std::memcmp(prev.data() + w * 8, next.data() + w * 8, 8) != 0;
        return load_word(prev, w * 8) != load_word(next, w * 8);
    };
    for (size_t w = 0; w < total;) {
        const size_t equal_from = w;
        while (w + 8 <= common && std::memcmp(prev.data() + w * 8, next.data() + w * 8, 64) == 0) w += 8;
        while (w < total && !differs(w)) w++;
        const size_t changed_from = w;
        while (w < total && differs(w)) w++;
        const size_t changed = w - changed_from;
        const size_t record = out.size();
        out.resize(record + 8 + changed * 8);
        put32(out.data() + record, uint32_t(changed_from - equal_from));
        put32(out.data() + record + 4, uint32_t(changed));
        for (size_t k = 0; k < changed; k++) {
            const size_t word = changed_from + k;
            uint64_t a, b;
            if (word < common) {
                std::memcpy(&a, prev.data() + word * 8, 8);
                std::memcpy(&b, next.data() + word * 8, 8);
            } else {
                a = load_word(prev, word * 8), b = load_word(next, word * 8);
            }
            const uint64_t x = a ^ b;
            std::memcpy(out.data() + record + 8 + k * 8, &x, 8);
        }
    }
    out.shrink_to_fit();
    return out;
}

inline std::vector<uint8_t> undo_delta(const std::vector<uint8_t> &delta, const std::vector<uint8_t> &next) {
    const size_t size = size_t(get64(delta.data()));
    std::vector<uint8_t> prev((size + 7) / 8 * 8, 0);
    std::memcpy(prev.data(), next.data(), std::min(prev.size(), next.size()));
    size_t word = 0, at = 8;
    while (at + 8 <= delta.size()) {
        word += get32(delta.data() + at);
        const uint32_t changed = get32(delta.data() + at + 4);
        at += 8;
        for (uint32_t k = 0; k < changed; k++, word++, at += 8) {
            uint64_t x, w;
            std::memcpy(&x, delta.data() + at, 8);
            std::memcpy(&w, prev.data() + word * 8, 8);
            w ^= x;
            std::memcpy(prev.data() + word * 8, &w, 8);
        }
    }
    prev.resize(size);
    return prev;
}

// The deltas of a state made of parts, each against the same part of the other state: parts that change size (the sounds
// being played) don't shift those that follow. `prev_parts`, `next_parts`: where the parts start, the first at 0. As one
// delta of the whole when their numbers differ. Layout: u32 parts, then for each u64 size of next's, u64 size of its
// delta, the delta.
inline std::vector<uint8_t> parts_delta(const std::vector<uint8_t> &prev, const std::vector<size_t> &prev_parts,
                                        const std::vector<uint8_t> &next, const std::vector<size_t> &next_parts) {
    const bool split = !prev_parts.empty() && prev_parts.size() == next_parts.size();
    const size_t count = split ? prev_parts.size() : 1;
    const auto part = [&](const std::vector<uint8_t> &all, const std::vector<size_t> &starts, size_t i) {
        if (!split) return Bytes(all);
        const size_t end = i + 1 < count ? starts[i + 1] : all.size();
        return Bytes(all).subspan(starts[i], end - starts[i]);
    };
    std::vector<uint8_t> out(4);
    put32(out.data(), uint32_t(count));
    for (size_t i = 0; i < count; i++) {
        const Bytes a = part(prev, prev_parts, i), b = part(next, next_parts, i);
        const std::vector<uint8_t> d = xor_delta(a, b);
        const size_t at = out.size();
        out.resize(at + 16);
        put64(out.data() + at, b.size());
        put64(out.data() + at + 8, d.size());
        out.insert(out.end(), d.begin(), d.end());
    }
    out.shrink_to_fit();
    return out;
}

// `next` back into the state before it; `parts` gets where its parts start.
inline std::vector<uint8_t> undo_parts(const std::vector<uint8_t> &delta, const std::vector<uint8_t> &next, std::vector<size_t> *parts = nullptr) {
    std::vector<uint8_t> prev;
    prev.reserve(next.size());
    if (parts) parts->clear();
    size_t at = 4, from = 0;
    for (uint32_t i = 0, count = get32(delta.data()); i < count; i++) {
        const size_t size = size_t(get64(delta.data() + at)), length = size_t(get64(delta.data() + at + 8));
        at += 16;
        const auto begin = delta.begin() + std::ptrdiff_t(at), now = next.begin() + std::ptrdiff_t(from);
        const std::vector<uint8_t> old = undo_delta({begin, begin + std::ptrdiff_t(length)}, {now, now + std::ptrdiff_t(size)});
        if (parts) parts->push_back(prev.size());
        prev.insert(prev.end(), old.begin(), old.end());
        at += length, from += size;
    }
    return prev;
}

// What turns a state's memory back into the one before. For each page (ascending): its number,
// with ADDED (bit 31) for a page that was not committed before (it goes away), REMOVED (bit 30)
// for one that was (its old bytes follow in `data`), otherwise the old page as runs of the words
// that differ, XOR the new ones (u16 equal words, u16 changed words, the XORed words): a page of
// which the game changed a few bytes takes a few bytes.
struct PageDelta {
    static constexpr uint32_t ADDED = 0x80000000u, REMOVED = 0x40000000u, NUMBER = 0x000FFFFFu;
    std::vector<uint32_t> pages;
    std::vector<uint8_t> data;
    size_t bytes() const { return pages.size() * 4 + data.size(); }

    void removed(uint32_t page, const uint8_t *old) {
        pages.push_back(page | REMOVED);
        data.insert(data.end(), old, old + PAGE);
    }
    void changed(uint32_t page, const uint8_t *old, const uint8_t *now) {
        pages.push_back(page);
        constexpr size_t WORDS = PAGE / 8;
        const size_t length_at = data.size();
        data.resize(length_at + 4);
        for (size_t w = 0; w < WORDS;) {
            const size_t equal_from = w;
            while (w + 8 <= WORDS && std::memcmp(old + w * 8, now + w * 8, 64) == 0) w += 8;
            while (w < WORDS && std::memcmp(old + w * 8, now + w * 8, 8) == 0) w++;
            const size_t changed_from = w;
            while (w < WORDS && std::memcmp(old + w * 8, now + w * 8, 8) != 0) w++;
            if (w == changed_from) break; // only equal words left
            const size_t at = data.size();
            data.resize(at + 4 + (w - changed_from) * 8);
            const uint16_t counts[2] = {uint16_t(changed_from - equal_from), uint16_t(w - changed_from)};
            std::memcpy(data.data() + at, counts, 4);
            for (size_t k = changed_from; k < w; k++) {
                uint64_t a, b;
                std::memcpy(&a, old + k * 8, 8);
                std::memcpy(&b, now + k * 8, 8);
                a ^= b;
                std::memcpy(data.data() + at + 4 + (k - changed_from) * 8, &a, 8);
            }
        }
        put32(data.data() + length_at, uint32_t(data.size() - length_at - 4));
    }
};

// Turns a page back into what it was, with the runs PageDelta::changed wrote (`length` bytes).
inline void apply_page_runs(uint8_t *page, const uint8_t *runs, size_t length) {
    size_t word = 0, at = 0;
    while (at + 4 <= length) {
        uint16_t counts[2];
        std::memcpy(counts, runs + at, 4);
        at += 4;
        word += counts[0];
        for (uint16_t k = 0; k < counts[1] && at + 8 <= length && word < PAGE / 8; k++, word++, at += 8) {
            uint64_t x, w;
            std::memcpy(&x, runs + at, 8);
            std::memcpy(&w, page + word * 8, 8);
            w ^= x;
            std::memcpy(page + word * 8, &w, 8);
        }
    }
}

} // namespace savestate::codec
