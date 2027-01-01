// Regression tests for padded PICA200 render targets (e.g. IE3's 256x512 top -> 240x400 LCD
// and 256x432 bottom -> 240x320 LCD), widescreen + internal resolution scaling on padded targets,
// stereoscopic right-eye exclusion, YW2_WIDESCREEN parsing, and pica.frag safe normalization.
#include "memory.h"
#include "video/gpu/gpu.h"
#include "video/internal.h"
#include "video/pica.h"
#include "video/target_classify.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            std::abort();                                                                                              \
        }                                                                                                              \
    } while (0)

namespace kernel {
uint64_t ticks() { return 0; }
}

// Minimal GPU stubs so this test links cleanly without SDL3 (works under CLOCKWORK_TESTS_ONLY=ON).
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

uint32_t pack_f24(float f) {
    if (f == 0.0f) return 0;
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    uint32_t sign = (bits >> 31) & 1u;
    int exp = int((bits >> 23) & 0xFFu) - 127 + 63;
    uint32_t mant = (bits >> 7) & 0xFFFFu;
    if (exp <= 0) return 0;
    if (exp > 127) exp = 127;
    return (sign << 23) | (uint32_t(exp) << 16) | mant;
}

void setup_basic_pica_state(uint32_t color_paddr, uint32_t fb_w, uint32_t fb_h, uint32_t vp_x, uint32_t vp_y,
                            float vp_w, float vp_h, uint32_t sc_y0, uint32_t sc_y1) {
    std::memset(pica::regs, 0, sizeof pica::regs);
    pica::regs[pica::COLOR_ADDR] = color_paddr >> 3;
    pica::regs[pica::COLOR_FORMAT] = (pica::FB_RGBA8 << 16);
    pica::regs[pica::COLOR_WRITE_ALLOW] = 0xF;
    pica::regs[pica::FB_DIM] = (fb_w & 0x7FFu) | (((fb_h - 1u) & 0x3FFu) << 12);
    pica::regs[pica::DEPTH_COLOR_MASK] = (0xFu << 8); // write RGBA, no depth test
    pica::regs[pica::LOGIC_OP] = 3u;                  // COPY
    pica::regs[pica::LIGHTING_OFF] = 1u;
    pica::regs[pica::VIEWPORT_WIDTH] = pack_f24(vp_w * 0.5f);
    pica::regs[pica::VIEWPORT_HEIGHT] = pack_f24(vp_h * 0.5f);
    pica::regs[pica::VIEWPORT_XY] = (vp_x & 0x3FFu) | ((vp_y & 0x3FFu) << 16);
    pica::regs[pica::SCISSOR_MODE] = 3u; // include
    pica::regs[pica::SCISSOR_MIN] = (0u) | ((sc_y0 & 0x3FFu) << 16);
    pica::regs[pica::SCISSOR_MAX] = ((fb_w - 1u) & 0x3FFu) | ((sc_y1 & 0x3FFu) << 16);
    // TEV stage 0: output primary color (src=0, op=0, comb=REPLACE)
    pica::regs[0x0C0] = 0u;
    pica::regs[0x0C1] = 0u;
    pica::regs[0x0C2] = 0u;
    for (int i = 1; i < 6; ++i) {
        static constexpr uint32_t kStage[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
        pica::regs[kStage[i] + 0] = 0x000F000Fu; // passthrough previous
        pica::regs[kStage[i] + 1] = 0u;
        pica::regs[kStage[i] + 2] = 0u;
    }
}

pica::Vertex make_vtx(float x, float y, float z, float w, float r, float g, float b) {
    pica::Vertex v{};
    v.a[pica::POS + 0] = x;
    v.a[pica::POS + 1] = y;
    v.a[pica::POS + 2] = z;
    v.a[pica::POS + 3] = w;
    v.a[pica::COLOR + 0] = r;
    v.a[pica::COLOR + 1] = g;
    v.a[pica::COLOR + 2] = b;
    v.a[pica::COLOR + 3] = 1.0f;
    return v;
}

void test_pure_classification() {
    using namespace pica;

    // DisplayTransfer classification: native, padded IE3, AA downscale, and non-LCD texture outputs
    CHECK(classify_display_transfer(240, 400, 0x00001000u) == ScreenKind::Top);
    CHECK(classify_display_transfer(240, 320, 0x00001000u) == ScreenKind::Bottom);
    CHECK(classify_display_transfer(240, 400, 0x00001004u) == ScreenKind::Top);    // IE3 top flags
    CHECK(classify_display_transfer(240, 320, 0x00001004u) == ScreenKind::Bottom); // IE3 bottom flags
    CHECK(classify_display_transfer(480, 400, (1u << 24) | 0x1000u) == ScreenKind::Top);
    CHECK(classify_display_transfer(480, 800, (2u << 24) | 0x1000u) == ScreenKind::Top);
    CHECK(classify_display_transfer(240, 400, 0x00001002u) == ScreenKind::Unknown); // linear->tiled texture
    CHECK(classify_display_transfer(240, 400, 0x00001020u) == ScreenKind::Unknown); // tiled->tiled
    CHECK(classify_display_transfer(240, 400, 0x00002000u) == ScreenKind::Unknown); // RGB565 non-LCD

    // Render target classification: exact + padded + sub-viewport fallback + offscreen rejection
    TargetGeometry g = classify_render_target(240, 400, 0.0f, 400.0f);
    CHECK(g.screen == ScreenKind::Top && g.visible_h == 400 && g.pad_y == 0);

    g = classify_render_target(240, 320, 0.0f, 320.0f);
    CHECK(g.screen == ScreenKind::Bottom && g.visible_h == 320 && g.pad_y == 0);

    g = classify_render_target(256, 512, 112.0f, 400.0f); // IE3 top screen
    CHECK(g.screen == ScreenKind::Top && g.visible_w == 240 && g.visible_h == 400 && g.pad_y == 112);

    g = classify_render_target(256, 432, 112.0f, 320.0f); // IE3 bottom screen
    CHECK(g.screen == ScreenKind::Bottom && g.visible_w == 240 && g.visible_h == 320 && g.pad_y == 112);

    // Sub-viewport draw inside IE3's 256x512 / 256x432 using observed DisplayTransfer hints
    g = classify_render_target(256, 512, 200.0f, 100.0f, 512, 432);
    CHECK(g.screen == ScreenKind::Top && g.visible_h == 400 && g.pad_y == 112);
    g = classify_render_target(256, 432, 160.0f, 100.0f, 512, 432);
    CHECK(g.screen == ScreenKind::Bottom && g.visible_h == 320 && g.pad_y == 112);

    // Offscreen shadow/RTT targets must remain Unknown
    CHECK(classify_render_target(256, 256, 0.0f, 256.0f, 512, 432).screen == ScreenKind::Unknown);
    CHECK(classify_render_target(128, 128, 0.0f, 128.0f, 512, 432).screen == ScreenKind::Unknown);
    CHECK(classify_render_target(512, 512, 0.0f, 512.0f, 512, 432).screen == ScreenKind::Unknown);

    // Exact LCD cropping & widening dimensions
    LcdBlitDims d = calc_lcd_blit_dims(256, 512, 400, 1, 0, 240, 400, 0x1004u);
    CHECK(d.width == 400 && d.height == 240 && !d.widened);

    d = calc_lcd_blit_dims(256, 512, 400, 2, 0, 240, 400, 0x1004u);
    CHECK(d.width == 800 && d.height == 480 && !d.widened);

    d = calc_lcd_blit_dims(256, 432, 320, 2, 54, 240, 320, 0x1004u);
    CHECK(d.width == 856 && d.height == 480 && d.widened);

    d = calc_lcd_blit_dims(256, 432, 320, 2, 32, 240, 320, 0x1004u);
    CHECK(d.width == 768 && d.height == 480 && d.widened);

    d = calc_lcd_blit_dims(256, 432, 320, 1, 120, 240, 320, 0x1004u);
    CHECK(d.width == 560 && d.height == 240 && d.widened);

    // 2x2 AA downscale shifts both width (vs) and height (hs)
    d = calc_lcd_blit_dims(480, 800, 800, 2, 14, 480, 800, (2u << 24) | 0x1000u);
    CHECK(d.width == 828 && d.height == 480 && d.widened);

    // YW2_WIDESCREEN parsing (320x240 bottom screen: 16:10=32, 16:9=54, 21:9=120)
    int m = -1;
    CHECK(!parse_widescreen_env(nullptr, &m));
    CHECK(!parse_widescreen_env("", &m));
    CHECK(parse_widescreen_env("0", &m) && m == 0);
    CHECK(parse_widescreen_env("off", &m) && m == 0);
    CHECK(parse_widescreen_env("16:10", &m) && m == 32);
    CHECK(parse_widescreen_env("1", &m) && m == 54);
    CHECK(parse_widescreen_env("16:9", &m) && m == 54);
    CHECK(parse_widescreen_env("21:9", &m) && m == 120);
    CHECK(parse_widescreen_env("48", &m) && m == 48);
    CHECK(parse_widescreen_env("999", &m) && m == 120);

    // Top-screen 5:3 (400x240) widescreen margin derivation & pure-2D protection
    CHECK(top_widescreen_margin(0) == 0);
    CHECK(top_widescreen_margin(32) == 0);   // 16:10 (384) < native 5:3 (400) -> no stretch
    CHECK(top_widescreen_margin(54) == 14);  // 16:9 -> 400 + 2*14 = 428
    CHECK(top_widescreen_margin(120) == 80); // 21:9 -> 400 + 2*80 = 560

    // Pure-2D screens ALWAYS stay margin=0 regardless of requested widescreen shape.
    CHECK(screen_widescreen_margin(ScreenKind::Top, 54, false) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Top, 120, false) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Bottom, 54, false) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Bottom, 120, false) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Unknown, 54, true) == 0);

    // Active 3D screens widen to the exact matching aspect ratio.
    CHECK(screen_widescreen_margin(ScreenKind::Bottom, 0, true) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Bottom, 32, true) == 32);
    CHECK(screen_widescreen_margin(ScreenKind::Bottom, 54, true) == 54);
    CHECK(screen_widescreen_margin(ScreenKind::Bottom, 120, true) == 120);
    CHECK(screen_widescreen_margin(ScreenKind::Top, 0, true) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Top, 32, true) == 0);
    CHECK(screen_widescreen_margin(ScreenKind::Top, 54, true) == 14);
    CHECK(screen_widescreen_margin(ScreenKind::Top, 120, true) == 80);

    // ScreenWidescreenLatch hysteresis: pure 2D stays 0, 3D activates immediately for next frame,
    // 1-frame flash does not drop widescreen, 2D-only menus or opposite-screen 3D revert cleanly.
    ScreenWidescreenLatch latch;
    CHECK(!latch.active_for(ScreenKind::Top) && !latch.active_for(ScreenKind::Bottom));
    latch.on_frame_done(ScreenKind::Top, false);
    latch.on_frame_done(ScreenKind::Bottom, false);
    CHECK(!latch.active_for(ScreenKind::Top) && !latch.active_for(ScreenKind::Bottom));

    // Enter overworld (Bottom 3D, Top 2D minimap)
    latch.on_frame_done(ScreenKind::Bottom, true);
    latch.on_frame_done(ScreenKind::Top, false);
    CHECK(!latch.active_for(ScreenKind::Top) && latch.active_for(ScreenKind::Bottom));

    // 1-frame flash/fadeout during overworld does not drop Bottom widescreen
    latch.on_frame_done(ScreenKind::Bottom, false);
    CHECK(latch.active_for(ScreenKind::Bottom));
    latch.on_frame_done(ScreenKind::Bottom, true);
    CHECK(latch.active_for(ScreenKind::Bottom));

    // 2 consecutive 2D-only frames (e.g. menu) cleanly drop Bottom widescreen
    latch.on_frame_done(ScreenKind::Bottom, false);
    CHECK(latch.active_for(ScreenKind::Bottom));
    latch.on_frame_done(ScreenKind::Bottom, false);
    CHECK(!latch.active_for(ScreenKind::Bottom));

    // Overworld -> Hissatsu (Top 3D starts, Bottom goes 2D/black -> Bottom drops immediately)
    latch.on_frame_done(ScreenKind::Bottom, true);
    CHECK(latch.active_for(ScreenKind::Bottom));
    latch.on_frame_done(ScreenKind::Top, true);
    latch.on_frame_done(ScreenKind::Bottom, false);
    CHECK(latch.active_for(ScreenKind::Top) && !latch.active_for(ScreenKind::Bottom));

    // 1-frame white flash during Hissatsu does not drop Top widescreen
    latch.on_frame_done(ScreenKind::Top, false);
    CHECK(latch.active_for(ScreenKind::Top));
    latch.on_frame_done(ScreenKind::Top, true);
    CHECK(latch.active_for(ScreenKind::Top));

    // Hissatsu -> Back to pitch (Bottom 3D resumes, Top goes 2D scoreboard -> Top drops immediately)
    latch.on_frame_done(ScreenKind::Bottom, true);
    latch.on_frame_done(ScreenKind::Top, false);
    CHECK(!latch.active_for(ScreenKind::Top) && latch.active_for(ScreenKind::Bottom));
}

void test_padded_software_widescreen_and_scale() {
    using namespace pica;
    mem::init();
    mem::commit(mem::VRAM_BASE, mem::VRAM_SIZE);
    std::memset(mem::ptr(mem::VRAM_BASE), 0, mem::VRAM_SIZE);
    reset_scene_widescreen_state();

    constexpr uint32_t FB_PADDR = 0x180C4E00u;
    constexpr uint32_t FB_VADDR = mem::VRAM_BASE + 0x0C4E00u;
    constexpr uint32_t LCD_TOP_L = mem::VRAM_BASE + 0x300000u;
    constexpr uint32_t LCD_TOP_R = mem::VRAM_BASE + 0x346500u;
    constexpr uint32_t LCD_BOT = mem::VRAM_BASE + 0x38CA00u;

    register_lcd_buffers(0, LCD_TOP_L, LCD_TOP_R);
    register_lcd_buffers(1, LCD_BOT, 0u);
    CHECK(!is_right_eye_lcd(LCD_TOP_L));
    CHECK(is_right_eye_lcd(LCD_TOP_R));
    CHECK(!is_right_eye_lcd(LCD_BOT));

    auto draw_quad_and_xfer = [&](uint32_t fb_h, float vp_h, uint32_t lcd_out, bool is_3d, float r, float g, float b) {
        const ScreenKind scr = (vp_h > 350.0f) ? ScreenKind::Top : ScreenKind::Bottom;
        setup_basic_pica_state(FB_PADDR, 256, fb_h, 0, 112, 240.0f, vp_h, 112, fb_h - 1u);
        begin_draw();
        const float w = is_3d ? 2.0f : 1.0f;
        const float ext = is_3d ? 4.0f : 1.0f;
        const Vertex a = make_vtx(-w, -ext, -0.5f, w, r, g, b);
        const Vertex bv = make_vtx(w, -ext, -0.5f, w, r, g, b);
        const Vertex c = make_vtx(w, ext, -0.5f, w, r, g, b);
        const Vertex d = make_vtx(-w, ext, -0.5f, w, r, g, b);
        draw_triangle(a, bv, c);
        draw_triangle(a, c, d);
        end_draw();
        flush_draws();
        note_scene_draw(scr, is_3d);
        display_transfer(FB_VADDR, lcd_out, (fb_h << 16) | 256u, (uint32_t(vp_h) << 16) | 240u, 0x00001004u);
    };

    uint32_t cols = 0, col_h = 0, stride = 0, fmt = 0;
    std::vector<uint8_t> rgba;
    auto px = [&](int x, int y) -> const uint8_t * { return &rgba[(size_t(y) * cols + size_t(x)) * 4u]; };

    // 1. Pure 2D screens (Title / Save select / Menus) @ 16:9 (margin=54) & 2x scale:
    //    Top stays exact native 5:3 (800x480, margin=0) and Bottom stays exact native 4:3 (640x480, margin=0).
    set_widescreen_margin(54);
    set_resolution_scale(2);
    set_camera_zoom(1.0f);

    const uint64_t serial_before = take_frame_timing().serial;
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, false, 1.0f, 0.0f, 0.0f);

    const FrameTiming ft_left = take_frame_timing();
    CHECK(ft_left.serial == serial_before + 1);
    CHECK(ft_left.scale == 2);

    const uint8_t *wide_top = wide_lcd(LCD_TOP_L, &cols, &col_h, &stride, &fmt);
    CHECK(wide_top != nullptr);
    CHECK(cols == 800u && col_h == 480u && fmt == FB_RGB8);
    rgba.assign(size_t(cols) * col_h * 4u, 0);
    read_lcd_host(wide_top, stride, fmt, int(cols), int(col_h), rgba.data());
    CHECK(px(4, 240)[0] == 255 && px(4, 240)[1] == 0 && px(4, 240)[2] == 0);
    CHECK(px(400, 240)[0] == 255 && px(400, 240)[1] == 0 && px(400, 240)[2] == 0);
    CHECK(px(795, 240)[0] == 255 && px(795, 240)[1] == 0 && px(795, 240)[2] == 0);

    // Pure-2D bottom screen stays exact native 4:3 (640x480 at 2x, margin=0).
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, false, 0.5f, 0.5f, 0.0f);
    const uint8_t *wide_bot = wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt);
    CHECK(wide_bot != nullptr);
    CHECK(cols == 640u && col_h == 480u && fmt == FB_RGB8);

    // 2. Stereoscopic right-eye transfer MUST NOT advance AutoResolution frame timing!
    display_transfer(FB_VADDR, LCD_TOP_R, (512u << 16) | 256u, (400u << 16) | 240u, 0x00001004u);
    CHECK(take_frame_timing().serial == ft_left.serial);

    // 3. Overworld (Bottom 3D, Top 2D minimap) @ 16:9 (margin=54) & 2x:
    //    Frame 1 primes Bottom 3D; Frame 2 widens Bottom to 856x480 (428x240) while Top stays 800x480 (400x240).
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, true, 0.0f, 1.0f, 0.0f); // prime Bottom 3D
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, false, 1.0f, 0.0f, 0.0f);
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, true, 0.0f, 1.0f, 0.0f); // widened Bottom 3D

    wide_bot = wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt);
    CHECK(wide_bot != nullptr);
    CHECK(cols == 856u && col_h == 480u && fmt == FB_RGB8);
    rgba.assign(size_t(cols) * col_h * 4u, 0);
    read_lcd_host(wide_bot, stride, fmt, int(cols), int(col_h), rgba.data());
    CHECK(px(4, 240)[0] == 0 && px(4, 240)[1] == 255 && px(4, 240)[2] == 0);
    CHECK(px(428, 240)[0] == 0 && px(428, 240)[1] == 255 && px(428, 240)[2] == 0);
    CHECK(px(851, 240)[0] == 0 && px(851, 240)[1] == 255 && px(851, 240)[2] == 0);

    // Top 2D minimap remains exact 5:3 (800x480).
    CHECK(wide_lcd(LCD_TOP_L, &cols, &col_h, &stride, &fmt) != nullptr);
    CHECK(cols == 800u && col_h == 480u);

    // 4. Top-3D Hissatsu transition (Top 3D, Bottom 2D/black) @ 16:9 & 2x:
    //    Top widens to 856x480 (margin=14 -> 428x240), Bottom cleanly reverts to 640x480 (margin=0 -> 320x240)!
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, true, 1.0f, 0.0f, 1.0f); // prime Top 3D
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, false, 0.0f, 0.0f, 0.0f);  // Bottom drops 3D
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, true, 1.0f, 0.0f, 1.0f); // widened Top 3D 16:9!
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, false, 0.0f, 0.0f, 0.0f);  // native 4:3 Bottom

    wide_top = wide_lcd(LCD_TOP_L, &cols, &col_h, &stride, &fmt);
    CHECK(wide_top != nullptr);
    CHECK(cols == 856u && col_h == 480u && fmt == FB_RGB8);
    rgba.assign(size_t(cols) * col_h * 4u, 0);
    read_lcd_host(wide_top, stride, fmt, int(cols), int(col_h), rgba.data());
    CHECK(px(4, 240)[0] == 255 && px(4, 240)[1] == 0 && px(4, 240)[2] == 255);
    CHECK(px(428, 240)[0] == 255 && px(428, 240)[1] == 0 && px(428, 240)[2] == 255);
    CHECK(px(851, 240)[0] == 255 && px(851, 240)[1] == 0 && px(851, 240)[2] == 255);

    wide_bot = wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt);
    CHECK(wide_bot != nullptr);
    CHECK(cols == 640u && col_h == 480u);

    // 5. Top-3D Hissatsu @ 16:10 (margin=32) & 2x stays native 5:3 (800x480, top_margin=0).
    set_widescreen_margin(32);
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, true, 1.0f, 1.0f, 0.0f);
    wide_top = wide_lcd(LCD_TOP_L, &cols, &col_h, &stride, &fmt);
    CHECK(wide_top != nullptr && cols == 800u && col_h == 480u);

    // 6. Top-3D Hissatsu @ 21:9 (margin=120) & 1x -> Top widens to 560x240 (top_margin=80),
    //    while 2D Bottom @ 1x clears its wide_lcd entry cleanly (no stale shadow!).
    set_widescreen_margin(120);
    set_resolution_scale(1);
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, true, 0.0f, 1.0f, 1.0f);
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, false, 0.0f, 0.0f, 0.0f);

    wide_top = wide_lcd(LCD_TOP_L, &cols, &col_h, &stride, &fmt);
    CHECK(wide_top != nullptr && cols == 560u && col_h == 240u);
    rgba.assign(size_t(cols) * col_h * 4u, 0);
    read_lcd_host(wide_top, stride, fmt, int(cols), int(col_h), rgba.data());
    CHECK(px(4, 120)[0] == 0 && px(4, 120)[1] == 255 && px(4, 120)[2] == 255);
    CHECK(px(555, 120)[0] == 0 && px(555, 120)[1] == 255 && px(555, 120)[2] == 255);
    CHECK(wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt) == nullptr);

    // 7. Return from Hissatsu to Bottom-3D 21:9 (margin=120) @ 1x -> Bottom 560x240 solid blue, Top native 1x!
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, true, 0.0f, 0.0f, 1.0f);   // prime Bottom 3D
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, false, 0.0f, 0.0f, 0.0f); // Top drops 3D
    draw_quad_and_xfer(432, 320.0f, LCD_BOT, true, 0.0f, 0.0f, 1.0f);   // widened Bottom 21:9
    draw_quad_and_xfer(512, 400.0f, LCD_TOP_L, false, 0.0f, 0.0f, 0.0f); // native 1x Top

    wide_bot = wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt);
    CHECK(wide_bot != nullptr);
    CHECK(cols == 560u && col_h == 240u);
    rgba.assign(size_t(cols) * col_h * 4u, 0);
    read_lcd_host(wide_bot, stride, fmt, int(cols), int(col_h), rgba.data());
    CHECK(px(4, 120)[0] == 0 && px(4, 120)[1] == 0 && px(4, 120)[2] == 255);
    CHECK(px(555, 120)[0] == 0 && px(555, 120)[1] == 0 && px(555, 120)[2] == 255);
    CHECK(wide_lcd(LCD_TOP_L, &cols, &col_h, &stride, &fmt) == nullptr);

    // 8. Reset enhancements -> native 1x disables wide_lcd cleanly
    set_widescreen_margin(0);
    set_resolution_scale(1);
    CHECK(wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt) == nullptr);
}

void test_smooth_textures_nearest_vs_linear() {
    using namespace pica;
    // Build a 2x2 checkerboard texture (black/white) with mag_linear = true
    std::vector<Rgba> pixels = {
        {0, 0, 0, 255},
        {255, 255, 255, 255},
        {255, 255, 255, 255},
        {0, 0, 0, 255},
    };
    Texture t{};
    t.width = 2;
    t.height = 2;
    t.pow2_w = true;
    t.pow2_h = true;
    t.mag_linear = true;
    t.min_linear = true;
    t.decoded = pixels.data();
    t.data = reinterpret_cast<const uint8_t *>(pixels.data());

    // smooth_textures = false -> crisp nearest texel (either 0 or 255, never blurry mid-gray)
    set_smooth_textures(false);
    CHECK(!smooth_textures());
    const Rgba sharp = sample_texture_cached(t, 0.5f, 0.25f);
    CHECK(sharp.r == 0 || sharp.r == 255);

    // smooth_textures = true -> bilinear blend halfway between 0 and 255 (~128)
    set_smooth_textures(true);
    CHECK(smooth_textures());
    const Rgba smooth = sample_texture_cached(t, 0.5f, 0.25f);
    CHECK(smooth.r > 100 && smooth.r < 156);
}

void test_hud_and_camera_zoom_120_range() {
    using namespace pica;
    set_hud_scale(0.20f);
    CHECK(std::fabs(hud_scale() - 0.40f) < 1e-4f);
    set_hud_scale(1.00f);
    CHECK(std::fabs(hud_scale() - 1.00f) < 1e-4f);
    set_hud_scale(1.20f);
    CHECK(std::fabs(hud_scale() - 1.20f) < 1e-4f);
    set_hud_scale(1.50f);
    CHECK(std::fabs(hud_scale() - 1.20f) < 1e-4f);
    set_hud_scale(1.00f);

    set_camera_zoom(0.20f);
    CHECK(std::fabs(camera_zoom() - 0.60f) < 1e-4f);
    set_camera_zoom(1.00f);
    CHECK(std::fabs(camera_zoom() - 1.00f) < 1e-4f);
    set_camera_zoom(1.15f);
    CHECK(std::fabs(camera_zoom() - 1.15f) < 1e-4f);
    set_camera_zoom(1.20f);
    CHECK(std::fabs(camera_zoom() - 1.20f) < 1e-4f);
    set_camera_zoom(1.80f);
    CHECK(std::fabs(camera_zoom() - 1.20f) < 1e-4f);
    set_camera_zoom(1.00f);
}

void test_pica_frag_safe_normalize() {
#ifdef CLOCKWORK_SOURCE_DIR
    const std::string path = std::string(CLOCKWORK_SOURCE_DIR) + "/runtime/src/video/gpu/shaders/pica.frag";
    std::ifstream f(path);
    CHECK(f.is_open());
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string src = ss.str();
    CHECK(src.find("vec3 safe_normalize(") != std::string::npos);
    CHECK(src.find("safe_normalize(view)") != std::string::npos);
    CHECK(src.find("safe_normalize(half_v)") != std::string::npos);
    CHECK(src.find("normalize(view)") == std::string::npos ||
          src.find("normalize(view)") == src.find("safe_normalize(view)") + 5);
    CHECK(src.find("normalize(half_v)") == std::string::npos ||
          src.find("normalize(half_v)") == src.find("safe_normalize(half_v)") + 5);
    CHECK(src.find("layout(early_fragment_tests) in;") != std::string::npos);
    CHECK(src.find("NO_ALPHA_TEST") != std::string::npos);
    CHECK(src.find("!isnan(ql) && !isinf(ql)") != std::string::npos);
    CHECK(src.find("tex_wrap[unit].w > 0") != std::string::npos);
#endif
}

void test_mid_batch_scale_margin_and_lru_eviction() {
    using namespace pica;
    mem::init();
    mem::commit(mem::VRAM_BASE, mem::VRAM_SIZE);
    std::memset(mem::ptr(mem::VRAM_BASE), 0, mem::VRAM_SIZE);
    reset_scene_widescreen_state();

    constexpr uint32_t DEPTH_PADDR = 0x18000000u;
    constexpr uint32_t TARGET_BASE = 0x180C0000u;
    constexpr uint32_t TARGET_STRIDE = 0x060000u; // 384 KiB apart (240*320*4 = 307200 bytes)
    constexpr uint32_t LCD_BOT = mem::VRAM_BASE + 0x480000u;
    register_lcd_buffers(1, LCD_BOT, 0u);

    auto queue_draw = [&](uint32_t color_paddr, bool full_screen, float r, float g, float b) {
        setup_basic_pica_state(color_paddr, 240, 320, 0, 0, 240.0f, 320.0f, 0, 319);
        // Enable depth buffer so both Draw::st.color and Draw::st.depth point into Shadow vectors.
        regs[DEPTH_ADDR] = DEPTH_PADDR >> 3;
        regs[DEPTH_FORMAT] = 3; // D24S8 (4 bpp)
        regs[DEPTH_STENCIL_READ_ALLOW] = 1;
        regs[DEPTH_STENCIL_WRITE_ALLOW] = 1;
        regs[DEPTH_COLOR_MASK] = 0x1F10u; // depth write + always pass + RGBA write
        begin_draw();
        const float ext = full_screen ? 1.0f : 0.25f;
        const Vertex a = make_vtx(-ext, -ext, -0.5f, 1.0f, r, g, b);
        const Vertex bv = make_vtx(ext, -ext, -0.5f, 1.0f, r, g, b);
        const Vertex c = make_vtx(ext, ext, -0.5f, 1.0f, r, g, b);
        const Vertex d = make_vtx(-ext, ext, -0.5f, 1.0f, r, g, b);
        draw_triangle(a, bv, c);
        draw_triangle(a, c, d);
        end_draw();
    };

    // Prime bottom 3D widescreen latch so margin changes actually resize shadow targets.
    set_widescreen_margin(54);
    set_resolution_scale(2);
    note_scene_draw(ScreenKind::Bottom, true);
    scene_frame_done(ScreenKind::Bottom, false);
    commit_widescreen_frame(ScreenKind::Bottom, false);
    CHECK(screen_widescreen_3d(ScreenKind::Bottom));

    // 1. Live scale & widescreen margin changes MID-BATCH (no explicit flush_draws() between draws).
    //    Before 1.7.c-34 fix, Shadow::color/depth were reallocated or cleared while batch held raw pointers.
    queue_draw(TARGET_BASE, true, 1.0f, 0.0f, 0.0f);  // scale 2, margin 54 (multi-threaded batch)
    set_resolution_scale(4);
    queue_draw(TARGET_BASE, true, 0.0f, 1.0f, 0.0f);  // scale 4, margin 54 -> realloc
    set_widescreen_margin(120);
    queue_draw(TARGET_BASE, false, 0.0f, 0.0f, 1.0f); // scale 4, margin 120 -> realloc
    set_resolution_scale(1);
    set_widescreen_margin(0);
    queue_draw(TARGET_BASE, true, 1.0f, 1.0f, 0.0f);  // scale 1, margin 0 -> clear & sync_to_guest
    set_resolution_scale(2);
    set_widescreen_margin(54);
    queue_draw(TARGET_BASE, true, 0.25f, 0.5f, 0.75f); // re-enable shadow mid-batch
    flush_draws();

    // 2. Shadow LRU eviction MID-BATCH: cycle 6 distinct render targets (> kMaxShadows = 4) without flushing.
    for (int round = 0; round < 2; round++) {
        for (uint32_t i = 0; i < 6; i++) {
            queue_draw(TARGET_BASE + i * TARGET_STRIDE, (i & 1u) == 0, 0.2f * float(i % 5), 0.8f, 0.4f);
        }
    }
    flush_draws();

    // Verify last target still transfers cleanly to wide LCD after eviction stress.
    const uint32_t last_paddr = TARGET_BASE + 5u * TARGET_STRIDE;
    const uint32_t last_vaddr = mem::VRAM_BASE + (last_paddr - 0x18000000u);
    display_transfer(last_vaddr, LCD_BOT, (320u << 16) | 240u, (320u << 16) | 240u, 0x00001004u);
    uint32_t cols = 0, col_h = 0, stride = 0, fmt = 0;
    const uint8_t *wide = wide_lcd(LCD_BOT, &cols, &col_h, &stride, &fmt);
    CHECK(wide != nullptr && cols == 856u && col_h == 480u);

    set_widescreen_margin(0);
    set_resolution_scale(1);
    reset_scene_widescreen_state();
}

} // namespace

// IE3 shows its Level-5 logo and its movies with a full-screen quad drawn at the far end of its
// 256x512 top target (viewport y 0..400, rows 112..511 in memory), then a display transfer starting
// 112 rows into the buffer. No shadow starts there, so the transfer reads the game's buffer, which at
// 2x had never received the shadow's pixels: the logo and the movies were black.
void test_offset_transfer_out_of_a_scaled_shadow() {
    using namespace pica;
    mem::init();
    mem::commit(mem::VRAM_BASE, mem::VRAM_SIZE);
    std::memset(mem::ptr(mem::VRAM_BASE), 0, mem::VRAM_SIZE);
    reset_scene_widescreen_state();

    constexpr uint32_t FB_PADDR = 0x180C4E00u;
    constexpr uint32_t FB_VADDR = mem::VRAM_BASE + 0x0C4E00u;
    constexpr uint32_t LCD_TOP = mem::VRAM_BASE + 0x300000u;
    register_lcd_buffers(0, LCD_TOP, 0u);

    for (int margin : {0, 54}) {
        set_widescreen_margin(margin);
        set_resolution_scale(2);
        // an ordinary frame first (viewport at 112: rows 0..399), so the 256x512 target is known as the top screen
        setup_basic_pica_state(FB_PADDR, 256, 512, 0, 112, 240.0f, 400.0f, 112, 511);
        begin_draw();
        draw_triangle(make_vtx(-1, -1, -0.5f, 1, 0, 0, 1), make_vtx(1, -1, -0.5f, 1, 0, 0, 1), make_vtx(1, 1, -0.5f, 1, 0, 0, 1));
        draw_triangle(make_vtx(-1, -1, -0.5f, 1, 0, 0, 1), make_vtx(1, 1, -0.5f, 1, 0, 0, 1), make_vtx(-1, 1, -0.5f, 1, 0, 0, 1));
        end_draw();
        flush_draws();
        note_scene_draw(ScreenKind::Top, false);
        display_transfer(FB_VADDR, LCD_TOP, (512u << 16) | 256u, (400u << 16) | 240u, 0x00001004u);

        // the logo: the game clears its buffer, draws at the far end and shows it from 112 rows in
        std::memset(phys(FB_PADDR, 256u * 512u * 4u), 0, 256u * 512u * 4u);
        wide_memory_filled(FB_PADDR, FB_PADDR + 256u * 512u * 4u);
        setup_basic_pica_state(FB_PADDR, 256, 512, 0, 0, 240.0f, 400.0f, 0, 399);
        begin_draw();
        draw_triangle(make_vtx(-1, -1, 0, 1, 1, 1, 0), make_vtx(1, -1, 0, 1, 1, 1, 0), make_vtx(1, 1, 0, 1, 1, 1, 0));
        draw_triangle(make_vtx(-1, -1, 0, 1, 1, 1, 0), make_vtx(1, 1, 0, 1, 1, 1, 0), make_vtx(-1, 1, 0, 1, 1, 1, 0));
        end_draw();
        flush_draws();
        note_scene_draw(ScreenKind::Top, false);
        display_transfer(FB_VADDR + 112u * 256u * 4u, LCD_TOP, (512u << 16) | 256u, (400u << 16) | 240u, 0x00001004u);

        uint32_t cols = 0, col_h = 0, stride = 0, fmt = 0;
        CHECK(wide_lcd(LCD_TOP, &cols, &col_h, &stride, &fmt) == nullptr); // an ordinary (native) frame
        std::vector<uint8_t> rgba(400u * 240u * 4u, 0);
        read_lcd(LCD_TOP, 240u * 3u, FB_RGB8, 400, rgba.data());
        for (int x : {2, 200, 397})
            for (int y : {2, 120, 237}) {
                const uint8_t *p = &rgba[(size_t(y) * 400u + size_t(x)) * 4u];
                CHECK(p[0] == 255 && p[1] == 255 && p[2] == 0); // the yellow picture, not black
            }
    }
    set_widescreen_margin(0);
    set_resolution_scale(1);
}

// Where a display transfer starts inside a target: the GPU renderer cuts those rows out of the
// target's texture instead of reading the whole target back into guest memory every frame.
void test_transfer_row_offset() {
    using pica::transfer_row_offset;
    constexpr uint32_t A = 0x180C4E00u, ROW = 256u * 4u;
    // IE3's logo and movies: 112 rows into its 256x512 RGBA8 top target, 240x400 out
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 112u * ROW, 256, 4, 240, 400) == 112);
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 112u * ROW, 256, 4, 256, 400) == 112);
    // the target's own start is an ordinary transfer, not an offset one
    CHECK(transfer_row_offset(A, 256, 512, 4, A, 256, 4, 240, 400) == -1);
    CHECK(transfer_row_offset(A, 256, 512, 4, A - 8u * ROW, 256, 4, 240, 400) == -1);
    // not on a row of tiles (8 rows), another width or pixel size
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 4u * ROW, 256, 4, 240, 400) == -1);
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 112u * ROW + 16u, 256, 4, 240, 400) == -1);
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 112u * ROW, 240, 4, 240, 400) == -1);
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 112u * ROW, 256, 3, 240, 400) == -1);
    // rows shown past the target's end, or wider than it
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 120u * ROW, 256, 4, 240, 400) == -1);
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 112u * ROW, 256, 4, 264, 400) == -1);
    CHECK(transfer_row_offset(A, 256, 512, 4, A + 104u * ROW, 256, 4, 240, 400) == 104);
}

// A menu of Inazuma Eleven GO over its match, in widescreen: its bands go to the new edges, its panels keep their place.
void test_panels_of_draw() {
    using pica::panel_of_draw;
    CHECK(!panel_of_draw(-1, 0.2f)); // any other draw: as before
    pica::draw_holds_panels = true;
    CHECK(!panel_of_draw(-1, 1) && !panel_of_draw(-1.01f, 1.01f));
    CHECK(panel_of_draw(-1, 0.3f) && panel_of_draw(0.3f, 1) && panel_of_draw(-0.5f, 0.5f));
    pica::draw_holds_panels = false;
}

void test_screen_quarter() {
    using pica::screen_quarter;
    // the four corners of IE3's dark veil
    CHECK(screen_quarter(-1, 0, 0, 1) && screen_quarter(0, 1, 0, 1) && screen_quarter(-1, 0, -1, 0) && screen_quarter(0, 1, -1, 0));
    // the whole screen, a half, a card a few pixels short of the middle or of the corner
    CHECK(!screen_quarter(-1, 1, -1, 1) && !screen_quarter(-1, 1, 0, 1) && !screen_quarter(0, 1, -1, 1));
    CHECK(!screen_quarter(0.02f, 1, 0, 1) && !screen_quarter(0, 0.98f, 0, 1) && !screen_quarter(0, 1, -0.5f, 0.5f));
}

void test_covers_screen() {
    using pica::covers_screen;
    CHECK(covers_screen({1, -1, -3, -1, 1, 3}) && covers_screen({1, 3, -3, -1, 1, -1})); // Inazuma Eleven GO's fade, both ways round
    CHECK(!covers_screen({1, -1, -1, -1, 1, 1}) && !covers_screen({1, -1, -2.9f, -1, 1, 3})); // half of it; a corner missing
    CHECK(!covers_screen({-3, -1, 1, 3, 5, 7}) && !covers_screen({0, 0, 0, 0, 0, 0}));
}

int main() {
    test_covers_screen();
    test_screen_quarter();
    test_panels_of_draw();
    test_pure_classification();
    test_transfer_row_offset();
    test_padded_software_widescreen_and_scale();
    test_smooth_textures_nearest_vs_linear();
    test_hud_and_camera_zoom_120_range();
    test_pica_frag_safe_normalize();
    test_mid_batch_scale_margin_and_lru_eviction();
    test_offset_transfer_out_of_a_scaled_shadow();
    std::printf("test_pica_padded_targets: all checks passed\n");
    return 0;
}
