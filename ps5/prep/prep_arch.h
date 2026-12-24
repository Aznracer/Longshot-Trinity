/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE) */
/* (longshot-prep on a CPU that is not x86-64, the Mac's VM: the console's x86 time stamp counter and pause, as the renderer's
   PS5 code reads them through host/posix/windows.h, answered by the host's monotonic clock and its own pause) */
#pragma once
#if !defined(__x86_64__)
#ifdef __cplusplus
extern "C" {
#endif
unsigned long long prep_rdtsc(void);
#ifdef __cplusplus
}
#endif
#define __builtin_ia32_rdtsc() prep_rdtsc()
#if defined(__aarch64__)
#define __builtin_ia32_pause() __asm__ __volatile__("yield")
#else
#define __builtin_ia32_pause() ((void)0)
#endif
#endif
