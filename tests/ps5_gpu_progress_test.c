/* SPDX-License-Identifier: GPL-3.0-or-later
   (Longshot Trinity) ps5/mesa-patches/0009-gpu-progress.patch: radv_ps5_queue_poll, its own lines, with a submission made and run between its two reads, where a thread can lose its
   processor. tests/test_ps5_gpu_progress.py gives it the patch's code (new.inc) and the code before it (old.inc). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct radv_ps5_queue { volatile uint32_t *marker; uint64_t submitted_seq, completed_seq; };
static uint32_t word;
static struct radv_ps5_queue q;
static int reads, at, busy;   /* (at the read of that number the thread stops, and others hand over `busy` submissions that the GPU runs) */
static void stop(void) {
    if (++reads != at) return;
    for (int i = 0; i < busy; i++) q.submitted_seq++, word = (uint32_t)q.submitted_seq;
}
#define p_atomic_read(p) (stop(), __atomic_load_n((p), __ATOMIC_ACQUIRE))
#define p_atomic_cmpxchg(p, was, now) __sync_val_compare_and_swap((p), (was), (now))
#define radv_ps5_cpu_flush(p, n) ((void)(p), (void)(n), stop())   /* (between the two in either order) */
#include POLL

static uint64_t run(uint64_t submitted, uint64_t done, int where, int n) {
    q = (struct radv_ps5_queue){&word, submitted, done};
    word = (uint32_t)done, reads = 0, at = where, busy = n;
    const uint64_t said = radv_ps5_queue_poll(&q);
    at = 0;
    const uint64_t after = radv_ps5_queue_poll(&q);
    return said > q.submitted_seq || after != (uint64_t)(q.submitted_seq - (uint32_t)((uint32_t)q.submitted_seq - word)) ? 1 : 0;
}
int main(void) {
    int wrong = 0, n = 0;
    const uint64_t from[] = {0, 5, 1000, 0xfffffffeull, 0xffffffffull, 0x100000000ull, 0x7fffffffffull};
    for (unsigned i = 0; i < sizeof from / sizeof *from; i++)
        for (int behind = 0; behind < 4; behind++)
            for (int where = 0; where < 7; where++)
                for (int more = 0; more < 4; more++) {
                    if (from[i] < (uint64_t)behind) continue;
                    wrong += (int)run(from[i], from[i] - (uint64_t)behind, where, more), n++;
                }
    printf("%d of %d wrong\n", wrong, n);
    return 0;
}
