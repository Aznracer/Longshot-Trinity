"""The Debug tab's Infinite rupees (game/oot_tools.c oot_infinite_rupees) over a stand-in for the game's flags, whose adder
queues: the wallet is filled to its size once, not again before the game has taken the first add, again after the rupees are
spent, and never while the size is not known or the row is off. The rupees' hash is their flag's name's (it asked in the
wrong place until v0.8.84 and did nothing). --bug shows the check catches a second add."""
import argparse
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
RUN_ALL_ARGS = ["--cc", "{cc}"]
MAIN = r'''
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct Ctx Ctx;
enum { GAME_FLAG_INT = 1, HOS_OPT_CHEAT_RUPEES = 68 };
static int on = 1, adder = 1, calls, fails;
static int64_t now, have, most, queued;
int rx_option(int id, int otherwise) { return id == HOS_OPT_CHEAT_RUPEES ? on : otherwise; }
static int64_t hos_now_ns(void) { return now; }
static void hos_log(const char *f, ...) { (void)f; }
static int game_has(uint64_t a) { return a == 0x80fe42d0ULL && adder; }
static uint64_t game_flags_mgr(void) { return 0x1000; }
static int game_flag_number(uint64_t mgr, int kind, uint32_t hash, int64_t *v) {
    if (mgr != 0x1000 || kind != GAME_FLAG_INT) return 0;
    if (hash == RUPEES) return *v = have, 1;
    if (hash == RUPEES_MAX) return *v = most, 1;
    return 0;
}
static int game_call(Ctx *c, uint64_t fn, uint64_t frame, int n, const uint64_t *a, uint64_t *r) {
    (void)c, (void)frame, (void)r;
    if (fn != 0x80fe42d0ULL || n != 3 || a[0] != 0x1000 || a[2] != RUPEES) fails++;
    queued += (int32_t)(uint32_t)a[1], calls++;
    return 1;
}
@CODE@
#define CHECK(x) do { if (!(x)) fails++, printf("FAIL line %d: %s (have %d, queued %d, calls %d)\n", __LINE__, #x, (int)have, (int)queued, calls); } while (0)
static void frames(int n) { while (n--) oot_infinite_rupees(NULL), now += 16666667; }
static void game_takes(void) { have += queued, queued = 0; if (have > most) have = most; }
int main(void) {
    have = 20, most = 0;
    frames(100); CHECK(!calls);                       /* (the wallet's size not known yet) */
    most = 99;
    frames(60); CHECK(calls == 1 && queued == 79);    /* (queued, not taken: asked once) */
    game_takes(); CHECK(have == 99);
    frames(200); CHECK(calls == 1);
    have = 59; frames(16); CHECK(calls == 2 && queued == 40);   /* (40 spent) */
    game_takes(), frames(16); CHECK(have == 99 && calls == 2);
    most = 200; frames(16); CHECK(queued == 101); game_takes(), frames(16);   /* (the Adult's Wallet) */
    CHECK(have == 200 && calls == 3);
    have = 0, frames(16), queued = 0; CHECK(calls == 4);        /* (an add the game dropped: again after 2 s) */
    frames(60); CHECK(calls == 4); frames(120); CHECK(calls == 5 && queued == 200); game_takes();
    on = 0, have = 5, frames(200); CHECK(calls == 5);
    on = 1, adder = 0, frames(200); CHECK(calls == 5);
    if (!fails) puts("ok");
    return fails != 0;
}
'''


def murmur3(b):
    m = 0xffffffff
    h = 0
    for i in range(0, len(b) // 4 * 4, 4):
        k = int.from_bytes(b[i:i + 4], "little") * 0xcc9e2d51 & m
        h ^= ((k << 15 | k >> 17) & m) * 0x1b873593 & m
        h = ((h << 13 | h >> 19) & m) * 5 + 0xe6546b64 & m
    t = b[len(b) // 4 * 4:]
    if t:
        k = int.from_bytes(t, "little") * 0xcc9e2d51 & m
        h ^= ((k << 15 | k >> 17) & m) * 0x1b873593 & m
    h ^= len(b)
    h = (h ^ h >> 16) * 0x85ebca6b & m
    h = (h ^ h >> 13) * 0xc2b2ae35 & m
    return h ^ h >> 16


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="cc")
    ap.add_argument("--bug", action="store_true")
    a = ap.parse_args()
    src = (ROOT / "game" / "oot_tools.c").read_text(encoding="utf-8")
    code = src[src.index("#define OOT_RUPEES "):src.index("static void oot_invincible(Ctx *c, uint64_t components) {")]
    rupees, most = murmur3(b"PlayerStatus.CurrentRupee"), 0xe0010a50   # (the wallet's size: PC Longshot's layout::player FLAG_MAX_RUPEES)
    if a.bug:
        code = code.replace("if (have == asked_from && now - asked_at < 2000000000LL) return;", "")
    with tempfile.TemporaryDirectory() as d:
        c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
        c.write_text("#define RUPEES %#xu\n#define RUPEES_MAX %#xu\n" % (rupees, most) + MAIN.replace("@CODE@", code), encoding="utf-8")
        subprocess.run([a.cc, "-std=gnu11", "-Wall", "-Wno-unused", "-O1", str(c), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    if a.bug:
        sys.exit("FAIL: a second add was not caught" if r.returncode == 0 else 0)
    if r.returncode:
        sys.exit("FAIL\n" + r.stdout)
    print("ok: the wallet is filled once, stays full, and only while it can be")


main()
