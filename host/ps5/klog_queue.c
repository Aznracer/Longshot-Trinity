/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE), and the authors named below */
/* Standard error between the title and klog: a queue, so that no thread of the game waits for klog.

   (Longshot Trinity, after Grapnel Shot Next by hypnotiqphil, GPL-3.0, github.com/hypnotiqphil/PS5_GrapnelShotNext 896f995f, whose
   measurements these are) klog takes about 11 KB a second, the speed of a serial line. The platform layer's reader of standard error
   gives it each line itself (PS5_PayloadSDK klog.c), so after a burst the pipe is full, and who writes to standard error next stands
   there, holding the stream, until klog has made room: the log's writer, and behind it the driver's report of every 10 s, printed by
   the thread that submits the picture. It measured a freeze of 4.6 s in play, twice in a day.

   Here standard error is one more pipe, whose reader does nothing but read: into 1 MiB, from which a thread of its own feeds klog at
   klog's pace. Every line still goes to klog, later when there are many; a line there is no room for is left out and counted. The
   title's ends wait a moment for what is queued (hos_ps5_klog_drain). Without the pipe or a
   thread, standard error stays as it was. tests/test_ps5_klog_queue.py

   (v1.0.0) The log's own lines go into the 1 MiB directly (hos_ps5_klog_line, from host/hos_thread.c hos_vlog): through the pipe each was a write
   of its own and a wake of the reader, on the thread that logs, and the render thread logs some 70 lines, 18 KB, in one frame every 10 s. */
#if defined(__PROSPERO__) || defined(KLOG_QUEUE_TEST)
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef KQ_BYTES
#define KQ_BYTES (1u << 20)
#endif
#define KQ_PIECE 4096u

static char kq[KQ_BYTES];
static size_t kq_from, kq_n;              /* what waits: kq_n bytes from kq_from on, round the end */
static unsigned long kq_left_out;         /* whole lines not taken since the last word about them */
static int kq_writing;                    /* the feeder has a piece in hand */
static int kq_started, kq_in = -1, kq_out = -1;
static pthread_mutex_t kq_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t kq_some = PTHREAD_COND_INITIALIZER;

/* one line, or the first part of a long one: whole or not at all */
static void kq_put(const char *p, size_t n) {
    pthread_mutex_lock(&kq_lock);
    if (kq_n + n > KQ_BYTES) kq_left_out++;
    else {
        for (size_t at = (kq_from + kq_n) % KQ_BYTES, left = n; left;) {
            const size_t k = left < KQ_BYTES - at ? left : KQ_BYTES - at;
            memcpy(kq + at, p, k), p += k, left -= k, at = (at + k) % KQ_BYTES;
        }
        kq_n += n;
        pthread_cond_signal(&kq_some);
    }
    pthread_mutex_unlock(&kq_lock);
}
/* A line of the log, whole, by the thread that logs it: no call into the system but to wake a feeder that has nothing to do. 0: there is no queue */
int hos_ps5_klog_line(const char *p, size_t n) {
    if (!__atomic_load_n(&kq_started, __ATOMIC_ACQUIRE)) return 0;
    if (n) kq_put(p, n);
    return 1;
}
static void *kq_reader(void *unused) {
    (void)unused;
    static char line[KQ_PIECE], chunk[KQ_PIECE];
    size_t n = 0;
    for (;;) {
        const ssize_t got = read(kq_in, chunk, sizeof chunk);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) return NULL;
        for (ssize_t i = 0; i < got; i++) {
            line[n++] = chunk[i];
            if (chunk[i] == '\n' || n == sizeof line) kq_put(line, n), n = 0;
        }
    }
}
static void kq_write(const char *p, size_t n) {
    while (n) {
        const ssize_t k = write(kq_out, p, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return;
        p += k, n -= (size_t)k;
    }
}
static void *kq_feeder(void *unused) {
    (void)unused;
    static char piece[1024];
    for (;;) {
        pthread_mutex_lock(&kq_lock);
        kq_writing = 0;
        while (!kq_n && !kq_left_out) pthread_cond_wait(&kq_some, &kq_lock);
        size_t n = kq_n < sizeof piece ? kq_n : sizeof piece;
        for (size_t i = 0; i < n; i++) piece[i] = kq[(kq_from + i) % KQ_BYTES];
        kq_from = (kq_from + n) % KQ_BYTES, kq_n -= n;
        unsigned long lost = 0;
        if (!kq_n) lost = kq_left_out, kq_left_out = 0;   /* (said once there is room again, after what was before it) */
        kq_writing = 1;
        pthread_mutex_unlock(&kq_lock);
        kq_write(piece, n);
        if (lost) {
            const int k = snprintf(piece, sizeof piece, "[ps5] klog: %lu lines are not here: it was too slow for them\n", lost);
            kq_write(piece, (size_t)k);
        }
    }
    return NULL;
}
/* Before the title ends: up to ms for klog to have what is queued */
void hos_ps5_klog_drain(int ms) {
    if (!kq_started) return;
    for (int t = 0; t < ms; t += 20) {
        usleep(20000);   /* (first: the reader may still have a line in hand) */
        if (pthread_mutex_trylock(&kq_lock)) continue;   /* (a thread that crashed with a line in hand has it for good) */
        const int done = !kq_n && !kq_writing;
        pthread_mutex_unlock(&kq_lock);
        if (done) return;
    }
}
/* Right after the platform layer has taken standard error (platform.c platform_init). 1: queued from here */
int hos_ps5_klog_queue_start(void) {
    int ends[2];
    if (kq_started || pipe(ends) != 0) return kq_started;
    FILE *const stream = fdopen(ends[1], "w");
    if (!stream) return close(ends[0]), close(ends[1]), 0;
    setvbuf(stream, NULL, _IOLBF, 0);
    fflush(stderr);
    kq_in = ends[0], kq_out = fileno(stderr);
    pthread_t feeder, reader;
    if (pthread_create(&feeder, NULL, kq_feeder, NULL) != 0) return fclose(stream), close(ends[0]), 0;
    pthread_detach(feeder);
    if (pthread_create(&reader, NULL, kq_reader, NULL) != 0) return fclose(stream), close(ends[0]), 0;
    pthread_detach(reader);
    stderr = stream;   /* (as the platform layer does: the console refuses a title's dup2) */
    __atomic_store_n(&kq_started, 1, __ATOMIC_RELEASE);
    return 1;
}
#endif
