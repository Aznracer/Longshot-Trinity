"""host/nn_applet.c's nn::crypto::GenerateCryptographicallyRandomBytes hook (PC Longshot's #3959) and the generator under it (host/hos_report_run.c). A save from
a player's own console is linked to a Nintendo Account; it wakes the game's online thread, which asks for random bytes, and the SDK's own function aborts the game
where nothing serves them: 22 s into every start, exit 3 (a PS5 player's imported save, v2.0.0). The hook and hos_guest_range are cut out as they are.

A call in the guest window is the host's (the bytes, then their mark) and the SDK's own never runs; outside it nothing is touched and the SDK's own runs; a generator
that fails part-way leaves the whole range marked. Each of the wrong versions below must be caught. No game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

HOOK = "ENTRY_HOOK_SYM(_ZN2nn6crypto36GenerateCryptographicallyRandomBytesEPvm)"
HEAD = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WINDOW 0x10000ull
static uint8_t window[WINDOW], marked[WINDOW];
typedef struct { uint64_t x[32]; } Ctx;
#define ARG(n) (c->x[n])
#define GP(a) ((void *)((uintptr_t)window + (uint64_t)(a)))
#define HOS_SPACE_END WINDOW
#define ENTRY_HOOK_SYM(sym) int entry_sym_##sym(Ctx *c)
#define HOS_WRITTEN(p, n) written((p), (n))
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static int asked, sdk, marks;
static uint64_t mark_at, mark_n;
static long fail_after = -1;
static void hos_log(const char *f, ...) { (void)f; }
static uint8_t pattern(size_t i) { return (uint8_t)(0x5a + i * 37); }
static int hos_random_bytes(void *out, size_t n) {
    asked++;
    const uint64_t at = (uint64_t)((uintptr_t)out - (uintptr_t)window);
    if (at >= WINDOW || n > WINDOW - at) return 0;
    const size_t k = fail_after < 0 || (size_t)fail_after > n ? n : (size_t)fail_after;
    for (size_t i = 0; i < k; i++) ((uint8_t *)out)[i] = pattern(i);
    return fail_after < 0;
}
static void written(const void *p, uint64_t n) {
    marks++, mark_at = (uint64_t)((uintptr_t)p - (uintptr_t)window), mark_n = n;
    if (mark_at < WINDOW && n <= WINDOW - mark_at) memcpy(marked, window + mark_at, n);
}
"""
TAIL = r"""
static int generate(uint64_t out, uint64_t n) {   /* (as the lifted function: the hook, then the SDK's own when it declines) */
    Ctx c = {{0}};
    c.x[0] = out, c.x[1] = n;
    if (entry_sym__ZN2nn6crypto36GenerateCryptographicallyRandomBytesEPvm(&c)) return 1;
    return sdk++, 0;
}
static void reset(void) { memset(window, 0xee, sizeof window), memset(marked, 0, sizeof marked), asked = sdk = marks = 0, fail_after = -1; }
static int untouched(uint64_t at, uint64_t n) { while (n--) if (window[at++] != 0xee) return 0; return 1; }
int main(void) {
    const uint64_t sizes[] = {1, 16, 32, 256, 257, 1024};
    for (int k = 0; k < 6; k++) {
        const uint64_t n = sizes[k];
        reset();
        CHECK(generate(0x1000, n) == 1 && !sdk && asked == 1 && marks == 1 && mark_at == 0x1000 && mark_n == n);
        for (uint64_t i = 0; i < n; i++) CHECK(window[0x1000 + i] == pattern(i) && marked[i] == pattern(i));   /* (in place when the mark went up) */
        CHECK(untouched(0, 0x1000) && untouched(0x1000 + n, WINDOW - 0x1000 - n));
    }
    reset();
    CHECK(generate(WINDOW - 16, 16) == 1 && !sdk && mark_at == WINDOW - 16);
    reset();
    CHECK(generate(WINDOW, 0) == 1 && !sdk && !asked && !marks);
    const uint64_t out[][2] = {{WINDOW, 16}, {WINDOW - 8, 16}, {WINDOW - 8, ~0ull}, {~0ull, 16}, {0, WINDOW + 1}};
    for (int k = 0; k < 5; k++) {
        reset();
        CHECK(generate(out[k][0], out[k][1]) == 0 && sdk == 1 && !asked && !marks && untouched(0, WINDOW));
    }
    reset(), fail_after = 5;
    CHECK(generate(0x2000, 32) == 0 && sdk == 1 && marks == 1 && mark_at == 0x2000 && mark_n == 32 && untouched(0x2005, 27));
    for (int i = 0; i < 5; i++) CHECK(marked[i] == pattern(i));
    puts("OK");
}
"""
REAL = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hos_report_run.h"
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
int main(void) {
    unsigned char a[1026], b[1024];
    memset(a, 0xee, sizeof a), memset(b, 0xee, sizeof b);
    CHECK(hos_random_bytes(a, 0) == 1 && hos_random_bytes(a + 1, 1024) == 1 && hos_random_bytes(b, 1024) == 1);
    CHECK(a[0] == 0xee && a[1025] == 0xee && memcmp(a + 1, b, 1024));
    for (int piece = 0; piece < 4; piece++) {
        int other = 0;
        for (int i = 0; i < 256; i++) other |= a[1 + piece * 256 + i] != 0xee;
        CHECK(other);
    }
    CHECK(strlen(hos_report_run_id()) == 32 && hos_report_run_id() == hos_report_run_id() && strspn(hos_report_run_id(), "0123456789abcdef") == 32);
    puts("OK");
}
"""
WRONG = {
    "no hook: every call left to the SDK": ("    if (!n) return 1;\n", "    return 0;\n"),
    "a range outside the window handed to the generator": ("    if (!hos_guest_range(out, n)) return 0;\n", ""),
    "a partial failure left unmarked": ("    HOS_WRITTEN(GP(out), n);", "    if (ok) HOS_WRITTEN(GP(out), n);"),
    "the range marked before it is written": ("    const int ok = hos_random_bytes(GP(out), (size_t)n);\n", "    HOS_WRITTEN(GP(out), n); marks--;\n    const int ok = hos_random_bytes(GP(out), (size_t)n); if (ok) return 1;\n"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default=shutil.which("clang") or shutil.which("gcc") or "cc")
    a = ap.parse_args()
    applet = (ROOT / "host/nn_applet.c").read_text(encoding="utf-8")
    assert any(line.startswith(HOOK) for line in applet.splitlines()), "the lift reads lines that start so"
    hook, window = block(applet, HOOK), block((ROOT / "host/hos.h").read_text(encoding="utf-8"), "static inline void *hos_guest_range(")
    with tempfile.TemporaryDirectory() as d:
        src, exe = Path(d) / "t.c", Path(d) / ("t.exe" if sys.platform == "win32" else "t")

        def run(text, *more):
            src.write_text(text, encoding="utf-8")
            subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", "-I", str(ROOT / "host"), str(src), *more, "-o", str(exe)], check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)

        r = run(HEAD + window + "\n" + hook + TAIL)
        assert r.returncode == 0 and r.stdout == "OK\n", r.stdout
        for name, (was, now) in WRONG.items():
            assert hook.count(was) == 1, name
            assert run(HEAD + window + "\n" + hook.replace(was, now) + TAIL).returncode, "not caught: " + name
        r = run(REAL, str(ROOT / "host/hos_report_run.c"), *(["-ladvapi32"] if sys.platform == "win32" else []))
        assert r.returncode == 0 and r.stdout == "OK\n", r.stdout
    print("PASS: the game's random bytes are the host's")


if __name__ == "__main__":
    main()
