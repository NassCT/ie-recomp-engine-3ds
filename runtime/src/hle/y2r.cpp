// y2r:u: the hardware YUV -> RGB converter, used for video frames (the game decodes its
// movies in software and converts each frame here). Conversions run synchronously when
// started; the coefficient math follows the hardware's fixed point (3dbrew, Citra).
#include "service.h"

#include "log.h"
#include "memory.h"
#include "video/color.h"
#include "video/gpu/gpu.h"
#include "video/pica.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace hle {

void gsp_mark_lcd_dirty(uint32_t addr, uint32_t size);

namespace y2r {

enum InputFormat : uint8_t { YUV422_8 = 0, YUV420_8 = 1, YUV422_16 = 2, YUV420_16 = 3, YUYV422 = 4 };
enum OutputFormat : uint8_t { RGBA8 = 0, RGB8 = 1, RGB5A1 = 2, RGB565 = 3 };
enum Rotation : uint8_t { ROT_NONE = 0, ROT_90 = 1, ROT_180 = 2, ROT_270 = 3 };

constexpr uint32_t MAX_DIM = 1024;

struct ClampedDims {
    uint32_t w = 0, h = 0;
    uint32_t cw = 0, ch = 0;
    uint32_t dst_w = 0, dst_h = 0;
    bool valid = false;
};

ClampedDims clamp_dimensions(uint32_t width, uint32_t height, uint8_t input_format, uint8_t block_alignment) {
    if (input_format > YUYV422 || width == 0 || height == 0) return {};
    const bool half_v = (input_format == YUV420_8 || input_format == YUV420_16);
    // All Y2R input formats subsample chroma horizontally 2:1; YUV420 also subsamples vertically 2:1.
    // Clamp to hardware bounds and round down odd dimensions so chroma indexing stays strictly in bounds.
    uint32_t w = std::min(width, MAX_DIM) & ~1u;
    uint32_t h = std::min(height, MAX_DIM);
    if (half_v) h &= ~1u;
    if (w == 0 || h == 0) return {};
    uint32_t cw = w / 2;
    uint32_t ch = half_v ? h / 2 : h;
    uint32_t dst_w = block_alignment ? ((w + 7u) & ~7u) : w;
    uint32_t dst_h = block_alignment ? ((h + 7u) & ~7u) : h;
    return {w, h, cw, ch, dst_w, dst_h, true};
}

std::vector<uint8_t> convert_buffers(const std::vector<uint8_t> &yb, const std::vector<uint8_t> &ub,
                                     const std::vector<uint8_t> &vb, uint32_t width, uint32_t height,
                                     uint8_t input_format, uint8_t output_format, uint8_t block_alignment,
                                     uint16_t alpha, const int16_t c[8], uint8_t rotation = 0) {
    ClampedDims d = clamp_dimensions(width, height, input_format, block_alignment);
    if (!d.valid) return {};
    const bool wide = (input_format == YUV422_16 || input_format == YUV420_16);
    const bool half_v = (input_format == YUV420_8 || input_format == YUV420_16);
    const uint32_t sample = wide ? 2 : 1;

    if (input_format == YUYV422) {
        if (yb.size() < size_t(d.w) * d.h * 2) return {};
    } else {
        if (yb.size() < size_t(d.w) * d.h * sample) return {};
        if (ub.size() < size_t(d.cw) * d.ch * sample || vb.size() < size_t(d.cw) * d.ch * sample) return {};
    }

    auto at = [&](const std::vector<uint8_t> &b, size_t i) { return int(b[i * sample + (wide ? 1 : 0)]); };

    const uint8_t out_fmt = output_format & 3u;
    const uint8_t rot = rotation & 3u;
    const uint32_t rot_w = (rot == ROT_90 || rot == ROT_270) ? d.h : d.w;
    const uint32_t rot_h = (rot == ROT_90 || rot == ROT_270) ? d.w : d.h;
    const uint32_t dst_w = block_alignment ? ((rot_w + 7u) & ~7u) : rot_w;
    const uint32_t dst_h = block_alignment ? ((rot_h + 7u) & ~7u) : rot_h;
    const uint32_t bpp = out_fmt == RGBA8 ? 4 : out_fmt == RGB8 ? 3 : 2;
    static constexpr uint32_t FB[4] = {pica::FB_RGBA8, pica::FB_RGB8, pica::FB_RGB5A1, pica::FB_RGB565};
    std::vector<uint8_t> dst(size_t(dst_w) * dst_h * bpp, 0);

    for (uint32_t row = 0; row < d.h; row++) {
        for (uint32_t x = 0; x < d.w; x++) {
            int Y, U, V;
            if (input_format == YUYV422) {
                const uint8_t *p = &yb[(size_t(row) * d.w + (x & ~1u)) * 2];
                Y = p[(x & 1u) * 2], U = p[1], V = p[3];
            } else {
                const size_t ci = size_t(half_v ? row / 2 : row) * d.cw + (x / 2);
                Y = at(yb, size_t(row) * d.w + x), U = at(ub, ci), V = at(vb, ci);
            }
            int cy = c[0] * Y;
            int r = ((cy + c[1] * V) >> 3) + c[5] + 0x18;
            int g = ((cy - c[2] * V - c[3] * U) >> 3) + c[6] + 0x18;
            int b = ((cy + c[4] * U) >> 3) + c[7] + 0x18;
            pica::Rgba px = {uint8_t(std::clamp(r >> 5, 0, 255)), uint8_t(std::clamp(g >> 5, 0, 255)),
                             uint8_t(std::clamp(b >> 5, 0, 255)), uint8_t(alpha)};
            uint32_t dx = x, dy = row;
            switch (rot) {
            case ROT_90: dx = d.h - 1u - row; dy = x; break;
            case ROT_180: dx = d.w - 1u - x; dy = d.h - 1u - row; break;
            case ROT_270: dx = row; dy = d.w - 1u - x; break;
            default: break;
            }
            uint32_t index = block_alignment ? pica::tiled_index(dx, dy, dst_w) : dy * dst_w + dx;
            pica::fb_encode(FB[out_fmt], px, &dst[size_t(index) * bpp]);
        }
    }
    return dst;
}

} // namespace y2r

namespace {

constexpr int16_t STANDARD_COEFFICIENTS[4][8] = {
    {0x100, 0x166, 0xB6, 0x58, 0x1C5, -0x166F, 0x10EE, -0x1C5B}, // ITU-R BT.601
    {0x100, 0x193, 0x77, 0x2F, 0x1DB, -0x1933, 0xA7C, -0x1D51},  // ITU-R BT.709
    {0x12A, 0x198, 0xD0, 0x64, 0x204, -0x1BDE, 0x10F2, -0x229B}, // BT.601, TV range
    {0x12A, 0x1CA, 0x88, 0x36, 0x21C, -0x1F04, 0x99C, -0x2421},  // BT.709, TV range
};

// a DMA-style buffer: `unit` bytes are transferred, then `gap` bytes skipped
struct Buffer {
    uint32_t addr = 0, size = 0, unit = 0, gap = 0;

    template <typename F> void each_run(uint32_t total, F f) const {
        if (!total) return;
        const uint32_t limit = size ? std::min(total, size) : total;
        uint64_t at64 = addr;
        uint32_t done = 0;
        const uint32_t step = unit ? unit : limit;
        while (done < limit) {
            const uint32_t n = std::min(step, limit - done);
            const uint64_t end = at64 + uint64_t(n);
            if (end > (uint64_t(1) << 32)) return;
            for (uint64_t page = mem::page_down(uint32_t(at64)); page < end; page += mem::PAGE)
                if (!mem::is_committed(uint32_t(page))) return;
            f(mem::ptr(uint32_t(at64)), uint32_t(at64), done, n);
            done += n;
            at64 += uint64_t(n) + uint64_t(gap);
        }
    }
    std::vector<uint8_t> read(uint32_t total) const {
        std::vector<uint8_t> v(total, 0);
        each_run(total, [&](uint8_t *p, uint32_t, uint32_t off, uint32_t n) { std::memcpy(v.data() + off, p, n); });
        return v;
    }
    // The GPU renderer defers surface reloads under its dedicated lcd_lock (no race with GX),
    // so movies decoded into a texture or framebuffer never display stale GPU copies.
    // Batch GPU/texture invalidation and GSP dirty tracking once over [min_guest, max_guest_end).
    void write(const std::vector<uint8_t> &v) const {
        uint64_t min_guest = UINT64_MAX;
        uint64_t max_guest_end = 0;
        each_run(uint32_t(v.size()), [&](uint8_t *p, uint32_t guest, uint32_t off, uint32_t n) {
            std::memcpy(p, v.data() + off, n);
            if (n > 0) {
                min_guest = std::min<uint64_t>(min_guest, guest);
                max_guest_end = std::max<uint64_t>(max_guest_end, uint64_t(guest) + n);
            }
        });
        if (min_guest < max_guest_end) {
            const uint32_t span = uint32_t(std::min<uint64_t>(max_guest_end - min_guest, 0xFFFFFFFFull));
            pica::gpu::invalidate(uint32_t(min_guest), span);
            pica::invalidate_texture_cache(uint32_t(min_guest), span);
            gsp_mark_lcd_dirty(uint32_t(min_guest), span);
        }
    }
};

struct Y2r : Service {
    std::shared_ptr<kernel::Event> transfer_end =
        std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "Y2R transfer end");
    uint8_t input_format = 0, output_format = 0, rotation = 0, block_alignment = 0;
    uint16_t line_width = 0, lines = 0, alpha = 0xFF;
    int16_t coefficients[8];
    Buffer y, u, v, yuyv, out;

    Y2r() : Service("y2r:u") { std::memcpy(coefficients, STANDARD_COEFFICIENTS[0], sizeof coefficients); }

    void state(state::Io &io) override {
        kernel::ref(io, transfer_end);
        io.value(input_format);
        io.value(output_format);
        io.value(rotation);
        io.value(block_alignment);
        io.value(line_width);
        io.value(lines);
        io.value(alpha);
        io.value(coefficients);
        for (Buffer *b : {&y, &u, &v, &yuyv, &out}) {
            io.value(b->addr);
            io.value(b->size);
            io.value(b->unit);
            io.value(b->gap);
        }
    }

    Buffer buffer_args(Request &req) { return {req.arg(0), req.arg(1), req.arg(2) & 0xFFFF, req.arg(3) & 0xFFFF}; }

    void convert(Request &req) {
        const y2r::ClampedDims d = y2r::clamp_dimensions(line_width, lines, input_format, block_alignment);
        if (!d.valid) return;
        pica::movie_pictures.fetch_add(1, std::memory_order_relaxed);
        const uint8_t in_fmt = input_format;
        const uint8_t out_fmt = output_format;
        const uint8_t rot = rotation;
        const uint8_t align = block_alignment;
        const uint16_t alpha_val = alpha;
        int16_t coeffs[8];
        std::memcpy(coeffs, coefficients, sizeof coeffs);
        const Buffer out_buf = out;

        const bool wide = (in_fmt == y2r::YUV422_16 || in_fmt == y2r::YUV420_16);
        const uint32_t sample = wide ? 2 : 1;
        std::vector<uint8_t> yb, ub, vb;
        if (in_fmt == y2r::YUYV422) {
            yb = yuyv.read(d.w * d.h * 2);
        } else {
            yb = y.read(d.w * d.h * sample);
            ub = u.read(d.cw * d.ch * sample);
            vb = v.read(d.cw * d.ch * sample);
        }

        // Perform the CPU-heavy YUV -> RGB pixel conversion outside k().lock so other guest
        // threads and timers (audio, VBlank) keep making progress during movie playback.
        std::vector<uint8_t> dst;
        if (req.lock && req.lock->owns_lock()) {
            kernel::Thread *self = kernel::fixed_clock() ? nullptr : kernel::current_thread();
            if (self) kernel::release_cpu();
            req.lock->unlock();
            struct ReacquireGuard {
                std::unique_lock<std::mutex> *lk;
                kernel::Thread *self;
                ~ReacquireGuard() {
                    lk->lock();
                    if (self) kernel::reacquire_cpu(*lk, self);
                }
            } guard{req.lock, self};
            dst = y2r::convert_buffers(yb, ub, vb, d.w, d.h, in_fmt, out_fmt, align, alpha_val, coeffs, rot);
        } else {
            dst = y2r::convert_buffers(yb, ub, vb, d.w, d.h, in_fmt, out_fmt, align, alpha_val, coeffs, rot);
        }
        if (!dst.empty()) out_buf.write(dst);
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: input_format = uint8_t(req.arg(0)); req.reply(1, 0); break;
        case 0x0003: output_format = uint8_t(req.arg(0)); req.reply(1, 0); break;
        case 0x0005: rotation = uint8_t(req.arg(0)); req.reply(1, 0); break;
        case 0x0007: block_alignment = uint8_t(req.arg(0)); req.reply(1, 0); break;
        case 0x0010: y = buffer_args(req); req.reply(1, 0); break;
        case 0x0011: u = buffer_args(req); req.reply(1, 0); break;
        case 0x0012: v = buffer_args(req); req.reply(1, 0); break;
        case 0x0013: yuyv = buffer_args(req); req.reply(1, 0); break;
        case 0x0018: out = buffer_args(req); req.reply(1, 0); break;
        case 0x001A: line_width = uint16_t(req.arg(0)); req.reply(1, 0); break;
        case 0x001C: lines = uint16_t(req.arg(0)); req.reply(1, 0); break;
        case 0x001E: // SetCoefficient(8 x s16)
            for (int i = 0; i < 8; i++) coefficients[i] = int16_t(req.arg(i / 2) >> (16 * (i & 1)));
            req.reply(1, 0);
            break;
        case 0x0020: // SetStandardCoefficient(index)
            if (req.arg(0) < 4) std::memcpy(coefficients, STANDARD_COEFFICIENTS[req.arg(0)], sizeof coefficients);
            req.reply(1, 0);
            break;
        case 0x0022: alpha = uint16_t(req.arg(0)); req.reply(1, 0); break;
        case 0x0029: { // SetPackageParameter(formats, rotation, alignment, size, coefficient, alpha)
            uint32_t a = req.arg(0), b = req.arg(1), d = req.arg(2);
            input_format = uint8_t(a), output_format = uint8_t(a >> 8), rotation = uint8_t(a >> 16);
            block_alignment = uint8_t(a >> 24);
            line_width = uint16_t(b), lines = uint16_t(b >> 16);
            if ((d & 0xFF) < 4) std::memcpy(coefficients, STANDARD_COEFFICIENTS[d & 0xFF], sizeof coefficients);
            alpha = uint16_t(d >> 16);
            req.reply(1, 0);
            break;
        }
        // dithering, interrupt enable, stop, driver init/finalize
        case 0x0009: case 0x000B: case 0x000D: case 0x0024: case 0x0027: case 0x002B: case 0x002C:
            req.reply(1, 0);
            break;
        case 0x000F: { // GetTransferEndEvent
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(transfer_end)});
            break;
        }
        case 0x0026: // StartConversion: done synchronously (conversion unlocked)
            convert(req);
            transfer_end->signal();
            req.reply(1, 0);
            break;
        // queries: sending/receiving finished, busy (no), ping
        case 0x0014: case 0x0015: case 0x0016: case 0x0017: case 0x0019: case 0x0028: case 0x002A: {
            auto r = req.reply(2, 0);
            r.push(req.id() == 0x0028 ? 0 : 1);
            break;
        }
        default:
            unimplemented(*this, req);
        }
    }
};

} // namespace

void register_y2r() { register_service({"y2r:u"}, std::make_shared<Y2r>()); }

} // namespace hle
