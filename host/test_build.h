/* SPDX-License-Identifier: GPL-3.0-only
   Copyright (C) 2026 the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.4.7) 1 in a test build, 0 in a release: a test build measures itself as it is played, so that one ordinary run answers what the next build needs to know. The start
   times the graphics chip (gpu/vk/gpu_units.h), its passes are timed where the most is in view (gpu/vk/pass_timing_self.h), the render thread is sampled there (host/ps5/win32_ps5.c
   HOS_PS5_SAMPLE), and a long stand of the game's main thread is explained (host/stand_watch.h). Each has its own switch, on or off, whatever this says. tests/test_test_build.py: it goes
   by the version's row in the README. */
#pragma once
#define TRINITY_TEST_BUILD 0
/* (v1.4.9) Of what a test build measures, how often: the passes timed (gpu/vk/pass_timing_self.h: at most so many looks of 20 s, each some 2 ms of the render thread's time a frame), and the
   render thread sampled (1) or not. v1.4.8 did all of it, and the player saw it: 56 fps for 20 s at the entrance of Kokiri Forest, twice */
#define TRINITY_TEST_LOOKS 0
#define TRINITY_TEST_SAMPLES 0
/* (v1.6.0) The graphics chip timed at the start (gpu/vk/gpu_units.h), and a picture's way to the screen in play (gpu/vk/end_times.h): 1 or 0. v1.4.6 and v1.5.0 answered both. And no passes
   are timed: v1.5.0's one look of 25 s was the only place Kakariko fell under 60, with 60 before it and after */
#define TRINITY_TEST_UNITS 0
#define TRINITY_TEST_ENDS 0
/* (v1.0.1, after v1.6.0) The game's upscaler made both ways and compared (gpu/vk/network_trial.h): v1.6.0 answered it, and each comparison is a slow frame */
#define TRINITY_TEST_NETWORK 0
/* (v1.5.0) Every picture looked at, small, for a part that is black or a little lighter or darker for one frame (gpu/vk/vk_flicker.cpp): the fog in the graveyard. v1.5.0's last
   run answered it: no part of a picture is off for one frame, the fog's light changes slowly as the camera turns, and that is the game's */
#define TRINITY_TEST_FLICKER 0
/* (v1.5.0) While a warp song's effect plays and the game reads the next place, the threads' cores dealt out both ways in turn and compared (gpu/vk/play_cores.h Trial): no
   difference */
#define TRINITY_TEST_CORES 0
/* (v1.5.1) A virtual core kept for the game's worker that left it, and the cores given out as before, in turn and compared (gpu/vk/keep_trial.h, host/vcore_keep.h):
   better while the next place is read (in two warp songs 2 of 144 frames late, 25 of 216 as before), no difference else. So it is on then alone */
#define TRINITY_TEST_KEEP 0
/* (v1.5.1) What the game does while the renderer waits for its word that a frame's data is there (host/late_signal.h) */
#define TRINITY_TEST_LATE 1
/* (v2.0.0) Who holds the heap: a block noted in each 256 KB asked for, and each of the graphics chip's buffers, with where (gpu/vk/heap_who.h). 650 MB more of it in twenty minutes of play, and nothing said whose */
#define TRINITY_TEST_HEAP 1
