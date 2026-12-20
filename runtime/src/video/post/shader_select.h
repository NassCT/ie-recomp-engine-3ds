// Selects an embedded post-processing shader bytecode and entrypoint for the active SDL_GPU
// backend (Vulkan SPIR-V, Direct3D 12 DXIL, or Metal MSL 2.3). Kept header-only and free of
// SDL headers so post.cpp and standalone C++ unit tests share the exact selection logic (from the DS engine).
#pragma once

#include <cstddef>

#include "shaders_embedded.h"

namespace post {

enum class ShaderBackendFormat {
    None = 0,
    Spirv,
    Dxil,
    Msl,
};

struct SelectedShader {
    const unsigned char* code = nullptr;
    size_t code_size = 0;
    const char* entrypoint = nullptr;
    ShaderBackendFormat format = ShaderBackendFormat::None;
};

// Picks the first shader representation accepted by the active GPU device:
//   - SPIR-V (Vulkan):      entrypoint "main"
//   - DXIL   (Direct3D 12): entrypoint "main"
//   - MSL    (Metal 2.3):   entrypoint "main0" (spirv-cross --msl convention; SDL_gpu_metal.m)
inline bool select_embedded_shader(bool accept_spirv, bool accept_dxil, bool accept_msl,
                                   const EmbeddedShader& code, SelectedShader& out) {
    out = {};
    if (accept_spirv && code.spirv && code.spirv_size) {
        out.code = code.spirv;
        out.code_size = code.spirv_size;
        out.entrypoint = "main";
        out.format = ShaderBackendFormat::Spirv;
        return true;
    }
    if (accept_dxil && code.dxil && code.dxil_size) {
        out.code = code.dxil;
        out.code_size = code.dxil_size;
        out.entrypoint = "main";
        out.format = ShaderBackendFormat::Dxil;
        return true;
    }
    if (accept_msl && code.msl && code.msl_size) {
        out.code = code.msl;
        out.code_size = code.msl_size;
        out.entrypoint = "main0";
        out.format = ShaderBackendFormat::Msl;
        return true;
    }
    return false;
}

}  // namespace post
