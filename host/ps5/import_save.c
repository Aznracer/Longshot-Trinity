/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Aznracer (Longshot Trinity) */
/* PS5: a save brought from somewhere else, taken in at the next start (Longshot Trinity v0.8.88).
 *
 * The player puts the save, as it is, in /data/longshottrinity/import-save (or import-save in the title folder): the save folder
 * itself, or any folder above it: an emulator's, another Longshot's user/, a dump. The builder's Import save sends it there too.
 * At the start, before anything of the game opens a file:
 *  - the save is looked for in there: the folder with slot_NN/progress.sav. Two different ones are not chosen between;
 *  - its files are checked (each slot whole, none empty or over 4 MB, a picture as long as its header says: an upload that was cut,
 *    or sent as text, is not taken) and copied beside the saves;
 *  - the drop folder is moved to imported-saves/<time>, so it is taken once;
 *  - the save there was is moved to user/save-backup/<time>, whole, and the new one put in its place. A settings or account
 *    file the new one lacks is the old one's.
 * What the game has is changed last, by moves: anything that fails leaves it as it was, and a start cut on the way is
 * finished by the next one. A slot's file time is made the date in its picture's header, since the game's newest save is
 * found by it and FTP gives every file the upload's. Says what it did on the screen.
 *
 * And before that (v2.0.1, own_saves): a save, or the whole user folder, copied into the title folder by hand belongs to the program that
 * copied it. The game could not make its working copy there and was refused its saves at the start, or could read them and never write one,
 * and an import could not move them away. They are put aside whole, under another name, and the game gets a copy of its own.
 *
 * Or (v2.0.2, hos_ps5_shared_saves) the saves of another port, played where they are, so both go on with the same ones: user/save (or the
 * save's folder in it, or user) is a link to the other title's, or HOS_PS5_SAVES in longshot_env.txt names that title. Nothing is moved. A
 * copy of them as they were is made once. What the game writes there stays open to the other port. */
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef IMPORT_DATA   /* (the test's own folders) */
#define IMPORT_DATA "/data/longshottrinity"
#define IMPORT_APP "/app0"
#endif
#ifndef TITLES
#define TITLES "/data/homebrew"
#endif
#define SAVES IMPORT_APP "/user"
#define UID_NAME "5a3c9e1f0b7d24680000000000000001"   /* (host/nn_applet.c user_uid) */
#define TARGET SAVES "/save/" UID_NAME
#define JOURNAL SAVES "/save-work/" UID_NAME ".journal"
#define INCOMING_NAME "save-incoming"
#define WHOLE_NAME "save-incoming.txt"
#define TAKEN_NAME "save-imported.txt"
#define NEW_SAVES SAVES ".new"
#define INCOMING SAVES "/" INCOMING_NAME
#define WHOLE SAVES "/" WHOLE_NAME   /* (there while INCOMING is whole and has not been put in place) */
#define TAKEN SAVES "/" TAKEN_NAME
#define SAVE_DIR SAVES "/save"
#define WORK_DIR SAVES "/save-work"
#define SHARED SAVES "/save-shared.txt"   /* (which saves of another title are played, a copy of them made) */
#define SHARED_WORK SAVES "/shared"   /* (their working copy's folder) */
#define PATH_CAP 1024
#define FILE_CAP (4 << 20)

void hos_ps5_notify(const char *text);   /* (host/ps5/win32_ps5.c) */

static void tell(int screen, const char *fmt, ...) {
    char text[1200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[ps5] import save: %s\n", text);
    if (screen) hos_ps5_notify(text);
}
static int join(char *out, const char *a, const char *b) { return snprintf(out, PATH_CAP, "%s/%s", a, b) < PATH_CAP; }
/* 'd' a folder, 'f' a file, 0 neither (a link is neither: it could lead anywhere) */
static int kind(const char *p, struct stat *st) {
    struct stat own;
    if (!st) st = &own;
    if (stat(p, st) != 0) return 0;
    /* (stat, which every other file of the title is found by, and lstat for the links alone: were lstat refused on a console, no
       save would be found and nothing would say why) */
    struct stat link;
    if (lstat(p, &link) == 0 && S_ISLNK(link.st_mode)) return 0;
    return S_ISDIR(st->st_mode) ? 'd' : S_ISREG(st->st_mode) ? 'f' : 0;
}
static int is_slot(const char *n) {
    if (strncmp(n, "slot_", 5)) return 0;
    size_t i = 5;
    while (n[i] >= '0' && n[i] <= '9') i++;
    return !n[i] && (i == 7 || i == 8);
}
static void remove_tree(const char *p) {
    if (kind(p, NULL) == 'd') {
        DIR *d = opendir(p);
        for (struct dirent *e; d && (e = readdir(d));) {
            char c[PATH_CAP];
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && join(c, p, e->d_name)) remove_tree(c);
        }
        if (d) closedir(d);
        rmdir(p);
    } else unlink(p);
}
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* a whole file (NULL: not there, empty or too large to be a save) */
static uint8_t *read_file(const char *p, size_t *n) {
    struct stat st;
    if (kind(p, &st) != 'f' || st.st_size <= 0 || st.st_size > FILE_CAP) return NULL;
    FILE *f = fopen(p, "rb");
    uint8_t *data = f ? malloc((size_t)st.st_size) : NULL;
    if (data && fread(data, 1, (size_t)st.st_size, f) != (size_t)st.st_size) free(data), data = NULL;
    if (f) fclose(f);
    *n = (size_t)st.st_size;
    return data;
}
static int write_file(const char *p, const uint8_t *data, size_t n) {
    FILE *f = fopen(p, "wb");
    if (!f) return 0;
    const int whole = fwrite(data, 1, n, f) == n;
    return (fclose(f) == 0) && whole;
}
/* a folder or file of the saves moved: a rename, or where the disk refuses one, a copy (whole, then the first one goes) */
static int copy_tree(const char *from, const char *to) {
    struct stat st;
    const int k = kind(from, &st);
    if (k == 'f') {
        size_t n = 0;
        uint8_t *data = read_file(from, &n);
        const int ok = st.st_size == 0 ? write_file(to, (const uint8_t *)"", 0) : data && write_file(to, data, n);
        free(data);
        const struct timeval t[2] = {{st.st_mtime, 0}, {st.st_mtime, 0}};
        if (ok) utimes(to, t);
        return ok;
    }
    if (k != 'd' || mkdir(to, 0777) != 0) return 0;
    DIR *d = opendir(from);
    int ok = d != NULL;
    for (struct dirent *e; ok && (e = readdir(d));) {
        char a[PATH_CAP], b[PATH_CAP];
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) ok = join(a, from, e->d_name) && join(b, to, e->d_name) && copy_tree(a, b);
    }
    if (d) closedir(d);
    return ok;
}
static int move(const char *from, const char *to) {
    if (kind(to, NULL)) return errno = EEXIST, 0;
    if (rename(from, to) == 0) return 1;
    const int e = errno;
    if (copy_tree(from, to)) return remove_tree(from), 1;
    remove_tree(to);
    errno = e;
    return 0;
}
/* caption.sav (scripts/longshot_saves.py has its layout): the picture's length at 1392, up to the file's end. A file of another
   layout is not judged */
static int caption_whole(const uint8_t *c, size_t n) {
    if (n < 4 || le32(c) != 0x01020304) return 1;
    if (n < 1396) return 0;
    if (le32(c + 540) != 1392) return 1;
    return 1396 + (uint64_t)le32(c + 1392) == n;
}
/* the time the save was made, from its header's six date entries (key, value); 0: not read */
static time_t caption_time(const uint8_t *c, size_t n) {
    static const uint32_t keys[6] = {0x9811a3f7, 0xdfd840d3, 0xbd46f485, 0x23f3d75e, 0x27853bf7, 0x5ee50bed};
    uint32_t v[6];
    for (int k = 0; k < 6; k++) {
        size_t i = 0;
        while (i + 8 <= 1392 && i + 8 <= n && le32(c + i) != keys[k]) i++;
        if (i + 8 > 1392 || i + 8 > n) return 0;
        v[k] = le32(c + i + 4);
    }
    if (v[0] < 2020 || v[0] > 2100 || v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 || v[3] > 23 || v[4] > 59 || v[5] > 60) return 0;
    /* (days from the civil date: no time zone, the order is what counts) */
    const int y = (int)v[0] - (v[1] <= 2), era = y / 400, yoe = y - era * 400;
    const int doy = (153 * ((int)v[1] + (v[1] > 2 ? -3 : 9)) + 2) / 5 + (int)v[2] - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (time_t)(era * 146097LL + doe - 719468) * 86400 + v[3] * 3600 + v[4] * 60 + v[5];
}

static uint64_t mix(uint64_t h, const void *p, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ULL;
    return h;
}
typedef struct { char path[PATH_CAP]; uint64_t id; int found, differ, closed; } Search;   /* (closed: a folder of another program's that can't be looked into) */

/* the save in dir checked and, with to, copied there. The slots it has (0: not a whole save, why says what is wrong);
   *id: what it holds, whatever the order the disk lists it in */
static int take(const char *dir, const char *to, uint64_t *id, char *why, size_t cap) {
    int slots = 0;
    *id = 0;
    DIR *d = opendir(dir);
    if (!d) return snprintf(why, cap, "it can't be read"), 0;
    int ok = !to || mkdir(to, 0777) == 0;
    if (!ok) snprintf(why, cap, "there is no room, or the title's folder can't be written");
    for (struct dirent *e; ok && (e = readdir(d));) {
        const int slot = is_slot(e->d_name);
        char from[PATH_CAP], out[PATH_CAP] = "";
        if (!slot && strcmp(e->d_name, "account.sav") && strcmp(e->d_name, "option.sav")) continue;
        if (!join(from, dir, e->d_name) || (to && !join(out, to, e->d_name)) || kind(from, NULL) != (slot ? 'd' : 'f')) {
            snprintf(why, cap, "%s is not a save's", e->d_name), ok = 0;
            break;
        }
        if (slot && to && mkdir(out, 0777) != 0) {
            snprintf(why, cap, "there is no room, or the title's folder can't be written"), ok = 0;
            break;
        }
        time_t when = 0;
        for (int i = 0; ok && i < (slot ? 2 : 1); i++) {   /* (the picture first: it has the date) */
            const char *name = i ? "progress.sav" : "caption.sav";
            char f[PATH_CAP], g[PATH_CAP] = "";
            if (slot ? !join(f, from, name) || (to && !join(g, out, name)) : (strcpy(f, from), strcpy(g, out), 0)) { ok = 0; break; }
            struct stat st;
            if (slot && !i && kind(f, &st) != 'f') continue;   /* (a slot without its picture: the game's own list copes) */
            size_t n = 0;
            errno = 0;
            uint8_t *data = read_file(f, &n);
            const int caption = slot && !i, closed = !data && (errno == EACCES || errno == EPERM);
            if (!data || (caption && !caption_whole(data, n))) {
                snprintf(why, cap, "%s%s%s is %s", e->d_name, slot ? "/" : "", slot ? name : "",
                         closed ? "another program's: give the folder import-save full rights (777) over FTP" :
                         kind(f, NULL) ? "cut or damaged: copy it again (over FTP, in binary mode)" : "missing");
                ok = 0;
            } else {
                if (caption) when = caption_time(data, n);
                uint64_t h = mix(0xcbf29ce484222325ULL, e->d_name, strlen(e->d_name));
                *id += mix(mix(h, slot ? name : "", slot ? strlen(name) : 0), data, n);
                if (to && !write_file(g, data, n)) snprintf(why, cap, "it could not be copied (is the console's disk full?)"), ok = 0;
                if (to && ok) {
                    kind(f, &st);
                    const struct timeval t[2] = {{when ? when : st.st_mtime, 0}, {when ? when : st.st_mtime, 0}};
                    utimes(g, t);
                }
            }
            free(data);
        }
        slots += ok && slot;
    }
    closedir(d);
    if (ok && !slots) snprintf(why, cap, "it has no save slot");
    return ok ? slots : 0;
}

/* every save folder under dir. Two that hold the same are one */
static void search(const char *dir, int depth, Search *s, char *why, size_t cap) {
    DIR *d = opendir(dir);
    if (!d) { s->closed |= errno == EACCES || errno == EPERM; return; }
    int here = 0;
    for (struct dirent *e; !here && (e = readdir(d));) {
        char p[PATH_CAP];
        here = is_slot(e->d_name) && join(p, dir, e->d_name) && kind(p, NULL) == 'd';
    }
    if (here) {
        uint64_t id = 0;
        take(dir, NULL, &id, why, cap);
        if (!s->found) snprintf(s->path, sizeof s->path, "%s", dir), s->id = id;
        else if (s->id != id) s->differ = 1;
        s->found++;
    } else if (depth < 12) {
        rewinddir(d);
        for (struct dirent *e; (e = readdir(d));) {
            char p[PATH_CAP];
            /* (a Longshot's working copy and its backups are not its save) */
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "save-work") || !strcmp(e->d_name, "save-backup") || !strcmp(e->d_name, "save-incoming"))
                continue;
            if (join(p, dir, e->d_name) && kind(p, NULL) == 'd') search(p, depth + 1, s, why, cap);
        }
    }
    closedir(d);
}

/* a file the new save has not, from the one there was */
static void keep_old(const char *name) {
    char from[PATH_CAP], to[PATH_CAP];
    size_t n = 0;
    join(from, TARGET, name), join(to, INCOMING, name);
    if (kind(to, NULL)) return;
    uint8_t *data = read_file(from, &n);
    if (data && !write_file(to, data, n)) unlink(to);
    free(data);
}

/* a name after the time for what goes in the folder a, a number after it where one is there */
static void new_stamp(char *stamp, size_t cap, const char *a) {
    const time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(stamp, cap, "%Y%m%d-%H%M%S", &tm);
    const size_t len = strlen(stamp);
    char p[PATH_CAP];
    for (int i = 2; join(p, a, stamp) && kind(p, NULL) && i < 1000; i++) snprintf(stamp + len, cap - len, "-%d", i);
}

/* INCOMING, whole, put in the saves' place, the save there is moved to its backup first. 1 when done; 0: as it was */
static int put_in_place(int say) {
    char stamp[40], backup[PATH_CAP], j[PATH_CAP];
    mkdir(SAVE_DIR, 0777);   /* (own_saves, cut after the old one was put aside) */
    mkdir(SAVES "/save-backup", 0777);
    new_stamp(stamp, sizeof stamp, SAVES "/save-backup");
    snprintf(backup, sizeof backup, SAVES "/save-backup/%s", stamp);
    snprintf(j, sizeof j, SAVES "/save-backup/%s.journal", stamp);
    const int had = kind(TARGET, NULL) == 'd', journal = kind(JOURNAL, NULL) == 'f';
    /* (a write of the old save a kill cut, which the next mount would finish, over the new one: it goes with the old one) */
    int moved_journal = 0, moved_save = 0, back = 1;
    int ok = !journal || (moved_journal = move(JOURNAL, j));
    ok = ok && (!had || (moved_save = move(TARGET, backup)));
    if (ok && rename(INCOMING, TARGET) != 0) {
        const int e = errno;
        ok = copy_tree(INCOMING, TARGET);
        if (!ok) remove_tree(TARGET), errno = e;
    }
    const int e = errno;
    if (!ok) {
        if (moved_save) back = move(backup, TARGET);
        if (moved_journal && back) move(j, JOURNAL);
        if (!back) tell(1, "Save not imported (%s). Your own save is in user/save-backup/%s: move it back to user/save/" UID_NAME ".", strerror(e), stamp);
        else tell(1, "Save not imported (%s). Your own save is unchanged.", strerror(e));
        errno = e;
        return 0;
    }
    unlink(WHOLE);
    remove_tree(INCOMING);
    int slots = 0;
    DIR *d = opendir(TARGET);
    for (struct dirent *f; d && (f = readdir(d));) slots += is_slot(f->d_name);
    if (d) closedir(d);
    if (say) tell(1, "Save imported: %d slot%s.%s%s", slots, slots == 1 ? "" : "s", had ? " Your old save is kept in user/save-backup/" : "", had ? stamp : "");
    return 1;
}

/* the save in drop_parent's import-save. 0: none to take; 1: there is one, taken in or refused (it is said which) */
static int import_from(const char *drop_parent) {
    char drop[PATH_CAP], why[300] = "", stamp[40], p[PATH_CAP], q[PATH_CAP];
    join(drop, drop_parent, "import-save");
    struct stat at;
    if (stat(drop, &at) != 0) return fprintf(stderr, "[ps5] import save: none in %s (%s)\n", drop, strerror(errno)), 0;
    if (kind(drop, NULL) != 'd') return tell(0, "%s is not a folder", drop), 0;
    fprintf(stderr, "[ps5] import save: looking in %s\n", drop);
    Search s = {0};
    search(drop, 0, &s, why, sizeof why);
    if (!s.found && s.closed)
        return tell(1, "Save not imported: import-save can't be read, its files are another program's. Send the save with the builder's Import a save, or give the folder full rights (777) over FTP."), 1;
    if (!s.found) return tell(0, "%s holds no save (a folder with slot_00 and the like)", drop), 0;
    if (s.differ) return tell(1, "Save not imported: %s holds more than one save. Leave only the one you want there.", drop), 1;
    char id[32], was[32] = "";
    snprintf(id, sizeof id, "%016llx", (unsigned long long)s.id);
    FILE *f = fopen(TAKEN, "r");
    if (f) { if (!fgets(was, sizeof was, f)) was[0] = 0; fclose(f); }
    if (!strcmp(id, was)) return tell(0, "%s was taken in already and could not be moved away: left alone", drop), 0;

    unlink(WHOLE);
    remove_tree(INCOMING);
    mkdir(SAVES, 0777), mkdir(SAVES "/save", 0777);
    uint64_t again = 0;
    if (!take(s.path, INCOMING, &again, why, sizeof why)) {
        remove_tree(INCOMING);
        return tell(1, "Save not imported: %s. Your own save is unchanged.", why), 1;
    }
    keep_old("account.sav"), keep_old("option.sav");
    join(p, drop_parent, "imported-saves"), mkdir(p, 0777);
    new_stamp(stamp, sizeof stamp, p);
    join(q, p, stamp);
    int ok = write_file(WHOLE, (const uint8_t *)id, strlen(id)), away = 0;
    if (ok && !(away = rename(drop, q) == 0)) {   /* (remembered instead, or it would be taken again over what is played from here) */
        fprintf(stderr, "[ps5] import save: %s not moved away (%s)\n", drop, strerror(errno));
        ok = write_file(TAKEN, (const uint8_t *)id, strlen(id));
    }
    if (!ok) {
        unlink(WHOLE), remove_tree(INCOMING);
        return tell(1, "Save not imported: the console's folders can't be written. Your own save is unchanged."), 1;
    }
    if (away) unlink(TAKEN);
    if (!put_in_place(1)) {   /* (the drop folder as it was, for another try at the next start) */
        unlink(WHOLE), remove_tree(INCOMING);
        if (away) rename(q, drop);
        else unlink(TAKEN);
    }
    return 1;
}

/* whether the game can write p, a file, or a folder and with deep all that is in it. Its own files are not tried: nothing changes for a save that is */
static int ours(const char *p, int deep) {
    struct stat st;
    const int k = kind(p, &st);
    if (!k) return 1;   /* (not there, or a link: nothing to take over) */
    const int own = st.st_uid == geteuid() && (st.st_mode & 0600) == 0600;
    if (k == 'f') {
        FILE *f = own ? NULL : fopen(p, "rb+");
        const int no = !own && !f && (errno == EACCES || errno == EPERM);
        if (f) fclose(f);
        return !no;
    }
    if (!own) {
        char probe[PATH_CAP];
        if (!join(probe, p, ".longshot-can-write")) return 1;
        FILE *f = fopen(probe, "wb");
        if (!f && (errno == EACCES || errno == EPERM)) return 0;
        if (f) fclose(f), unlink(probe);
    }
    DIR *d = deep ? opendir(p) : NULL;
    if (deep && !d) return !(errno == EACCES || errno == EPERM);
    int all = 1;
    for (struct dirent *e; d && all && (e = readdir(d));) {
        char c[PATH_CAP];
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && join(c, p, e->d_name)) all = ours(c, 1);
    }
    if (d) closedir(d);
    return all;
}
/* a folder of another program's put aside, whole, as <its name>.before-<time>: the disk lets it be renamed where it is, whoever's it is */
static int put_aside(const char *p, char *to) {
    char parent[PATH_CAP], stamp[40];
    snprintf(parent, sizeof parent, "%s", p);
    *strrchr(parent, '/') = 0;
    new_stamp(stamp, sizeof stamp, parent);
    snprintf(to, PATH_CAP, "%s.before-%s", p, stamp);
    for (int i = 2; kind(to, NULL) && i < 1000; i++) snprintf(to, PATH_CAP, "%s.before-%s-%d", p, stamp, i);
    return rename(p, to) == 0;
}
/* (v2.0.1) The saves made the game's own where another program put them there. Nothing is deleted. The copy is whole before anything is moved, and a start
   cut at any step is gone on with by the next one: INCOMING with its mark is put in place, a new user folder with that mark in it becomes the user folder */
static void own_saves(void) {
    char old[PATH_CAP], aside[PATH_CAP];
    if (kind(SAVES, NULL) != 'd' && kind(NEW_SAVES "/" WHOLE_NAME, NULL) == 'f') rename(NEW_SAVES, SAVES);
    if (kind(NEW_SAVES, NULL) == 'd') remove_tree(NEW_SAVES);
    if (kind(SAVES, NULL) != 'd') return;
    const int whole = !ours(SAVES, 0);   /* (the user folder itself: nothing can be made or moved in it, so another takes its place) */
    if (whole || !ours(SAVE_DIR, 1)) {
        const char *const to = whole ? NEW_SAVES "/" INCOMING_NAME : INCOMING, *const mark = whole ? NEW_SAVES "/" WHOLE_NAME : WHOLE;
        const int had = kind(TARGET, NULL) == 'd';
        if (whole && mkdir(NEW_SAVES, 0777) != 0) goto refused;
        unlink(mark), remove_tree(to);
        int copied = had && copy_tree(TARGET, to) && write_file(mark, (const uint8_t *)"own", 3);
        if (!copied) unlink(mark), remove_tree(to);
        if (whole && kind(TAKEN, NULL) == 'f') (void)copy_tree(TAKEN, NEW_SAVES "/" TAKEN_NAME);   /* (or a save sent long ago, in a folder that can't be moved away, would be taken again) */
        if (!put_aside(whole ? SAVES : SAVE_DIR, old) || (whole && rename(NEW_SAVES, SAVES) != 0)) {
            const int e = errno;
            if (whole) remove_tree(NEW_SAVES);
            else unlink(mark), remove_tree(to);
            errno = e;
            goto refused;
        }
        if (copied) copied = put_in_place(0);
        const char *name = strrchr(old, '/') + 1;
        if (copied) tell(1, "Your save is the game's own now. The folder you copied in is kept as %s%s", whole ? "" : "user/", name);
        else if (had) tell(1, "The save copied into user/save can't be read: its files are another program's. It is kept as %s%s. Use the builder's Import a save.", whole ? "" : "user/", name);
    }
    /* (the game's working copy, made again at each start; one brought along by hand can't be) */
    if (!ours(WORK_DIR, 1)) {
        if (!put_aside(WORK_DIR, aside)) goto refused;
        tell(0, "%s was another program's: put aside as %s", WORK_DIR, aside);
    }
    return;
refused:
    tell(1, "The game can't write its saves (%s): its folder is another program's. Give /data/homebrew/PPSA99198 full rights (777) over FTP, then start again.", strerror(errno));
}

/* ---- another title's saves (v2.0.2) ---- */
void hos_saves_share(const char *save, const char *work);   /* (host/nn_fs.c) */
static int shared;   /* (1: HOS_PS5_SAVES, 2: a link) */
static int folder(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int is_link(const char *p) {
    struct stat st, up, here;
    char q[PATH_CAP];
    if (lstat(p, &st) == 0) return S_ISLNK(st.st_mode);
    /* (no lstat: a link's .. is not the folder the link is in) */
    if (!join(q, p, "..") || stat(q, &up) != 0) return 0;
    snprintf(q, sizeof q, "%s", p);
    *strrchr(q, '/') = 0;
    return stat(q, &here) == 0 && (up.st_ino != here.st_ino || up.st_dev != here.st_dev);
}
/* the folder that has save/ in it, from what HOS_PS5_SAVES says: a title ID, or a path: the title's folder, its user folder, that one's save, or
   the save's own folder */
static int shared_root(const char *say, char *root) {
    char p[PATH_CAP], q[PATH_CAP];
    if (snprintf(p, sizeof p, "%s%s", strchr(say, '/') ? "" : TITLES "/", say) >= PATH_CAP) return 0;
    for (size_t n = strlen(p); n > 1 && p[n - 1] == '/';) p[--n] = 0;
    char *last = strrchr(p, '/');
    if (folder(p) && last && !strcmp(last + 1, UID_NAME)) *last = 0, last = strrchr(p, '/');
    if (folder(p) && last && !strcmp(last + 1, "save")) *last = 0;
    if (join(q, p, "user/save") && folder(q)) return join(root, p, "user");
    return join(q, p, "save") && folder(q) && snprintf(root, PATH_CAP, "%s", p) < PATH_CAP;
}
static int has_slot(const char *p) {
    DIR *d = opendir(p);
    int found = 0;
    for (struct dirent *e; d && !found && (e = readdir(d));) found = is_slot(e->d_name);
    if (d) closedir(d);
    return found;
}
/* 1: go on (with the saves of this title, or with another's); 0: the other's are not there or can't be written, and the player was told. It is
   never this title's own instead: the player would go on in an older save and not know it */
int hos_ps5_shared_saves(void) {
    const char *set = getenv("HOS_PS5_SAVES"), *from = "the linked folder";
    char root[PATH_CAP] = "", save[PATH_CAP], mine[PATH_CAP];
    shared = 0;
    if (set && *set && strcmp(set, "0")) {
        if (!shared_root(set, root))
            return tell(1, "HOS_PS5_SAVES in longshot_env.txt says %s, and there is no save folder there. Put a # in front of that line to play your own save.", set), 0;
        struct stat own, its;
        if (stat(SAVES, &own) == 0 && stat(root, &its) == 0 && own.st_ino == its.st_ino && own.st_dev == its.st_dev) set = NULL;   /* (this title's own) */
        else shared = 1, from = set, join(save, root, "save"), join(mine, save, UID_NAME);
    } else set = NULL;
    if (!set) {
        const char *const link = is_link(TARGET) ? TARGET : is_link(SAVE_DIR) ? SAVE_DIR : is_link(SAVES) ? SAVES : NULL;
        if (!link) return unlink(SHARED), 1;
        if (!folder(link)) return tell(1, "%s is a link, and the folder it leads to isn't there. Mend the link, or delete it to start with no save.", link + strlen(IMPORT_APP "/")), 0;
        shared = 2;
        snprintf(save, sizeof save, SAVE_DIR "/."), snprintf(mine, sizeof mine, TARGET "/.");
        if (!folder(mine) && (has_slot(SAVE_DIR) || folder(SAVE_DIR "/save") || folder(SAVE_DIR "/user")))
            return tell(1, "The link user/save leads to the wrong folder: it must lead to the other game's user/save."), 0;
    }
    if (!ours(save, 0) || !ours(mine, 1) || (!folder(mine) && mkdir(shared == 1 ? mine : TARGET, 0777) != 0))   /* (none saved there yet: begun there) */
        return tell(1, "The game can't write the saves it shares (%s). Give that game's user folder full rights (777) over FTP, then start again.", shared == 1 ? root : "a link"), 0;
    chmod(mine, 0777);
    hos_saves_share(shared == 1 ? root : NULL, SHARED_WORK);
    /* (a copy of them as they are, the first time) */
    struct stat st;
    char key[PATH_CAP + 32], was[PATH_CAP + 32] = "";
    if (stat(mine, &st) != 0) return 1;
    snprintf(key, sizeof key, "%s %llx", root, (unsigned long long)st.st_ino);
    size_t n = 0;
    uint8_t *old = read_file(SHARED, &n);
    if (old) snprintf(was, sizeof was, "%.*s", (int)n, (const char *)old);
    free(old);
    tell(0, "the saves played are another title's: %s", shared == 1 ? root : "a link");
    if (!strcmp(key, was)) return 1;
    remove_tree(SHARED_WORK);   /* (of others) */
    mkdir(SAVES, 0777), mkdir(SAVES "/save-backup", 0777);
    char stamp[40], backup[PATH_CAP] = "";
    int copied = 1;
    if (has_slot(mine)) {
        new_stamp(stamp, sizeof stamp, SAVES "/save-backup");
        snprintf(backup, sizeof backup, SAVES "/save-backup/%s", stamp);
        copied = copy_tree(mine, backup);
        if (!copied) remove_tree(backup);
    }
    if (copied) write_file(SHARED, (const uint8_t *)key, strlen(key));
    tell(1, "Playing the save of %s from now on: both games go on with the same one.%s%s", from, !copied ? " No copy of it could be made first: is the disk full?" : *backup ? " A copy of it as it was is in user/save-backup/" : "", *backup && copied ? stamp : "");
    return 1;
}

void hos_ps5_import_save(void) {
    if (shared != 2) own_saves();
    if (shared) {
        if (kind(IMPORT_DATA "/import-save", NULL) == 'd' || kind(IMPORT_APP "/import-save", NULL) == 'd')
            tell(1, "Save not imported: the save played now is another game's too. Stop sharing it first, or import it in that game.");
        return;
    }
    if (import_from(IMPORT_DATA) || import_from(IMPORT_APP)) return;
    /* (the last start was cut with a save on its way in, its drop folder moved already: finished now) */
    if (kind(WHOLE, NULL) == 'f' && kind(INCOMING, NULL) == 'd' && !put_in_place(1)) return;
    if (kind(WHOLE, NULL) || kind(INCOMING, NULL)) unlink(WHOLE), remove_tree(INCOMING);
}
