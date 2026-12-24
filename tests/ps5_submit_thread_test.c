/* tests/test_ps5_submit_thread.py's: the driver's submit thread (ps5/mesa-patches/0003) over a system whose calls take their time */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SANITIZE_THREAD__   /* (the thread sanitizer does not know C11's threads: the same over pthreads) */
typedef pthread_mutex_t mtx_t;
typedef pthread_cond_t cnd_t;
typedef pthread_t thrd_t;
typedef pthread_once_t once_flag;
enum { mtx_plain, thrd_success = 0 };
#define ONCE_FLAG_INIT PTHREAD_ONCE_INIT
#define call_once pthread_once
#define mtx_init(m, k) pthread_mutex_init(m, NULL)
#define mtx_lock pthread_mutex_lock
#define mtx_unlock pthread_mutex_unlock
#define cnd_init(c) pthread_cond_init(c, NULL)
#define cnd_wait pthread_cond_wait
#define cnd_signal pthread_cond_signal
#define cnd_broadcast pthread_cond_broadcast
#define thrd_create(t, f, a) pthread_create(t, NULL, (void *(*)(void *))(void *)(f), a)
#define thrd_detach pthread_detach
#else
#include <threads.h>
#endif
#include <time.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define p_atomic_add(p, v) __atomic_add_fetch(p, v, __ATOMIC_RELAXED)
#define p_atomic_inc(p) __atomic_add_fetch(p, 1, __ATOMIC_RELAXED)
#define p_atomic_read(p) __atomic_load_n(p, __ATOMIC_RELAXED)
#define p_atomic_set(p, v) __atomic_store_n(p, v, __ATOMIC_RELAXED)
#define p_atomic_xchg(p, v) __atomic_exchange_n(p, v, __ATOMIC_RELAXED)
static uint64_t os_time_get_nano(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
struct ps5_agc_submit_description { void *words; uint32_t word_count; uint8_t flag, padding[3]; };
static uint32_t ran[4096];
static unsigned ran_n, unkicked, kicks, refuse_at = ~0u;
static int32_t sceAgcDriverSubmitDcb(struct ps5_agc_submit_description *d) {
    usleep(100);
    const unsigned n = __atomic_load_n(&ran_n, __ATOMIC_ACQUIRE);
    if (n == __atomic_load_n(&refuse_at, __ATOMIC_ACQUIRE)) return 0x80000001;
    CHECK(d->word_count == 1 && d->flag == 0);
    ran[n] = *(uint32_t *)d->words;
    __atomic_add_fetch(&unkicked, 1, __ATOMIC_ACQ_REL);
    __atomic_store_n(&ran_n, n + 1, __ATOMIC_RELEASE);
    return 0;
}
static int32_t sceAgcSuspendPoint(void) { usleep(300); __atomic_store_n(&unkicked, 0, __ATOMIC_RELEASE); __atomic_add_fetch(&kicks, 1, __ATOMIC_RELEASE); return 0; }
static void radv_ps5_cpu_flush(const void *a, size_t n) { (void)a, (void)n; }
void radv_ps5_submit_times(uint64_t times[5]);
int radv_ps5_submit(uint32_t *words, uint32_t count, volatile uint32_t *marker, uint32_t marker_value);
#include "submit.inc"
int main(int argc, char **argv) {
    const bool handed = argc > 1 && !strcmp(argv[1], "handed");
    static uint32_t w[2000];
    uint64_t t0 = os_time_get_nano(), slowest = 0;
    for (unsigned i = 0; i < 1500; i++) {
        w[i] = i + 7;
        const uint64_t a = os_time_get_nano();
        CHECK(radv_ps5_submit(&w[i], 1, NULL, 0) == 0);
        const uint64_t b = os_time_get_nano() - a;
        if (b > slowest) slowest = b;
        if (i % 12 == 11) usleep(3000);   /* (a frame's submissions, then the next frame) */
    }
    const double caller = (os_time_get_nano() - t0) / 1e6;
    for (int i = 0; i < 4000 && __atomic_load_n(&ran_n, __ATOMIC_ACQUIRE) != 1500; i++) usleep(1000);
    usleep(20000);
    CHECK(ran_n == 1500 && __atomic_load_n(&unkicked, __ATOMIC_ACQUIRE) == 0);   /* (all of them, and none left without its suspend point) */
    for (unsigned i = 0; i < 1500; i++) CHECK(ran[i] == i + 7);
    const unsigned kicked = __atomic_load_n(&kicks, __ATOMIC_ACQUIRE);
    uint64_t t[5];
    radv_ps5_submit_times(t);
    CHECK(t[1] > 100000000 && t[2] && t[3] == kicked);
    if (handed) CHECK(kicked < 1000 && t[4] >= 2 && t[4] <= 64);
    printf("%s: 1500 in order, %u suspend points, the caller held at most %.2f ms, %.0f ms in all\n", argv[1], kicked, slowest / 1e6, caller);
    if (handed) {   /* a refused one is told at a later submission */
        __atomic_store_n(&refuse_at, ran_n, __ATOMIC_RELEASE);
        CHECK(radv_ps5_submit(&w[0], 1, NULL, 0) == 0);
        usleep(50000);
        CHECK(radv_ps5_submit(&w[1], 1, NULL, 0) != 0);
    }
    return 0;
}
