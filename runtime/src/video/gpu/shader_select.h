#pragma once
// Backend-neutral shader format selection for the SDL_GPU PICA200 renderer.
// Header-only and SDL-independent so standalone unit tests run without SDL3.
#include <cstdint>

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

} // namespace pica::gpu
