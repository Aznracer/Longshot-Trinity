#!/usr/bin/env python3
"""The console's memcmp and bcmp done 32 bytes at a time (host/ps5/fast_mem.c, Longshot Oberon's FM1): the file compiled as
it is (without __PROSPERO__, so the libc names stay libc's) and longshot_memcmp checked against the C library's memcmp,
by sign, over every length 0 to 300 at every pair of start offsets 0 to 33, each with the first difference at every place
and with none; and HOS_FAST_MEMCMP=0's byte-at-a-time path the same way. Every buffer ends at a page with no access after
it, so a read past either end fails the run."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

MAIN = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
int longshot_memcmp(const void *, const void *, size_t);
int hos_fast_mem_env(void);
static int sign(int v) { return (v > 0) - (v < 0); }
static unsigned char *page_end(void) {   /* (two pages, the second with no access: a buffer's last byte the first's last) */
    unsigned char *p = mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect(p + 4096, 4096, PROT_NONE)) exit(3);
    return p + 4096;
}
static int run(void) {
    unsigned char *ea = page_end(), *eb = page_end();
    int bad = 0;
    long checks = 0;
    for (size_t n = 0; n <= 300; n++)
        for (size_t oa = 0; oa <= 33; oa += 11)
            for (size_t ob = 0; ob <= 33; ob += 3) {
                unsigned char *a = ea - n - oa, *b = eb - n - ob;   /* (oa, ob bytes of slack after: the end moves too) */
                for (size_t i = 0; i < n; i++) a[i] = b[i] = (unsigned char)(i * 37 + n);
                for (long at = -1; at < (long)n; at++) {
                    if (at >= 0) b[at] = (unsigned char)(a[at] ^ (at & 1 ? 0x80 : 0x01));
                    const int want = sign(memcmp(a, b, n)), got = sign(longshot_memcmp(a, b, n));
                    if (want != got && bad++ < 5) printf("n %zu offsets %zu %zu difference at %ld: %d, want %d\n", n, oa, ob, at, got, want);
                    if (want == 0 && longshot_memcmp(a, b, n) != 0) bad++;
                    if (at >= 0) b[at] = a[at];
                    checks++;
                }
            }
    printf("%ld compares\n", checks);
    return bad;
}
int main(void) {
    int bad = run();
    setenv("HOS_FAST_MEMCMP", "0", 1);
    if (hos_fast_mem_env() != 0) bad++;
    bad += run();
    unsetenv("HOS_FAST_MEMCMP");
    if (hos_fast_mem_env() != 1) bad++;
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="clang")   # (no_builtin is clang's, as the console's compiler)
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(MAIN)
        exe = Path(d) / "t"
        subprocess.run([a.cc, "-O2", "-Wall", "-Werror", "-o", str(exe), str(c), str(ROOT / "host/ps5/fast_mem.c")], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        if r.returncode:
            print("test_ps5_fast_memcmp: failed")
            return 1
    print("test_ps5_fast_memcmp: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
