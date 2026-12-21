// Standalone Release-active unit tests for SDL_GPU SPIR-V / Metal MSL shader selection
// and embedded shader payload integrity (Decision 0013 / Q3=A).

#include "video/gpu/blend_const.h"
#include "video/gpu/shader_select.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>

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
    check_spirv(SPIRV_pica_opaque_frag, sizeof SPIRV_pica_opaque_frag);
    check_spirv(SPIRV_pica_wdepth_frag, sizeof SPIRV_pica_wdepth_frag);
    check_spirv(SPIRV_fullscreen_vert, sizeof SPIRV_fullscreen_vert);
    check_spirv(SPIRV_blit_lcd_frag, sizeof SPIRV_blit_lcd_frag);

    check_msl(MSL_pica_vert, sizeof MSL_pica_vert, "vertex main0_out main0(");
    check_msl(MSL_pica_frag, sizeof MSL_pica_frag, "fragment main0_out main0(");
    check_msl(MSL_pica_opaque_frag, sizeof MSL_pica_opaque_frag, "fragment main0_out main0(");
    check_msl(MSL_pica_wdepth_frag, sizeof MSL_pica_wdepth_frag, "fragment main0_out main0(");
    check_msl(MSL_fullscreen_vert, sizeof MSL_fullscreen_vert, "vertex main0_out main0(");
    check_msl(MSL_blit_lcd_frag, sizeof MSL_blit_lcd_frag, "fragment main0_out main0(");

    // W-depth variant must emit [[depth(any)]]; opaque variant must enable [[early_fragment_tests]]
    // with no discard_fragment(); alpha-test variant keeps discard_fragment() without [[depth(any)]].
    const std::string_view frag(reinterpret_cast<const char *>(MSL_pica_frag), sizeof MSL_pica_frag);
    const std::string_view opaque(reinterpret_cast<const char *>(MSL_pica_opaque_frag), sizeof MSL_pica_opaque_frag);
    const std::string_view wdepth(reinterpret_cast<const char *>(MSL_pica_wdepth_frag), sizeof MSL_pica_wdepth_frag);
    CHECK(frag.find("[[depth(any)]]") == std::string_view::npos);
    CHECK(frag.find("discard_fragment();") != std::string_view::npos);
    CHECK(frag.find("early_fragment_tests") == std::string_view::npos);

    CHECK(opaque.find("[[depth(any)]]") == std::string_view::npos);
    CHECK(opaque.find("discard_fragment();") == std::string_view::npos);
    CHECK(opaque.find("early_fragment_tests") != std::string_view::npos);

    CHECK(wdepth.find("[[depth(any)]]") != std::string_view::npos);
    CHECK(wdepth.find("early_fragment_tests") == std::string_view::npos);
}

static void test_early_z_variant_selection() {
    using namespace pica::gpu;

    auto reg = [](bool enable, uint32_t func, uint32_t ref) -> uint32_t {
        return (enable ? 1u : 0u) | ((func & 7u) << 4) | ((ref & 0xFFu) << 8);
    };

    // Disabled alpha test never discards regardless of func/ref.
    for (uint32_t f = 0; f < 8; ++f) {
        CHECK(!alpha_test_can_discard(reg(false, f, 0)));
        CHECK(!alpha_test_can_discard(reg(false, f, 128)));
        CHECK(!alpha_test_can_discard(reg(false, f, 255)));
        CHECK(select_pica_frag_variant(false, reg(false, f, 128)) == PicaFragVariant::OpaqueEarlyZ);
        CHECK(select_pica_frag_variant(true, reg(false, f, 128)) == PicaFragVariant::WDepth);
    }

    // Enabled ALWAYS (1), GEQUAL 0 (7, 0), LEQUAL 255 (5, 255) never discard -> OpaqueEarlyZ.
    CHECK(!alpha_test_can_discard(reg(true, 1, 0)));
    CHECK(!alpha_test_can_discard(reg(true, 1, 255)));
    CHECK(!alpha_test_can_discard(reg(true, 7, 0)));
    CHECK(!alpha_test_can_discard(reg(true, 5, 255)));
    CHECK(select_pica_frag_variant(false, reg(true, 1, 128)) == PicaFragVariant::OpaqueEarlyZ);
    CHECK(select_pica_frag_variant(false, reg(true, 7, 0)) == PicaFragVariant::OpaqueEarlyZ);
    CHECK(select_pica_frag_variant(false, reg(true, 5, 255)) == PicaFragVariant::OpaqueEarlyZ);

    // Discarding combinations must route to AlphaTest (or WDepth when w-buffer is active).
    for (uint32_t r : {reg(true, 0, 0), reg(true, 2, 128), reg(true, 3, 0), reg(true, 4, 255),
                       reg(true, 5, 254), reg(true, 6, 0), reg(true, 7, 1)}) {
        CHECK(alpha_test_can_discard(r));
        CHECK(select_pica_frag_variant(false, r) == PicaFragVariant::AlphaTest);
        CHECK(select_pica_frag_variant(true, r) == PicaFragVariant::WDepth);
    }
}

static void test_pipeline_key_pod_and_hash() {
    using namespace pica::gpu;

    PipelineKey a{};
    a.blend_cfg = 0x12345678u;
    a.blend = 1;
    a.color_mask = 0xFu;
    a.depth_test = 1;
    a.depth_func = 5;
    a.depth_write = 1;
    a.stencil = 1;
    a.stencil_func = 2;
    a.stencil_fail = 1;
    a.stencil_zfail = 2;
    a.stencil_zpass = 3;
    a.stencil_read = 0xAAu;
    a.stencil_write = 0x55u;
    a.has_depth = 1;
    a.frag_variant = static_cast<uint8_t>(PicaFragVariant::OpaqueEarlyZ);

    // Different explicit pad bytes must still compare equal and produce identical hashes.
    PipelineKey b = a;
    b.pad[0] = 0xDEu;
    b.pad[1] = 0xADu;
    CHECK(a == b);
    PipelineKeyHash hasher;
    CHECK(hasher(a) == hasher(b));

    // Mutating frag_variant (or any active field) must distinguish keys cleanly in an unordered_map.
    PipelineKey c = a;
    c.frag_variant = static_cast<uint8_t>(PicaFragVariant::AlphaTest);
    PipelineKey d = a;
    d.frag_variant = static_cast<uint8_t>(PicaFragVariant::WDepth);
    CHECK(!(a == c) && !(a == d) && !(c == d));

    std::unordered_map<PipelineKey, int, PipelineKeyHash> map;
    map[a] = 10;
    map[c] = 20;
    map[d] = 30;
    CHECK(map.size() == 3);
    CHECK(map[b] == 10);
    CHECK(map[c] == 20);
    CHECK(map[d] == 30);
}

// CONSTANT_ALPHA blend factors are drawn with SDL_GPU's CONSTANT_COLOR: the constant's alpha must be
// in its RGB, or IE3's fades (BLEND_COLOR = 0x??000000, src * CONSTANT_ALPHA + dst) draw nothing.
static void test_blend_constant_alpha() {
    using namespace pica::gpu;
    // IE3's logo and movie quads: src color * CONSTANT_ALPHA (12) + dst * ONE (1), alpha the same
    const uint32_t ie3 = 0x1C1C0000u;
    BlendConstant c = blend_constant(ie3, 0xFF000000u);
    CHECK(c.r == 1.0f && c.g == 1.0f && c.b == 1.0f && c.a == 1.0f);
    c = blend_constant(ie3, 0x80000000u); // half-way through a fade
    CHECK(c.r == c.a && c.g == c.a && c.b == c.a && c.a > 0.5f && c.a < 0.51f);
    // ONE_MINUS_CONSTANT_ALPHA (13) as the destination factor too
    c = blend_constant(0x0D0D0000u | (1u << 16) | (1u << 24), 0x40102030u);
    CHECK(c.r == c.a && c.g == c.a && c.b == c.a);
    // CONSTANT_COLOR (10) keeps the constant's own RGB
    c = blend_constant(0x1A1A0000u, 0xFF336699u);
    CHECK(c.r == float(0x99) / 255.0f && c.g == float(0x66) / 255.0f && c.b == float(0x33) / 255.0f && c.a == 1.0f);
    // both kinds on the color channels cannot be drawn exactly: the RGB is kept
    c = blend_constant(0x00000000u | (12u << 16) | (11u << 20), 0x80336699u);
    CHECK(c.r == float(0x99) / 255.0f);
    // ordinary alpha blending (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) leaves the constant alone
    c = blend_constant(0x76760000u, 0x11223344u);
    CHECK(c.r == float(0x44) / 255.0f && c.a == float(0x11) / 255.0f);
}

int main() {
    test_shader_backend_selection();
    test_embedded_shader_blobs();
    test_early_z_variant_selection();
    test_pipeline_key_pod_and_hash();
    test_blend_constant_alpha();
    std::printf("test_gpu_shader_select: all checks passed\n");
    return 0;
}
