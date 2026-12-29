"""A recording's copy is not let go under a thread that reads it or submits it (Longshot Trinity v1.5.0, host/nvn_native.c free_dead_copies, after PC Longshot's #4051): the code that lets
copies go, cut from the file, with threads that call recordings, submit them, replay them and release them. A copy let go is filled with another recording at once, as the pool's next
user does; no reader and no submission may meet that. The same with the readers not naming themselves and the submissions not counted, as it was: the check must see it."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEAD = r"""
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef long LONG;
typedef long long LONG64;
#define InterlockedAdd64(p, v) __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
#define COPY_MAGIC 0x59504f43444d43ull
typedef struct { uint64_t magic, bytes, cls; } copy_prefix;
typedef struct { copy_prefix *p; uint64_t after; } dead_copy;
static dead_copy *dead;
static size_t ndead, cap_dead;
static volatile LONG64 copy_bytes;
static uint64_t pushed, replayed;
static uint64_t rx_nvn_pushed(void) { return __atomic_load_n(&pushed, __ATOMIC_SEQ_CST); }
static uint64_t rx_nvn_replayed(void) { return __atomic_load_n(&replayed, __ATOMIC_SEQ_CST); }
static uint64_t held_count(void) { return 0; }
static void *hos_xrealloc(void *p, size_t n, const char *why) { (void)why; return realloc(p, n); }
static void pool_put(void *p, unsigned cls);
"""
TAIL = r"""
#define BLOCKS 24
#define WORDS 512
typedef struct { copy_prefix pre; volatile uint64_t w[WORDS]; } Block;
static Block *blocks;
static pthread_mutex_t copy_lock = PTHREAD_MUTEX_INITIALIZER, queue_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t next_gen = 1, let_go;
static volatile int stop, bad;
static void pool_put(void *p, unsigned cls) {   /* (copy_lock held: the next recording is written over it at once) */
    (void)cls;
    Block *b = (Block *)p;
    const uint64_t g = ++next_gen;
    for (int i = 0; i < WORDS; i++) b->w[i] = g;
    let_go++;
    __atomic_store_n(&b->pre.magic, COPY_MAGIC, __ATOMIC_SEQ_CST);
}
static uint64_t whole(const Block *b) {   /* (its recording, 0: two mixed) */
    const uint64_t g = b->w[0];
    for (int i = 1; i < WORDS; i++)
        if (b->w[i] != g) return 0;
    return g;
}
#ifdef AS_BEFORE
#define BEGIN(h) (void)(h)
#define END() (void)0
#define OPEN() (void)0
#define DONE() (void)0
#else
#define BEGIN(h) copy_read_begin(h)
#define END() copy_read_end()
#define OPEN() __atomic_add_fetch(&submits_open, 1, __ATOMIC_SEQ_CST)
#define DONE() __atomic_sub_fetch(&submits_open, 1, __ATOMIC_SEQ_CST)
#endif
static void *caller(void *a) {
    unsigned s = (unsigned)(uintptr_t)a;
    while (!stop) {
        Block *b = &blocks[rand_r(&s) % BLOCKS];
        BEGIN((uint64_t)(uintptr_t)(&b->pre + 1));
        if (__atomic_load_n(&b->pre.magic, __ATOMIC_SEQ_CST) == COPY_MAGIC && !whole(b)) bad = 1;
        END();
    }
    return NULL;
}
#define QUEUE 4096
static struct { Block *b; uint64_t gen; } queue[QUEUE];
static void *submitter(void *a) {
    unsigned s = (unsigned)(uintptr_t)a;
    while (!stop) {
        Block *b = &blocks[rand_r(&s) % BLOCKS];
        OPEN();
        if (__atomic_load_n(&b->pre.magic, __ATOMIC_SEQ_CST) == COPY_MAGIC) {
            const uint64_t g = b->w[0];
            if (rand_r(&s) % 8 == 0) sched_yield();
            pthread_mutex_lock(&queue_lock);
            if (pushed - replayed < QUEUE) queue[pushed % QUEUE].b = b, queue[pushed % QUEUE].gen = g, __atomic_store_n(&pushed, pushed + 1, __ATOMIC_SEQ_CST);
            pthread_mutex_unlock(&queue_lock);
        }
        DONE();
    }
    return NULL;
}
static void *replay(void *a) {
    (void)a;
    while (!stop) {
        const uint64_t at = replayed;
        if (at == rx_nvn_pushed()) { sched_yield(); continue; }
        pthread_mutex_lock(&queue_lock);
        Block *b = queue[at % QUEUE].b;
        const uint64_t g = queue[at % QUEUE].gen;
        pthread_mutex_unlock(&queue_lock);
        if (whole(b) != g) bad = 2;
        __atomic_store_n(&replayed, at + 1, __ATOMIC_SEQ_CST);
    }
    return NULL;
}
int main(void) {
    blocks = (Block *)calloc(BLOCKS, sizeof *blocks);
    for (int i = 0; i < BLOCKS; i++) pool_put(&blocks[i], 0);
    pthread_t t[6];
    for (int i = 0; i < 3; i++) pthread_create(&t[i], NULL, caller, (void *)(uintptr_t)(i + 1));
    for (int i = 3; i < 5; i++) pthread_create(&t[i], NULL, submitter, (void *)(uintptr_t)(i + 1));
    pthread_create(&t[5], NULL, replay, NULL);
    unsigned s = 99;
    for (long k = 0; k < ROUNDS && !bad; k++) {
        pthread_mutex_lock(&copy_lock);
        free_dead_copies();
        Block *b = &blocks[rand_r(&s) % BLOCKS];
        if (b->pre.magic == COPY_MAGIC) {
            __atomic_store_n(&b->pre.magic, 0, __ATOMIC_SEQ_CST);
            dead_copy_add(&b->pre, copy_after());
            free_dead_copies();   /* (a replay that has caught up: it may go now) */
        }
        pthread_mutex_unlock(&copy_lock);
        if (k % 64 == 0) sched_yield();
    }
    stop = 1;
    for (int i = 0; i < 6; i++) pthread_join(t[i], NULL);
    printf("%d %llu %zu\n", bad, (unsigned long long)let_go, dead_unsettled);
    return 0;
}
"""


def main():
    text = (ROOT / "host/nvn_native.c").read_text(encoding="utf-8")
    block = text[text.index("static uint64_t dead_first = UINT64_MAX;"):text.index("static void release_copies(")].replace("static uint64_t held_count(void);\n", "")
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(HEAD + block + TAIL, encoding="utf-8")
        seen = {}
        for name, flags in (("now", ["-DROUNDS=150000"]), ("before", ["-DROUNDS=4000000", "-DAS_BEFORE"])):
            exe = Path(d) / name
            subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wno-unused", *flags, str(c), "-o", str(exe), "-pthread"], check=True)
            seen[name] = [int(x) for x in subprocess.run([str(exe)], capture_output=True, text=True, check=True, timeout=60).stdout.split()]
    assert not seen["now"][0], "a copy was let go under a %s" % ("call" if seen["now"][0] == 1 else "submission")
    assert seen["now"][1] > 1000, "hardly any copy was let go: %d" % seen["now"][1]
    assert seen["before"][0], "the check does not see what it is for"
    body = text[text.index("static void inline_recording("):]
    body = body[:body.index("\n}\n")]
    assert body.index("copy_read_begin(h);") < body.index("check_handle(h);") < body.index("memcpy(r->cur") < body.rindex("copy_read_end();")
    submit = text[text.index("NV(nvnQueueSubmitCommands) {"):]
    submit = submit[:submit.index("\n}\n")]
    assert submit.index("__atomic_add_fetch(&submits_open") < submit.index("check_handle(h[i]);") and submit.count("__atomic_sub_fetch(&submits_open") == 2
    print("PASS: no recording's copy goes under a thread that reads or submits it (%d let go)" % seen["now"][1])


if __name__ == "__main__":
    main()
