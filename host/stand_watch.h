/* SPDX-License-Identifier: GPL-3.0-only
   Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.4.7) HOS_STAND_WATCH: what the game's main thread waits for when a frame stands still. The rule alone, no threads: tests/test_stand_watch.py; hos_thread.c looks.

   Two frames of a fourteen-minute run took 77 and 70 ms with 13 ms of work on the render thread, none waited for on the graphics chip, and 14 ms of the main thread's own. It stood in a
   wait for the rest, and nothing said in which, or who was at work meanwhile. So a thread looks every few milliseconds: once the main thread has given its core up for 12 ms, each look
   notes who holds the game's cores. A stand of 25 ms or more has a line: how long, the game's code it waits in, who was on the cores at how many of the looks, and what was read. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STAND_LOOK_NS 12000000
#define STAND_SAY_NS 25000000
#define STAND_RUNS 5
#define STAND_MOST 200   /* (lines a session: loads have some too) */
/* One look: since when the main thread has stood (0: it runs, or waits for a core), how long its last long stand was once it ended, the guest code it waits in, the names on the cores,
   and the file reads so far (count, bytes, ns) */
typedef struct StandLook {
    int64_t since, ended;
    uint64_t code[6];
    int codes, cores;
    char on[8][32];
    uint64_t runs[8][STAND_RUNS];   /* (v1.5.0: and the guest code each of them runs: its return address and its callers', as they are while it runs, so one of a look may be off) */
    int64_t reads[3];
} StandLook;
typedef struct StandWatch {
    int64_t since;
    int looks, names, said;
    struct { char name[32]; int looks; uint64_t runs[STAND_RUNS]; int same; } who[16];   /* (runs: the code it was in at the most looks, by a vote) */
    uint64_t code[6];
    int codes;
    int64_t reads[3], before[3], prev[3], last;   /* (the reads before the stand, as of the look before its first one; and that look's, and since when it stood at it) */
} StandWatch;

/* The next look. 1: a stand is over that is worth a line, in out */
static inline int stand_watch_step(StandWatch *w, const StandLook *l, int64_t now, double at, char *out, size_t cap) {
    int line = 0;
    if (l->since != w->last) memcpy(w->before, w->prev, sizeof w->before), w->last = l->since;
    memcpy(w->prev, l->reads, sizeof w->prev);
    if (w->since && l->since != w->since) {   /* (it is over; ended is its length) */
        if (l->ended >= STAND_SAY_NS && w->looks && w->said < STAND_MOST) {
            int n = snprintf(out, cap, "the game's main thread stood still for %.0f ms, at %.1f s, in the code at", l->ended / 1e6, at);
            for (int i = 0; i < w->codes && n < (int)cap; i++) n += snprintf(out + n, cap - (size_t)n, "%s %#llx", i ? " <" : "", (unsigned long long)w->code[i]);
            if (n < (int)cap) n += snprintf(out + n, cap - (size_t)n, "; on the game's cores, of %d looks:", w->looks);
            for (int k = 0; k < 6; k++) {   /* (those there the most) */
                int best = -1;
                for (int i = 0; i < w->names; i++)
                    if (w->who[i].looks > 0 && (best < 0 || w->who[i].looks > w->who[best].looks)) best = i;
                if (best < 0) break;
                if (n < (int)cap) n += snprintf(out + n, cap - (size_t)n, "%s %s %d", k ? "," : "", w->who[best].name, w->who[best].looks);
                if (!k && w->who[best].runs[0]) {   /* (the one there the most: what it did) */
                    for (int i = 0; i < STAND_RUNS && w->who[best].runs[i] && n < (int)cap; i++) n += snprintf(out + n, cap - (size_t)n, "%s %#llx", i ? " <" : " (in", (unsigned long long)w->who[best].runs[i]);
                    if (n < (int)cap) n += snprintf(out + n, cap - (size_t)n, ")");
                }
                w->who[best].looks = 0;
                line = 1;
            }
            if (!line && n < (int)cap) n += snprintf(out + n, cap - (size_t)n, " nobody");
            if (n < (int)cap) snprintf(out + n, cap - (size_t)n, "; the game's files: %lld reads of %.1f MB, %.0f ms", (long long)(l->reads[0] - w->reads[0]), (l->reads[1] - w->reads[1]) / 1048576.0, (l->reads[2] - w->reads[2]) / 1e6);
            w->said++, line = 1;
        }
        w->since = 0;
    }
    if (l->since && now - l->since >= STAND_LOOK_NS) {
        if (!w->since) {
            w->since = l->since, w->looks = w->names = 0;
            memcpy(w->code, l->code, sizeof w->code), w->codes = l->codes;
            memcpy(w->reads, w->before, sizeof w->reads);
        }
        w->looks++;
        for (int c = 0; c < l->cores; c++) {
            if (!l->on[c][0]) continue;
            int i = 0;
            while (i < w->names && strcmp(w->who[i].name, l->on[c])) i++;
            if (i == w->names) {
                if (i == (int)(sizeof w->who / sizeof *w->who)) continue;
                snprintf(w->who[i].name, sizeof w->who[i].name, "%s", l->on[c]), w->who[i].looks = 0, w->who[i].same = 0, memset(w->who[i].runs, 0, sizeof w->who[i].runs), w->names++;
            }
            w->who[i].looks++;
            if (l->runs[c][0]) {   /* (the majority's: the callers decide, the innermost address changes from look to look) */
                const int like = !memcmp(w->who[i].runs + 1, l->runs[c] + 1, (STAND_RUNS - 1) * sizeof(uint64_t));
                if (like) w->who[i].same++;
                else if (w->who[i].same) w->who[i].same--;
                if (like || !w->who[i].same) memcpy(w->who[i].runs, l->runs[c], sizeof w->who[i].runs);
            }
        }
    }
    return line;
}
