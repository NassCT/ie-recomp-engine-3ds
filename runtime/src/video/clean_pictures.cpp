// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "clean_pictures.h"

#include "clean_texture.h"
#include "game/control_words.h"
#include "photo_camera.h"
#include "pica.h"

#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace pica::clean_pictures {
namespace {

constexpr size_t kMostBytes = 96u << 20; // above, those not used lately go
constexpr int kMostWaiting = 96;
constexpr uint32_t kLargest = 256 * 256;
constexpr int kThreads = 2;

std::atomic<bool> enabled{[] {
    const char *v = std::getenv("NTR_CLEAN_TEXTURES");
    return v && *v == '1';
}()};
bool at_once = false;

struct Job {
    std::shared_ptr<Picture> to;
    std::vector<uint8_t> rgba;
    uint32_t width = 0, height = 0;
    ntr::clean::Wrap wrap;
};

void make(const Job &j) {
    ntr::clean::Picture in(int(j.width), int(j.height));
    for (size_t i = 0; i < in.px.size(); i++) {
        const uint8_t *p = &j.rgba[4 * i];
        constexpr float k = 31.0f / 255;
        in.px[i] = {p[0] * k, p[1] * k, p[2] * k, p[3] * k};
    }
    const ntr::clean::Picture out = ntr::clean::clean(in, j.wrap);
    j.to->rgba.resize(out.px.size() * 4);
    for (size_t i = 0; i < out.px.size(); i++) {
        const auto byte = [](float v) { return uint8_t(std::clamp(v * (255.0f / 31) + 0.5f, 0.0f, 255.0f)); };
        uint8_t *p = &j.to->rgba[4 * i];
        const auto &c = out.px[i];
        p[0] = byte(c.r), p[1] = byte(c.g), p[2] = byte(c.b), p[3] = byte(c.a);
    }
    j.to->ready.store(true, std::memory_order_release);
}

// Never destroyed: a texture may still be on its way when the game ends.
struct Workers {
    std::mutex lock;
    std::condition_variable work;
    std::deque<Job> jobs;
    std::atomic<int> waiting{0};

    Workers() {
        for (int i = 0; i < kThreads; i++) std::thread([this] { run(); }).detach();
    }
    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock lk(lock);
                work.wait(lk, [&] { return !jobs.empty(); });
                j = std::move(jobs.front());
                jobs.pop_front();
            }
            make(j);
            waiting--;
        }
    }
    void post(Job j) {
        waiting++;
        {
            std::lock_guard lk(lock);
            jobs.push_back(std::move(j));
        }
        work.notify_one();
    }
};

// The models are drawn without looking at the transparency of their textures, and their empty pixels have a color: the lines
// between the fingers. Such a draw gets a picture made of all the pixels.
bool ignores_alpha() {
    const uint32_t test = regs[ALPHA_TEST];
    if ((test & 1) && ((test >> 4) & 7) != 1) return false;
    if (((regs[COLOR_OP] >> 8) & 1) && (regs[BLEND_FUNC] & 0x00FF0007) != 0x00010000) return false;
    // nor may a stage of the combiner make a color of it: only the alpha of the vertices and of the constants
    for (const uint32_t stage : {0x0C0u, 0x0C8u, 0x0D0u, 0x0D8u, 0x0F0u, 0x0F8u})
        for (int s = 0; s < 12; s += 4) {
            const uint32_t source = (regs[stage] >> s) & 15, part = (regs[stage + 1] >> s) & 15;
            if ((part == 2 || part == 3) && source > 2 && source != 14) return false;
        }
    return true;
}

std::unordered_map<uint64_t, std::shared_ptr<Picture>> pictures;
size_t bytes = 0;
uint64_t clock = 0;

// What was last at an address, and since which command list: a texture the game changes all the time is not worth a picture.
struct Still {
    uint64_t key, since;
};
std::unordered_map<uint32_t, Still> stills;
uint64_t lists = 0;
constexpr uint64_t kStill = 16;

} // namespace

bool on() { return !console_look() && enabled.load(std::memory_order_relaxed); }

void set(bool on, bool wait) {
    enabled.store(on, std::memory_order_relaxed);
    at_once = wait;
}

void next_list() { lists++; }

bool wanted(const Texture &t) {
    if (!on() || !t.data || t.width * t.height > kLargest) return false;
    if (t.format == 11 || t.format > 13) return false; // the sheets of a font
    if (!photo::is_perspective(reinterpret_cast<const float(*)[4]>(&vs.f[photo::kProjection]))) return false;
    return true;
}

std::shared_ptr<const Picture> find(const Texture &t, uint64_t hash, const std::function<void(uint8_t *)> &decode) {
    const bool full = ignores_alpha();
    const uint64_t shape = uint64_t(full) << 60 | uint64_t(t.width) << 40 | uint64_t(t.height) << 24 | t.format << 8 | t.wrap_s << 4 | t.wrap_t;
    const uint64_t key = (hash ^ shape) * 0x9E3779B97F4A7C15ull;
    clock++;
    if (const auto it = pictures.find(key); it != pictures.end()) {
        it->second->last_used = clock;
        return it->second->ready.load(std::memory_order_acquire) ? it->second : nullptr;
    }
    if (!at_once) {
        if (stills.size() > 8192) stills.clear();
        Still &still = stills.try_emplace(t.addr, Still{key, lists}).first->second;
        if (still.key != key) still = {key, lists};
        if (lists - still.since < kStill) return nullptr;
    }
    if (!game::control_words::spots(hash).empty()) return nullptr; // it shows our keys, which change
    // A character of the towns, of pixels drawn one by one: two triangles that are not a strip. A model has a few such parts
    // too, but others with the same texture.
    if (t.format == 2 && ((regs[PRIMITIVE_CONFIG] >> 8) & 3) != 1 && regs[VERTEX_COUNT] <= 6) return nullptr;
    static Workers &workers = *new Workers;
    if (!at_once && workers.waiting.load(std::memory_order_relaxed) >= kMostWaiting) return nullptr;
    const size_t size = size_t(t.width) * t.height * 4 * kZoom * kZoom;
    while (bytes + size > kMostBytes && !pictures.empty()) {
        const auto old = std::min_element(pictures.begin(), pictures.end(), [](const auto &a, const auto &b) { return a.second->last_used < b.second->last_used; });
        bytes -= std::min(bytes, old->second->size);
        pictures.erase(old);
    }
    Job j;
    j.to = std::make_shared<Picture>();
    j.to->last_used = clock, j.to->size = size;
    j.width = t.width, j.height = t.height;
    j.wrap = {(t.wrap_s & 3) >= 2, (t.wrap_t & 3) >= 2, t.wrap_s == 3, t.wrap_t == 3};
    j.rgba.resize(size_t(t.width) * t.height * 4);
    decode(j.rgba.data());
    if (full)
        for (size_t i = 3; i < j.rgba.size(); i += 4) j.rgba[i] = 255;
    bytes += size;
    pictures.emplace(key, j.to);
    if (at_once) {
        make(j);
        return j.to;
    }
    workers.post(std::move(j));
    return nullptr;
}

} // namespace pica::clean_pictures
