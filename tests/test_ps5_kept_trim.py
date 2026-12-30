#!/usr/bin/env python3
"""The decommitted units' memory given back under pressure (host/ps5/win32_ps5.c kept_trim_pass, Longshot Oberon's
KEPT_PRESSURE): the pass compiled from the source beside stand-ins for the system's release, then run over kept units in
runs of every kind. What it must do: give back only whole pieces aligned to their own size, of units that lie one after
another; keep at least the cap; leave the rest sorted lowest first (commit_units takes runs off the top); keep every unit it
does not give back; and the caps by free memory: 256 MiB from 1 GiB free, 64 under it, 32 under 512 MiB. And what those passes can't give
back for the heap's list (kept_to_pieces, Longshot Trinity v2.0.0): the longest runs first, never under the cap nor over what may be
listed, no more than so many at once, and nothing lost when the list is full."""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def block(text, start):
    i = text.index(start)
    j = text.index("\n}\n", i) + 3
    return text[i:j]


HEAD = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define UNIT 0x10000ULL
static int64_t *free_units;
static size_t free_count;
static uint64_t kept_given;
static int64_t released[4096][2];
static int nreleased;
static int sceKernelReleaseDirectMemory(int64_t start, size_t len) {
    released[nreleased][0] = start, released[nreleased][1] = (int64_t)len, nreleased++;
    return 0;
}
static int64_t listed[4096][2];
static int nlisted, list_room;
static int ps5_heap_piece_give(int64_t start, size_t bytes) {
    if (nlisted >= list_room) return 0;
    listed[nlisted][0] = start, listed[nlisted][1] = (int64_t)bytes, nlisted++;
    return 1;
}
'''

MAIN = r'''
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL:%d %s\n", __LINE__, #x); exit(1); } } while (0)
static unsigned seed = 4242;
static unsigned rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }
int main(void) {
    CHECK(kept_cap_for(2ull << 30) == 256ull << 20);
    CHECK(kept_cap_for(1000ull << 20) == 64ull << 20);
    CHECK(kept_cap_for(400ull << 20) == 32ull << 20);
    for (int trial = 0; trial < 3000; trial++) {
        /* (runs of adjacent units at random places, some on 4 MiB boundaries, some not, in a random order) */
        int64_t all[6000];
        size_t n = 0;
        int64_t at = (int64_t)(rnd() % 64) * (int64_t)UNIT;
        while (n < 5000) {
            const size_t len = 1 + rnd() % 300;
            for (size_t k = 0; k < len && n < 5000; k++) all[n++] = at + (int64_t)(k * UNIT);
            at += (int64_t)((len + 1 + rnd() % 70) * UNIT);
        }
        for (size_t i = n; i > 1; i--) { const size_t j = rnd() % i; const int64_t t = all[i - 1]; all[i - 1] = all[j]; all[j] = t; }
        free_units = malloc(n * sizeof *free_units);
        memcpy(free_units, all, n * sizeof *all);
        free_count = n, nreleased = 0, kept_given = 0;
        const uint64_t cap = (uint64_t)(32 + rnd() % 300) << 20;
        const uint64_t chunk = (uint64_t[]){64, 32, 16}[rnd() % 3];
        kept_trim_pass(cap, chunk);
        /* given back: whole aligned pieces of the units there were, none twice */
        uint64_t given = 0;
        for (int r = 0; r < nreleased; r++) {
            CHECK(released[r][1] == (int64_t)(chunk * UNIT));
            CHECK(released[r][0] % (int64_t)(chunk * UNIT) == 0);
            for (uint64_t k = 0; k < chunk; k++) {
                const int64_t u = released[r][0] + (int64_t)(k * UNIT);
                int found = 0;
                for (size_t i = 0; i < n; i++) found |= all[i] == u;
                CHECK(found);
                for (size_t i = 0; i < free_count; i++) CHECK(free_units[i] != u);
            }
            given += chunk;
        }
        CHECK(given == kept_given);
        CHECK(free_count + given == n);
        /* the cap kept, unless nothing more could be given back; sorted lowest first */
        CHECK(given == 0 || (uint64_t)free_count * UNIT + chunk * UNIT > cap);
        if ((uint64_t)n * UNIT > cap)   /* (sorted when the pass ran; under the cap they are left as the decommits pushed them) */
            for (size_t i = 1; i < free_count; i++) CHECK(free_units[i - 1] < free_units[i]);
        /* and the short runs of what is left, for the heap */
        const size_t left = free_count;
        int64_t *was = malloc((left + 1) * sizeof *was);
        qsort(free_units, free_count, sizeof *free_units, cmp_i64);
        memcpy(was, free_units, left * sizeof *was);
        const uint64_t low = (uint64_t)(rnd() % 200) << 20, there = (uint64_t)(rnd() % 40) << 20, most = (uint64_t)(rnd() % 4 ? 96 : 8) << 20;
        nlisted = 0, list_room = rnd() % 8 ? 4096 : (int)(rnd() % 20);
        const uint64_t units = kept_to_pieces(low, there, most);
        uint64_t sum = 0;
        for (int r = 0; r < nlisted; r++) {
            CHECK(listed[r][1] > 0 && listed[r][1] % (int64_t)UNIT == 0);
            sum += (uint64_t)listed[r][1] / UNIT;
            for (int64_t u = listed[r][0]; u < listed[r][0] + listed[r][1]; u += (int64_t)UNIT) {
                CHECK(bsearch(&u, was, left, sizeof u, cmp_i64));
                CHECK(!bsearch(&u, free_units, free_count, sizeof u, cmp_i64));
            }
        }
        CHECK(sum == units && free_count + units == left && nlisted <= KEPT_PIECES_MOST);
        CHECK(!units || ((uint64_t)free_count * UNIT >= low && there + units * UNIT <= most));
        for (size_t i = 1; i < free_count; i++) CHECK(free_units[i - 1] < free_units[i]);
        if (list_room == 4096 && nlisted < KEPT_PIECES_MOST)   /* (all it may) */
            CHECK((uint64_t)free_count * UNIT < low + UNIT || there + units * UNIT + UNIT > most || !free_count);
        free(was);
        free(free_units);
    }
    /* scattered units alone, as after a long session: the runs of 16 and up go before those of 4 and up, and those before the single ones */
    int64_t odd[40];
    size_t m = 0;
    for (int k = 0; k < 3; k++) odd[m++] = (int64_t)(k * 2 * UNIT);
    for (int k = 0; k < 5; k++) odd[m++] = (int64_t)((100 + k) * UNIT);
    for (int k = 0; k < 20; k++) odd[m++] = (int64_t)((200 + k) * UNIT);
    free_units = odd, free_count = m, nlisted = 0, list_room = 4096;
    CHECK(kept_to_pieces(0, 0, 26 * UNIT) == 26 && nlisted == 3 && listed[0][0] == (int64_t)(200 * UNIT) && listed[1][0] == (int64_t)(100 * UNIT) && listed[2][0] == 0 && free_count == 2);
    /* nothing past the cap: nothing given back */
    int64_t few[4] = {0, (int64_t)UNIT, 2 * (int64_t)UNIT, 3 * (int64_t)UNIT};
    free_units = few, free_count = 4, nreleased = 0;
    kept_trim_pass(1ull << 20, 4);
    CHECK(nreleased == 0 && free_count == 4);
    printf("PASS: kept units given back in aligned whole pieces, the cap kept, the rest sorted, the caps by free memory\n");
    return 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="cc")
    a = ap.parse_args()
    src = (ROOT / "host/ps5/win32_ps5.c").read_text(encoding="utf-8")
    parts = [block(src, "static int cmp_i64(const void *a, const void *b) {"),
             block(src, "static uint64_t kept_cap_for(uint64_t room) {"),
             block(src, "static void kept_trim_pass(uint64_t cap, uint64_t chunk_units) {"),
             "enum { KEPT_PIECES_MOST = 256 };\n" + block(src, "static uint64_t kept_to_pieces(uint64_t cap, uint64_t listed, uint64_t most) {")]
    trim = block(src, "static uint64_t kept_trim(uint64_t room) {")
    if not trim.index("kept_trim_pass(cap, 16)") < trim.index("kept_to_pieces(") < trim.index("pthread_mutex_unlock(&window_lock);"):
        raise SystemExit("FAIL: the short runs are given before the driver's, or without the window's lock")
    for need in ("if (room < floor || now_ms() - trimmed_at >= 1000) {", "if (kept_trim(room)) room = direct_room_now(&pieces);"):
        if need not in src:
            raise SystemExit("FAIL: the memory floor does not trim the kept units: " + need)
    with tempfile.TemporaryDirectory() as tmp:
        c, exe = Path(tmp) / "t.c", Path(tmp) / "t"
        c.write_text(HEAD + "\n".join(parts) + MAIN, encoding="utf-8")
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Wno-unused-function", str(c), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    sys.exit(main())
