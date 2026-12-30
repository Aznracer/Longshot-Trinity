/* SPDX-License-Identifier: GPL-3.0-only
   Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.5.1) HOS_LATE_WATCH: what the game does while the renderer waits for its word that a frame's data is there. The rule alone, no threads: tests/test_late_signal.py;
   hos_thread.c looks.

   As a warp song plays in Kakariko the word comes 14 ms after the renderer could have begun, where it is 1 to 2 ms else, frame after frame, and each of the main thread's stands is shorter
   than what host/stand_watch.h has a line for. So a thread looks every millisecond, and once the word is 4 ms late each look notes where the main thread stands, who is on the game's cores
   and in which code, who waits for one, and where the job systems' workers stand. Over a run of such frames that is some thousand looks, and what is seen the most has a few lines. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LATE_FROM_NS 4000000
#define LATE_QUIET_NS 1500000000LL   /* (a run of late frames is over) */
#define LATE_FEW 8                   /* (frames: fewer have no lines) */
#define LATE_MOST 40                 /* (runs a session) */
#define LATE_CODES 5
enum { LATE_MAIN, LATE_ON, LATE_WANTS, LATE_STANDS, LATE_KINDS };

/* One thread at one look: what about it, its name (and the core's), the guest code: its return address and its callers' */
typedef struct LateSeen { int kind; char name[80]; uint64_t code[LATE_CODES]; } LateSeen;
typedef struct LateLook { int64_t since; int n; LateSeen seen[48]; } LateLook;   /* (since: when the renderer began to wait; 0: it does not) */
typedef struct LateWatch {
    int64_t since, last;
    int64_t late_ns;      /* (of the frames before the one at hand, by their last look) */
    int frames, looks, said, used, kinds[LATE_KINDS];
    struct { LateSeen what; int looks; } e[256];
} LateWatch;

/* The same thread at the same thing: by its callers, as the innermost address changes from look to look; by that one where it has no caller */
static inline int late_like(const LateSeen *a, const LateSeen *b) {
    if (a->kind != b->kind || strcmp(a->name, b->name)) return 0;
    return a->code[1] || b->code[1] ? !memcmp(a->code + 1, b->code + 1, (LATE_CODES - 1) * sizeof(uint64_t)) : a->code[0] == b->code[0];
}

/* The next look. 1: a run of late frames is over that is worth its lines (late_watch_line, then late_watch_clear) */
static inline int late_watch_step(LateWatch *w, const LateLook *l, int64_t now) {
    if (l->since && now - l->since >= LATE_FROM_NS) {
        if (l->since != w->since) w->late_ns += w->since ? w->last - w->since : 0, w->since = l->since, w->frames++;
        w->last = now, w->looks++;
        for (int i = 0; i < l->n; i++) {
            int k = 0;
            while (k < w->used && !late_like(&w->e[k].what, &l->seen[i])) k++;
            if (k == w->used) {
                if (k == (int)(sizeof w->e / sizeof *w->e)) continue;
                w->e[k].what = l->seen[i], w->e[k].looks = 0, w->used++;
            }
            w->e[k].looks++, w->kinds[l->seen[i].kind]++;
        }
        return 0;
    }
    if (!w->frames || now - w->last < LATE_QUIET_NS) return 0;
    if (w->frames >= LATE_FEW && w->said < LATE_MOST) return 1;
    const int said = w->said;
    memset(w, 0, sizeof *w), w->said = said;
    return 0;
}
/* One of its lines: what was seen the most of a kind, as much as fits (the log cuts a line at some 900 characters); asked for again, the ones after those. 0: there are none */
#define LATE_LINE 820
static inline int late_watch_line(LateWatch *w, int kind, double at, char *out, size_t cap) {
    static const char *const what[LATE_KINDS] = {"the main thread", "on the game's cores", "waiting for one", "the workers that stood"};
    int n = 0, shown = 0;
    if (!kind) n = snprintf(out, cap, "the game's word late: %d frames until %.1f s, by %.1f ms and more, %d looks; ", w->frames, at, (w->late_ns + w->last - w->since) / 1e6 / w->frames, w->looks);
    else n = snprintf(out, cap, "the game's word late, ");
    if (n < (int)cap) n += snprintf(out + n, cap - (size_t)n, "%s:", what[kind]);
    for (; n < (int)cap; shown++) {
        int best = -1;
        for (int i = 0; i < w->used; i++)
            if (w->e[i].what.kind == kind && w->e[i].looks > 0 && (best < 0 || w->e[i].looks > w->e[best].looks)) best = i;
        if (best < 0) break;
        const LateSeen *s = &w->e[best].what;
        char one[220];
        int m = snprintf(one, sizeof one, "%s %s %.2f a look", shown ? ";" : "", s->name, (double)w->e[best].looks / w->looks);
        for (int i = 0; i < LATE_CODES && s->code[i] && m < (int)sizeof one; i++) m += snprintf(one + m, sizeof one - (size_t)m, "%s%llx", i ? "<" : " in ", (unsigned long long)s->code[i]);
        if (n + m >= (int)cap) break;   /* (whole or not at all: the next line has it) */
        memcpy(out + n, one, (size_t)m + 1), n += m;
        w->e[best].looks = 0;
    }
    return shown;
}
static inline void late_watch_clear(LateWatch *w) {
    const int said = w->said + 1;
    memset(w, 0, sizeof *w), w->said = said;
}
