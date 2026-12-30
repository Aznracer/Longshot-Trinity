"""HOS_VCORE_KEEP (host/vcore_keep.h, Longshot Trinity v1.5.1): the virtual cores of host/hos_thread.c as they are, with real threads. A frame's worker and three loaders are tied to one
core, and a second worker to another; the main thread hands the workers short steps and waits for both at each. With a core kept for the worker that left it, the worker asks for it far less
often, the steps take less time, and the loaders still get on; no two threads ever hold a core at once, nobody escapes, and a switch in the middle loses nobody. The rule's edges are checked
alone. Broken variants are caught.

python -I -B tests/test_vcore_keep.py [--cxx clang++]
"""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cxx", "{cxx}"]


def block(source, marker):
    start = source.index(marker)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + (";" if source[end:end + 1] == ";" else "")


HARNESS = r"""
#define __PROSPERO__ 1
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <atomic>
typedef void *HANDLE; typedef int BOOL; typedef unsigned long DWORD;
typedef pthread_mutex_t SRWLOCK, *PSRWLOCK;
typedef pthread_cond_t CONDITION_VARIABLE, *PCONDITION_VARIABLE;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define HOS_TLS_SLOTS 64
typedef struct { uint64_t x[32]; volatile int poll; } Ctx;
static int64_t hos_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static volatile int hos_fps_timing;
#define STAND_LOOK_NS 12000000
enum { HOS_CHAIN_WAIT = 1, HOS_CHAIN_WOKE, HOS_CHAIN_SIGNAL, HOS_CHAIN_SLEEP, HOS_CHAIN_AWAKE, HOS_CHAIN_PRESENT };
#define HOS_CHAIN(kind, key) ((void)(kind), (void)(key))
static std::atomic<int> escapes;
static void hos_log(const char *fmt, ...) { if (strstr(fmt, "ran without a core")) escapes++; }
static const char *hos_profiling_dir(void) { return 0; }
static void hos_profiling_event(const char *fmt, ...) { (void)fmt; }
static int hos_cores(void) { return 3; }
static void cv_until(pthread_cond_t *cv, pthread_mutex_t *l, int64_t ns) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
    ns += t.tv_nsec; t.tv_sec += ns / 1000000000, t.tv_nsec = ns % 1000000000;
    pthread_cond_timedwait(cv, l, &t);
}
static BOOL SleepConditionVariableSRW(PCONDITION_VARIABLE cv, PSRWLOCK l, DWORD ms, unsigned long) { cv_until(cv, l, ms * 1000000LL); return 1; }
static std::atomic<int> dozes;
static void hos_posix_cv_srw_ns(CONDITION_VARIABLE *cv, SRWLOCK *l, int64_t ns) { dozes++; cv_until(cv, l, ns); }
static void hos_ps5_cpu_note(void) {}
static void WakeConditionVariable(PCONDITION_VARIABLE cv) { pthread_cond_signal(cv); }
static void AcquireSRWLockExclusive(PSRWLOCK l) { pthread_mutex_lock(l); }
static void ReleaseSRWLockExclusive(PSRWLOCK l) { pthread_mutex_unlock(l); }
@STRUCT@
static thread_local HosThread *cur;
@CORE@
static volatile int core_tls_slot = -1;
static SRWLOCK tls_slot_lock = SRWLOCK_INIT;
static int core_tls_alias_now(void) { return 1; }
static int hos_thread_wrapper_mask(HosThread *t, uint32_t *out) { (void)t; (void)out; return 0; }
static void pin_by_core(HosThread *t) { (void)t; }
@VCORES@
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static void rule(void) {
    CHECK(vc_keep_worker("ModuleSystemWorker1") && vc_keep_worker("BaseProcExecutor5") && !vc_keep_worker("tera::FileResourceMgr") && !vc_keep_worker("BaseProcCreateAndDeleteThread"));
    const VcKeep k = {1000000 + VC_KEEP_NS, 16};
    CHECK(vc_keep_bars(&k, 19, 1000000, 1000000) && vc_keep_bars(&k, 29, 1000000, 1000000 + VC_KEEP_NS - 1));
    CHECK(!vc_keep_bars(&k, 18, 1000000, 1000000));                        /* (nearly as good: no) */
    CHECK(!vc_keep_bars(&k, 29, 1000000, 1000000 + VC_KEEP_NS));           /* (the moment is over) */
    CHECK(!vc_keep_bars(&k, 29, 1000000 - VC_KEEP_MOST_NS, 1000000));      /* (kept off long enough) */
    CHECK(vc_keep_left(&k, 1000000, 1000000) == VC_KEEP_NS && vc_keep_left(&k, 1000100 - VC_KEEP_MOST_NS, 1000000) == 100);
}
static HosThread th[6];
static const char *const names[6] = {"sead::MainThread", "ModuleSystemWorker1", "ModuleSystemWorker2", "tera::FileResourceMgr", "Resource Control", "GeneralFormatAsync_"};
static const int prios[6] = {16, 16, 16, 25, 20, 24}, cores[6] = {0, 1, 2, 1, 1, 1};
static std::atomic<int> holds[3], stop, step, done;
static std::atomic<int64_t> loaded, two;
static pthread_mutex_t jm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t jc = PTHREAD_COND_INITIALIZER;
static void in(int c) { if (holds[c].fetch_add(1)) two++; }
static void out(int c) { holds[c]--; }
static void work(int64_t ns, int c) {   /* (guest code: a look for a request every so often) */
    const int64_t end = hos_now_ns() + ns;
    while (hos_now_ns() < end)
        for (volatile int i = 0; i < 200; i++) {}
    if (cur->vc_kick) { out(c); hos_vcore_checkpoint(); in(c); }
}
template <class F> static void blocked(int c, F f) { out(c); const int away = hos_vcore_away(); f(); if (away) hos_vcore_back(); in(c); }
static void *body(void *arg) {
    const int me = (int)(intptr_t)arg, c = cores[me];
    cur = &th[me];
    hos_vcore_back(); in(c);
    int seen = 0;
    if (me == 1 || me == 2)
        while (!stop) {
            blocked(c, [&] { pthread_mutex_lock(&jm); while (step == seen && !stop) pthread_cond_wait(&jc, &jm); seen = step; pthread_mutex_unlock(&jm); });
            if (stop) break;
            work(15000, c);
            pthread_mutex_lock(&jm); done++; pthread_cond_broadcast(&jc); pthread_mutex_unlock(&jm);
        }
    else
        while (!stop) work(5000, c), loaded++;
    out(c); hos_vcore_away();
    return 0;
}
static double frames(int n, int steps) {   /* (the main thread: ms a frame) */
    const int64_t t0 = hos_now_ns();
    for (int f = 0; f < n; f++) {
        for (int s = 0; s < steps; s++) {
            pthread_mutex_lock(&jm); done = 0, step++; pthread_cond_broadcast(&jc); pthread_mutex_unlock(&jm);
            blocked(0, [&] { pthread_mutex_lock(&jm); while (done < 2) pthread_cond_wait(&jc, &jm); pthread_mutex_unlock(&jm); });
        }
        blocked(0, [] { usleep(3000); });   /* (between two frames the loaders have the core) */
    }
    return (hos_now_ns() - t0) / 1e6 / n - 3;
}
int main(void) {
    rule();
    for (int i = 0; i < 6; i++) {
        snprintf(th[i].name, sizeof th[i].name, "%s", names[i]);
        th[i].priority = prios[i], th[i].core_mask = 1u << cores[i], th[i].mask_set = 1, th[i].ideal_core = cores[i], th[i].frame_worker = !i || vc_keep_worker(names[i]);
        pthread_cond_init(&th[i].vc_cv, 0);
    }
    cur = &th[0]; hos_vcore_back(); in(0);
    pthread_t p[6];
    for (int i = 1; i < 6; i++) pthread_create(&p[i], 0, body, (void *)(intptr_t)i);
    frames(5, 20);
    double ms[2] = {}; int64_t got[2] = {}, was[2][VCK_N], c[2][VCK_N];
    hos_vcore_keep_counts(was);
    for (int r = 0; r < 10; r++) {
        hos_vcore_keep(r & 1);
        const int64_t l = loaded;
        ms[r & 1] += frames(12, 30) / 5, got[r & 1] += loaded - l;
    }
    hos_vcore_keep(0);
    hos_vcore_keep_counts(c);
    for (int k = 0; k < 2; k++) for (int i = 0; i < VCK_N; i++) c[k][i] -= was[k][i];
    stop = 1; pthread_mutex_lock(&jm); pthread_cond_broadcast(&jc); pthread_mutex_unlock(&jm);
    out(0); hos_vcore_away();
    for (int i = 1; i < 6; i++) pthread_join(p[i], 0);
    printf("30 steps: %.2f ms as before, %.2f kept; the worker's asks %lld and %lld; the loaders' work %lld and %lld; %d short dozes\n", ms[0], ms[1], (long long)c[0][VCK_ASKS],
           (long long)c[1][VCK_ASKS], (long long)got[0], (long long)got[1], (int)dozes);
    CHECK(!two && !escapes);
    CHECK(c[0][VCK_TAKES] > 1000 && c[1][VCK_TAKES] > 1000 && c[0][VCK_ASKS] > 300);
    CHECK(c[1][VCK_ASKS] * 2 < c[0][VCK_ASKS]);   /* (it finds its core as it left it) */
    CHECK(got[1] * 10 > got[0]);                  /* (and the loading goes on) */
    CHECK(dozes > 0 && c[1][VCK_OTHER_NS] > 0 && c[0][VCK_LET_NS] > 0 && c[0][VCK_RUN_NS] > 0);
    puts("ok");
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="clang++")
    args = parser.parse_args()
    compiler = shutil.which(args.cxx)
    if not compiler:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    src = (ROOT / "host/hos_thread.c").read_text(encoding="utf-8")
    start = src.index("static SRWLOCK vc_lock = SRWLOCK_INIT;")
    end = src.index("\n#else", src.index("int hos_cv_sleep(void *cv, void *lk, unsigned ms) {", start))
    header = (ROOT / "host/vcore_keep.h").read_text(encoding="utf-8")
    fixture = (HARNESS.replace("@STRUCT@", block(src, "struct HosThread {") + "\ntypedef struct HosThread HosThread;")
               .replace("@CORE@", block(src, "int hos_thread_core(HosThread *t) {")).replace("@VCORES@", src[start:end]))
    broken = [("no core is kept", fixture, "if (vc_keep_on && t->frame_worker) vc_keep[t->vc_held - 1]", "if (0) vc_keep[t->vc_held - 1]", 0),
              ("kept from everyone", fixture, "|| t->frame_worker || t->vc_starved) return 0;", "|| t->vc_starved) return 0;", None),
              ("kept for good", header, "&& now - since < VC_KEEP_MOST_NS", "", 1),
              ("kept past its moment", header, "return now < k->until && ", "return ", 1),
              ("kept from the nearly as good", header, "priority >= k->priority + VC_KEEP_WORSE", "priority > k->priority", 1)]
    with tempfile.TemporaryDirectory(prefix="vcore-keep-") as temporary:
        def run(name, text, head):
            folder = Path(temporary) / name
            folder.mkdir()
            (folder / "vcore_keep.h").write_text(head, encoding="utf-8")
            (folder / "fixture.cpp").write_text(text, encoding="utf-8")
            subprocess.run([compiler, "-std=c++17", "-O1", "-w", "-pthread", "-include", str(ROOT / "gpu/vk/compat/longshot_env.h"), "-include", str(folder / "vcore_keep.h"),
                            str(folder / "fixture.cpp"), "-o", str(folder / "fixture")], check=True, timeout=120)
            r = subprocess.run([str(folder / "fixture")], capture_output=True, text=True, timeout=60)
            return r.returncode == 0 and "ok" in r.stdout, r.stdout
        good, said = run("as_it_is", fixture, header)
        print(said, end="")
        if not good:
            raise SystemExit("the cores kept for the frame's workers")
        caught = 0
        for i, (what, _, old, new, where) in enumerate(broken):
            if where is None:   # (the worker is as good as itself by priority: the rule alone keeps it in; nothing to catch)
                continue
            assert (header if where else fixture).count(old) == 1, what
            good, said = run("broken%d" % i, fixture if where else fixture.replace(old, new), header.replace(old, new) if where else header)
            if good:
                raise SystemExit("not caught: " + what)
            caught += 1
    tick = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    assert "hos_vcore_keep(" in tick
    print("PASS: a core kept for the worker that left it, with real threads; %d broken variants caught" % caught)


if __name__ == "__main__":
    main()
