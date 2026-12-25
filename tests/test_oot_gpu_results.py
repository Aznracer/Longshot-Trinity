"""The GPU's results the game reads at a frame's end, a frame older where the GPU is still making them (game/oot_gpu_results.c, the hook sites wait.*).

The file is compiled as it is over a made-up guest (its headers' few names below) and run: a count the GPU has not written is given from the frame
before and set to zero a frame later, none lost and none twice; the exposure's sums come from the renderer's copies with the game's zeros put beside them,
the last ones again where there is no new one; the sky light's block goes to the renderer whole; and with the renderer's order off everything is read
and written where it lies, each read's wait as before. And the sites: the instructions each names, and that a build may be without them.

python -I -B tests/test_oot_gpu_results.py [--cc gcc]
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]

HOST = r"""
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
extern uint8_t mem[1 << 20];
#define GP(a) ((void *)(mem + (a)))
#define MKWVK_CO_RESET_BYTES 0x90
extern volatile int64_t hos_present_count;
static inline void hos_log(const char *f, ...) { (void)f; }
static inline int env_value_off(const char *e) { return !*e || *e == '0'; }
uint64_t hos_region_alloc(uint64_t size, uint64_t align);
int hos_gpu_in_order(void);
int hos_gpu_pending(uint64_t guest, uint64_t size);
int hos_gpu_reset(uint64_t guest, uint64_t from);
int hos_gpu_sums(uint64_t at, uint32_t out[4]);
"""
A64 = r"""
#pragma once
#include <stdint.h>
#include <string.h>
typedef struct Ctx { uint64_t x[32], vreg[32][2]; } Ctx;
#define A64_NOESC
static inline uint64_t recomp_load32(Ctx *c, uint64_t a) { uint32_t v; (void)c; memcpy(&v, GP(a), 4); return v; }
static inline void recomp_store32(Ctx *c, uint64_t a, uint64_t v) { uint32_t w = (uint32_t)v; (void)c; memcpy(GP(a), &w, 4); }
static inline void recomp_store64(Ctx *c, uint64_t a, uint64_t v) { (void)c; memcpy(GP(a), &v, 8); }
"""
MAIN = r"""
#include "game_host.h"
#include "a64.h"
#include "game.h"
int hos_site_wait_count(Ctx *c), hos_site_wait_count_clear(Ctx *c), hos_site_wait_sky_reset(Ctx *c), hos_site_wait_sky_reset_done(Ctx *c);
int hos_site_wait_sum(Ctx *c), hos_site_wait_sum_clear(Ctx *c), hos_site_wait_sums(Ctx *c), hos_site_wait_sums_clear(Ctx *c);
uint8_t mem[1 << 20];
volatile int64_t hos_present_count = 100;
static uint64_t region = 0x80000, pending_at, reset_to;
static int in_order, sums_answer, resets;
static uint32_t sums_now[4];
static uint8_t reset_bytes[0x90];
uint64_t hos_region_alloc(uint64_t size, uint64_t align) { (void)align; const uint64_t at = region; region += size; return at; }
int hos_gpu_in_order(void) { return in_order; }
int hos_gpu_pending(uint64_t g, uint64_t n) { return pending_at >= g && pending_at < g + n; }
int hos_gpu_reset(uint64_t g, uint64_t from) { reset_to = g, resets++, memcpy(reset_bytes, GP(from), 0x90); return 1; }
int hos_gpu_sums(uint64_t at, uint32_t out[4]) { (void)at; memcpy(out, sums_now, 16); return sums_answer; }
static int bad;
#define CHECK(what, ok) do { if (!(ok)) printf("FAIL: %s (line %d)\n", what, __LINE__), bad++; } while (0)
static void put(uint64_t at, uint32_t v) { memcpy(GP(at), &v, 4); }
static uint32_t at(uint64_t a) { uint32_t v; memcpy(&v, GP(a), 4); return v; }
static uint32_t count(Ctx *c, uint64_t slot, uint64_t object) {   /* (f_80354060's load and store of a slot) */
    c->x[8] = slot - 0x1000, c->x[21] = 0x1000, c->x[19] = object, c->vreg[0][1] = 9;
    hos_site_wait_count(c), hos_site_wait_count_clear(c);
    hos_present_count++;
    return c->vreg[0][1] ? ~0u : (uint32_t)c->vreg[0][0];
}
static uint32_t sum(Ctx *c, uint64_t block) {   /* (f_80357060's of its third sum: a load, a store) */
    c->x[21] = block, c->x[8] = 4;
    hos_site_wait_sum(c), hos_site_wait_sum_clear(c);
    return (uint32_t)c->vreg[0][0];
}
int main(int argc, char **argv) {
    Ctx c;
    memset(&c, 0, sizeof c);
    in_order = argc > 1 && !strcmp(argv[1], "on");
    CHECK("no hook come by yet: every read waits", !game_reads_older(0x80354174) && !game_reads_older(0x80357cc8) && !game_reads_older(0x80357d58));
    put(0x2000, 11);
    CHECK("a count that is there is read and set to zero", count(&c, 0x2000, 0x777000) == 11 && at(0x2000) == 0);
    if (!in_order) {
        pending_at = 0x2040, put(0x2040, 12);
        CHECK("the order off: where it lies, whatever is pending", count(&c, 0x2040, 0x777000) == 12 && at(0x2040) == 0);
        c.x[8] = 0x3000, hos_site_wait_sky_reset(&c);
        CHECK("and the block filled where it lies", c.x[8] == 0x3000);
        hos_site_wait_sky_reset_done(&c);
        put(0x4004, 5), sums_answer = 1, sums_now[1] = 50;
        CHECK("and the sums", sum(&c, 0x4000) == 5 && at(0x4004) == 0 && !resets);
        CHECK("each read waits, as before", !game_reads_older(0x80354174) && !game_reads_older(0x80357cc8) && !game_reads_older(0x80357d10) && !game_reads_older(0x80357d58));
        return bad;
    }
    CHECK("the counts' read waits no more, the others still do", game_reads_older(0x80354174) && !game_reads_older(0x80357cc8) && !game_reads_older(0x80357d58));
    /* the GPU a frame behind: each frame's slot still to be written when it is read (three slots in turn) */
    const uint64_t slot[3] = {0x2000, 0x2040, 0x2080};
    pending_at = slot[1];
    CHECK("not written yet: the last one given", count(&c, slot[1], 0x777000) == 11);
    CHECK("and the slot left as it is", at(slot[1]) == 0);
    for (uint32_t f = 2; f < 40; f++) {
        put(slot[(f - 1) % 3], 100 + f - 1);   /* (the GPU gets to the frame before) */
        pending_at = slot[f % 3];
        const uint32_t v = count(&c, slot[f % 3], 0x777000);
        if (v != 100 + f - 1) CHECK("each frame's count once, a frame later", 0);
        if (at(slot[(f - 1) % 3])) CHECK("and its slot set to zero then", 0);
    }
    put(slot[39 % 3], 139), put(slot[40 % 3], 140), pending_at = 0;
    CHECK("the GPU in time again: this frame's", count(&c, slot[40 % 3], 0x777000) == 140);
    CHECK("the one left is gone past, both at zero", !at(slot[0]) && !at(slot[1]) && !at(slot[2]));
    pending_at = slot[0], count(&c, slot[0], 0x777000), hos_present_count += 20, put(slot[0], 77);
    pending_at = slot[1];
    CHECK("an object not seen for a while leaves another's memory alone", count(&c, slot[1], 0x777000) == 0 && at(slot[0]) == 77);
    /* the sky light's block */
    c.x[8] = 0x3000, memset(GP(0x3000), 0x11, 0x90);
    hos_site_wait_sky_reset(&c);
    CHECK("another block to fill", c.x[8] != 0x3000 && game_reads_older(0x80357cc8) && game_reads_older(0x80357d10));
    memset(GP(c.x[8]), 0x22, 0x90);
    hos_site_wait_sky_reset_done(&c);
    CHECK("the renderer gets its bytes and the place", resets == 1 && reset_to == 0x3000 && reset_bytes[0] == 0x22 && reset_bytes[0x8f] == 0x22);
    CHECK("the game's own block is not touched", *(uint8_t *)GP(0x3000) == 0x11);
    hos_site_wait_sky_reset_done(&c);
    CHECK("once", resets == 1);
    /* the exposure's sums */
    put(0x4004, 5), sums_answer = -1;
    CHECK("a block's first read: where it lies", sum(&c, 0x4000) == 5 && at(0x4004) == 0 && game_reads_older(0x80357d58));
    sums_answer = 1, sums_now[1] = 50, put(0x4004, 999);
    CHECK("then from the copies", sum(&c, 0x4000) == 50 && at(0x4004) == 999);
    sums_answer = 0;
    CHECK("no new one: the last again, not the zero", sum(&c, 0x4000) == 50 && at(0x4004) == 999);
    sums_answer = 1, sums_now[1] = 60, sums_now[3] = 8, sums_now[0] = 4;
    CHECK("a new one", sum(&c, 0x4000) == 60);
    c.x[20] = 0x5000, hos_site_wait_sums(&c);
    CHECK("the other block's", (uint32_t)c.vreg[2][0] == 8 && !c.vreg[2][1]);
    put(0x5000, 1), put(0x500c, 2);
    hos_site_wait_sums_clear(&c);
    CHECK("its zeros beside it too", at(0x5000) == 1 && at(0x500c) == 2);
    sums_answer = 0;
    for (int i = 0; i < 8; i++) sum(&c, 0x4000);
    CHECK("no copies for eight looks: the game's own again, from zero", sum(&c, 0x4000) == 0 && at(0x4004) == 0);
    put(0x4004, 6);
    CHECK("and what is added from then on", sum(&c, 0x4000) == 6 && at(0x4004) == 0);
    return bad;
}
"""
SITES = {   # (each hook's instruction, as the file's comment beside it says)
    "wait.count": ("f_80354060", "replace", "bc756900"), "wait.countClear": ("f_80354060", "replace", "b8286abf"),
    "wait.skyReset": ("f_80357060", "after", "8b0802c8 9100c100"), "wait.skyResetDone": ("f_80357060", "before", None),
    "wait.sum": ("f_80357060", "replace", "bc686aa0"), "wait.sumClear": ("f_80357060", "replace", "b8286abf"),
    "wait.sums": ("f_80357060", "replace", "bd400e82"), "wait.sumsClear": ("f_80357060", "replace", "a9007e9f"),
}


def need(cond, why):
    if not cond:
        raise SystemExit("FAIL: " + why)


def entries(path):
    out = {}
    for part in path.read_text(encoding="utf-8").split("[[site]]\n")[1:]:
        name = part.split('name = "')[1].split('"')[0]
        out[name] = part
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="gcc")
    a = ap.parse_args()
    defs = entries(ROOT / "game/sites/sites.toml")
    locs = entries(ROOT / "game/sites/e0f3ccfaf50065ae4ea01eb5aeb13b1a45da3348/locations.toml")
    need({n for n in defs if n.startswith("wait.")} == set(SITES) == {n for n in locs if n.startswith("wait.")}, "the sites are not these eight")
    for name, (function, form, words) in SITES.items():
        need(f'at = "{form}"' in defs[name] and "require = false" in defs[name], f"{name}: its form, or a build must have it")
        need(f'function = "{function}"' in locs[name] and (words is None or f'words = "{words}"' in locs[name]), f"{name}: its place")
    need("offset = 0x5c0" in locs["wait.skyResetDone"], "the fill's end is not after its call")
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        (t / "game_host.h").write_text(HOST, encoding="utf-8")
        (t / "a64.h").write_text(A64, encoding="utf-8")
        (t / "game.h").write_text("#pragma once\n#include <stdint.h>\nint game_reads_older(uint64_t lr);\n", encoding="utf-8")
        (t / "oot_gpu_results.c").write_text((ROOT / "game/oot_gpu_results.c").read_text(encoding="utf-8"), encoding="utf-8")
        (t / "main.c").write_text(MAIN, encoding="utf-8")
        exe = t / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", f"-I{t}", str(t / "main.c"), str(t / "oot_gpu_results.c"), "-o", str(exe)], check=True)
        # (asked for in the console's order, asked for out of it, and, "off", not asked for: every read waits)
        for order, asked in (("on", "1"), ("off", "1"), ("off", None), ("off", "0")):
            env = {k: v for k, v in os.environ.items() if k != "HOS_GPU_RESULTS"}
            if asked is not None:
                env["HOS_GPU_RESULTS"] = asked
            r = subprocess.run([str(exe), order], capture_output=True, text=True, env=env)
            need(r.returncode == 0, f"the order {order}, HOS_GPU_RESULTS {asked}:\n{r.stdout}{r.stderr}")
        env = {k: v for k, v in os.environ.items() if k != "HOS_GPU_RESULTS"}
        need(subprocess.run([str(exe), "on"], capture_output=True, text=True, env=env).returncode != 0, "on without being asked for")
    print("ok: the GPU's results at a frame's end")


if __name__ == "__main__":
    main()
