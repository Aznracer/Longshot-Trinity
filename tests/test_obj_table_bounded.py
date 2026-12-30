"""The sync objects' table (host/nn_os_sync.c insert_locked) stays bounded while the game makes and finalizes objects at
addresses it never used before, and still finds every live object.

The game makes and finalizes mutexes and events all the time, many of them in heap memory at a new address each time. A
finalized object is a tombstone in its slot until another address takes the slot. Each time half the slots were used,
live objects and tombstones alike, insert_locked made a table twice the size, and the old one stays allocated for the
lookups that read it without the lock. So the table, and the objects a full table holds, grew for the whole session even
with only a few objects alive: about 7 MB a minute in a memory tour (RTX 3090, Linux, a jemalloc heap profile of
obj_lookup, the same area one and three laps apart).

Compiles the real table (find_locked, bury_locked, find_dead_locked, insert_locked, find_unlocked, obj_lookup, drop) from
host/nn_os_sync.c with test_obj_cache_size.py's single-threaded harness (locks and clock stubbed, allocations of 64 KB
and up counted). Checks:

- churn: 25 objects a frame made at new addresses and finalized, for 120,000 frames (33 minutes at 60 fps), beside 3,000
  objects that stay alive: the table never grows past 2^17 slots, the counted large allocations (the tables and the
  objects' chunks: the tombstones a table holds, 30 s of graves, the spares) grow no more in the second half and stay
  under 64 MB, and every one of the 3,000 is found again as the same object at the end;
- HOS_SYNC_TABLE_COMPACT=0: the same churn succeeds and explicitly checks that the table grows past 2^17 slots;
- growth: 200,000 objects alive at once still make the table grow (at least 2^19 slots, at most half of them used), and
  each is found again as the same object;
- sweep (HOS_SYNC_TABLE_SWEEP=1, the PS5's default; 27/12/2026): as on the PS5 after its first places, 190,000 objects alive
  and 800,000 short-lived ones at new addresses after them, some alive for a while, some made again at their address. Without
  the sweep the table holds over 400,000 objects and is compacted; with it at most 100,000 more than are alive (two turns of
  the sweep and 30 s of graves), it is never compacted, an address made again each frame keeps its object but for a few times, and
  every live one is found again as itself.

python -I -B tests/test_obj_table_bounded.py [--cc COMPILER]   (the compiler as test_obj_cache_size.py picks it)
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
import test_obj_cache_size as cache_test  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

MAIN = r'''
static void hos_log(const char *fmt, ...) { (void)fmt; logs++; }
static void require(int ok, const char *m) { if (!ok) { fprintf(stderr, "FAIL: %s\n", m); exit(1); } }
static Obj *counted_lookup(uint64_t key, int kind) { return obj_lookup_real(key, kind); }

static int churn(int expect_growth) {
    enum { LIVE = 3000, PER_FRAME = 25 };
    const long frames = 120000;
    static uint64_t live_keys[LIVE];
    static Obj *live_objs[LIVE];
    for (int i = 0; i < LIVE; i++) {
        live_keys[i] = 0x2000000000ull + (uint64_t)i * 0x40;
        live_objs[i] = obj_lookup_real(live_keys[i], K_MUTEX);
        require(live_objs[i] != NULL, "a live object is made");
    }
    uint64_t key = 0x3000000000ull, peak_cap = 0;
    long long peak_big = 0, half_big = 0;
    for (long f = 0; f < frames; f++) {
        if (f == frames / 2) half_big = peak_big;
        uint64_t keys[PER_FRAME];
        for (int i = 0; i < PER_FRAME; i++) {
            keys[i] = key, key += 0x40;   /* (an address never used before, as heap memory gives) */
            require(obj_lookup_real(keys[i], i & 1 ? K_EVENT : K_MUTEX) != NULL, "a short-lived object is made");
        }
        for (int i = 0; i < PER_FRAME; i++) drop(keys[i]);
        clock_ns += 16666667;
        if (cap > peak_cap) peak_cap = cap;
        if (big_live > peak_big) peak_big = big_live;
    }
    for (int i = 0; i < LIVE; i++)
        require(obj_lookup_real(live_keys[i], K_MUTEX) == live_objs[i], "a live object is found again as itself");
    printf("churn: %ld frames, %ld objects made and finalized: the table at most %llu slots, %.1f MB in large allocations "
           "at most (%.1f MB by half time; %u numbered objects)\n", frames, frames * PER_FRAME, (unsigned long long)peak_cap,
           peak_big / 1048576.0, half_big / 1048576.0, obj_count);
    if (expect_growth) {
        require(peak_cap > (1u << 17), "the table grows past 2^17 slots with compaction off");
    } else {
        require(peak_cap <= (1u << 17), "the table stays at 2^17 slots or fewer while few objects are alive");
        /* (the tombstones a table holds, the graves' 30 s and the spares: a size reached early and kept, not one that grows) */
        require(peak_big <= half_big + (1ll << 20), "the tables and the objects' chunks grow no more in the run's second half");
        require(peak_big < (64ll << 20), "the tables and the objects' chunks stay under 64 MB");
    }
    return 0;
}

static int growth(void) {
    enum { LIVE = 200000 };
    static Obj *objs[LIVE];
    for (int i = 0; i < LIVE; i++) objs[i] = obj_lookup_real(0x4000000000ull + (uint64_t)i * 0x40, K_EVENT);
    for (int i = 0; i < LIVE; i++)
        require(obj_lookup_real(0x4000000000ull + (uint64_t)i * 0x40, K_EVENT) == objs[i], "each live object is found again");
    printf("growth: %d live objects: the table %llu slots, %llu used\n", LIVE, (unsigned long long)cap, (unsigned long long)used);
    require(cap >= (1u << 19) && used * 2 <= cap, "the table grows with the live objects, at most half full");
    return 0;
}

/* swept: what is asked of the run with the sweep on */
static int sweep(int swept) {
    enum { LIVE = 190000, PER_FRAME = 8, HELD = 4096, AGAIN = 8, FRAMES = 100000 };
    static Obj *objs[LIVE], *held[HELD], *again[AGAIN];
    static uint64_t held_keys[HELD];
    for (int i = 0; i < LIVE; i++) objs[i] = obj_lookup_real(0x4000000000ull + (uint64_t)i * 0x40, K_EVENT);
    uint64_t key = 0x3000000000ull;
    int moved = 0;
    const uint32_t first = obj_count;
    uint64_t half = 0;
    for (long f = 0; f < FRAMES; f++) {
        if (f == FRAMES / 2) half = used;
        for (int i = 0; i < PER_FRAME; i++, key += 0x40) {
            Obj *o = obj_lookup_real(key, i & 1 ? K_EVENT : K_MUTEX);
            require(o && o->key == key && o->kind, "a new object is its address's");
            if (i) { drop(key); continue; }
            const int h = f % HELD;   /* (one a frame lives for 4,096 frames) */
            if (held[h]) {
                require(obj_lookup_real(held_keys[h], K_MUTEX) == held[h], "one that lived a while is found as itself");
                drop(held_keys[h]);
            }
            held[h] = o, held_keys[h] = key;
        }
        for (int i = 0; i < AGAIN; i++) {   /* (an object on a stack: made and finalized each frame) */
            const uint64_t k = 0x5000000000ull + (uint64_t)i * 0x40;
            Obj *o = obj_lookup_real(k, K_MUTEX);
            moved += again[i] && again[i] != o;
            again[i] = o;
            drop(k);
        }
        clock_ns += 16666667;
    }
    for (int i = 0; i < LIVE; i++)
        require(obj_lookup_real(0x4000000000ull + (uint64_t)i * 0x40, K_EVENT) == objs[i], "a live object is found again as itself");
    printf("sweep %s: %u objects held for %d alive, %d compactions, %llu of %llu slots used (%llu by half time), an address made again got another object %d times in %d\n", swept ? "on" : "off",
           obj_count, LIVE + HELD, (int)table_log_compacted, (unsigned long long)used, (unsigned long long)cap, (unsigned long long)half, moved, FRAMES * AGAIN);
    uint64_t there = 0, live_n = 0;
    for (uint64_t i = 0; i < cap; i++) {
        there += table[i] != NULL, live_n += table[i] && table[i]->kind;
        require(!table[i] || table[i]->key == table_keys[i], "each slot's key is its object's");
        require(!table[i] || (table[i]->kind ? find_locked(table[i]->key) : find_dead_locked(table[i]->key)) == table[i], "each object in the table is found from its address");
    }
    require(obj_count >= first && there == used && live_n == LIVE + HELD, "the slots used are counted right, and nobody is lost");
    if (swept) {
        require(obj_count < LIVE + HELD + 100000, "the dead are given back");
        require(table_log_compacted == 0 && used < LIVE + HELD + 80000 && used < half + 10000, "the table does not fill up");
        require(moved < 200, "an address made again each frame keeps its object, but for a slot taken by another now and then");
    } else
        require(obj_count > 400000 || table_log_compacted > 0, "without the sweep the dead pile up");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "churn")) return churn(0);
    if (argc > 1 && !strcmp(argv[1], "churn-growth")) return churn(1);
    if (argc > 1 && !strcmp(argv[1], "growth")) return growth();
    if (argc > 1 && !strncmp(argv[1], "sweep", 5)) return sweep(argv[1][5] == '1');
    fprintf(stderr, "usage: churn | churn-growth | growth\n");
    return 2;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cc")
    a = ap.parse_args()
    cc = cache_test.compiler(a.cc)
    if not cc:
        raise SystemExit("SKIP: no C compiler (--cc, CC, LONGSHOT_MINGW, or cc, clang or gcc on PATH)")
    src = (ROOT / "host/nn_os_sync.c").read_text(encoding="utf-8")
    code = (cache_test.ENV_ON_H.read_text(encoding="utf-8") + cache_test.HARNESS + "\n".join(cache_test.source_pieces(src))
            + MAIN)
    failed = []
    with tempfile.TemporaryDirectory() as tmp:
        c = os.path.join(tmp, "obj_table.c")
        exe = os.path.join(tmp, "obj_table.exe" if os.name == "nt" else "obj_table")
        Path(c).write_text(code, encoding="utf-8")
        flags = ["-O2", "-std=gnu11", "-w"]
        if os.name != "nt":
            flags += ["-fsanitize=address,undefined", "-pthread"]
        r = subprocess.run([cc, *flags, c, "-o", exe], capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(r.stdout + r.stderr)
            raise SystemExit("FAIL: the fixture does not build")
        for mode, compact in (("churn", None), ("growth", None), ("churn-growth", "0"), ("sweep0", None), ("sweep1", None), ("churn", "swept")):
            env = dict(os.environ)
            for name in ("HOS_OBJ_CACHE", "HOS_NO_OBJ_CACHE", "HOS_KEEP_DEAD_OBJECTS", "HOS_SYNC_TABLE_LOCK",
                         "HOS_MUTEX_GUEST_ID", "HOS_SYNC_TABLE_COMPACT", "HOS_SYNC_TABLE_SWEEP"):
                env.pop(name, None)   # (each read by the cut code: a developer's own value would change what runs)
            if mode == "sweep1" or compact == "swept":
                env["HOS_SYNC_TABLE_SWEEP"] = "1"
            elif compact:
                env["HOS_SYNC_TABLE_COMPACT"] = compact
                print("HOS_SYNC_TABLE_COMPACT=%s (as before: the table should grow):" % compact)
            r = subprocess.run([exe, mode], capture_output=True, text=True, env=env, timeout=600)
            sys.stdout.write(r.stdout)
            if r.returncode:
                sys.stdout.write(r.stderr)
                failed.append(mode + (" with HOS_SYNC_TABLE_COMPACT=" + compact if compact else ""))
    if failed:
        raise SystemExit("FAIL: " + ", ".join(failed))
    print("ok: test_obj_table_bounded")


if __name__ == "__main__":
    main()
