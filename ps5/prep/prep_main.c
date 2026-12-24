/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE) */
/* longshot-prep: the console's renderer (gpu/vk built as the PS5 builds it, __PROSPERO__) started with no window and no
   game, as a --prepare-shaders run starts it (host/rx_backend.c rx_prepare_shaders): it translates every shader of
   longshot_shaders.bin into cache/longshot_programs.zst.bin and builds the pipelines into the driver's cache, through the
   console's RADV built for this PC (VK_DRIVER_FILES). The two caches are then the console's to take.

   longshot-prep <title folder>   (the folder with longshot_shaders.bin, longshot_pipeline_states_shipped.bin, longshot_env.txt)

   What the renderer asks of the host here is answered as a start with no game answers it: no guest memory, no pads,
   no sound; the log to standard error. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct MkwVkRenderer MkwVkRenderer;
typedef struct MkwVkHost MkwVkHost;
const MkwVkRenderer *mkwvk_init(const MkwVkHost *h);
/* (the host table, filled by prep_host.cpp, which sees vk_api.h) */
const MkwVkHost *prep_host_table(void);
int prep_start(const MkwVkRenderer *r);

static char folder[4096];
const char *prep_folder(void) { return folder; }

static void load_env(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        if (!getenv(line)) setenv(line, eq + 1, 1);   /* (what the command line's environment says comes first) */
    }
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <title folder>\n", argv[0]);
        return 2;
    }
    if (!realpath(argv[1], folder)) {
        fprintf(stderr, "no folder %s\n", argv[1]);
        return 2;
    }
    if (chdir(folder)) return 2;
    char env[4200];
    snprintf(env, sizeof env, "%s/longshot_env.txt", folder);
    load_env(env);
    setenv("LONGSHOT_PREPARE_ONLY", "1", 1);
    {   /* (what the console plays with unless the env file says otherwise: host/hos_main.c's __PROSPERO__ defaults, the same
           list and the same rule) */
        static const char *const defaults[][2] = {
            {"RX_VK_TEX_MAX_DIM", "1024"}, {"RX_VK_TEX_SKIP_MB", "16"}, {"RX_VK_ASTC_BC_ALL", "1"},
            {"RX_VK_ASTC_BC_MB", "0"}, {"RX_VK_PACE", "1"}, {"RX_VK_FSR_FG", "0"}, {"RX_VK_NO_WARM", "1"},
            {"RX_VK_DESC_POOL_DIV", "8"}, {"RX_VK_PROGRAM_CACHE_ZSTD", "1"}, {"RX_VK_PRECOMPILE_COMPUTES", "learned"},
        };
        for (size_t i = 0; i < sizeof defaults / sizeof *defaults; i++) setenv(defaults[i][0], defaults[i][1], 0);
    }
    {   /* (the renderer's shader store, a copy of the program cache for other game folders on a PC: none of the console's.
           Kept out of the user's home: a folder of this run's own, removed by the caller) */
        static char home[4200];
        snprintf(home, sizeof home, "%s/.prep-home", folder);
        mkdir(home, 0777);
        setenv("HOME", home, 1);
        setenv("XDG_CACHE_HOME", home, 1);
    }
    if (!getenv("MESA_SHADER_CACHE_DIR")) {   /* (where the console keeps it: /app0/radv-shader-cache) */
        static char cache[4200];
        snprintf(cache, sizeof cache, "%s/radv-shader-cache", folder);
        mkdir(cache, 0777);
        setenv("MESA_SHADER_CACHE_DIR", cache, 1);
    }
    /* (as the console's RADV and its start set them: radv_ps5_platform.c, host/hos_main.c) */
    setenv("MESA_DISK_CACHE_DATABASE", "1", 0);
    setenv("MESA_SHADER_CACHE_MAX_SIZE", "10G", 0);
    const MkwVkRenderer *r = mkwvk_init(prep_host_table());
    if (!r) {
        fprintf(stderr, "prep: the renderer did not start (mkwvk_init)\n");
        return 3;
    }
    if (!prep_start(r)) {
        fprintf(stderr, "prep: no usable Vulkan here\n");
        return 3;
    }
    printf("@@done shaders\n");
    return 0;
}
