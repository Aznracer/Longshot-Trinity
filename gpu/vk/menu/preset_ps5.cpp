// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.5.0) A console preset's rows set (menu/preset_ps5.h); vk_menu.cpp set_row chooses between these and the PC's apply_preset, whose tiers Auto still uses. The
// Output resolution is set there too (preset_output). The console alone.
#ifdef __PROSPERO__
#include "menu_module.h"

#include "menu/preset_ps5.h"
#include "upscaler_rows.h"
#include "vk_menu.h"

namespace mkwvk {
bool apply_console_preset(int p) {
    const ps5_preset::Rows* const c = ps5_preset::rows_of(p);
    if (!c) return false;
    env_release(&opts.dlss);
    static_assert(ps5_preset::rows_of(ps5_preset::kFirst)->upscaler == upscaler_rows::OFF && !upscaler_rows::GAME);
    opts.dlss = c->upscaler, opts.upscaler_auto = 0;   // (before the resolution: that row's stops are the Upscaler's)
    opts.resolution = upscaler_rows::snap_render(upscaler(), c->resolution ? c->resolution : 1), opts.upscale = c->upscale, opts.sharpness = c->sharpness;
    opts.anisotropy = c->anisotropy, opts.grass_distance = c->grass, opts.shadow_res = c->shadow;
    opts.fps_cap = 0, opts.pace = 1, opts.realtime = 1, opts.handheld = 0, opts.mode_auto = !c->resolution;
    for (const int* v : {&opts.resolution, &opts.upscale, &opts.sharpness, &opts.anisotropy, &opts.grass_distance, &opts.fps_cap, &opts.pace, &opts.realtime, &opts.handheld})
        env_release(v);   // (the preset's from now on, over longshot_env.txt's lines)
    if (c->framegen >= 0) opts.framegen = c->framegen, env_release(&opts.framegen);
    if (c->hdr >= 0) opts.hdr = c->hdr, env_release(&opts.hdr);   // (vk_menu.cpp set_row: the swapchain made again, as for the row)
    opts.budget = 0;   // (no memory tier of a PC's)
    return true;
}
} // namespace mkwvk
#endif
