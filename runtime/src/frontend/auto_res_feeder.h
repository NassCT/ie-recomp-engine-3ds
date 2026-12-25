#pragma once
// Game-frame-gated feeder for pica::AutoResolution.
//
// High-refresh monitors (120/144/240 Hz) run SDL_RenderPresent 2x-4x more often than the 3DS
// guest produces frames (30/60 Hz). Feeding every host present tick into AutoResolution diluted
// average render work by 2.4x-4x with empty 0-work ticks. This helper advances AutoResolution
// only when a new guest frame actually completed while still capturing genuine GPU VBlank stalls.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "video/pica.h"
#include "video/res_auto.h"

#include <algorithm>
#include <cstdint>

namespace frontend {

struct AutoResolutionFeeder {
    uint64_t last_pica_serial = 0;
    int last_top_frames = 0;
    uint64_t pending_stall_ns = 0;
    bool judge_pictures = false; // the processor draws: each picture's own time counts too, not only the average

    void reset(uint64_t pica_serial, int top_frames) {
        last_pica_serial = pica_serial;
        last_top_frames = top_frames;
        pending_stall_ns = 0;
    }

    // Observes one host presentation tick and feeds `ar` only when a new guest frame arrived.
    // Returns true if `ar.scale()` changed.
    bool observe(pica::AutoResolution &ar, uint64_t now_ns, const pica::FrameTiming &ft, int cur_top_frames,
                 int fallback_scale, uint64_t pre_present_ns, uint64_t sdl_total_present_ns,
                 uint64_t present_elapsed_ns, uint64_t budget_ns, bool hw_vsync) {
        const bool has_pica = (ft.serial != last_pica_serial);
        const bool has_top = (cur_top_frames != last_top_frames);
        if (!has_pica && !has_top) {
            if (hw_vsync && budget_ns > 0 && present_elapsed_ns > budget_ns + budget_ns / 4) {
                pending_stall_ns = std::max(pending_stall_ns, present_elapsed_ns);
            }
            return false;
        }

        const uint64_t pictures = std::max<uint64_t>(1, ft.serial - last_pica_serial); // `ft` adds up their times
        last_pica_serial = ft.serial;
        last_top_frames = cur_top_frames;
        const uint64_t eff_elapsed = std::max(present_elapsed_ns, pending_stall_ns);
        pending_stall_ns = 0;

        uint64_t work_ns = 0;
        uint64_t scaled_ns = 0;
        bool drew_3d = false;
        int shown_scale = fallback_scale;
        if (has_pica) {
            pica::effective_auto_work_ns(ft.work_ns, ft.scaled_ns, ft.cmd_ns, pre_present_ns, sdl_total_present_ns,
                                         eff_elapsed, budget_ns, hw_vsync, work_ns, scaled_ns);
            drew_3d = ft.drew_3d;
            shown_scale = ft.scale;
        } else {
            work_ns = hw_vsync ? pre_present_ns : sdl_total_present_ns;
            if (hw_vsync && budget_ns > 0 && eff_elapsed > budget_ns + budget_ns / 4 && eff_elapsed > work_ns) {
                work_ns = eff_elapsed;
            }
            scaled_ns = 0;
            drew_3d = false;
        }
        return ar.frame(now_ns, work_ns, scaled_ns, drew_3d, shown_scale, budget_ns,
                        has_pica && judge_pictures ? ft.work_ns / pictures : 0,
                        has_pica && judge_pictures ? ft.scaled_ns / pictures : 0);
    }
};

} // namespace frontend
