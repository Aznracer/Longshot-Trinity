/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v2.0.0) Which Quality preset (gpu/vk/menu/preset_ps5.h) a PS5 Pro starts with, asked alike by the host, which sizes the game's picture (host/nn_applet.c), by the
   menu (gpu/vk/vk_menu.cpp menu_init).

   Until v2.0.0 Trinity came with a 1440p picture and the game's own upscaler; from it on with native 4K, no upscaler, HDR and Frame generation off, and the 1440p one is the preset
   beside it, with Frame generation. ps5_presets= in the options file says which list its quality_preset= is of: 1 the one of v1.5.0, PRESET_LIST this one. A player on what v1.5.0 came
   with, HDR and Frame generation off, goes on with what Trinity comes with now. One who had turned either on keeps the 1440p picture.

   Over Remote Play it is the same picture (since v2.0.1; v2.0.0 played it at 1440p there with the game's own upscaler): what is sent is 1080p at most, and each of its pixels is made of the four of
   native 4K under it and their neighbours (gpu/vk/shaders/fg_scale.comp).

   Plain C: tests/test_ps5_preset_start.py. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PRESET_LIST = 2, PRESET_SHIPPED = 1, PRESET_120 = 2 };
typedef struct {
    int list;                 /* ps5_presets=: 0 a file from before v1.5.0, or none */
    int preset, framegen, hdr;
} PresetStart;

static inline void preset_start_read(PresetStart *s, const char *path) {
    memset(s, 0, sizeof *s);
    FILE *f = path && *path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *const eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        int *const to = !strcmp(line, "ps5_presets") ? &s->list : !strcmp(line, "quality_preset") ? &s->preset : !strcmp(line, "frame_generation") ? &s->framegen
                        : !strcmp(line, "hdr") ? &s->hdr : NULL;
        if (to) *to = atoi(eq + 1);
    }
    fclose(f);
}
/* The preset a PS5 Pro starts with. lines: longshot_env.txt has lines of the menu's rows (env_menu.h env_menu_has_rows): a file from before v1.5.0 is then as the player left it. 0: Custom */
static inline int preset_start_number(const PresetStart *s, int lines) {
    if (s->list >= PRESET_LIST) return s->preset;
    if (s->list <= 0 && lines) return 0;
    const int plain = !s->framegen && !s->hdr;
    switch (s->list <= 0 ? 1 : s->preset) {
    case 1: return plain ? PRESET_SHIPPED : s->framegen == 1 ? PRESET_120 : 0;
    case 5: return plain ? PRESET_SHIPPED : 0;   /* (4K native, no AA: what Trinity comes with now) */
    case 2: case 3: case 4: return s->preset + 1;
    }
    return s->preset;
}
/* Whether the rows are the preset's and not the file's, the Output resolution among them: a first start, a file from before v1.5.0, and one on what v1.5.0 came with that moves on. *w, *h: that size */
static inline int preset_start_rows(const PresetStart *s, int lines, uint32_t *w, uint32_t *h) {
    const int plain = !s->framegen && !s->hdr;
    if (s->list <= 0 ? lines : !(s->list < PRESET_LIST && s->preset == 1 && plain)) return 0;
    *w = plain ? 3840 : 2560, *h = plain ? 2160 : 1440;
    return 1;
}
