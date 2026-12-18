#pragma once
// Backend-neutral shader format selection for the SDL_GPU PICA200 renderer.
// Header-only and SDL-independent so standalone unit tests run without SDL3.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pica::gpu {

// Matches SDL_GPUShaderFormat bit values in <SDL3/SDL_gpu.h>.
inline constexpr uint32_t kShaderFormatSpirv = 1u << 1; // SDL_GPU_SHADERFORMAT_SPIRV
inline constexpr uint32_t kShaderFormatMsl = 1u << 4;   // SDL_GPU_SHADERFORMAT_MSL

enum class ShaderBackend {
    None,
    Spirv,
    Msl,
};

struct ShaderSelection {
    ShaderBackend backend = ShaderBackend::None;
    uint32_t sdl_format = 0;
    const char *entrypoint = nullptr;
};

// Selects the shader payload format supported by the active SDL_GPUDevice.
// Prefers SPIR-V (Vulkan) when available, otherwise Metal Shading Language (MSL) on Apple platforms.
inline constexpr ShaderSelection select_shader_backend(uint32_t supported_formats) {
    if ((supported_formats & kShaderFormatSpirv) != 0) {
        return {ShaderBackend::Spirv, kShaderFormatSpirv, "main"};
    }
    if ((supported_formats & kShaderFormatMsl) != 0) {
        return {ShaderBackend::Msl, kShaderFormatMsl, "main0"};
    }
    return {ShaderBackend::None, 0, nullptr};
}

// Fragment shader variants compiled from pica.frag:
//   - OpaqueEarlyZ: compiled with -DNO_ALPHA_TEST + layout(early_fragment_tests) in; (no discard, no gl_FragDepth)
//   - AlphaTest:    runtime alpha-test discard, no gl_FragDepth write
//   - WDepth:       writes gl_FragDepth (W-buffer) + runtime alpha-test discard
enum class PicaFragVariant : uint8_t {
    OpaqueEarlyZ = 0,
    AlphaTest = 1,
    WDepth = 2,
};

// Returns true when PICA ALPHA_TEST register can discard at least one 8-bit alpha value in [0, 255].
// Disabled (bit 0 == 0), ALWAYS (func == 1), GEQUAL 0 (func == 7, ref == 0), and
// LEQUAL 255 (func == 5, ref == 255) never discard any fragment.
inline constexpr bool alpha_test_can_discard(uint32_t alpha_test_reg) {
    if ((alpha_test_reg & 1u) == 0u) return false;
    const uint32_t func = (alpha_test_reg >> 4) & 7u;
    const uint32_t ref = (alpha_test_reg >> 8) & 0xFFu;
    if (func == 1u) return false;                 // ALWAYS
    if (func == 7u && ref == 0u) return false;    // GEQUAL 0
    if (func == 5u && ref == 255u) return false;  // LEQUAL 255
    return true;
}

inline constexpr PicaFragVariant select_pica_frag_variant(bool wdepth, uint32_t alpha_test_reg) {
    if (wdepth) return PicaFragVariant::WDepth;
    return alpha_test_can_discard(alpha_test_reg) ? PicaFragVariant::AlphaTest : PicaFragVariant::OpaqueEarlyZ;
}

// Compact POD pipeline cache key (replaces heap-allocated std::string keys in hot draw setup).
struct PipelineKey {
    uint32_t blend_cfg = 0;
    uint8_t blend = 0;
    uint8_t color_mask = 0;
    uint8_t depth_test = 0;
    uint8_t depth_func = 0;
    uint8_t depth_write = 0;
    uint8_t stencil = 0;
    uint8_t stencil_func = 0;
    uint8_t stencil_fail = 0;
    uint8_t stencil_zfail = 0;
    uint8_t stencil_zpass = 0;
    uint8_t stencil_read = 0;
    uint8_t stencil_write = 0;
    uint8_t has_depth = 0;
    uint8_t frag_variant = 0;
    uint8_t pad[2] = {0, 0};

    bool operator==(const PipelineKey &o) const {
        return blend_cfg == o.blend_cfg && blend == o.blend && color_mask == o.color_mask &&
               depth_test == o.depth_test && depth_func == o.depth_func && depth_write == o.depth_write &&
               stencil == o.stencil && stencil_func == o.stencil_func && stencil_fail == o.stencil_fail &&
               stencil_zfail == o.stencil_zfail && stencil_zpass == o.stencil_zpass &&
               stencil_read == o.stencil_read && stencil_write == o.stencil_write &&
               has_depth == o.has_depth && frag_variant == o.frag_variant;
    }
};
static_assert(sizeof(PipelineKey) == 20, "PipelineKey must remain 20 bytes without hidden padding");

struct PipelineKeyHash {
    size_t operator()(const PipelineKey &k) const noexcept {
        uint64_t a = 0, b = 0;
        uint32_t c = 0;
        // Pack explicit fields (ignore pad[2] so any padding value hashes identically).
        const uint8_t bytes[18] = {
            uint8_t(k.blend_cfg),       uint8_t(k.blend_cfg >> 8), uint8_t(k.blend_cfg >> 16),
            uint8_t(k.blend_cfg >> 24), k.blend,                   k.color_mask,
            k.depth_test,               k.depth_func,              k.depth_write,
            k.stencil,                  k.stencil_func,            k.stencil_fail,
            k.stencil_zfail,            k.stencil_zpass,           k.stencil_read,
            k.stencil_write,            k.has_depth,               k.frag_variant,
        };
        std::memcpy(&a, bytes + 0, 8);
        std::memcpy(&b, bytes + 8, 8);
        c = uint32_t(bytes[16]) | (uint32_t(bytes[17]) << 8);
        uint64_t h = a ^ (b * 0x9e3779b185ebca87ull) ^ (uint64_t(c) * 0xc2b2ae3d27d4eb4full);
        h ^= h >> 30;
        h *= 0xbf58476d1ce4e5b9ull;
        h ^= h >> 27;
        h *= 0x94d049bb133111ebull;
        h ^= h >> 31;
        return size_t(h);
    }
};

} // namespace pica::gpu
