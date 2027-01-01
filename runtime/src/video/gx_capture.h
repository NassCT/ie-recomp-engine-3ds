#pragma once
// Recording the work the game gives its GPU, to draw it again: a tape holds the GPU's state, then for each GX command
// the pages of the linear heap and of VRAM the game changed since the last one, and the command.
//
//  - Photo mode keeps one frame (request, take), draws it again through its free camera and at any resolution, then
//    puts the memory and the GPU back as they were (Scene).
//  - YW2_GX_CAPTURE=<dir> (a tool, docs/development/RENDERER-BENCH.md): when a file <dir>/go appears, holding
//    "<name> <commands>", the next GX commands go to <dir>/<name>.gxcap, for `bench_gx`. A recording holds pictures
//    and models of the game: it stays on the machine, never in a repository.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "memory.h"
#include "photo_camera.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace pica::gx_capture {

inline constexpr char kMagic[8] = {'G', 'X', 'C', 'A', 'P', '0', '0', '1'};
struct Range {
    uint32_t base, size;
};
inline constexpr Range kRanges[2] = {{mem::LINEAR_BASE, mem::LINEAR_SIZE}, {mem::VRAM_BASE, mem::VRAM_SIZE}};
inline constexpr uint32_t kDisplayTransfer = 3;

struct Command {
    uint32_t c[8];
    std::vector<uint32_t> addresses; // of the pages changed before it
    std::vector<uint8_t> pages;
};
struct Tape {
    std::vector<uint8_t> state; // the GPU's, before the first command
    std::vector<Command> commands;
};

// One thread at a time drives the GPU: held around each GX command, and by a Scene as long as it is open.
extern std::mutex gx_lock;

// Around each GX command, gx_lock held. Nothing unless something is asked.
void before(const uint32_t *c);
void after(const uint32_t *c);

// One frame of both screens, from the next one on (any thread); take: true once, when it is there.
void request();
void cancel();
bool coming(); // since request, the game drew something: its frame is on the way, or there
bool take(Tape &out);

// Does a command (gx_lock held or no game running): what gsp::Gpu does, without its interrupts.
void play(const uint32_t *c);
void put_pages(const Command &c);

// A tape drawn again while the game is stopped. Holds gx_lock from open to close.
class Scene {
public:
    ~Scene() { close(); }
    void hold(); // before the game is paused: no thread of the game is then in the middle of a command
    void open(Tape tape); // once it has stopped (kernel::is_stopped)
    void close(); // the memory and the GPU as they were
    void put_back(); // the same, but the game still cannot give its GPU work (it stays stopped)
    bool is_open() const { return !tape_.commands.empty(); }
    bool has_3d(int screen) const { return is_open() && draws_3d_[screen & 1] > 0; }
    // The frame through `view`; the pictures are then in the LCD framebuffers `lcd`.
    void draw(const photo::View &view);
    struct Lcd {
        uint32_t address = 0, stride = 0, format = 0;
    };
    Lcd lcd(int screen) const { return lcd_[screen & 1]; }

private:
    std::unique_lock<std::mutex> lock_;
    Tape tape_;
    std::vector<uint8_t> state_;   // the GPU's when it was opened
    std::vector<uint32_t> pages_;  // the committed pages, and what they held then
    std::vector<uint8_t> before_;
    Lcd lcd_[2];
    int draws_3d_[2] = {0, 0};
    float pivot_[2] = {1, 1};
    bool drawn_ = false;
};

} // namespace pica::gx_capture

namespace pica::photo {

// The camera the renderer draws the frame through (pica.cpp, draw); null: the game's.
struct Camera {
    View view;
    float pivot[2] = {1, 1};   // by screen: the depth it turns around
    bool flat_hidden[2] = {false, false};
    int draws_3d[2] = {0, 0};  // counted while drawing
    bool measures = false;        // whether `seen` is wanted
    Depths seen[2];               // how far the picture is
    std::vector<float> depths[2]; // some of their vertices'
};
extern Camera *camera;

} // namespace pica::photo
