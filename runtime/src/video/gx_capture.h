#pragma once
// Recording the work the game gives its GPU, to draw it again outside the game (a tool to measure the
// software renderer and to check that a change of it draws the same bytes; docs/development/RENDERER-BENCH.md).
//
// YW2_GX_CAPTURE=<dir>: when a file <dir>/go appears, holding "<name> <commands>", the next GX commands are
// written to <dir>/<name>.gxcap: the GPU's state, then for each command the pages of the linear heap and of
// VRAM the game changed since the last one, and the command. `bench_gx` (a target built on request) plays
// such a file. A recording holds pictures and models of the game: it stays on the machine, never in a repository.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "memory.h"
#include "pica.h"
#include "state_io.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace pica::gx_capture {

inline constexpr char kMagic[8] = {'G', 'X', 'C', 'A', 'P', '0', '0', '1'};
struct Range {
    uint32_t base, size;
};
inline constexpr Range kRanges[2] = {{mem::LINEAR_BASE, mem::LINEAR_SIZE}, {mem::VRAM_BASE, mem::VRAM_SIZE}};
// A record: 8 words of the command, the number of pages, then per page its address and its bytes.

class Recorder {
public:
    // Around one GX command (the caller holds the GPU). Nothing without YW2_GX_CAPTURE.
    void before(const uint32_t c[8]) {
        if (!dir_) return;
        if (!file_ && !start()) return;
        std::vector<uint8_t> pages;
        uint32_t count = 0;
        each_page([&](uint32_t address, uint8_t *known) {
            const uint8_t *now = mem::ptr(address);
            if (std::memcmp(known, now, mem::PAGE) == 0) return;
            std::memcpy(known, now, mem::PAGE);
            const uint8_t *a = reinterpret_cast<const uint8_t *>(&address);
            pages.insert(pages.end(), a, a + 4);
            pages.insert(pages.end(), known, known + mem::PAGE);
            count++;
        });
        std::fwrite(c, 4, 8, file_);
        std::fwrite(&count, 4, 1, file_);
        std::fwrite(pages.data(), 1, pages.size(), file_);
    }
    void after() {
        if (!file_) return;
        each_page([&](uint32_t address, uint8_t *known) { std::memcpy(known, mem::ptr(address), mem::PAGE); });
        if (--left_ > 0) return;
        std::fclose(file_);
        file_ = nullptr;
        for (auto &k : known_) k.reset();
    }

private:
    template <class F> void each_page(F &&f) {
        for (int i = 0; i < 2; i++)
            for (uint32_t at = 0; at < kRanges[i].size; at += mem::PAGE)
                if (mem::is_committed(kRanges[i].base + at)) f(kRanges[i].base + at, known_[i].get() + at);
    }
    bool start() {
        const std::string go = std::string(dir_) + "/go";
        std::FILE *g = std::fopen(go.c_str(), "r");
        if (!g) return false;
        char name[64] = {};
        const bool ok = std::fscanf(g, "%63s %d", name, &left_) == 2 && left_ > 0;
        std::fclose(g);
        std::remove(go.c_str());
        if (!ok || !(file_ = std::fopen((std::string(dir_) + "/" + name + ".gxcap").c_str(), "wb"))) return false;
        for (int i = 0; i < 2; i++) known_[i] = std::make_unique<uint8_t[]>(kRanges[i].size); // zeros, as committed pages
        std::vector<uint8_t> data;
        state::Io io(data, false);
        pica::state(io);
        const uint32_t size = uint32_t(data.size());
        std::fwrite(kMagic, 1, sizeof kMagic, file_);
        std::fwrite(&size, 4, 1, file_);
        std::fwrite(data.data(), 1, size, file_);
        return true;
    }

    const char *dir_ = std::getenv("YW2_GX_CAPTURE");
    std::FILE *file_ = nullptr;
    int left_ = 0;
    std::unique_ptr<uint8_t[]> known_[2];
};

} // namespace pica::gx_capture
