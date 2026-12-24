/* tests/test_ps5_klog_queue.py's: host/ps5/klog_queue.c with a klog of 11 KB a second behind it, as the console's */
#define _GNU_SOURCE
#define KLOG_QUEUE_TEST
#define KQ_BYTES (64u << 10)
#include "../host/ps5/klog_queue.c"
#include <stdlib.h>
#include <time.h>
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static char got[1 << 20];
static size_t got_n;
static int slow_us, klog_end;
static void *klog(void *u) {
    (void)u;
    char c[256];
    for (ssize_t k; (k = read(klog_end, c, sizeof c)) > 0;) {
        if (got_n + (size_t)k < sizeof got) memcpy(got + got_n, c, (size_t)k), __atomic_add_fetch(&got_n, (size_t)k, __ATOMIC_RELEASE);
        usleep((useconds_t)slow_us);
    }
    return NULL;
}
int main(void) {
    int p[2];
    CHECK(!pipe(p));
    FILE *const out = fdopen(p[1], "w");
    setvbuf(out, NULL, _IOLBF, 0);
    stderr = out, klog_end = p[0];
    pthread_t t;
    pthread_create(&t, NULL, klog, NULL);
    slow_us = 200;
    CHECK(hos_ps5_klog_queue_start() == 1 && hos_ps5_klog_queue_start() == 1 && stderr != out);
    /* every line, whole and in its order */
    for (int i = 0; i < 1000; i++) fprintf(stderr, "line %d of a thousand\n", i);
    fflush(stderr);
    hos_ps5_klog_drain(5000);
    usleep(300000);
    const char *at = got;
    for (int i = 0; i < 1000; i++) {
        char want[64];
        const int k = snprintf(want, sizeof want, "line %d of a thousand\n", i);
        CHECK(!strncmp(at, want, (size_t)k));
        at += k;
    }
    CHECK(at == got + got_n);
    /* klog at the console's speed, 1 MB at once: the writer does not wait for it, what has no room is counted, no line is cut */
    slow_us = 23000;
    const size_t before = got_n;
    const double t0 = now();
    for (int i = 0; i < 10000; i++) fprintf(stderr, "a line of the log, number %06d, as long as most of them are, a hundred bytes or so: 0123456789\n", i);
    const double took = now() - t0;
    CHECK(took < 1000);   /* (1 MB at 11 KB a second is 90 s) */
    slow_us = 0;
    hos_ps5_klog_drain(8000);
    usleep(300000);
    got[got_n] = 0;
    const char *said = strstr(got + before, "it was too slow for them\n");
    CHECK(said);
    int whole = 0;
    for (char *l = strtok(got + before, "\n"); l; l = strtok(NULL, "\n")) {
        int n;
        if (sscanf(l, "a line of the log, number %d", &n) == 1) {
            CHECK(!strcmp(l + strlen(l) - 10, "0123456789"));
            whole++;
        }
        else CHECK(strstr(l, "lines are not here"));
    }
    CHECK(whole > 600 && whole < 10000);
    printf("klog_queue: ok (1 MB written in %.0f ms with a klog of 11 KB a second; %d lines kept)\n", took, whole);
    return 0;
}
