#pragma once
// The PICA's blend constant for a draw, as SDL_GPU takes it. Header-only and SDL-free so it can be
// unit-tested standalone.
//
// The PICA has CONSTANT_ALPHA blend factors (12 and 13); SDL_GPU has none, so they are drawn with
// CONSTANT_COLOR. For the color channels that reads the constant's RGB instead of its alpha: a fade
// done with BLEND_COLOR = (0, 0, 0, a) and src * CONSTANT_ALPHA + dst (IE3's Level-5 logo, its
// opening movie and its other full-screen pictures) drew nothing at all, a black screen. When the
// color factors only use the constant's alpha, its alpha goes in the RGB too.
#include <cstdint>

namespace pica::gpu {

struct BlendConstant {
    float r, g, b, a;
};

inline bool blend_factor_constant_color(uint32_t f) { return (f & 0xFu) == 10u || (f & 0xFu) == 11u; }
inline bool blend_factor_constant_alpha(uint32_t f) { return (f & 0xFu) == 12u || (f & 0xFu) == 13u; }

// blend_cfg: the BLEND_FUNC register (src/dst color factors in bits 16-23, alpha factors in 24-31);
// blend_color: the BLEND_COLOR register (R in the low byte, A in the high byte)
inline BlendConstant blend_constant(uint32_t blend_cfg, uint32_t blend_color) {
    BlendConstant c{float(blend_color & 0xFFu) / 255.0f, float((blend_color >> 8) & 0xFFu) / 255.0f,
                    float((blend_color >> 16) & 0xFFu) / 255.0f, float((blend_color >> 24) & 0xFFu) / 255.0f};
    const uint32_t src_color = blend_cfg >> 16, dst_color = blend_cfg >> 20;
    const bool color_reads_alpha = blend_factor_constant_alpha(src_color) || blend_factor_constant_alpha(dst_color);
    const bool color_reads_rgb = blend_factor_constant_color(src_color) || blend_factor_constant_color(dst_color);
    // (the alpha channel always reads the constant's alpha, whichever of the two it names)
    if (color_reads_alpha && !color_reads_rgb) c.r = c.g = c.b = c.a;
    return c;
}

} // namespace pica::gpu
