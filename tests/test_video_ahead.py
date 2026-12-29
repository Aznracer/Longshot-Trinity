"""The movies' pictures decoded ahead on a thread of the decoder's own (host/nn_video.c worker_*, HOS_VIDEO_AHEAD; after Longshot Oberon's VAHEAD1), against the acquire that takes them.

The worker, the queue and dec_acquire are compiled as they are, with POSIX threads under the Windows calls and a decoder that takes 1 ms a picture and 90 ms for a few, as the opening
movie's worst did on a PS5 Pro (154 to 256 of its 5,947 pictures skipped, 70 ms the worst; a player's report, issue 6). A game that takes one every 16.7 ms:
- decoding in the acquire (HOS_VIDEO_AHEAD=0) skips pictures; ahead it skips none, hands them all out in order and never waits long;
- the end of the stream still marks the last picture, and only that;
- a decode under way when the movie is flushed is waited for and thrown away; the decoder's end takes the thread with it.
"""
import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block, between  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]

HARNESS = r"""
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
struct AVPacket { int64_t pts; uint8_t *data; int size; };
struct AVCodecContext { int unused; };
struct AVFrame { int unused; };
struct SwsContext;
typedef long long LONG64;
typedef unsigned long DWORD;
typedef void *LPVOID, *HANDLE;
#define WINAPI
#define INFINITE 0xffffffffu
typedef struct { pthread_mutex_t m; } SRWLOCK;
typedef struct { pthread_cond_t c; } CONDITION_VARIABLE;
static void AcquireSRWLockExclusive(SRWLOCK *l) { pthread_mutex_lock(&l->m); }
static void ReleaseSRWLockExclusive(SRWLOCK *l) { pthread_mutex_unlock(&l->m); }
static int SleepConditionVariableSRW(CONDITION_VARIABLE *v, SRWLOCK *l, unsigned ms, unsigned) {
    if (ms == INFINITE) return pthread_cond_wait(&v->c, &l->m) == 0;
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += ms * 1000000l; while (t.tv_nsec >= 1000000000) t.tv_nsec -= 1000000000, t.tv_sec++;
    return pthread_cond_timedwait(&v->c, &l->m, &t) == 0;
}
static void WakeAllConditionVariable(CONDITION_VARIABLE *v) { pthread_cond_broadcast(&v->c); }
struct Start { DWORD (*fn)(LPVOID); void *arg; };
static void *started(void *p) { Start s = *(Start *)p; delete (Start *)p; s.fn(s.arg); return nullptr; }
static HANDLE CreateThread(void *, size_t, DWORD (*fn)(LPVOID), void *arg, DWORD, DWORD *) { auto *t = new pthread_t; pthread_create(t, nullptr, started, new Start{fn, arg}); return t; }
static void WaitForSingleObject(HANDLE h, unsigned) { pthread_join(*(pthread_t *)h, nullptr); }
static void CloseHandle(HANDLE h) { delete (pthread_t *)h; }
typedef struct { uint64_t x[32]; } Ctx;
#define ARG(n) (c->x[n])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define GP(a) ((void *)(uintptr_t)(a))
#define G64(a) (*(uint64_t *)GP(a))
#define G32(a) (*(uint32_t *)GP(a))
#define HOS_WRITTEN(p, n) ((void)0)
#define AVERROR(e) (-(e))
static inline void hos_writing(const void *, size_t) {}
static LONG64 InterlockedCompareExchange64(volatile LONG64 *p, LONG64, LONG64) { return *p; }
static int video_log(void) { return 0; }
static void hos_log(const char *, ...) {}
static int64_t movie_totals[5];
static int64_t hos_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ll + t.tv_nsec; }
static void hos_sleep_ns(int64_t ns) { struct timespec t = {ns / 1000000000, ns % 1000000000}; nanosleep(&t, nullptr); }
static void *hos_guest_range(uint64_t, uint64_t) { return nullptr; }
static int hos_vcore_away(void) { return 0; }
static void hos_vcore_back(void) {}
static int avcodec_send_packet(AVCodecContext *, AVPacket *) { return 0; }
static void avcodec_flush_buffers(AVCodecContext *) {}
static void av_packet_free(AVPacket **p) { delete *p, *p = nullptr; }

@TYPES@

static void picture_free(Picture *p) { free(p->rgba), free(p->nv12); memset(p, 0, sizeof *p); }
static void pool_rgba(Pool *) {}
static void input_room(Dec *) {}
static void drain(Dec *) {}
static void mf_picture(void *user, const uint8_t *y, const uint8_t *uv, int w, int h, int stride, int64_t pts);
static Dec dec;
static Pool pool;
static void *host_of(uint64_t obj, uint32_t magic) { return magic == DEC_MAGIC ? (void *)&dec : obj == 2 ? (void *)&pool : nullptr; }

@QUEUE@
static void mf_picture(void *user, const uint8_t *, const uint8_t *, int, int, int, int64_t pts) {   // (queue_frame's end)
    Dec *d = (Dec *)user;
    Picture p; memset(&p, 0, sizeof p);
    p.w = p.h = 4, p.pts = pts, p.nv12 = (uint8_t *)calloc(1, 24);
@STAGE@
}
@NEXT@
@PENDING@
@WORKER@
@ACQUIRE@

static int bad;
#define CHECK(x) do { if (!(x)) printf("FAIL: line %d: %s\n", __LINE__, #x), bad = 1; } while (0)
static volatile int decoding_now;
static void decode(void *, const uint8_t *data, size_t, int64_t pts, mf_av1_picture_fn out, void *user) {
    if (!data && !pts) return;   // (the end)
    decoding_now = 1;
    const int n = (int)(pts / 16666667);
    hos_sleep_ns(n % 60 == 30 ? 90000000 : 1000000);
    out(user, nullptr, nullptr, 4, 4, 4, pts);
    decoding_now = 0;
}
static void submit(int n) {   // (a picture, or the end: n < 0)
    Pending *p = (Pending *)calloc(1, sizeof *p);
    static uint8_t some[1];
    if (n >= 0) p->pkt = new AVPacket{n * 16666667ll, some, 1};
    AcquireSRWLockExclusive(&dec.lock);
    if (dec.ptail) dec.ptail->next = p; else dec.phead = p;
    dec.ptail = p, dec.npending++;
    worker_start(&dec);
    if (dec.worker) WakeAllConditionVariable(&dec.cv);
    ReleaseSRWLockExclusive(&dec.lock);
}
static void acquire(void) {
    static uint32_t index; static uint64_t sync;
    Ctx c; memset(&c, 0, sizeof c);
    c.x[0] = (uint64_t)(uintptr_t)&index, c.x[1] = (uint64_t)(uintptr_t)&sync, c.x[2] = 1;
    dec_acquire(&c);
    dec.busy[0] = 0;
}
int main(void) {
    static Av1Decoder av1; av1.decode = decode;
    dec.mf = &dec, dec.av1 = &av1, dec.slots[0] = 2, pool.w = pool.h = 4, pool.count = 1, pool.nv12 = (uint8_t *)calloc(1, 24);
    pthread_mutex_init(&dec.lock.m, nullptr), pthread_cond_init(&dec.cv.c, nullptr);
    const int kMovie = 150;
    int sent = 0, in_order = 1, taken = 0;
    int64_t longest = 0, was = -1;
    for (; sent < 12; sent++) submit(sent);
    int64_t next = hos_now_ns();
    for (int f = 0; f < kMovie + 30 && !dec.slot_last[0]; f++) {
        while (sent <= kMovie && dec.npending < 12) submit(sent < kMovie ? sent : -1), sent++;
        const int64_t t0 = hos_now_ns();
        acquire();
        longest = hos_now_ns() - t0 > longest ? hos_now_ns() - t0 : longest;
        if (dec.last_pts != was) taken++, in_order &= dec.last_pts > was, was = dec.last_pts;
        next += 16666667;
        if (next > hos_now_ns()) hos_sleep_ns(next - hos_now_ns());
    }
    CHECK(in_order && dec.slot_last[0] && dec.last_pts == (kMovie - 1) * 16666667ll);
    printf("%s: %d taken of %d, %d skipped, the longest wait %.0f ms\n", video_ahead() ? "ahead" : "in the acquire", taken, kMovie, (int)dec.skipped, longest / 1e6);
    if (video_ahead()) CHECK(!dec.skipped && taken == kMovie && longest < 40000000 && dec.worker);
    else return dec.skipped > 0 && longest >= 80000000 && !dec.worker ? bad : (printf("FAIL: the old way skipped nothing: the test shows nothing\n"), 1);
    // a flush in the middle of a slow decode: it ends first, and its picture is not shown
    AcquireSRWLockExclusive(&dec.lock); dec.eos = 0; ReleaseSRWLockExclusive(&dec.lock);
    submit(30);
    while (!decoding_now) hos_sleep_ns(1000000);
    AcquireSRWLockExclusive(&dec.lock);
    worker_hold(&dec);
    CHECK(!decoding_now && !dec.decoding && !dec.qn && !dec.phead);
    // the decoder's end, as dec_finalize has it
    dec.quit = 1;
    WakeAllConditionVariable(&dec.cv);
    ReleaseSRWLockExclusive(&dec.lock);
    WaitForSingleObject(dec.worker, INFINITE);
    CloseHandle(dec.worker);
    return bad;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="clang++")
    args = parser.parse_args()
    src = (ROOT / "host/nn_video.c").read_text(encoding="utf-8")

    def through(first, last):
        at = src.index(first)
        return src[at:src.index(last, at) + len(last)]

    defines = "\n".join(re.findall(r"^#define (?:RESULT_NO_OUTPUT|POOL_MAGIC|DEC_MAGIC|MAX_SLOTS|MAX_QUEUE|SYNC_IDLE_TAG|SYNC_IDLE_MASK)\b.*$", src, re.M))
    types = "\n".join((defines, through("typedef struct {\n    int w, h, format, count;", "} Pool;"), through("typedef struct { uint8_t *rgba, *nv12;", "} Picture;"),
                       through("typedef struct Pending {", "} Pending;"), through("typedef void (*mf_av1_picture_fn)", "int64_t pts);"),
                       through("typedef struct {\n    const char *name;", "} Av1Decoder;"), through("typedef struct {\n    AVCodecContext *ctx;", "} Dec;"), "static volatile LONG64 submissions;"))
    frame = block(src, "static void queue_frame(Dec *d, const AVFrame *f) {")
    text = (HARNESS.replace("@TYPES@", types).replace("@QUEUE@", block(src, "static void queue_push(Dec *d, Picture p) {"))
            .replace("@STAGE@", frame[frame.index("    if (d->stage) {"):frame.rindex("}")])
            .replace("@NEXT@", block(src, "static void decode_next(Dec *d) {")).replace("@PENDING@", block(src, "static void decode_pending(Dec *d) {").replace("decode_pending", "decode_pending"))
            .replace("@WORKER@", between(src, "static int video_ahead(void) {", "/* (longshot, issue 2316)" if "/* (longshot, issue 2316)" in src else "static void movie_report(Dec *d) {"))
            .replace("@ACQUIRE@", block(src, "static void dec_acquire(Ctx *c) {")))
    cxx = shutil.which(args.cxx)
    if not cxx:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    with tempfile.TemporaryDirectory(prefix="video-ahead-") as td:
        cpp, exe = Path(td) / "fixture.cpp", Path(td) / "fixture"
        cpp.write_text(text, encoding="utf-8")
        subprocess.run([cxx, "-std=c++17", "-include", str(ROOT / "gpu/vk/compat/longshot_env.h"), "-O1", "-g", "-w", str(cpp), "-o", str(exe), "-lpthread"], check=True)
        for ahead in ("0", ""):
            env = {**os.environ, "HOS_VIDEO_AHEAD": ahead}
            r = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=60)
            print(r.stdout, end="")
            if r.returncode:
                raise SystemExit("FAIL " + r.stderr)
    final = block(src, "static void dec_finalize(Ctx *c) {")
    assert final.index("worker_hold(d);") < final.index("WaitForSingleObject(d->worker, INFINITE);") < final.index("movie_report(d);")
    assert "worker_hold(d);" in block(src, "static void dec_flush(Ctx *c, const char *what) {")
    print("ok")


if __name__ == "__main__":
    main()
