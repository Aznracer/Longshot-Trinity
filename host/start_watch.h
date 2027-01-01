/* SPDX-License-Identifier: GPL-3.0-only
   Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v2.0.2) HOS_PS5_START_WATCH: a start of the game that stands still. The rule alone: tests/test_start_watch.py; host/ps5/win32_ps5.c looks twice a second.

   One start of hundreds stayed black: the game drew its empty picture 60 times a second, read no file any more, and never came to its opening movie. The next start, the same in all
   else, was there 17 s after its first picture. So a start that has shown pictures for 40 s, has read nothing for 20 while the pictures kept coming, and has not said that its logo is over
   (nn::oe::FinishStartupLogo) stands. A slow disk does not look like that: it reads. Nor do pipelines being made: the pictures wait for them. And time in which nobody looked (rest mode)
   does not count. */
#pragma once
#include <stdint.h>

#define START_SHOWN_NS 40000000000ll
#define START_QUIET_NS 20000000000ll
#define START_PICTURES 600
typedef struct StartWatch { int64_t shown, quiet, reads, pictures, last; } StartWatch;
/* One look: pictures shown and files read so far, and whether the game is past its start. 1: it stands */
static inline int start_watch_step(StartWatch *w, int64_t now, int64_t pictures, int64_t reads, int past) {
    if (past || pictures <= 0) return 0;
    if (!w->shown) w->shown = w->quiet = now, w->reads = reads, w->pictures = pictures;
    else if (now - w->last > 2000000000ll) w->shown += now - w->last, w->quiet += now - w->last;
    w->last = now;
    if (reads != w->reads) w->quiet = now, w->reads = reads, w->pictures = pictures;
    return now - w->shown >= START_SHOWN_NS && now - w->quiet >= START_QUIET_NS && pictures - w->pictures >= START_PICTURES;
}
