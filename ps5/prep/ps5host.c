/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
 *
 * ps5host: the PS5 platform layer's kernel and AGC calls (ps5platform/kernel.h, agc.h) on Linux, so that PS5_Mesa's RADV
 * with its PS5 winsys runs on a PC to compile the console's shaders and pipelines into the console's own cache. No GPU:
 * "direct memory" is a sparse memfd, a submission's completion packets (RELEASE_MEM) are carried out on the CPU at once.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <linux/falloc.h>
#include <time.h>
#include <unistd.h>

#include "ps5platform/agc.h"
#include "ps5platform/kernel.h"

/* ---- direct memory: offsets into one sparse memfd, first fit over a list of free ranges ---- */
#define PS5HOST_DIRECT_BYTES ((int64_t)16 << 30)   /* (more than the Pro's 13.2 GiB: never the limit on a PC) */
#define PS5HOST_MAX_RANGES 65536

struct range { int64_t start, end; };
static struct range free_ranges[PS5HOST_MAX_RANGES];
static int free_count = -1;
static int memfd = -1;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

static void init_locked(void) {
   if (free_count >= 0)
      return;
   memfd = memfd_create("ps5host-direct", MFD_CLOEXEC);
   if (memfd < 0 || ftruncate(memfd, PS5HOST_DIRECT_BYTES) != 0) {
      fprintf(stderr, "ps5host: no memfd of %lld bytes: %s\n", (long long)PS5HOST_DIRECT_BYTES, strerror(errno));
      abort();
   }
   free_ranges[0] = (struct range){0, PS5HOST_DIRECT_BYTES};
   free_count = 1;
}

static int64_t align_up(int64_t v, int64_t a) { return a > 1 ? (v + a - 1) / a * a : v; }

int32_t sceKernelAllocateDirectMemory(int64_t search_start, int64_t search_end, size_t length, size_t alignment,
                                      int memory_type, int64_t *physical_start) {
   (void)memory_type;
   if (!length || !physical_start)
      return -1;
   if (alignment < PS5_KERNEL_PAGE_SIZE)
      alignment = PS5_KERNEL_PAGE_SIZE;
   pthread_mutex_lock(&mu);
   init_locked();
   for (int i = 0; i < free_count; i++) {
      int64_t lo = free_ranges[i].start > search_start ? free_ranges[i].start : search_start;
      lo = align_up(lo, (int64_t)alignment);
      int64_t hi = free_ranges[i].end < search_end ? free_ranges[i].end : search_end;
      if (lo + (int64_t)length > hi)
         continue;
      /* split the range around [lo, lo + length) */
      const struct range r = free_ranges[i];
      int n = 0;
      struct range parts[2];
      if (r.start < lo)
         parts[n++] = (struct range){r.start, lo};
      if (lo + (int64_t)length < r.end)
         parts[n++] = (struct range){lo + (int64_t)length, r.end};
      if (n == 0) {
         memmove(&free_ranges[i], &free_ranges[i + 1], (size_t)(free_count - i - 1) * sizeof free_ranges[0]);
         free_count--;
      } else {
         free_ranges[i] = parts[0];
         if (n == 2) {
            if (free_count == PS5HOST_MAX_RANGES) {
               pthread_mutex_unlock(&mu);
               return -1;
            }
            memmove(&free_ranges[i + 2], &free_ranges[i + 1], (size_t)(free_count - i - 1) * sizeof free_ranges[0]);
            free_ranges[i + 1] = parts[1];
            free_count++;
         }
      }
      *physical_start = lo;
      pthread_mutex_unlock(&mu);
      return 0;
   }
   pthread_mutex_unlock(&mu);
   return -1;
}

int32_t sceKernelReleaseDirectMemory(int64_t start, size_t length) {
   pthread_mutex_lock(&mu);
   init_locked();
   int64_t end = start + (int64_t)length;
   /* give the pages back to the system, then put the range back, merged with its neighbours */
   fallocate(memfd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, start, (off_t)length);
   int i = 0;
   while (i < free_count && free_ranges[i].start < start)
      i++;
   if (i > 0 && free_ranges[i - 1].end == start) {
      free_ranges[i - 1].end = end;
      if (i < free_count && free_ranges[i].start == end) {
         free_ranges[i - 1].end = free_ranges[i].end;
         memmove(&free_ranges[i], &free_ranges[i + 1], (size_t)(free_count - i - 1) * sizeof free_ranges[0]);
         free_count--;
      }
   } else if (i < free_count && free_ranges[i].start == end) {
      free_ranges[i].start = start;
   } else if (free_count < PS5HOST_MAX_RANGES) {
      memmove(&free_ranges[i + 1], &free_ranges[i], (size_t)(free_count - i) * sizeof free_ranges[0]);
      free_ranges[i] = (struct range){start, end};
      free_count++;
   }
   pthread_mutex_unlock(&mu);
   return 0;
}

static int prot_of(int protection) {
   int p = 0;
   if (protection & (PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_GPU_READ))
      p |= PROT_READ;
   if (protection & (PS5_KERNEL_PROT_CPU_WRITE | PS5_KERNEL_PROT_GPU_WRITE))
      p |= PROT_WRITE | PROT_READ;
   if (protection & PS5_KERNEL_PROT_CPU_EXEC)
      p |= PROT_EXEC;
   return p;
}

static void *aligned_hint(size_t length, size_t alignment) {
   /* an address of the alignment asked for: reserve more and keep the aligned part */
   if (alignment <= (size_t)sysconf(_SC_PAGESIZE))
      return NULL;
   void *r = mmap(NULL, length + alignment, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
   if (r == MAP_FAILED)
      return NULL;
   uintptr_t a = ((uintptr_t)r + alignment - 1) & ~(uintptr_t)(alignment - 1);
   if (a > (uintptr_t)r)
      munmap(r, a - (uintptr_t)r);
   uintptr_t tail = a + length, end = (uintptr_t)r + length + alignment;
   if (end > tail)
      munmap((void *)tail, end - tail);
   return (void *)a;
}

int32_t sceKernelMapDirectMemory(void **address, size_t length, int protection, int flags, int64_t direct_start,
                                 size_t alignment) {
   pthread_mutex_lock(&mu);
   init_locked();
   pthread_mutex_unlock(&mu);
   void *at = *address;
   int mflags = MAP_SHARED;
   if (flags & PS5_KERNEL_MAP_FIXED) {
      mflags |= MAP_FIXED;
   } else if (!at) {
      at = aligned_hint(length, alignment);
      if (at)
         mflags |= MAP_FIXED;
   }
   void *r = mmap(at, length, prot_of(protection), mflags, memfd, direct_start);
   if (r == MAP_FAILED)
      return -1;
   *address = r;
   return 0;
}

int64_t sceKernelGetDirectMemorySize(void) { return PS5HOST_DIRECT_BYTES; }

int32_t sceKernelAvailableDirectMemorySize(int64_t search_start, int64_t search_end, size_t alignment,
                                           int64_t *physical_start, size_t *available) {
   pthread_mutex_lock(&mu);
   init_locked();
   int64_t best_start = 0, best = 0;
   for (int i = 0; i < free_count; i++) {
      int64_t lo = align_up(free_ranges[i].start > search_start ? free_ranges[i].start : search_start,
                            alignment ? (int64_t)alignment : 1);
      int64_t hi = free_ranges[i].end < search_end ? free_ranges[i].end : search_end;
      if (hi - lo > best)
         best = hi - lo, best_start = lo;
   }
   pthread_mutex_unlock(&mu);
   if (physical_start)
      *physical_start = best_start;
   if (available)
      *available = (size_t)best;
   return 0;
}

int32_t sceKernelMprotect(const void *address, size_t length, int protection) {
   return mprotect((void *)address, length, prot_of(protection)) == 0 ? 0 : -1;
}

int32_t sceKernelReserveVirtualRange(void **address, size_t length, int flags, size_t alignment) {
   void *at = *address;
   int mflags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
   if (flags & PS5_KERNEL_MAP_FIXED)
      mflags |= MAP_FIXED;
   else if (!at && (at = aligned_hint(length, alignment)))
      mflags |= MAP_FIXED;
   void *r = mmap(at, length, PROT_NONE, mflags, -1, 0);
   if (r == MAP_FAILED)
      return -1;
   *address = r;
   return 0;
}

int32_t sceKernelMunmap(void *address, size_t length) { return munmap(address, length) == 0 ? 0 : -1; }

int32_t sceKernelQueryMemoryProtection(void *address, void **start, void **end, uint32_t *protection) {
   (void)address, (void)start, (void)end, (void)protection;
   return -1;
}
int32_t sceKernelAvailableFlexibleMemorySize(size_t *available) {
   if (available)
      *available = (size_t)1 << 30;
   return 0;
}
int32_t sceKernelConfiguredFlexibleMemorySize(size_t *configured) {
   if (configured)
      *configured = (size_t)1 << 30;
   return 0;
}

uint64_t sceKernelReadTsc(void) {
   struct timespec t;
   clock_gettime(CLOCK_MONOTONIC, &t);
   return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
uint64_t sceKernelGetTscFrequency(void) { return 1000000000ull; }

int32_t sceKernelGetSystemSwVersion(struct ps5_kernel_sw_version *version) {
   if (!version)
      return -1;
   memset(version->text, 0, sizeof version->text);
   snprintf(version->text, sizeof version->text, "13.60");
   version->version = 0x13600000u;
   return 0;
}

/* ---- AGC: no GPU. A submission's RELEASE_MEM packets (the completion's sequence number, a timestamp) are written on the
 * CPU as the GPU would at its end, so the winsys's waits are answered at once ---- */
#define PKT_TYPE(h) ((h) >> 30)
#define PKT3_OP(h) (((h) >> 8) & 0xffu)
#define PKT_COUNT(h) (((h) >> 16) & 0x3fffu)
#define OP_RELEASE_MEM 0x49u

int32_t sceAgcInit(uint32_t version) { (void)version; return 0; }
int32_t sceAgcSuspendPoint(void) { return 0; }
int32_t sceAgcDriverSetTFRing(uintptr_t address, uint32_t size) { (void)address, (void)size; return 0; }
int32_t sceAgcDriverGetTFRing(uintptr_t *address, uint32_t *size) {
   if (address) *address = 0;
   if (size) *size = 0;
   return 0;
}
int32_t sceAgcDriverSetHsOffchipParam(uint32_t granularity, uint32_t buffering) { (void)granularity, (void)buffering; return 0; }
int32_t sceAgcDriverGetHsOffchipParam(uint16_t *granularity, uint16_t *buffering) {
   if (granularity) *granularity = 0;
   if (buffering) *buffering = 0;
   return 0;
}
uint32_t sceAgcDriverGetWaitRenderingPacketSizeInDwords(void) { return 0; }
uint32_t sceAgcDriverWaitUntilSafeForRendering(uint32_t **up, uint32_t words, uint32_t reserved, uint32_t video,
                                               int buffer_index) {
   (void)up, (void)words, (void)reserved, (void)video, (void)buffer_index;
   return 0;
}
uint32_t *sceAgcDcbSetFlip(struct ps5_agc_command_buffer *buffer, uint32_t video, int buffer_index, uint32_t mode,
                           int64_t marker) {
   (void)video, (void)buffer_index, (void)mode, (void)marker;
   return buffer ? buffer->up : NULL;
}

int32_t sceAgcDriverSubmitDcb(struct ps5_agc_submit_description *description) {
   if (!description || !description->words)
      return -1;
   const uint32_t *w = description->words;
   const uint32_t n = description->word_count;
   for (uint32_t i = 0; i < n;) {
      const uint32_t h = w[i];
      if (PKT_TYPE(h) == 2) {   /* a type-2 filler */
         i++;
         continue;
      }
      if (PKT_TYPE(h) != 3) {   /* type 0 (registers): skip by its count; anything else ends the walk */
         if (PKT_TYPE(h) == 0) {
            i += PKT_COUNT(h) + 2;
            continue;
         }
         break;
      }
      const uint32_t len = PKT_COUNT(h) + 2;
      if (PKT3_OP(h) == OP_RELEASE_MEM && i + 7 < n) {
         const uint32_t sel = (w[i + 2] >> 29) & 7u;   /* DATA_SEL */
         uint64_t addr = (uint64_t)w[i + 3] | ((uint64_t)w[i + 4] << 32);
         if (addr) {
            if (sel == 1)
               __atomic_store_n((uint32_t *)(uintptr_t)addr, w[i + 5], __ATOMIC_RELEASE);
            else if (sel == 2)
               __atomic_store_n((uint64_t *)(uintptr_t)addr, (uint64_t)w[i + 5] | ((uint64_t)w[i + 6] << 32), __ATOMIC_RELEASE);
            else if (sel == 3)
               __atomic_store_n((uint64_t *)(uintptr_t)addr, sceKernelReadTsc(), __ATOMIC_RELEASE);
         }
      }
      i += len;
   }
   return 0;
}
