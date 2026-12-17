// Standalone Release-active unit tests for SDL_GPU SPIR-V / Metal MSL shader selection
// and embedded shader payload integrity (Decision 0013 / Q3=A).

#include "video/gpu/shader_select.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {
#include "video/gpu/shaders.inc"
} // namespace

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

static void test_shader_backend_selection() {
    using namespace pica::gpu;

    constexpr uint32_t kDxbc = 1u << 2;
    constexpr uint32_t kDxil = 1u << 3;
    constexpr uint32_t kMetallib = 1u << 5;

    // Vulkan (SPIR-V only)
    {
        const ShaderSelection s = select_shader_backend(kShaderFormatSpirv);
        CHECK(s.backend == ShaderBackend::Spirv);
        CHECK(s.sdl_format == kShaderFormatSpirv);
        CHECK(s.entrypoint != nullptr && std::strcmp(s.entrypoint, "main") == 0);
    }

    // Metal (MSL only, and SDL3's actual Metal mask MSL | METALLIB)
    for (uint32_t mask : {kShaderFormatMsl, kShaderFormatMsl | kMetallib}) {
        const ShaderSelection s = select_shader_backend(mask);
        CHECK(s.backend == ShaderBackend::Msl);
        CHECK(s.sdl_format == kShaderFormatMsl);
        CHECK(s.entrypoint != nullptr && std::strcmp(s.entrypoint, "main0") == 0);
    }

    // Both SPIR-V and MSL supported: prefers SPIR-V deterministically
    {
        const ShaderSelection s = select_shader_backend(kShaderFormatSpirv | kShaderFormatMsl);
        CHECK(s.backend == ShaderBackend::Spirv);
        CHECK(s.sdl_format == kShaderFormatSpirv);
        CHECK(s.entrypoint != nullptr && std::strcmp(s.entrypoint, "main") == 0);
    }

    // Unsupported formats (none, DXBC/DXIL only, metallib only) fall back cleanly
    for (uint32_t mask : {0u, kDxbc, kDxil, kDxbc | kDxil, kMetallib}) {
        const ShaderSelection s = select_shader_backend(mask);
        CHECK(s.backend == ShaderBackend::None);
        CHECK(s.sdl_format == 0u);
        CHECK(s.entrypoint == nullptr);
    }
}

static void check_spirv(const unsigned char *data, size_t size) {
    CHECK(size >= 20 && (size % 4) == 0);
    const uint32_t magic = uint32_t(data[0]) | (uint32_t(data[1]) << 8) |
                           (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
    CHECK(magic == 0x07230203u);
}

static void check_msl(const unsigned char *data, size_t size, const char *stage_decl) {
    CHECK(size > 64);
    // SDL_gpu_metal.m passes code_size directly to NSString initWithBytes:length:encoding:NSUTF8StringEncoding,
    // so embedded MSL must contain no NUL bytes.
    for (size_t i = 0; i < size; ++i) CHECK(data[i] != 0);
    const std::string_view src(reinterpret_cast<const char *>(data), size);
    CHECK(src.find("#include <metal_stdlib>") != std::string_view::npos);
    CHECK(src.find("using namespace metal;") != std::string_view::npos);
    CHECK(src.find(stage_decl) != std::string_view::npos);
}

static void test_embedded_shader_blobs() {
    check_spirv(SPIRV_pica_vert, sizeof SPIRV_pica_vert);
    check_spirv(SPIRV_pica_frag, sizeof SPIRV_pica_frag);
    check_spirv(SPIRV_pica_wdepth_frag, sizeof SPIRV_pica_wdepth_frag);
    check_spirv(SPIRV_fullscreen_vert, sizeof SPIRV_fullscreen_vert);
    check_spirv(SPIRV_blit_lcd_frag, sizeof SPIRV_blit_lcd_frag);

    check_msl(MSL_pica_vert, sizeof MSL_pica_vert, "vertex main0_out main0(");
    check_msl(MSL_pica_frag, sizeof MSL_pica_frag, "fragment main0_out main0(");
    check_msl(MSL_pica_wdepth_frag, sizeof MSL_pica_wdepth_frag, "fragment main0_out main0(");
    check_msl(MSL_fullscreen_vert, sizeof MSL_fullscreen_vert, "vertex main0_out main0(");
    check_msl(MSL_blit_lcd_frag, sizeof MSL_blit_lcd_frag, "fragment main0_out main0(");

    // W-depth variant must emit [[depth(any)]], while regular pica_frag must keep Early-Z.
    const std::string_view frag(reinterpret_cast<const char *>(MSL_pica_frag), sizeof MSL_pica_frag);
    const std::string_view wdepth(reinterpret_cast<const char *>(MSL_pica_wdepth_frag), sizeof MSL_pica_wdepth_frag);
    CHECK(frag.find("[[depth(any)]]") == std::string_view::npos);
    CHECK(wdepth.find("[[depth(any)]]") != std::string_view::npos);
}

int main() {
    test_shader_backend_selection();
    test_embedded_shader_blobs();
    std::printf("test_gpu_shader_select: all checks passed\n");
    return 0;
}
