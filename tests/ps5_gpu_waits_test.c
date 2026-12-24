/* tests/test_ps5_gpu_waits.py's: the driver's submit thread (ps5/mesa-patches/0004) over a stand-in GPU */
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
typedef pthread_mutex_t mtx_t;
typedef pthread_cond_t cnd_t;
typedef pthread_t thrd_t;
typedef pthread_once_t once_flag;
struct u_cnd_monotonic { pthread_cond_t cond; };
enum { mtx_plain, thrd_success = 0 };
#define ONCE_FLAG_INIT PTHREAD_ONCE_INIT
#define call_once pthread_once
#define mtx_init(m, k) pthread_mutex_init(m, NULL)
#define mtx_lock pthread_mutex_lock
#define mtx_unlock pthread_mutex_unlock
#define cnd_init(c) pthread_cond_init(c, NULL)
#define cnd_wait pthread_cond_wait
#define cnd_broadcast pthread_cond_broadcast
#define thrd_create(t, f, a) pthread_create(t, NULL, (void *(*)(void *))(void *)(f), a)
#define thrd_detach pthread_detach
static void u_cnd_monotonic_init(struct u_cnd_monotonic *c) {
    pthread_condattr_t a;
    pthread_condattr_init(&a), pthread_condattr_setclock(&a, CLOCK_MONOTONIC), pthread_cond_init(&c->cond, &a);
}
static void u_cnd_monotonic_wait(struct u_cnd_monotonic *c, mtx_t *m) { pthread_cond_wait(&c->cond, m); }
static void u_cnd_monotonic_timedwait(struct u_cnd_monotonic *c, mtx_t *m, const struct timespec *t) { pthread_cond_timedwait(&c->cond, m, t); }
static void u_cnd_monotonic_signal(struct u_cnd_monotonic *c) { pthread_cond_signal(&c->cond); }
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define MIN2(a, b) ((a) < (b) ? (a) : (b))
#define p_atomic_add(p, v) __atomic_add_fetch(p, v, __ATOMIC_RELAXED)
#define p_atomic_inc(p) __atomic_add_fetch(p, 1, __ATOMIC_RELAXED)
#define p_atomic_read(p) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define p_atomic_set(p, v) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define p_atomic_xchg(p, v) __atomic_exchange_n(p, v, __ATOMIC_RELAXED)
static uint64_t os_time_get_nano(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
struct ps5_agc_submit_description { void *words; uint32_t word_count; uint8_t flag, padding[3]; };

/* the GPU: a ring; one submission after another, 400 us each. It begins one that has had its suspend point; one that has not, at once
   when it comes to it from another (runs-on) or never (stands) */
enum { N = 1200 };
static uint32_t marker;
static struct { uint32_t *words; } ring[N + 4];
static unsigned put, got, kicked_to, kicks;   /* (ring_mu) */
static bool runs_on, busy;
static pthread_mutex_t ring_mu = PTHREAD_MUTEX_INITIALIZER, calls = PTHREAD_MUTEX_INITIALIZER;
static void *gpu(void *u) {
    (void)u;
    for (bool from = false;;) {
        pthread_mutex_lock(&ring_mu);
        const bool go = got < put && (got < kicked_to || (runs_on && from));
        const unsigned at = got;
        uint32_t *w = go ? ring[at].words : NULL;
        busy = go;
        pthread_mutex_unlock(&ring_mu);
        if (!go) { from = false; usleep(20); continue; }
        usleep(400);
        CHECK(*w == at + 1);   /* (in order) */
        __atomic_store_n(&marker, at + 1, __ATOMIC_RELEASE);
        pthread_mutex_lock(&ring_mu);
        got++;
        pthread_mutex_unlock(&ring_mu);
        from = true;
    }
    return NULL;
}
static int32_t sceAgcDriverSubmitDcb(struct ps5_agc_submit_description *d) {
    pthread_mutex_lock(&calls);
    usleep(10);
    pthread_mutex_lock(&ring_mu);
    ring[put++].words = d->words;
    pthread_mutex_unlock(&ring_mu);
    pthread_mutex_unlock(&calls);
    return 0;
}
static int32_t sceAgcSuspendPoint(void) {
    pthread_mutex_lock(&calls);
    pthread_mutex_lock(&ring_mu);
    kicked_to = put, kicks++;
    const bool b = busy;
    pthread_mutex_unlock(&ring_mu);
    usleep(b ? 1000 : 100);
    pthread_mutex_unlock(&calls);
    return 0;
}
static void radv_ps5_cpu_flush(const void *a, size_t n) { (void)a, (void)n; }
int radv_ps5_submit(uint32_t *words, uint32_t count, volatile uint32_t *marker, uint32_t marker_value);
unsigned radv_ps5_wait_nap_us(void);
void radv_ps5_submit_times(uint64_t times[5]);
#include "submit.inc"
int main(int argc, char **argv) {
    runs_on = argc > 1 && !strcmp(argv[1], "runs-on");
    static uint32_t w[N];
    pthread_t t;
    pthread_create(&t, NULL, gpu, NULL);
    CHECK(radv_ps5_wait_nap_us() == 100);
    const uint64_t t0 = os_time_get_nano();
    for (unsigned i = 0; i < N; i++) {   /* (frames of 12, the next begun once the GPU has run the last) */
        w[i] = i + 1;
        usleep(i % 12 < 3 ? 50 : 250);
        CHECK(radv_ps5_submit(&w[i], 1, &marker, i + 1) == 0);
        if (i % 12 == 11)
            for (int k = 0; __atomic_load_n(&marker, __ATOMIC_ACQUIRE) != i + 1; k++) {
                CHECK(k < 100000);   /* (never left standing) */
                usleep(50);
            }
    }
    const double ms = (os_time_get_nano() - t0) / 1e6 / (N / 12);
    usleep(20000);
    pthread_mutex_lock(&ring_mu);
    CHECK(put == N && got == N && kicked_to == N);   /* (all run, none left without its suspend point) */
    const unsigned k = kicks;
    pthread_mutex_unlock(&ring_mu);
    uint64_t times[5];
    radv_ps5_submit_times(times);
    CHECK(times[3] == k);
    printf("%s: %d in order, %u suspend points, %.2f ms a frame\n", argv[1], N, k, ms);
    return 0;
}
