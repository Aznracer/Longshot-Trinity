/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.0.5) How much of the game's memory one first touch backs.

   The heap is reserved, and each 64 KiB unit is given memory when the game first touches it: a fault, a signal and three of the kernel's calls (zero_first.h), with every core told of the
   new mapping. The game takes some 530 MB in the two seconds after the ocarina is taken out in Kakariko or in Kokiri Forest with the map open: 8,500 units one by one, while the main
   thread and the render thread ran at two thirds of their speed (v1.0.4's run: 46 fps, 135 late frames of 600). Such memory is written from front to back, so a touch right behind a stretch
   that touches backed takes more each time: 1, 2, 4, 8 and 16 units (1 MiB), as long as the next ones are reserved still. A touch anywhere else takes its one unit, as before. What is
   backed ahead and never touched stays zero, and the reclaim (reclaim_main) takes it back.

   Plain C, no kernel: tests/test_ps5_touch_ahead.py. */
#pragma once
#include <stdint.h>

enum { TOUCH_MOST = 16 };

/* How many units a touch of unit u backs. committed: one byte a unit, not 0 where it has memory. steps: one byte a unit, how many the touch that ended there took. Units in all: count.
   most: 1 with memory short, up to TOUCH_MOST. The caller holds the window's lock and backs [u, u + n) after it */
static inline uint32_t touch_ahead(const uint8_t *committed, uint8_t *steps, uint64_t u, uint64_t count, uint32_t most) {
    uint32_t n = 1;
    if (u && committed[u - 1] && steps[u - 1]) n = 2u * steps[u - 1];
    if (most > TOUCH_MOST) most = TOUCH_MOST;
    if (n > most) n = most ? most : 1;
    uint32_t got = 1;
    while (got < n && u + got < count && !committed[u + got]) got++;
    steps[u + got - 1] = (uint8_t)got;
    return got;
}
