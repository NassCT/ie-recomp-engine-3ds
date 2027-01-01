// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "gx_capture.h"

#include "gpu/gpu.h"
#include "pica.h"
#include "state_io.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace pica::photo {
Camera *camera = nullptr;
}

namespace pica::gx_capture {

std::mutex gx_lock;

namespace {

template <class F> void each_page(F &&f, bool vram_only = false) {
    for (const Range &r : kRanges) {
        if (vram_only && r.base != mem::VRAM_BASE) continue;
        for (uint32_t at = r.base; at < r.base + r.size; at += mem::PAGE)
            if (mem::is_committed(at)) f(at);
    }
}

alignas(64) const uint8_t kZeroPage[mem::PAGE]{};

// Copies of the pages as they were after the last command (null: never seen, all zeros).
class Pages {
public:
    // the pages that are not as known, known from now on
    void changed(Command &to, bool vram_only) {
        std::vector<const uint8_t *> src_pages;
        each_page([&](uint32_t at) {
            uint8_t *&known = slot(at);
            const uint8_t *now = mem::ptr(at);
            if (!known) {
                if (std::memcmp(now, kZeroPage, mem::PAGE) == 0) return;
                known = hold();
            } else if (std::memcmp(known, now, mem::PAGE) == 0) {
                return;
            }
            std::memcpy(known, now, mem::PAGE);
            to.addresses.push_back(at);
            src_pages.push_back(known);
        }, vram_only);
        if (!src_pages.empty()) {
            to.pages.resize(src_pages.size() * mem::PAGE);
            for (size_t i = 0; i < src_pages.size(); i++)
                std::memcpy(to.pages.data() + i * mem::PAGE, src_pages[i], mem::PAGE);
        }
    }
    // what the GPU drew: it is drawn again, not put back (the few pictures it puts in the linear heap are)
    void learn() {
        each_page([&](uint32_t at) {
            uint8_t *&known = slot(at);
            const uint8_t *now = mem::ptr(at);
            if (!known) {
                if (std::memcmp(now, kZeroPage, mem::PAGE) == 0) return;
                known = hold();
            } else if (std::memcmp(known, now, mem::PAGE) == 0) {
                return;
            }
            std::memcpy(known, now, mem::PAGE);
        }, true);
    }

private:
    static constexpr size_t kSlabPages = 256; // 1 MiB per allocation
    uint8_t *&slot(uint32_t at) {
        const bool vram = at >= kRanges[1].base && at < kRanges[1].base + kRanges[1].size;
        return vram ? vram_[(at - kRanges[1].base) / mem::PAGE] : linear_[(at - kRanges[0].base) / mem::PAGE];
    }
    uint8_t *hold() {
        if (slabs_.empty() || slab_used_ == kSlabPages) {
            slabs_.push_back(std::make_unique_for_overwrite<uint8_t[]>(kSlabPages * mem::PAGE));
            slab_used_ = 0;
        }
        return slabs_.back().get() + (slab_used_++) * mem::PAGE;
    }
    std::vector<uint8_t *> linear_ = std::vector<uint8_t *>(kRanges[0].size / mem::PAGE);
    std::vector<uint8_t *> vram_ = std::vector<uint8_t *>(kRanges[1].size / mem::PAGE);
    std::vector<std::unique_ptr<uint8_t[]>> slabs_;
    size_t slab_used_ = 0;
};

struct Recording {
    Tape tape;
    Pages pages;
    std::string file; // "": photo mode's frame
    int left = 0;     // commands at most
    bool seen[2] = {false, false};
    int seen_count[2] = {0, 0};
};
std::unique_ptr<Recording> recording; // under gx_lock
bool frame_over = false;              // the last command showed a screen: the next one begins a frame

std::atomic<bool> wanted{false};
std::atomic<bool> drawing{false}, drew{false}; // a command is running; one ran since request
std::mutex done_lock;
std::unique_ptr<Tape> done;

// the screen a transfer shows, or -1
int shown_screen(const uint32_t *c) {
    if ((c[0] & 0xFF) != kDisplayTransfer) return -1;
    const uint32_t height = c[4] >> 16;
    return height == 400 ? 0 : height == 320 ? 1 : -1;
}

void start(std::string file, int commands) {
    recording = std::make_unique<Recording>();
    recording->file = std::move(file);
    recording->left = commands;
    before_save(); // what the host's renderer still holds
    state::Io io(recording->tape.state, false);
    pica::state(io);
}

void write_file(const Recording &r) {
    std::FILE *f = std::fopen(r.file.c_str(), "wb");
    if (!f) return;
    const uint32_t size = uint32_t(r.tape.state.size());
    std::fwrite(kMagic, 1, sizeof kMagic, f);
    std::fwrite(&size, 4, 1, f);
    std::fwrite(r.tape.state.data(), 1, size, f);
    for (const Command &c : r.tape.commands) {
        const uint32_t count = uint32_t(c.addresses.size());
        std::fwrite(c.c, 4, 8, f);
        std::fwrite(&count, 4, 1, f);
        for (size_t i = 0; i < count; i++) {
            std::fwrite(&c.addresses[i], 4, 1, f);
            std::fwrite(&c.pages[i * mem::PAGE], 1, mem::PAGE, f);
        }
    }
    std::fclose(f);
}

void look_for_go() {
    static const char *const dir = std::getenv("YW2_GX_CAPTURE");
    if (!dir) return;
    const std::string go = std::string(dir) + "/go";
    std::FILE *f = std::fopen(go.c_str(), "r");
    if (!f) return;
    char name[64] = {};
    int commands = 0;
    const bool ok = std::fscanf(f, "%63s %d", name, &commands) == 2 && commands > 0;
    std::fclose(f);
    std::remove(go.c_str());
    if (ok) start(std::string(dir) + "/" + name + ".gxcap", commands);
}

void fill(uint32_t start, uint32_t value, uint32_t end, uint32_t control) {
    if (!start || end <= start) return;
    const uint32_t v = to_virtual(start) ? to_virtual(start) : start, size = end - start;
    for (uint32_t at = mem::page_down(v); at < v + size; at += mem::PAGE)
        if (!mem::is_committed(at)) return;
    const uint32_t width = (control >> 8) & 3, step = width == 0 ? 2 : width == 2 ? 4 : 3;
    uint8_t *p = mem::ptr(v), *e = p + size;
    for (; p + step <= e; p += step) std::memcpy(p, &value, step);
    invalidate_texture_cache(start, size);
    wide_memory_filled(start, end);
    gpu::memory_fill(start, end, value, control);
}

} // namespace

void before(const uint32_t *c) {
    drawing = drew = true;
    if (!recording) {
        if (frame_over && wanted.exchange(false)) start("", 60);
        else look_for_go();
    }
    if (!recording) return;
    Command &to = recording->tape.commands.emplace_back();
    std::memcpy(to.c, c, sizeof to.c);
    // the whole heap takes milliseconds to go through: only for the commands that read what the game put there
    const uint32_t kind = c[0] & 0xFF;
    const bool first = recording->tape.commands.size() == 1;
    const uint32_t dt_in = (kind == kDisplayTransfer && to_virtual(c[1])) ? to_virtual(c[1]) : c[1];
    const bool reads_heap =
        kind == 1 || kind == 4 ||
        (kind == 0 && c[3] > 0 && uint64_t(c[1]) < uint64_t(mem::LINEAR_BASE) + mem::LINEAR_SIZE &&
         uint64_t(c[1]) + uint64_t(c[3]) > mem::LINEAR_BASE) ||
        (kind == kDisplayTransfer && dt_in >= mem::LINEAR_BASE && dt_in < mem::LINEAR_BASE + mem::LINEAR_SIZE);
    // Command 0 follows start()'s before_save(), and no GPU work ran between after() and here.
    recording->pages.changed(to, !reads_heap && !first);
}

void after(const uint32_t *c) {
    drawing = false;
    const int screen = shown_screen(c);
    frame_over = screen >= 0;
    if (!recording) return;
    if (screen >= 0) {
        recording->seen[screen] = true;
        if (!(screen == 0 && is_right_eye_lcd(c[2]))) recording->seen_count[screen]++;
    }
    const bool photo = recording->file.empty();
    const bool one_screen_repeated = photo && (recording->seen_count[0] >= 3 || recording->seen_count[1] >= 3);
    if (--recording->left > 0 && !(photo && recording->seen[0] && recording->seen[1]) && !one_screen_repeated) {
        const uint32_t kind = c[0] & 0xFF;
        // File captures keep CPU-visible VRAM after GPU draws for software replay parity.
        // Photo/preview captures replay GPU commands from the tape, so avoid forcing full
        // VRAM readbacks here; still refresh known pages in place so any readback done
        // during command execution (for example texture sampling) is not recorded as a CPU write.
        if (!photo && kind == 1) gpu::before_cpu_read(mem::VRAM_BASE, mem::VRAM_SIZE);
        if (kind != 5) recording->pages.learn();
        return;
    }
    if (photo) {
        std::lock_guard lk(done_lock);
        done = std::make_unique<Tape>(std::move(recording->tape));
    } else {
        write_file(*recording);
    }
    recording.reset();
}

void request() {
    std::lock_guard lk(done_lock);
    done.reset();
    drew = false;
    wanted = true;
}

void cancel() {
    wanted = false;
    std::lock_guard lk(done_lock);
    done.reset();
}

bool coming() { return !wanted || drawing || drew; }

bool take(Tape &out) {
    std::lock_guard lk(done_lock);
    if (!done) return false;
    out = std::move(*done);
    done.reset();
    return true;
}

void play(const uint32_t *c) {
    switch (c[0] & 0xFF) {
    case 0:
        gpu::before_cpu_read(c[1], c[3]);
        std::memmove(mem::ptr(c[2]), mem::ptr(c[1]), c[3]);
        gpu::invalidate(c[2], c[3]);
        invalidate_texture_cache(c[2], c[3]);
        break;
    case 1: run_command_list(c[1], c[2]); break;
    case 2:
        fill(c[1], c[2], c[3], c[7] & 0xFFFF);
        fill(c[4], c[5], c[6], c[7] >> 16);
        break;
    case kDisplayTransfer: display_transfer(c[1], c[2], c[3], c[4], c[5]); break;
    case 4: texture_copy(c[1], c[2], c[3], c[4], c[5], c[6]); break;
    default: break;
    }
}

void put_pages(const Command &c) {
    for (size_t i = 0; i < c.addresses.size(); i++) {
        const uint32_t at = c.addresses[i];
        if (!mem::is_committed(at)) continue;
        std::memcpy(mem::ptr(at), &c.pages[i * mem::PAGE], mem::PAGE);
        gpu::invalidate(at, mem::PAGE);
        invalidate_texture_cache(at, mem::PAGE);
    }
}

void Scene::hold() {
    if (!lock_.owns_lock()) lock_ = std::unique_lock(gx_lock);
}

void Scene::open(Tape tape) {
    hold();
    tape_ = std::move(tape);
    if (tape_.commands.empty()) return;
    before_save();
    state::Io io(state_, false);
    pica::state(io);
    each_page([&](uint32_t at) {
        pages_.push_back(at);
        before_.insert(before_.end(), mem::ptr(at), mem::ptr(at) + mem::PAGE);
    });
    for (const Command &c : tape_.commands) {
        const int screen = shown_screen(c.c);
        if (screen < 0) continue;
        const uint32_t format = (c.c[5] >> 12) & 7;
        lcd_[screen] = {c.c[2], (c.c[4] & 0xFFFF) * (format == 0 ? 4 : format == 1 ? 3 : 2), format};
    }
    // once as the game drew it: which screens are 3D, how far their middle is
    draw({.hide_flat = false});
}

void Scene::draw(const photo::View &view) {
    if (!is_open()) return;
    photo::Camera camera;
    camera.view = view;
    camera.measures = !drawn_;
    for (int i = 0; i < 2; i++) camera.pivot[i] = pivot_[i], camera.flat_hidden[i] = view.hide_flat && draws_3d_[i] > 0;
    // the first command holds every page of then that was not empty; the others were empty
    for (uint32_t at : pages_)
        if (!std::binary_search(tape_.commands[0].addresses.begin(), tape_.commands[0].addresses.end(), at))
            std::memset(mem::ptr(at), 0, mem::PAGE);
    state::Io io(tape_.state, true);
    pica::state(io);
    after_load(true);
    photo::camera = &camera;
    for (const Command &c : tape_.commands) {
        put_pages(c);
        play(c.c);
    }
    photo::camera = nullptr;
    if (drawn_) return;
    drawn_ = true;
    for (int i = 0; i < 2; i++) {
        draws_3d_[i] = camera.draws_3d[i];
        std::vector<float> &d = camera.depths[i];
        const float seen = camera.seen[i].pivot();
        if (seen > 0) pivot_[i] = seen;
        if (d.empty() || seen > 0) continue;
        std::nth_element(d.begin(), d.begin() + ptrdiff_t(d.size() / 2), d.end());
        pivot_[i] = d[d.size() / 2];
    }
}

void Scene::close() {
    put_back();
    if (lock_.owns_lock()) lock_.unlock();
}

void Scene::put_back() {
    if (is_open()) {
        for (size_t i = 0; i < pages_.size(); i++) std::memcpy(mem::ptr(pages_[i]), &before_[i * mem::PAGE], mem::PAGE);
        state::Io io(state_, true);
        pica::state(io);
        after_load(true);
        take_frame_timing(); // not the game's
    }
    tape_ = {};
    state_.clear();
    pages_ = {}, before_ = {};
    lcd_[0] = lcd_[1] = {};
    draws_3d_[0] = draws_3d_[1] = 0;
    pivot_[0] = pivot_[1] = 1;
    drawn_ = false;
}

} // namespace pica::gx_capture
