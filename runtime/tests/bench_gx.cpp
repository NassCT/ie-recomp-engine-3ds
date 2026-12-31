// Draws a recording of the game's GPU work (video/gx_capture.h) with the software renderer: how long it takes, and a
// sum of every byte it left in memory after each command, to compare two versions of the renderer.
// docs/development/RENDERER-BENCH.md
//
//   bench_gx <file.gxcap> [--scale N] [--margin N] [--smooth 0|1] [--shadows 0|1] [--threads N] [--repeat N] [--sums <out.txt>]
//   [--clean-textures] [--round-models] (docs/SMOOTH-3D.md)
//   bench_gx <file.gxcap> --photo <yaw,pitch,roll,right,up,forward,zoom,hide 2D> <picture>: through photo mode's
//   camera, the two screens in <picture>0.ppm and <picture>1.ppm
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "memory.h"
#include "state_io.h"
#include "video/clean_pictures.h"
#include "video/gpu/gpu.h"
#include "video/gx_capture.h"
#include "video/internal.h"
#include "video/pica.h"
#include "video/soft_shadows.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// The GPU renderer is not part of this program.
namespace kernel {
uint64_t ticks() { return 0; }
}

namespace pica::gpu {
Costs costs{};
void shutdown() {}
bool active() { return false; }
int take_readback_count(int64_t *) { return 0; }
void take_pass_counts(int *passes, int *flushes) { *passes = 0, *flushes = 0; }
void begin_list() {}
void begin_draw() {}
void triangle(const Vertex &, const Vertex &, const Vertex &) {}
void drifting(uint32_t) {}
void end_draw() {}
void flush() {}
bool memory_fill(uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool display_transfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void before_cpu_read(uint32_t, uint32_t) {}
void invalidate(uint32_t, uint32_t) {}
void vblank(uint64_t) {}
SDL_GPUTexture *screen_frame(int, int *, int *, bool *) { return nullptr; }
SDL_GPUTexture *lcd_frame(uint32_t, int *, int *, bool *) { return nullptr; }
} // namespace pica::gpu

namespace {

using pica::gx_capture::Command;

uint64_t sum(const uint8_t *p, size_t n, uint64_t h) {
    for (size_t i = 0; i + 8 <= n; i += 8) {
        uint64_t v;
        std::memcpy(&v, p + i, 8);
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
    }
    return h;
}

int photo(pica::gx_capture::Tape tape, const char *text, const std::string &picture) {
    pica::photo::View v;
    int hide = 1;
    std::sscanf(text, "%f,%f,%f,%f,%f,%f,%f,%d", &v.yaw, &v.pitch, &v.roll, &v.pan_x, &v.pan_y, &v.dolly, &v.zoom, &hide);
    v.hide_flat = hide != 0;
    pica::gx_capture::Scene scene;
    const int scale = pica::resolution_scale();
    pica::set_resolution_scale(1); // as in the game: opened at one resolution, saved at another
    scene.open(std::move(tape));
    pica::set_resolution_scale(scale);
    const auto t0 = std::chrono::steady_clock::now();
    scene.draw(v);
    std::printf("drawn in %.1f ms, 3D: %d %d\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), scene.has_3d(0),
                scene.has_3d(1));
    for (int i = 0; i < 2; i++) {
        const auto lcd = scene.lcd(i);
        if (!lcd.address) continue;
        uint32_t w = i ? 320 : 400, h = 240, stride = 0, format = 0;
        const uint8_t *wide = pica::wide_lcd(lcd.address, &w, &h, &stride, &format);
        std::vector<uint8_t> rgba(size_t(w) * h * 4);
        if (wide) pica::read_lcd_host(wide, stride, format, int(w), int(h), rgba.data());
        else pica::read_lcd(lcd.address, lcd.stride, lcd.format, int(w), rgba.data());
        std::FILE *f = std::fopen((picture + char('0' + i) + ".ppm").c_str(), "wb");
        if (!f) return 1;
        std::fprintf(f, "P6 %u %u 255\n", w, h);
        for (size_t p = 0; p < rgba.size(); p += 4) std::fwrite(&rgba[p], 1, 3, f);
        std::fclose(f);
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    int scale = 1, margin = 0, threads = 1, repeat = 1;
    bool smooth = false;
    const char *sums = nullptr, *path = nullptr, *view = nullptr, *picture = nullptr;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        const auto next = [&] { return i + 1 < argc ? argv[++i] : "0"; };
        if (a == "--scale") scale = std::atoi(next());
        else if (a == "--margin") margin = std::atoi(next());
        else if (a == "--threads") threads = std::atoi(next());
        else if (a == "--repeat") repeat = std::max(1, std::atoi(next()));
        else if (a == "--shadows") pica::soft_shadows::on = std::atoi(next()) != 0;
        else if (a == "--round-models") pica::set_round_models(true);
        else if (a == "--clean-textures") pica::clean_pictures::set(true, true);
        else if (a == "--smooth") smooth = std::atoi(next()) != 0;
        else if (a == "--sums") sums = next();
        else if (a == "--photo") view = next(), picture = next();
        else path = argv[i];
    }
    std::FILE *f = path ? std::fopen(path, "rb") : nullptr;
    char magic[8];
    uint32_t size = 0;
    if (!f || std::fread(magic, 1, 8, f) != 8 || std::memcmp(magic, pica::gx_capture::kMagic, 8) != 0 ||
        std::fread(&size, 4, 1, f) != 1 || size > (1u << 24)) {
        std::fprintf(stderr, "bench_gx: no recording (%s)\n", path ? path : "no file given");
        return 1;
    }
    std::vector<uint8_t> first(size);
    if (std::fread(first.data(), 1, size, f) != size) return 1;
    std::vector<Command> commands;
    for (;;) {
        Command c;
        uint32_t count = 0;
        if (std::fread(c.c, 4, 8, f) != 8 || std::fread(&count, 4, 1, f) != 1) break;
        c.addresses.resize(count), c.pages.resize(size_t(count) * mem::PAGE);
        bool ok = true;
        for (uint32_t i = 0; i < count && ok; i++)
            ok = std::fread(&c.addresses[i], 4, 1, f) == 1 &&
                 std::fread(&c.pages[size_t(i) * mem::PAGE], 1, mem::PAGE, f) == mem::PAGE;
        if (!ok) break;
        commands.push_back(std::move(c));
    }
    std::fclose(f);

    mem::init();
    for (const auto &r : pica::gx_capture::kRanges) mem::commit(r.base, r.size);
    pica::set_smooth_textures(smooth);
    pica::set_resolution_scale(scale);
    if (margin) pica::set_widescreen_margin(margin);
    pica::set_raster_threads(threads);

    if (view) return photo({std::move(first), std::move(commands)}, view, picture);

    std::FILE *out = sums ? std::fopen(sums, "w") : nullptr;
    std::vector<double> times;
    for (int k = 0; k < repeat; k++) {
        for (const auto &r : pica::gx_capture::kRanges) std::memset(mem::ptr(r.base), 0, r.size);
        state::Io io(first, true);
        pica::state(io);
        pica::after_load();
        pica::time_commands = pica::time_raster = pica::time_transfer = pica::time_vertices = 0;
        double ms = 0;
        for (size_t n = 0; n < commands.size(); n++) {
            const Command &c = commands[n];
            pica::gx_capture::put_pages(c);
            const auto t0 = std::chrono::steady_clock::now();
            pica::gx_capture::play(c.c);
            ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (!out || k) continue;
            uint64_t h = 1;
            for (const auto &r : pica::gx_capture::kRanges) h = sum(mem::ptr(r.base), r.size, h);
            uint32_t columns, height, stride, format;
            uint64_t wide = 0;
            if ((c.c[0] & 0xFF) == 3)
                if (const uint8_t *w = pica::wide_lcd(c.c[2], &columns, &height, &stride, &format))
                    wide = sum(w, size_t(columns) * stride, 1);
            std::fprintf(out, "%zu %u %016llx %016llx\n", n, c.c[0] & 0xFF, (unsigned long long)h, (unsigned long long)wide);
        }
        times.push_back(ms);
        if (k == 0 || k + 1 == repeat)
            std::printf("run %d: %.1f ms (vertices %.1f, commands %.1f, raster %.1f, transfers %.1f)\n", k + 1, ms,
                        pica::time_vertices / 1e6, pica::time_commands / 1e6, pica::time_raster / 1e6,
                        pica::time_transfer / 1e6);
    }
    if (out) std::fclose(out);
    std::sort(times.begin(), times.end());
    std::printf("%s x%d margin %d smooth %d threads %d: %zu commands, best %.1f ms, middle %.1f ms\n", path, scale, margin,
                int(smooth), threads, commands.size(), times.front(), times[times.size() / 2]);
    return 0;
}
