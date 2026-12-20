#pragma once
// Shader passes on the finished picture of a screen, as on the DS games ([video] post_aa and
// upscaler): FXAA or SMAA 1x smooth jagged edges at the screen's own size, and AMD FSR 1 (EASU,
// then RCAS) enlarges it straight to its size on the window in place of the screen filter. They
// run on SDL's GPU renderer (Vulkan, Metal) only; elsewhere, or when a shader does not start,
// the screen is drawn as before and the log says why once.
//
// The DS shaders read a 3D mask in alpha (only the 3D is filtered there). A 3DS screen is one
// finished picture, 2D and 3D together, so each screen is first copied with alpha 1: the
// passes then work on the whole picture.

#include <SDL3/SDL.h>

#include <string>

namespace post {

enum class Aa { Off, Fxaa, Smaa };

Aa aa_from_name(const std::string &name);  // "fxaa", "smaa", else Off
bool fsr_from_name(const std::string &name); // "fsr1"

class Passes {
public:
    Passes() = default;
    Passes(const Passes &) = delete;
    Passes &operator=(const Passes &) = delete;
    ~Passes();

    void set_renderer(SDL_Renderer *renderer); // releases what belonged to the previous one
    void configure(Aa aa, bool fsr);
    bool active() const { return aa_ != Aa::Off || fsr_; }
    bool fsr() const { return fsr_; }

    // Draws `src` (a part of `tex`, in texels) into `dst` (renderer units; `px_per_unit` output
    // pixels each) through the passes, with `mode` for the final enlargement when FSR 1 does
    // not run and `alpha` as the picture's opacity. `which` (0 top, 1 bottom) keeps each
    // screen's targets apart. False when nothing was drawn: draw the screen as usual then.
    bool draw(SDL_Texture *tex, const SDL_FRect &src, const SDL_FRect &dst, float px_per_unit, SDL_ScaleMode mode,
              float alpha, int which);

    void release();

private:
    struct Pass;
    SDL_Texture *opaque_copy(SDL_Texture *tex, const SDL_FRect &src, int which);
    SDL_Texture *anti_alias(SDL_Texture *in, int which);
    SDL_Texture *upscale(SDL_Texture *in, int out_w, int out_h, int which);

    SDL_Renderer *renderer_ = nullptr;
    Aa aa_ = Aa::Off;
    bool fsr_ = false;
    Pass *passes_ = nullptr; // fxaa, smaa edges, weights, blend x2, easu, rcas
    SDL_Texture *opaque_[2] = {};
    SDL_Texture *aa_out_[2] = {};
    SDL_Texture *edges_[2] = {};
    SDL_Texture *weights_[2] = {};
    SDL_Texture *easu_out_[2] = {};
    SDL_Texture *rcas_out_[2] = {};
    SDL_Texture *area_tex_ = nullptr;
    SDL_Texture *search_tex_ = nullptr;
    SDL_GPUSampler *sampler_linear_ = nullptr;
    SDL_GPUSampler *sampler_point_ = nullptr;
    bool tables_broken_ = false;
    bool blend_broken_ = false;
};

} // namespace post
