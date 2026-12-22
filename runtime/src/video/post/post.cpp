// Shader passes on the finished picture of a screen (post.h), as the DS engine runs them
// (its host.cpp): SDL_GPURenderState fragment shaders drawn over SDL_RenderTexture.
#include "post.h"

#include "a11y_shaders.h"
#include "shader_select.h"
#include "shaders_embedded.h"

#include "log.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace post {

namespace {

constexpr float kRcasSharpness = 0.87f; // as on the DS games

int max_texture_size(SDL_Renderer *r) {
    if (!r) return 4096;
    const int m = int(SDL_GetNumberProperty(SDL_GetRendererProperties(r), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 8192));
    return std::max(m, 256);
}

SDL_GPUTexture *gpu_handle(SDL_Texture *tex) {
    return static_cast<SDL_GPUTexture *>(
        SDL_GetPointerProperty(SDL_GetTextureProperties(tex), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
}

// Makes `tex` a w x h render target; true when it is ready.
bool ensure_target(SDL_Renderer *r, SDL_Texture *&tex, int w, int h) {
    if (w <= 0 || h <= 0 || w > max_texture_size(r) || h > max_texture_size(r)) return false;
    float cw = 0, ch = 0;
    if (tex) SDL_GetTextureSize(tex, &cw, &ch);
    if (tex && int(cw) == w && int(ch) == h) return true;
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    return tex != nullptr;
}

void destroy(SDL_Texture *&tex) {
    if (tex) SDL_DestroyTexture(tex);
    tex = nullptr;
}

// An RGBA texture from a table with `channels` bytes per texel.
SDL_Texture *table_texture(SDL_Renderer *r, const unsigned char *data, int w, int h, int channels) {
    std::vector<uint8_t> rgba(size_t(w) * size_t(h) * 4, 0);
    for (size_t i = 0; i < size_t(w) * size_t(h); i++)
        for (int c = 0; c < channels; c++) rgba[i * 4 + size_t(c)] = data[i * size_t(channels) + size_t(c)];
    SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) SDL_UpdateTexture(t, nullptr, rgba.data(), w * 4);
    return t;
}

} // namespace

struct Passes::Pass {
    const EmbeddedShader *code;
    const char *setting; // the .ini key, for the log
    const char *label;
    int samplers = 1;    // t0 = the texture drawn; t1.. = textures bound to the render state
    SDL_GPUShader *shader = nullptr;
    SDL_GPURenderState *state = nullptr;
    SDL_GPUTextureSamplerBinding extra[2] = {};
    bool broken = false; // logged once; the pass stays off
};

enum PassId {
    kFxaa, kSmaaEdges, kSmaaWeights, kSmaaBlendTop, kSmaaBlendBottom, kEasu, kRcas,
    kA11yLumaTop, kA11yLumaBottom, kA11yColorTop, kA11yColorBottom, kPassCount
};

constexpr float kFlashStep = 0.06f; // a11y::FlashLimiter's max_step

Aa aa_from_name(const std::string &name) {
    if (name == "fxaa") return Aa::Fxaa;
    if (name == "smaa") return Aa::Smaa;
    return Aa::Off;
}

bool fsr_from_name(const std::string &name) { return name == "fsr1"; }

void Passes::configure_accessibility(const float *matrix, bool limit_flashes) {
    static constexpr float kId[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float *m = matrix ? matrix : kId;
    bool identity = true;
    for (int i = 0; i < 9; i++) identity = identity && m[i] == kId[i];
    if (limit_flashes && !flashes_) restart_[0] = restart_[1] = true;
    std::copy(m, m + 9, matrix_);
    colour_on_ = !identity;
    flashes_ = limit_flashes;
}

bool Passes::gpu_ready() const { return renderer_ && SDL_GetGPURendererDevice(renderer_); }

Passes::~Passes() { release(); }

void Passes::set_renderer(SDL_Renderer *renderer) {
    if (renderer == renderer_) return;
    release();
    renderer_ = renderer;
}

void Passes::configure(Aa aa, bool fsr) {
    if (aa != aa_ || fsr != fsr_)
        LOG("video: post_aa %s, upscaler %s", aa == Aa::Fxaa ? "fxaa" : aa == Aa::Smaa ? "smaa" : "off", fsr ? "fsr1" : "off");
    aa_ = aa;
    fsr_ = fsr;
}

void Passes::release() {
    SDL_GPUDevice *device = renderer_ ? SDL_GetGPURendererDevice(renderer_) : nullptr;
    if (passes_) {
        for (int i = 0; i < kPassCount; i++) {
            Pass &p = passes_[i];
            if (p.state) SDL_DestroyGPURenderState(p.state);
            if (p.shader && device) SDL_ReleaseGPUShader(device, p.shader);
        }
        delete[] passes_;
        passes_ = nullptr;
    }
    for (SDL_Texture **set : {opaque_, aa_out_, edges_, weights_, easu_out_, rcas_out_, state_, state_next_, a11y_out_})
        for (int i = 0; i < 2; i++) destroy(set[i]);
    destroy(area_tex_);
    destroy(search_tex_);
    if (device) {
        if (sampler_linear_) SDL_ReleaseGPUSampler(device, sampler_linear_);
        if (sampler_point_) SDL_ReleaseGPUSampler(device, sampler_point_);
        if (sampler_state_) SDL_ReleaseGPUSampler(device, sampler_state_);
    }
    sampler_linear_ = sampler_point_ = sampler_state_ = nullptr;
    tables_broken_ = false;
    restart_[0] = restart_[1] = true;
    serial_[0] = serial_[1] = ~0ull;
}

namespace {

bool shader_code(SDL_GPUDevice *device, const EmbeddedShader &code, SDL_GPUShaderCreateInfo &info) {
    const SDL_GPUShaderFormat accepted = SDL_GetGPUShaderFormats(device);
    SelectedShader picked;
    if (!select_embedded_shader((accepted & SDL_GPU_SHADERFORMAT_SPIRV) != 0, (accepted & SDL_GPU_SHADERFORMAT_DXIL) != 0,
                                (accepted & SDL_GPU_SHADERFORMAT_MSL) != 0, code, picked))
        return false;
    info.code = picked.code;
    info.code_size = picked.code_size;
    info.entrypoint = picked.entrypoint;
    info.format = picked.format == ShaderBackendFormat::Spirv  ? SDL_GPU_SHADERFORMAT_SPIRV
                  : picked.format == ShaderBackendFormat::Dxil ? SDL_GPU_SHADERFORMAT_DXIL
                                                               : SDL_GPU_SHADERFORMAT_MSL;
    return true;
}

// The render state of a pass, ready to draw with; `extra` are the textures it samples besides
// the one drawn (t1 and up). Null when the pass cannot run (logged once).
template <class P>
SDL_GPURenderState *ready(SDL_Renderer *r, P &pass, const SDL_GPUTextureSamplerBinding *extra = nullptr) {
    const int extras = pass.samplers - 1;
    if (pass.state) {
        bool same = true;
        for (int i = 0; same && i < extras; i++)
            same = pass.extra[i].texture == extra[i].texture && pass.extra[i].sampler == extra[i].sampler;
        if (same) return pass.state;
        SDL_DestroyGPURenderState(pass.state);
        pass.state = nullptr;
    }
    SDL_GPURenderStateCreateInfo create = {};
    create.num_sampler_bindings = extras;
    create.sampler_bindings = extra;
    if (!pass.shader) {
        if (pass.broken) return nullptr;
        pass.broken = true; // until it works
        SDL_GPUDevice *device = SDL_GetGPURendererDevice(r);
        if (!device) {
            LOG("video: %s needs the GPU renderer (api = auto, vulkan or metal); off", pass.setting);
            return nullptr;
        }
        SDL_GPUShaderCreateInfo info = {};
        if (!shader_code(device, *pass.code, info)) {
            LOG("video: %s: no %s shader for this graphics API; off", pass.setting, pass.label);
            return nullptr;
        }
        info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.num_samplers = Uint32(pass.samplers);
        info.num_uniform_buffers = 1;
        pass.shader = SDL_CreateGPUShader(device, &info);
        if (!pass.shader) {
            LOG("video: %s: the %s shader did not start (%s); off", pass.setting, pass.label, SDL_GetError());
            return nullptr;
        }
        pass.broken = false;
        LOG("video: %s: %s ready", pass.setting, pass.label);
    }
    create.fragment_shader = pass.shader;
    pass.state = SDL_CreateGPURenderState(r, &create);
    if (pass.state) std::copy(extra, extra + extras, pass.extra);
    return pass.state;
}

// Draws `src` through `state` into `dst` (a w x h target).
bool apply(SDL_Renderer *r, SDL_GPURenderState *state, SDL_Texture *src, SDL_Texture *&dst, int w, int h,
           const float *uniforms, size_t bytes, bool clear_first = false) {
    if (!state || !src || !ensure_target(r, dst, w, h)) return false;
    SDL_SetGPURenderStateFragmentUniforms(state, 0, uniforms, Uint32(bytes));
    SDL_Texture *old_target = SDL_GetRenderTarget(r);
    SDL_ScaleMode old_mode = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(src, &old_mode);
    SDL_SetRenderTarget(r, dst);
    if (clear_first) {
        SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
        SDL_RenderClear(r);
    }
    SDL_SetTextureScaleMode(src, SDL_SCALEMODE_LINEAR);
    SDL_SetGPURenderState(r, state);
    SDL_RenderTexture(r, src, nullptr, nullptr);
    SDL_SetGPURenderState(r, nullptr);
    SDL_SetTextureScaleMode(src, old_mode);
    SDL_SetRenderTarget(r, old_target);
    return true;
}

} // namespace

SDL_Texture *Passes::opaque_copy(SDL_Texture *tex, const SDL_FRect &src, int which) {
    const int w = int(std::lround(src.w)), h = int(std::lround(src.h));
    if (!ensure_target(renderer_, opaque_[which], w, h)) return nullptr;
    // the colour of the screen, alpha left at the 1 the target is cleared to
    static const SDL_BlendMode keep_alpha =
        SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD,
                                   SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    SDL_BlendMode old_blend = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(tex, &old_blend);
    SDL_ScaleMode old_mode = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(tex, &old_mode);
    float old_alpha = 1.0f;
    SDL_GetTextureAlphaModFloat(tex, &old_alpha);
    if (!SDL_SetTextureBlendMode(tex, keep_alpha)) {
        if (!blend_broken_) LOG("video: post_aa: this renderer keeps the screen's alpha (%s)", SDL_GetError());
        blend_broken_ = true;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
    }
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureAlphaModFloat(tex, 1.0f);
    SDL_Texture *old_target = SDL_GetRenderTarget(renderer_);
    SDL_SetRenderTarget(renderer_, opaque_[which]);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_RenderTexture(renderer_, tex, &src, nullptr);
    SDL_SetRenderTarget(renderer_, old_target);
    SDL_SetTextureBlendMode(tex, old_blend);
    SDL_SetTextureScaleMode(tex, old_mode);
    SDL_SetTextureAlphaModFloat(tex, old_alpha);
    return opaque_[which];
}

SDL_Texture *Passes::anti_alias(SDL_Texture *in, int which) {
    float fw = 0, fh = 0;
    SDL_GetTextureSize(in, &fw, &fh);
    const int w = int(fw), h = int(fh);
    if (w <= 0 || h <= 0) return in;
    const float metrics[4] = {1 / fw, 1 / fh, fw, fh};
    if (aa_ == Aa::Fxaa) {
        SDL_GPURenderState *st = ready(renderer_, passes_[kFxaa]);
        return apply(renderer_, st, in, aa_out_[which], w, h, metrics, sizeof metrics) ? aa_out_[which] : in;
    }
    // SMAA 1x: edges, blend weights (with SMAA's two lookup tables), then the blend
    if (!area_tex_ && !tables_broken_) {
        tables_broken_ = true;
        SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer_);
        if (device) {
            area_tex_ = table_texture(renderer_, kSmaaAreaTex, kSmaaAreaTexWidth, kSmaaAreaTexHeight, 2);
            search_tex_ = table_texture(renderer_, kSmaaSearchTex, kSmaaSearchTexWidth, kSmaaSearchTexHeight, 1);
            SDL_GPUSamplerCreateInfo sampler = {};
            sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w =
                SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
            sampler_linear_ = SDL_CreateGPUSampler(device, &sampler);
            sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
            sampler_point_ = SDL_CreateGPUSampler(device, &sampler);
            tables_broken_ = !(area_tex_ && search_tex_ && sampler_linear_ && sampler_point_ && gpu_handle(area_tex_) &&
                               gpu_handle(search_tex_));
        }
        if (tables_broken_) LOG("video: post_aa: the smaa lookup tables did not start; off");
    }
    if (tables_broken_) return in;
    const SDL_GPUTextureSamplerBinding tables[2] = {{gpu_handle(area_tex_), sampler_linear_},
                                                    {gpu_handle(search_tex_), sampler_point_}};
    SDL_GPURenderState *edges = ready(renderer_, passes_[kSmaaEdges]);
    SDL_GPURenderState *weights = ready(renderer_, passes_[kSmaaWeights], tables);
    if (!apply(renderer_, edges, in, edges_[which], w, h, metrics, sizeof metrics, true) ||
        !apply(renderer_, weights, edges_[which], weights_[which], w, h, metrics, sizeof metrics))
        return in;
    const SDL_GPUTextureSamplerBinding weight_binding = {gpu_handle(weights_[which]), sampler_linear_};
    if (!weight_binding.texture) return in;
    SDL_GPURenderState *mix = ready(renderer_, passes_[which == 0 ? kSmaaBlendTop : kSmaaBlendBottom], &weight_binding);
    return apply(renderer_, mix, in, aa_out_[which], w, h, metrics, sizeof metrics) ? aa_out_[which] : in;
}

SDL_Texture *Passes::upscale(SDL_Texture *in, int ow, int oh, int which) {
    float sw = 0, sh = 0;
    SDL_GetTextureSize(in, &sw, &sh);
    if (sw <= 0 || sh <= 0 || ow <= int(sw) || oh <= int(sh)) return nullptr; // FSR 1 only enlarges
    SDL_GPURenderState *easu = ready(renderer_, passes_[kEasu]);
    SDL_GPURenderState *rcas = ready(renderer_, passes_[kRcas]);
    const float easu_args[8] = {sw, sh, 1 / sw, 1 / sh, float(ow), float(oh), 1.0f / float(ow), 1.0f / float(oh)};
    const float rcas_args[8] = {float(ow), float(oh), 1.0f / float(ow), 1.0f / float(oh), kRcasSharpness, 0, 0, 0};
    if (!apply(renderer_, easu, in, easu_out_[which], ow, oh, easu_args, sizeof easu_args) ||
        !apply(renderer_, rcas, easu_out_[which], rcas_out_[which], ow, oh, rcas_args, sizeof rcas_args))
        return nullptr;
    return rcas_out_[which];
}

SDL_Texture *Passes::accessibility(SDL_Texture *in, int which, uint64_t serial) {
    if (!sampler_state_) {
        SDL_GPUDevice *device = SDL_GetGPURendererDevice(renderer_);
        SDL_GPUSamplerCreateInfo sampler = {};
        sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
        if (device) sampler_state_ = SDL_CreateGPUSampler(device, &sampler);
        if (!sampler_state_) {
            static bool told = false;
            if (!told) LOG("video: accessibility: no sampler for the flash limiter (%s); off", SDL_GetError());
            told = true;
            return in;
        }
    }
    const bool fresh_state = !state_[which];
    if (!ensure_target(renderer_, state_[which], 1, 1) || !ensure_target(renderer_, state_next_[which], 1, 1)) return in;
    if (fresh_state) { // alpha 0: no brightness shown yet
        SDL_Texture *old_target = SDL_GetRenderTarget(renderer_);
        SDL_SetRenderTarget(renderer_, state_[which]);
        SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0);
        SDL_RenderClear(renderer_);
        SDL_SetRenderTarget(renderer_, old_target);
    }
    const SDL_GPUTextureSamplerBinding state = {gpu_handle(state_[which]), sampler_state_};
    if (!state.texture) return in;
    if (flashes_ && (serial == 0 || serial != serial_[which])) {
        serial_[which] = serial;
        SDL_GPURenderState *luma = ready(renderer_, passes_[which == 0 ? kA11yLumaTop : kA11yLumaBottom], &state);
        const float args[4] = {kFlashStep, restart_[which] ? 1.0f : 0.0f, 0, 0};
        if (apply(renderer_, luma, in, state_next_[which], 1, 1, args, sizeof args)) {
            restart_[which] = false;
            SDL_Texture *old_target = SDL_GetRenderTarget(renderer_);
            SDL_SetRenderTarget(renderer_, state_[which]);
            SDL_SetTextureScaleMode(state_next_[which], SDL_SCALEMODE_NEAREST);
            SDL_RenderTexture(renderer_, state_next_[which], nullptr, nullptr);
            SDL_SetRenderTarget(renderer_, old_target);
        }
    }
    float w = 0, h = 0;
    SDL_GetTextureSize(in, &w, &h);
    const float args[16] = {matrix_[0], matrix_[1], matrix_[2], 0, matrix_[3], matrix_[4], matrix_[5], 0,
                            matrix_[6], matrix_[7], matrix_[8], 0, colour_on_ ? 1.0f : 0.0f, flashes_ ? 1.0f : 0.0f, 0, 0};
    SDL_GPURenderState *colour = ready(renderer_, passes_[which == 0 ? kA11yColorTop : kA11yColorBottom], &state);
    return apply(renderer_, colour, in, a11y_out_[which], int(w), int(h), args, sizeof args) ? a11y_out_[which] : in;
}

bool Passes::draw(SDL_Texture *tex, const SDL_FRect &src, const SDL_FRect &dst, float px_per_unit, SDL_ScaleMode mode,
                  float alpha, int which, uint64_t serial) {
    if (!active() || !renderer_ || !tex || which < 0 || which > 1 || dst.w <= 0 || dst.h <= 0 || src.w < 1 || src.h < 1)
        return false;
    if (!SDL_GetGPURendererDevice(renderer_)) {
        static bool told = false;
        if (!told && (aa_ != Aa::Off || fsr_))
            LOG("video: post_aa and upscaler need the GPU renderer (api = auto, vulkan or metal); off");
        told = told || aa_ != Aa::Off || fsr_;
        return false;
    }
    if (!passes_) {
        passes_ = new Pass[kPassCount]{
            {&kFxaaShader, "post_aa", "fxaa"},
            {&kSmaaEdgesShader, "post_aa", "smaa (edges)"},
            {&kSmaaWeightsShader, "post_aa", "smaa (weights)", 3},
            {&kSmaaBlendShader, "post_aa", "smaa (blend)", 2},
            {&kSmaaBlendShader, "post_aa", "smaa (blend)", 2},
            {&kEasuShader, "upscaler", "fsr1 (easu)"},
            {&kRcasShader, "upscaler", "fsr1 (rcas)"},
            {&kA11yLumaShader, "reduce_flashes", "flash limiter", 2},
            {&kA11yLumaShader, "reduce_flashes", "flash limiter", 2},
            {&kA11yColorShader, "accessibility", "colour filter", 2},
            {&kA11yColorShader, "accessibility", "colour filter", 2},
        };
    }
    SDL_Texture *pic = opaque_copy(tex, src, which);
    if (!pic) return false;
    if (accessibility_active()) pic = accessibility(pic, which, serial);
    if (aa_ != Aa::Off) pic = anti_alias(pic, which);
    SDL_Texture *out = pic;
    SDL_ScaleMode out_mode = mode;
    if (fsr_) {
        const int ow = int(std::lround(dst.w * px_per_unit)), oh = int(std::lround(dst.h * px_per_unit));
        if (SDL_Texture *up = upscale(pic, ow, oh, which)) {
            out = up;
            out_mode = SDL_SCALEMODE_NEAREST; // drawn pixel for pixel
        }
    }
    SDL_SetTextureScaleMode(out, out_mode);
    SDL_SetTextureBlendMode(out, alpha < 1.0f ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetTextureAlphaModFloat(out, alpha);
    SDL_RenderTexture(renderer_, out, nullptr, &dst);
    return true;
}

} // namespace post
