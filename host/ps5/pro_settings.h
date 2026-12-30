/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.5.0) What a PS5 Pro plays with, in the game itself. Until v1.0.5 these were lines of longshot_env.txt, set at every start over the game's menu. The file has them
   all still, each behind a # now, to try another value: a line without the # goes over what is here (host/hos_main.c).

   The rows of the game's menu are not here: their defaults are the first of the console's Quality presets, gpu/vk/menu/preset_ps5.h. tests/test_ps5_pro_settings.py holds the two and the
   files in ps5/settings together. A base PS5 (platform_is_pro) has the builder's lines, as before. */
#pragma once

static const char *const pro_settings[][2] = {
    /* the picture sent to the TV, and its rate where the TV has it */
    {"HOS_PS5_DISPLAY", "3840x2160"}, {"HOS_PS5_HZ", "120"},
    /* frame generation, once it is on */
    {"RX_VK_FG_AUTO_ROOM_MB", "400"},
    /* a first start keeps the settings Trinity comes with: it chooses no upscaler and no resolution by itself */
    {"RX_VK_AUTO_PRESET", "0"},
    /* textures */
    {"RX_VK_TEX_MAX_DIM", "4096"}, {"RX_VK_TEX_SKIP_MB", "64"}, {"RX_VK_ASTC_BC_ALL", "1"},
    /* memory */
    {"HOS_PS5_RENDER_MB", "2560"}, {"HOS_PS5_RESERVE_MB", "1536"}, {"HOS_PS5_TEX_RESERVE_MB", "1000"}, {"RX_VK_TEX_GOV", "1"}, {"RX_VK_TEX_GOV_LOW_MB", "500"},
    {"RX_VK_TEX_GOV_HIGH_MB", "800"}, {"RX_VK_TEX_RESTORE_FALL_MB", "48"}, {"RX_VK_EVICT_MIN_UNUSED", "60"}, {"RX_VK_PIPE_AREAS", "12"},
    /* the rest */
    {"HOS_PS5_ZERO_FIRST", "1"}, {"RX_VK_COMPILE_SHADERS", "most"}, {"RX_VK_PIPE_WAIT_MS", "3"}, {"RX_VK_EXACT_STALE", "1"}, {"RX_VK_IMPORT_CHUNK_MB", "4"}, {"RX_VK_IMPORT_SPAN_MB", "16"},
    {"RX_VK_WB_MAX_KB", "1024"}, {"RX_VK_COMPUTE_AT_ONCE", "2"}, {"RX_VK_RENDER_CORE", "6"},
};
/* While Remote Play is connected, over those: its display is 1080p at most */
static const char *const pro_settings_remote[][2] = {
    {"HOS_PS5_DISPLAY", "1920x1080"},
};
