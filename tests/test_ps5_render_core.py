#!/usr/bin/env python3
"""The render thread's own core on the console (Longshot Trinity v0.8.78, RX_VK_RENDER_CORE): host/posix/win32_posix.c's hos_ps5_render_core
and the threads' list, built with the console's affinity calls played by a table. While a core is kept no other thread may run on it, those
started meanwhile too, threads that end leave the list, one pinned by its handle keeps its place, and with it off all are where they were."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

C = r'''
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
typedef uintptr_t DWORD_PTR;
typedef struct { pthread_t th; int pinned; void *live_prev, *live_next; } HThread;
static DWORD_PTR process_affinity = 0x1fff;
static void init_process_affinity(void) {}
/* the console's table: where each thread may run */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static struct { pthread_t th; uint64_t mask; int live; } at[4096];
static int n, dead_calls;
int32_t scePthreadSetaffinity(pthread_t th, uint64_t mask) {
    pthread_mutex_lock(&mu);
    int i = n;
    while (i-- > 0 && !(at[i].live && pthread_equal(at[i].th, th))) {}
    if (i < 0) dead_calls++; else at[i].mask = mask;
    pthread_mutex_unlock(&mu);
    return i < 0 ? -1 : 0;
}
static int born(void) { pthread_mutex_lock(&mu); const int i = n++; at[i].th = pthread_self(), at[i].mask = 0x1fff, at[i].live = 1; pthread_mutex_unlock(&mu); return i; }
static uint64_t mask_of(int i) { pthread_mutex_lock(&mu); const uint64_t m = at[i].mask; pthread_mutex_unlock(&mu); return m; }
CUT
static __thread HThread *self;
static HThread *thread_self(void) { return self; }
static volatile int stop, bad;
static void *stays(void *p) { HThread t = {pthread_self(), 0, 0, 0}; self = &t; const int i = born(); live_add(&t); *(volatile int *)p = i + 1; while (!stop) usleep(200); live_drop(&t); pthread_mutex_lock(&mu); at[i].live = 0; pthread_mutex_unlock(&mu); return 0; }
static void *comes(void *p) { (void)p; HThread t = {pthread_self(), 0, 0, 0}; self = &t; const int i = born(); live_add(&t); live_drop(&t); pthread_mutex_lock(&mu); at[i].live = 0; pthread_mutex_unlock(&mu); return 0; }
static void *churn(void *p) { (void)p; for (int i = 0; i < 1500; i++) { pthread_t t; pthread_create(&t, 0, comes, 0); pthread_join(t, 0); } return 0; }
#define CHECK(x) ((x) ? (void)0 : (void)(bad++, printf("line %d: %s\n", __LINE__, #x)))
int main(void) {
    HThread me = {pthread_self(), 0, 0, 0};
    self = &me;
    const int mine = born();
    live_add(&me);
    volatile int id[6] = {0};
    pthread_t t[6], c;
    for (int i = 0; i < 6; i++) pthread_create(&t[i], 0, stays, (void *)&id[i]);
    for (int i = 0; i < 6; i++) while (!id[i]) usleep(100);
    int no = 0;
    CHECK(hos_ps5_render_core(6, &no) == 6 && !no);
    CHECK(mask_of(mine) == 0xc00);
    for (int i = 0; i < 6; i++) CHECK(mask_of(id[i] - 1) == 0x13ff);
    {   /* (one that comes later) */
        volatile int late = 0;
        pthread_t l;
        pthread_create(&l, 0, stays, (void *)&late);
        while (!late) usleep(100);
        CHECK(mask_of(late - 1) == 0x13ff);
        CHECK(hos_ps5_render_core(1, &no) == 7 && mask_of(mine) == 0x3 && mask_of(late - 1) == 0x1ffc);
        CHECK(hos_ps5_render_core(0, &no) == 7 && mask_of(mine) == 0x1fff && mask_of(late - 1) == 0x1fff && mask_of(id[0] - 1) == 0x1fff);
        CHECK(hos_ps5_render_core(7, &no) == -1 && hos_ps5_render_core(-1, &no) == -1 && hos_ps5_render_core(40, &no) == -1);   /* (half a core is the system's) */
        CHECK(mask_of(mine) == 0x1fff && !kept_cpus);
        pthread_create(&c, 0, churn, 0);
        for (int i = 0; i < 4000; i++) hos_ps5_render_core(i % 7, &no), no ? bad++ : 0;   /* (threads coming and going meanwhile) */
        pthread_join(c, 0);
        stop = 1;
        pthread_join(l, 0);
    }
    for (int i = 0; i < 6; i++) pthread_join(t[i], 0);
    CHECK(live_first == &me && !me.live_next && !dead_calls);
    me.pinned = 1;
    CHECK(hos_ps5_render_core(6, &no) == -1);
    puts(bad ? "FAIL" : "PASS: the render thread's core is its own while it is kept, and nothing is left behind");
    return bad != 0;
}
'''


def main():
    src = (ROOT / "host/posix/win32_posix.c").read_text(encoding="utf-8")
    cut = between(src, "static pthread_mutex_t live_mu = PTHREAD_MUTEX_INITIALIZER;", "#endif\n/* A thread this file did not start gives its record back")
    cut += "static HThread *thread_self(void);\n" + block(src, "int hos_ps5_render_core(int core, int *refused) {")
    for f in ("static HThread *thread_self(void) {\n", "static void *thread_entry(void *p) {"):
        assert "live_add(t);" in block(src, f), f
    assert "live_drop(t);" in block(src, "static void thread_done(HThread *t, DWORD code) {")
    rp = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    assert "render_core_tick();" in block(rp, "void replay_thread_main() {")
    assert 'env_int("RX_VK_RENDER_CORE", 0)' in rp   # (off unless asked for)
    broken = {"a thread that comes later runs on the core": ("(uint64_t)process_affinity & ~kept_cpus", "(uint64_t)process_affinity"),
              "the others stay on it": ("mask : all & ~mask);", "mask : all);"),
              "half a core taken": ("(mask & ~all) || ", "")}
    with tempfile.TemporaryDirectory() as tmp:
        for name, change in [(None, None), *broken.items()]:
            text = cut
            if change:
                assert text.count(change[0]) == 1, name
                text = text.replace(*change)
            c, exe = Path(tmp) / "t.c", Path(tmp) / "t"
            c.write_text(C.replace("CUT", text), encoding="utf-8")
            subprocess.run(["cc", "-std=gnu11", "-O1", "-w", str(c), "-o", str(exe), "-pthread"], check=True)
            p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            if name is None:
                print(p.stdout.strip())
            if (p.returncode == 0) != (name is None):
                raise SystemExit(f"FAIL: {name or 'as it is'}\n{p.stdout}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
