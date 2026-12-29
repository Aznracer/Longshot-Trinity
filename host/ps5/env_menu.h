/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.5.0) A row changed in the game's menu goes over the line longshot_env.txt has for it, from then on.

   The file's lines were set at every start, over what the player had chosen in the menu: the output resolution, the sharpness, the scaling filter, the frame rate cap, the texture
   filtering and the grass distance went back to the file's each time, and the only way to change them was to edit the file (a player's report, December 28, 2026). The menu writes the
   lines it went over into longshot_env_menu.txt beside it, NAME=<the file's value then>, and a line that still says that is left out. One edited since is the newer choice: it counts
   again. Deleting longshot_env_menu.txt gives the whole file its say back.

   Plain C: tests/test_ps5_env_menu.py. */
#pragma once
#include <stdio.h>
#include <string.h>

#define ENV_MENU_FILE "longshot_env_menu.txt"
enum { ENV_MENU_MOST = 32 };
typedef struct {
    int n;
    struct { char name[64], value[64]; } line[ENV_MENU_MOST];
} EnvMenu;

static inline void env_menu_read(EnvMenu *m, const char *path) {
    char text[256];
    m->n = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (m->n < ENV_MENU_MOST && fgets(text, sizeof text, f)) {
        text[strcspn(text, "\r\n")] = 0;
        char *const eq = strchr(text, '=');
        if (text[0] == '#' || !eq || eq == text || (size_t)(eq - text) >= sizeof m->line[0].name || strlen(eq + 1) >= sizeof m->line[0].value) continue;
        *eq = 0;
        strcpy(m->line[m->n].name, text), strcpy(m->line[m->n].value, eq + 1);
        m->n++;
    }
    fclose(f);
}
/* Whether the menu went over this line: the one the file has now is the one it had then */
static inline int env_menu_over(const EnvMenu *m, const char *name, const char *value) {
    for (int i = 0; i < m->n; i++)
        if (!strcmp(m->line[i].name, name) && !strcmp(m->line[i].value, value)) return 1;
    return 0;
}
/* The menu goes over NAME=value: 1 when that is new (one line a name and value: the file for Remote Play may have another value) */
static inline int env_menu_take(EnvMenu *m, const char *name, const char *value) {
    if (env_menu_over(m, name, value) || strlen(name) >= sizeof m->line[0].name || strlen(value) >= sizeof m->line[0].value || strpbrk(value, "\r\n")) return 0;
    if (m->n == ENV_MENU_MOST) memmove(m->line, m->line + 1, sizeof m->line[0] * (ENV_MENU_MOST - 1)), m->n--;
    strcpy(m->line[m->n].name, name), strcpy(m->line[m->n].value, value);
    m->n++;
    return 1;
}
/* Whether longshot_env.txt still has lines of the menu's rows, as every PS5 Pro build's had until v1.0.5: the rows without a line are then as the player left them. Without any (the
   file of v1.5.0, or none), an options file from before has the rows' old values, which nothing ever showed: they start from what Trinity comes with (gpu/vk/vk_menu.cpp menu_init,
   host/nn_applet.c) */
static inline int env_menu_has_rows(const char *(*value_of)(const char *)) {
    static const char *const rows[] = {"HOS_OUTPUT_RES", "HOS_DYNRES", "RX_VK_UPSCALE", "RX_VK_SHARPNESS", "HOS_FPS_MAX", "RX_VK_ANISO", "RX_VK_GRASS_DISTANCE"};
    for (int i = 0; i < (int)(sizeof rows / sizeof *rows); i++)
        if (value_of(rows[i])) return 1;
    return 0;
}
/* The menu's rows whose value the file's line names in its own units: the row's value, -9 for a number the row does not have (that line goes over the row, as it did) */
enum { ENV_MENU_NO_ROW = -9 };
static inline int env_menu_fps_row(int fps) {   /* (HOS_FPS_MAX: the Game frame rate cap) */
    static const int caps[] = {60, 90, 120, 144, 165, 240, 1000};
    if (fps == 30) return -1;
    for (int i = 0; i < (int)(sizeof caps / sizeof *caps); i++)
        if (caps[i] == fps) return i;
    return ENV_MENU_NO_ROW;
}
static inline int env_menu_aniso_row(int times) {   /* (RX_VK_ANISO: Anisotropic filtering) */
    static const int t[] = {0, 2, 4, 8, 16};
    for (int i = 0; i < (int)(sizeof t / sizeof *t); i++)
        if (t[i] == times) return i;
    return ENV_MENU_NO_ROW;
}
static inline int env_menu_grass_row(double times) {   /* (RX_VK_GRASS_DISTANCE: Grass distance) */
    return times == 1 || times == 2 || times == 3 || times == 4 ? (int)times - 1 : ENV_MENU_NO_ROW;
}
static inline int env_menu_write(const EnvMenu *m, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    fputs("# Lines of longshot_env.txt that a choice in the game's menu goes over. Delete this file, or change the line there, to go by longshot_env.txt again\n", f);
    for (int i = 0; i < m->n; i++) fprintf(f, "%s=%s\n", m->line[i].name, m->line[i].value);
    return fclose(f) == 0;
}
