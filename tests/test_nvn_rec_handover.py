#!/usr/bin/env python3
"""A finished recording handed over in place (PC #4279, Longshot Trinity v0.8.73, host/nvn_native.c rec_hand_over): the pool, the
segments and the copies as they are, with recordings of 16 bytes to 600 KB on 40 command buffers, their handles kept for a while
and given back. Every handle reads the bytes recorded and stays whole while others are recorded; large ones are handed over and
small ones copied; what is counted comes back to nothing. With the switch off, and with the heap in place of the pool, too."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PRE = r'''
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef long long LONG64;
typedef pthread_mutex_t SRWLOCK;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define AcquireSRWLockExclusive pthread_mutex_lock
#define ReleaseSRWLockExclusive pthread_mutex_unlock
#define InterlockedAdd64(p, v) __atomic_add_fetch(p, v, __ATOMIC_SEQ_CST)
#define InterlockedIncrement64(p) InterlockedAdd64(p, 1)
#define InterlockedDecrement64(p) InterlockedAdd64(p, -1)
static int env_on_or(const char *k, int d) { const char *e = getenv(k); return e ? atoi(e) != 0 : d; }
static int env_on(const char *k) { return env_on_or(k, 0); }
static void *hos_xmalloc(size_t n, const char *w) { (void)w; void *p = malloc(n); if (!p) abort(); memset(p, 0xA5, n); return p; }
static volatile LONG64 seg_bytes, seg_count, copy_bytes;
#define COPY_MAGIC 0x59504f43444d43ull
'''
MAIN = r'''
enum { CMDS = 40, KEEP = 200, ROUNDS = 20000 };
typedef struct { uint8_t *copy; size_t n; uint32_t seed; } Kept;
static uint32_t rnd = 12345;
static uint32_t next(void) { return rnd = rnd * 1664525u + 1013904223u; }
static void fill(uint8_t *p, size_t n, uint32_t s) { for (size_t i = 0; i < n; i += 8) { uint64_t v = (uint64_t)s * 0x9E3779B97F4A7C15ull + i; memcpy(p + i, &v, 8); } }
static int same(const uint8_t *p, size_t n, uint32_t s) { for (size_t i = 0; i < n; i += 8) { uint64_t v; memcpy(&v, p + i, 8); if (v != (uint64_t)s * 0x9E3779B97F4A7C15ull + i) return 0; } return 1; }
static void let_go(Kept *k) {
    if (!k->copy) return;
    copy_prefix *p = (copy_prefix *)k->copy - 1;
    if (p->magic != COPY_MAGIC || p->bytes != SEG_PFX + k->n || !same(k->copy, k->n, k->seed)) { printf("a handle is not what was recorded\n"); exit(1); }
    InterlockedAdd64(&copy_bytes, -(LONG64)p->bytes);
    pool_put(p, (unsigned)p->cls);
    k->copy = NULL;
}
int main(void) {
    static cmd_rec r[CMDS];
    static Kept kept[KEEP];
    long handed = 0, copied = 0;
    for (int i = 0; i < ROUNDS; i++) {
        cmd_rec *c = &r[next() >> 8 & 31];
        const uint32_t kind = next() >> 8 & 15, seed = next();
        const size_t n = (kind == 0 ? 8 + next() % 600000 : kind < 6 ? 8 + next() % 60000 : 16 + next() % 2000) & ~(size_t)7;
        c->cur = c->seg;   /* (BeginRecording) */
        for (size_t at = 0; at < n;) {   /* (in pieces: the segment grows under it) */
            size_t piece = (8 + next() % 9000) & ~(size_t)7;
            if (piece > n - at) piece = n - at;
            cmd_reserve_rec(c, piece);
            c->cur += piece, at += piece;
            if ((uintptr_t)c->cur & 7) return 2;
        }
        fill(c->seg, n, seed);
        const size_t cap = seg_cap(c);
        uint8_t *was = c->seg, *copy = rec_hand_over(c);
        if (copy) {
            handed++;
            if (copy != was || SEG_PFX + n <= cap / 4 || seg_cap(c) != cap || c->seg == was || c->cur != c->seg) return 3;
        } else copied++, copy = flatten(c->seg, (size_t)(c->cur - c->seg));
        Kept *k = &kept[next() % KEEP];
        let_go(k);
        *k = (Kept){copy, n, seed};
    }
    for (int i = 0; i < KEEP; i++) let_go(&kept[i]);
    for (int i = 0; i < CMDS; i++) if (r[i].seg) {   /* (cmd_release's) */
        InterlockedAdd64(&seg_bytes, -(LONG64)seg_cap(&r[i])), InterlockedDecrement64(&seg_count);
        pool_put(seg_block(&r[i]), pool_off() ? POOL_MAX + 1 : pool_class(seg_cap(&r[i])));
    }
    printf("%ld handed over, %ld copied; left: %lld B of segments, %lld segments, %lld B of copies\n", handed, copied, seg_bytes, seg_count, copy_bytes);
    if (seg_bytes || seg_count || copy_bytes || !copied) return 4;
    if (env_on_or("HOS_NVN_REC_HANDOVER", 1) ? handed < 500 : handed != 0) return 5;
    for (int c = 0; c <= POOL_MAX; c++) while (pool_head[c]) { void *b = pool_head[c]; pool_head[c] = *(void **)b; free(b); }
    return 0;
}
'''


def block(src, sig):
    at = src.index(sig)
    return src[at:src.index("\n}\n", at) + 3]


def main():
    s = (ROOT / "host/nvn_native.c").read_text(encoding="utf-8")
    reserve = next(l for l in s.splitlines() if "OP_RESERVE" in l and ("#define" in l or "enum" in l))
    code = "\n".join([
        s[s.index("#define POOL_MIN 6"):s.index("static void pool_put(")], block(s, "static void pool_put("), reserve,
        s[s.index("typedef struct { uint64_t owner; uint8_t *seg, *cur, *end; } cmd_rec;"):s.index("#define CMD_CHUNK_BITS")],
        s[s.index("typedef struct { uint64_t magic, bytes, cls; } copy_prefix;"):s.index("/* released copies wait until")],
        block(s, "static void cmd_reserve_rec("), block(s, "static uint8_t *flatten("), block(s, "static uint8_t *rec_hand_over(")])
    if "uint8_t *copy = rec_hand_over(r);\n    if (!copy) copy = flatten(" not in s:
        raise SystemExit("FAIL: EndRecording does not hand its recording over")
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.c", Path(d) / "t"
        c.write_text(PRE + code + MAIN)
        subprocess.run(["gcc", "-O1", "-g", "-Wall", "-Wno-unused-function", "-fsanitize=address", "-include", "stddef.h", str(c), "-o", str(exe), "-lpthread"], check=True)
        for env in ({}, {"HOS_NVN_REC_HANDOVER": "0"}, {"NVN_NO_POOL": "1"}):
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            print(env, r.stdout.strip() or r.stderr[:1500])
            if r.returncode:
                raise SystemExit("FAIL: %d with %s" % (r.returncode, env))
    print("PASS: recordings handed over in place read as recorded, and nothing leaks")


if __name__ == "__main__":
    main()
