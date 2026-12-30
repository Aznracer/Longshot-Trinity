/* SPDX-License-Identifier: GPL-3.0-only
   Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.5.1) HOS_VCORE_KEEP: a virtual core stays free for a moment for the frame's worker that left it. The rule alone, no threads: tests/test_vcore_keep.py; hos_thread.c
   has the cores.

   The game ties every thread that loads (its files, resources, texture moves: priorities 19 to 29) to core 1, where one worker of each of its two job systems lives too (priority 16), and
   the frame waits for that worker at each of its dozens of short job steps. On the console a woken worker runs at once in the loader's place. Here the loader has to be asked, comes to a
   checkpoint, lets the core go, and the system wakes the worker: some tens of microseconds, at each step, and the core goes to a loader again as soon as the worker blocks for its next one.
   As a warp song in Kakariko plays, the threads waited for a core 126 times a frame for 86 us each, where it is 63 times and 63 us else (v1.5.0's run of December 28, 2026), and the game's
   word that a frame's data is there came 14 ms late.

   So the core a frame's worker leaves for a block is kept from the threads that are much worse for VC_KEEP_NS, and a worker that asks for its core back looks for it for VC_SPIN_NS before it
   sleeps. A thread kept off for VC_KEEP_MOST_NS in one wait takes any core as before, so the loading goes on under the busiest frame.

   Both ways in turn on a PS5 Pro (December 28, 2026, three warp songs): with cores kept 2 of 144 frames late in the two songs that fell, 25 of 216 as before, and the game's word 2 to 3 ms late
   where it was 6 to 7. In the rest of play, turns on Epona included, there is no difference, 80 frames late of some 10,000 each way, and the loading threads wait longer. So it is on only
   while the game reads the next place in play (gpu/vk/play_cores.h Reading). On all the time there, the lowest 120 frames of three songs were 58.0 fps in one run and 44
   to 51 in the next: the songs' falls had another cause, which is the end of the frame's (gpu/vk/early_start.h TailWait). */
#pragma once
#include <stdint.h>
#include <string.h>

#define VC_KEEP_NS 250000        /* (the waits at the game's barriers are 200 to 380 us long on average) */
#define VC_KEEP_MOST_NS 4000000
#define VC_KEEP_WORSE 3          /* (priorities: from the worker's 16, those from 19 on) */
#define VC_SPIN_NS 20000

typedef struct VcKeep { int64_t until; int priority; } VcKeep;

/* The frame's workers by their names: the two job systems' threads. (Its serial threads are known already, hos_thread_serial) */
static inline int vc_keep_worker(const char *name) { return !strncmp(name, "ModuleSystemWorker", 18) || !strncmp(name, "BaseProcExecutor", 16); }

/* Whether a core kept is closed to a thread of this priority that has waited since `since` */
static inline int vc_keep_bars(const VcKeep *k, int priority, int64_t since, int64_t now) {
    return now < k->until && priority >= k->priority + VC_KEEP_WORSE && now - since < VC_KEEP_MOST_NS;
}
/* ... and for how long from now */
static inline int64_t vc_keep_left(const VcKeep *k, int64_t since, int64_t now) {
    const int64_t a = k->until - now, b = since + VC_KEEP_MOST_NS - now;
    return a < b ? a : b;
}

/* What it is worth, counted for the way in force (0: as before, 1: kept) */
enum { VCK_TAKES, VCK_WAITS, VCK_WAIT_NS, VCK_ASKS, VCK_LET_NS, VCK_RUN_NS, VCK_OTHER_WAITS, VCK_OTHER_NS, VCK_N };
