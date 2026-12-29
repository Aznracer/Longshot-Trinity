/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.0.1) The game's .nup on a USB drive or on extended storage, for a console with no 25 GB to spare inside: looked for when the console's own folders have none
   (host/ps5/win32_ps5.c hos_ps5_nup). Where such a drive is mounted is after Grapnel Shot Next (host/posix/ps5_game_file.h) and PS5_Mariachii, which read from these places too:
   whether a title sees them is up to what started it (ShadowMountPlus 1.7beta4 and later mounts them into its titles).

   On each drive the folders made for it first (longshottrinity, longshot, roms), then the drive itself and two folders deep. A .nup counts by the title id in its list of titles
   (nup_is_oot), not by its name, which a dump has as it likes. Plain C and a root of its own for tests/test_ps5_game_on_drive.py. */
#pragma once
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* Whether a .nup has the game among its titles. Its layout is builder/crates/game-files/src/nup.rs's: "NUP\x01", at 0x80 "TOC\x01" and the number of titles, from 0xb0 on 0x40 bytes a title,
   its id first, as a number. (Until v1.0.1 the id was looked for as text in the file's first 16 KB, as Plus 0.3.5 did: no package has it there, so only the fixed names were ever found) */
static int nup_is_oot(const char *path) {
    uint8_t head[0x80 + 0x30 + 0x40 * 64];
    uint32_t titles;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const size_t got = fread(head, 1, sizeof head, f);
    fclose(f);
    if (got < 0xb0 + 0x40 || memcmp(head, "NUP\x01", 4) || memcmp(head + 0x80, "TOC\x01", 4)) return 0;
    memcpy(&titles, head + 0x84, 4);
    for (uint32_t i = 0; i < titles && i < 64 && 0xb0 + 0x40 * (size_t)(i + 1) <= got; i++) {
        uint64_t id;
        memcpy(&id, head + 0xb0 + 0x40 * i, 8);
        if ((id & ~0xfffull) == 0x0400486024dec000ull) return 1;   /* (an update's or an add-on's differs in the last digits) */
    }
    return 0;
}

typedef struct {
    int drives, looked;   /* (how many drives are there; how many names were read on the one at hand) */
} GameOnDrive;
enum { GOD_MOST_NAMES = 4000, GOD_DEEP = 2 };   /* (a drive full of files does not hold the start up) */

static int god_skip(const char *name) {   /* (hidden ones, and folders that hold no player's file) */
    static const char *const not_these[] = {"System Volume Information", "$RECYCLE.BIN", "lost+found", "PS4", "PS5"};
    if (name[0] == '.') return 1;
    for (size_t i = 0; i < sizeof not_these / sizeof *not_these; i++)
        if (!strcasecmp(name, not_these[i])) return 1;
    return 0;
}
static int god_in(GameOnDrive *g, const char *dir, int deep, char *out, size_t cap) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    char kept[64][256];   /* (the folders in it: after its own files) */
    int n = 0, found = 0;
    struct dirent *e;
    while (!found && (e = readdir(d)) != NULL && g->looked < GOD_MOST_NAMES) {
        g->looked++;
        const size_t len = strlen(e->d_name);
        char path[1024];
        struct stat st;
        if (god_skip(e->d_name) || (size_t)snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= sizeof path) continue;
        const int nup = len > 4 && !strcasecmp(e->d_name + len - 4, ".nup");
        if (!nup && (!deep || n == 64 || len >= sizeof kept[0])) continue;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (deep && n < 64 && len < sizeof kept[0]) memcpy(kept[n++], e->d_name, len + 1);
        } else if (nup && strlen(path) < cap && nup_is_oot(path)) {
            memcpy(out, path, strlen(path) + 1);
            found = 1;
        }
    }
    closedir(d);
    for (int i = 0; !found && i < n; i++) {
        char path[1024];
        if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, kept[i]) < sizeof path) found = god_in(g, path, deep - 1, out, cap);
    }
    return found;
}
/* (Longshot Trinity v1.0.4) The M.2 drive in the console's slot is ext1, and comes before the USB ones: with the file on both, the faster is read. ext0 is the USB extended storage */
/* The game's file on a drive under `root` ("/mnt"): 1 and its path in out, or 0; g->drives says how many drives there are */
static int game_on_drive(GameOnDrive *g, const char *root, char *out, size_t cap) {
    static const char *const names[] = {"ext1", "usb0", "usb1", "usb2", "usb3", "usb4", "usb5", "usb6", "usb7", "ext0"};
    static const char *const first[] = {"longshottrinity", "longshot", "roms"};
    g->drives = 0;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char drive[256], dir[320];
        snprintf(drive, sizeof drive, "%s/%s", root, names[i]);
        DIR *d = opendir(drive);
        if (!d) continue;
        int any = 0;   /* (a place with nothing mounted is an empty folder) */
        for (struct dirent *e; !any && (e = readdir(d)) != NULL;) any = strcmp(e->d_name, ".") && strcmp(e->d_name, "..");
        closedir(d);
        if (!any) continue;
        g->drives++, g->looked = 0;
        for (size_t k = 0; k < sizeof first / sizeof *first; k++) {
            snprintf(dir, sizeof dir, "%s/%s", drive, first[k]);
            if (god_in(g, dir, 0, out, cap)) return 1;
        }
        if (god_in(g, drive, GOD_DEEP, out, cap)) return 1;
    }
    return 0;
}

/* ---- why there is no game file, for the screen (Longshot Trinity v1.0.3) ----
   "Not on the PS5, or can't be read" was all a player got, and one whose file lay in Longshot Oberon's folder, or was sent so that the game may not read it, had nothing to go by. The
   folders a player puts it in are looked at once more: `data` ("/data"), its longshottrinity, and the title's own folder. The first thing found wrong is said; none: where it goes */
static int god_ends(const char *name, const char *end) {
    const size_t n = strlen(name), e = strlen(end);
    return n > e && !strcasecmp(name + n - e, end);
}
static void game_file_trouble(const char *data, const char *title, char *out, size_t cap) {
    char ours[512], path[1024], other[300] = "";
    snprintf(ours, sizeof ours, "%s/longshottrinity", data);
    DIR *d = opendir(data);
    const int sees_data = d != NULL;
    if (d) closedir(d);
    const char *const dirs[] = {ours, title};
    for (size_t i = 0; i < 2; i++) {
        if (!(d = opendir(dirs[i]))) continue;
        for (struct dirent *e; (e = readdir(d)) != NULL;) {
            struct stat st;
            if (e->d_name[0] == '.' || (size_t)snprintf(path, sizeof path, "%s/%s", dirs[i], e->d_name) >= sizeof path) continue;
            if (!other[0] && (god_ends(e->d_name, ".nsp") || god_ends(e->d_name, ".xci") || god_ends(e->d_name, ".nsz") || god_ends(e->d_name, ".xcz")))
                snprintf(other, sizeof other, "%s", e->d_name);
            if (!god_ends(e->d_name, ".nup")) continue;
            const char *const where = i ? "in the game's folder" : "in /data/longshottrinity";
            FILE *f = fopen(path, "rb");
            const int why = f ? 0 : errno;
            uint8_t head[4] = {0};
            const size_t got = f ? fread(head, 1, sizeof head, f) : 0;
            if (f) fclose(f);
            closedir(d);
            if (!f && (why == EACCES || why == EPERM))
                snprintf(out, cap, "%s is there (%s), but the PS5 does not let the game read it. Set its permissions to 777, or copy it again over FTP", e->d_name, where);
            else if (!f) snprintf(out, cap, "%s is there (%s), but can't be opened (error %d). Copy it again", e->d_name, where, why);
            else if (stat(path, &st) == 0 && st.st_size == 0) snprintf(out, cap, "%s is empty (%s). Copy it again", e->d_name, where);
            else if (got < sizeof head || memcmp(head, "NUP\x01", 4)) snprintf(out, cap, "%s is not a .nup inside, whatever its name says (%s)", e->d_name, where);
            else if (!nup_is_oot(path)) snprintf(out, cap, "%s is another game's (%s)", e->d_name, where);
            else snprintf(out, cap, "%s is not whole (%s). Copy it again", e->d_name, where);
            return;
        }
        closedir(d);
    }
    if (other[0]) snprintf(out, cap, "%s is not a .nup. Longshot Trinity needs your game as a .nup file", other);
    else if (!sees_data)
        snprintf(out, cap, "the game can't see /data. Start it with ShadowMountPlus, or put your .nup into the game's own folder, /data/homebrew/PPSA99198");
    else snprintf(out, cap, "no .nup found. Copy yours to /data/longshottrinity/oot.nup, or to a USB drive (exFAT) you leave plugged in");
}
