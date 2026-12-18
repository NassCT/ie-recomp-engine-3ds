// Display transfer engine (tiled <-> linear copies with format conversion and downscaling),
// TextureCopy, and reading the LCD framebuffers for presentation.
#include "internal.h"
#include "pica.h"

#include "gpu/gpu.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace pica {
namespace {

// host pointer to `size` bytes at a guest virtual or GPU physical address
uint8_t *any_ptr(uint32_t addr, uint32_t size) {
    if (uint8_t *p = phys(addr, size)) return p;
    if (!size) return nullptr;
    uint64_t end = uint64_t(addr) + uint64_t(size);
    if (end > (uint64_t(1) << 32)) return nullptr;
    for (uint64_t page = mem::page_down(addr); page < end; page += mem::PAGE)
        if (!mem::is_committed(uint32_t(page))) return nullptr;
    return mem::ptr(addr);
}

} // namespace

void convert_transfer(const uint8_t *src, uint32_t in_w, uint32_t in_h, uint8_t *dst, uint32_t out_w, uint32_t out_h,
                      uint32_t flags) {
    bool flip = flags & 1, input_linear = flags & 2, tiled_both = flags & 0x20;
    uint32_t in_fmt = (flags >> 8) & 7, out_fmt = (flags >> 12) & 7;
    uint32_t scale = (flags >> 24) & 3;
    uint32_t hs = scale ? 1 : 0, vs = scale == 2 ? 1 : 0;
    uint32_t w = out_w >> hs, h = out_h >> vs;
    uint32_t ibpp = fb_bpp(in_fmt), obpp = fb_bpp(out_fmt);

    // Fast path for the common unscaled tiled-to-linear LCD display transfer (RGBA8/RGB8 -> RGB8/RGBA8).
    if (!scale && !input_linear && !tiled_both && w <= in_w && h <= in_h &&
        (in_fmt == FB_RGBA8 || in_fmt == FB_RGB8) && (out_fmt == FB_RGB8 || out_fmt == FB_RGBA8)) {
        static constexpr uint32_t kMx[8] = {0, 1, 4, 5, 16, 17, 20, 21};
        static constexpr uint32_t kMy[8] = {0, 2, 8, 10, 32, 34, 40, 42};
        for (uint32_t y = 0; y < h; y++) {
            const uint32_t oy = flip ? h - 1u - y : y;
            const uint32_t row_base = (y & ~7u) * in_w + kMy[y & 7u];
            uint8_t *row_dst = dst + size_t(oy) * w * obpp;
            if (in_fmt == FB_RGBA8 && out_fmt == FB_RGB8) {
                for (uint32_t x = 0; x < w; x++) {
                    const uint8_t *sp = src + (row_base + ((x & ~7u) << 3) + kMx[x & 7u]) * 4u;
                    uint8_t *dp = row_dst + x * 3u;
                    dp[0] = sp[1], dp[1] = sp[2], dp[2] = sp[3];
                }
            } else if (in_fmt == FB_RGB8 && out_fmt == FB_RGB8) {
                for (uint32_t x = 0; x < w; x++) {
                    const uint8_t *sp = src + (row_base + ((x & ~7u) << 3) + kMx[x & 7u]) * 3u;
                    uint8_t *dp = row_dst + x * 3u;
                    dp[0] = sp[0], dp[1] = sp[1], dp[2] = sp[2];
                }
            } else if (in_fmt == FB_RGBA8 && out_fmt == FB_RGBA8) {
                for (uint32_t x = 0; x < w; x++) {
                    const uint8_t *sp = src + (row_base + ((x & ~7u) << 3) + kMx[x & 7u]) * 4u;
                    std::memcpy(row_dst + x * 4u, sp, 4);
                }
            } else { // FB_RGB8 -> FB_RGBA8
                for (uint32_t x = 0; x < w; x++) {
                    const uint8_t *sp = src + (row_base + ((x & ~7u) << 3) + kMx[x & 7u]) * 3u;
                    uint8_t *dp = row_dst + x * 4u;
                    dp[0] = 255, dp[1] = sp[0], dp[2] = sp[1], dp[3] = sp[2];
                }
            }
        }
        return;
    }

    auto src_offset = [&](uint32_t x, uint32_t y) {
        x = std::min(x, in_w - 1), y = std::min(y, in_h - 1);
        return (input_linear && !tiled_both ? x + y * in_w : tiled_index(x, y, in_w)) * ibpp;
    };
    for (uint32_t y = 0; y < h; y++) {
        uint32_t oy = flip ? h - 1 - y : y;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t ix = x << hs, iy = y << vs;
            Rgba c = fb_decode(in_fmt, src + src_offset(ix, iy));
            if (scale) {
                uint32_t r = c.r, g = c.g, b = c.b, a = c.a, n = 1;
                for (uint32_t dy = 0; dy <= vs; dy++)
                    for (uint32_t dx = 0; dx <= hs; dx++) {
                        if (!dx && !dy) continue;
                        Rgba d = fb_decode(in_fmt, src + src_offset(ix + dx, iy + dy));
                        r += d.r, g += d.g, b += d.b, a += d.a, n++;
                    }
                c = {uint8_t(r / n), uint8_t(g / n), uint8_t(b / n), uint8_t(a / n)};
            }
            uint32_t o = (input_linear || tiled_both) ? tiled_index(x, oy, w) : x + oy * w;
            fb_encode(out_fmt, c, dst + o * obpp);
        }
    }
}

void display_transfer(uint32_t in, uint32_t out, uint32_t in_dims, uint32_t out_dims, uint32_t flags) {
    LOG_GPU("display transfer %08x %ux%u -> %08x %ux%u flags %08x", in, in_dims & 0xFFFF, in_dims >> 16, out,
            out_dims & 0xFFFF, out_dims >> 16, flags);
    uint32_t in_w = in_dims & 0xFFFF, in_h = in_dims >> 16;
    uint32_t out_w = out_dims & 0xFFFF, out_h = out_dims >> 16;
    uint32_t in_fmt = (flags >> 8) & 7, out_fmt = (flags >> 12) & 7, scale = (flags >> 24) & 3;
    note_display_transfer_target(in_w, in_h, out_w, out_h, flags);
    const ScreenKind scr = classify_display_transfer(out_w, out_h, flags);
    const bool right_eye = scr == ScreenKind::Top && is_right_eye_lcd(out);
    scene_frame_done(scr, right_eye);
    // Keep the active widescreen margin constant across gpu::display_transfer / wide_display_transfer
    // for the frame being presented, then latch this frame's 3D status for the next frame on exit.
    struct WideLatchCommit {
        ScreenKind screen;
        bool right_eye;
        ~WideLatchCommit() { commit_widescreen_frame(screen, right_eye); }
    } wide_commit{scr, right_eye};
    if (flags & 8) {
        LOG("pica: display transfer in raw-copy mode is not supported");
        return;
    }
    if (in_fmt > 4 || out_fmt > 4 || !in_w || !in_h || !out_w || !out_h) return;
    uint32_t w = out_w >> (scale ? 1 : 0), h = out_h >> (scale == 2 ? 1 : 0);
    if (!w || !h) return;
    uint64_t src_bytes = uint64_t(in_w) * uint64_t(in_h) * fb_bpp(in_fmt);
    uint64_t dst_bytes = uint64_t(w) * uint64_t(h) * fb_bpp(out_fmt);
    if (src_bytes > 0x10000000ull || dst_bytes > 0x10000000ull) return;
    const uint8_t *src = any_ptr(in, uint32_t(src_bytes));
    uint8_t *dst = any_ptr(out, uint32_t(dst_bytes));
    if (!src || !dst) {
        LOG("pica: display transfer %08x -> %08x outside mapped memory", in, out);
        return;
    }
    auto t0 = std::chrono::steady_clock::now();
    if (gpu::display_transfer(in, out, in_w, in_h, out_w, out_h, flags)) return;
    gpu::before_cpu_read(in, uint32_t(src_bytes));
    src = any_ptr(in, uint32_t(src_bytes));
    if (!src) return;
    wide_display_transfer(in, out, in_w, in_h, out_w, out_h, flags);
    convert_transfer(src, in_w, in_h, dst, out_w, out_h, flags);
    gpu::invalidate(out, uint32_t(dst_bytes));
    invalidate_texture_cache(out, uint32_t(dst_bytes));
    const int64_t xfer_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
    time_transfer += xfer_ns;
    if (scr == ScreenKind::Top && !right_eye) {
        int margin = 0, s = 1;
        requested_enhancement(&margin, &s);
        finish_top_frame_timing(xfer_ns, s, top_has_3d() || bottom_has_3d());
    }
}

void texture_copy(uint32_t in, uint32_t out, uint32_t size, uint32_t in_line, uint32_t out_line, uint32_t) {
    LOG_GPU("texture copy %08x -> %08x (%#x bytes)", in, out, size);
    size &= ~15u;
    uint32_t in_width = (in_line & 0xFFFF) * 16, in_gap = (in_line >> 16) * 16;
    uint32_t out_width = (out_line & 0xFFFF) * 16, out_gap = (out_line >> 16) * 16;
    if (!size || !in_width || !out_width) return;
    // exact total spans including only gaps crossed before the final byte
    uint64_t in_span = uint64_t(size) + uint64_t((size - 1) / in_width) * in_gap;
    uint64_t out_span = uint64_t(size) + uint64_t((size - 1) / out_width) * out_gap;
    if (in_span > 0x10000000 || out_span > 0x10000000) return;
    gpu::before_cpu_read(in, uint32_t(in_span));
    const uint8_t *src = any_ptr(in, uint32_t(in_span));
    uint8_t *dst = any_ptr(out, uint32_t(out_span));
    if (!src || !dst) {
        LOG("pica: texture copy %08x -> %08x outside mapped memory", in, out);
        return;
    }
    gpu::invalidate(out, uint32_t(out_span));
    invalidate_texture_cache(out, uint32_t(out_span));
    uint32_t ipos = 0, opos = 0;
    while (size) {
        uint32_t n = std::min({in_width - ipos, out_width - opos, size});
        std::memmove(dst, src, n);
        src += n, dst += n, ipos += n, opos += n, size -= n;
        if (size && ipos == in_width) src += in_gap, ipos = 0;
        if (size && opos == out_width) dst += out_gap, opos = 0;
    }
}

void read_lcd_host(const uint8_t *fb, uint32_t stride, uint32_t format, int width, int height, uint8_t *out) {
    format &= 7;
    if (format > 4) format = FB_RGB8;
    uint32_t bpp = fb_bpp(format);
    if (stride < uint32_t(height) * bpp) stride = uint32_t(height) * bpp;
    // the LCDs scan out rotated: each memory row is one screen column, bottom pixel first
    for (int x = 0; x < width; x++) {
        const uint8_t *col = fb + size_t(x) * stride;
        for (int y = 0; y < height; y++) {
            Rgba c = fb_decode(format, col + size_t(height - 1 - y) * bpp);
            uint8_t *o = out + (size_t(y) * width + x) * 4;
            o[0] = c.r, o[1] = c.g, o[2] = c.b, o[3] = 255;
        }
    }
}

void read_lcd(uint32_t addr, uint32_t stride, uint32_t format, int width, uint8_t *out) {
    if (width <= 0) return;
    uint32_t bpp = fb_bpp((format & 7) > 4 ? FB_RGB8 : format & 7);
    uint64_t bytes = uint64_t(std::max(stride, 240u * bpp)) * uint64_t(width);
    const uint8_t *fb = bytes <= 0x10000000ull ? any_ptr(addr, uint32_t(bytes)) : nullptr;
    if (!fb) {
        std::memset(out, 0, size_t(width) * 240 * 4);
        return;
    }
    read_lcd_host(fb, stride, format, width, 240, out);
}

} // namespace pica
