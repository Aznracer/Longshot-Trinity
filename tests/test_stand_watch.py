"""host/stand_watch.h (Longshot Trinity v1.4.7, HOS_STAND_WATCH): a stand of the game's main thread of 25 ms or more has one line, with its length, the code it waits in, who was on the
game's cores meanwhile and what was read; the waits of every frame have none, and none is counted twice. Variants with a rule left out are caught. No threads, no game."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cc", "{cc}"]
FIXTURE = r'''
#include "stand_watch.h"
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n%s\n", __LINE__, #x, line); exit(1); } } while (0)
#define MS 1000000ll
static StandWatch w;
static char line[900];
static int64_t now = 1000 * MS, ended, reads[3];
static int lines;
static StandLook at_now(int64_t since) {
    StandLook l;
    memset(&l, 0, sizeof l);
    l.since = since, l.ended = ended, l.cores = 4, l.codes = 2, l.code[0] = 0x8066189c, l.code[1] = 0x80001234;
    memcpy(l.reads, reads, sizeof reads);
    return l;
}
static void look(int64_t since, const char* a, const char* b) {
    StandLook l = at_now(since);
    snprintf(l.on[0], sizeof l.on[0], "%s", a), snprintf(l.on[2], sizeof l.on[2], "%s", b);
    static int turn;   /* (the code: the same callers at two looks of three, the innermost another each time) */
    if (a[0]) l.runs[0][0] = 0x80100000 + ++turn, l.runs[0][1] = turn % 3 ? 0x80200000 : 0x80300000 + turn, l.runs[0][2] = 0x80400000;
    lines += stand_watch_step(&w, &l, now, now / 1e9, line, sizeof line);
}
/* it stands for so long, looked at every 4 ms; then it runs for a look (or stands again at once) */
static void stand(int64_t ms, const char* a, const char* b, int again) {
    const int64_t since = now + 1 * MS, over = since + ms * MS;
    for (now += 4 * MS; now < over; now += 4 * MS) {
        look(since, a, (now / (4 * MS)) % 2 ? b : "");
        if (now - since < 8 * MS) reads[0] += 1, reads[1] += 5 << 20, reads[2] += 6 * MS;   /* (what it waits for is read as it begins) */
    }
    if (ms >= 12) ended = ms * MS;
    if (!again) look(0, "", "");
}
int main(void) {
    for (int i = 0; i < 100; i++) now += 4 * MS, look(0, "sead::MainThread", "");
    for (int i = 0; i < 50; i++) stand(3 + i % 21, "Presentation Thread", "Worker", 0);   /* (each frame's own waits) */
    CHECK(!lines && !w.since);
    reads[0] += 100, now += 4 * MS, look(0, "", "");
    stand(63, "ModuleSystemWorker3", "LoadThread", 0);
    CHECK(lines == 1);
    CHECK(strstr(line, "stood still for 63 ms") && strstr(line, "in the code at 0x8066189c < 0x80001234;"));
    CHECK(strstr(line, "of 12 looks: ModuleSystemWorker3 12 (in 0x8010"));
    CHECK(strstr(line, " < 0x80200000 < 0x80400000), LoadThread 6;"));
    CHECK(strstr(line, "the game's files: 2 reads of 10.0 MB, 12 ms"));
    puts(line);
    stand(14, "a", "b", 0), stand(24, "a", "b", 0);
    CHECK(lines == 1);
    stand(40, "a", "b", 1), stand(30, "c", "d", 0);   /* (one right after the other) */
    CHECK(lines == 3 && strstr(line, "stood still for 30 ms") && strstr(line, " c ") && !strstr(line, " a "));
    stand(30, "", "", 0);
    CHECK(lines == 4 && strstr(line, "looks: nobody"));
    for (int i = 0; i < 40; i++) {   /* (more names than there is room for) */
        char a[32], b[32];
        snprintf(a, sizeof a, "a rather long name of a thread %d", i), snprintf(b, sizeof b, "b%d", i);
        look(now - 20 * MS - i, a, b);
    }
    ended = 60 * MS, look(0, "", "");
    for (int i = 0; i < 400; i++) stand(26, "a", "b", 0);
    CHECK(w.said == STAND_MOST && lines <= STAND_MOST);
    return 0;
}
'''
BROKEN = {
    "each frame's waits": ("if (l->ended >= STAND_SAY_NS && ", "if ("),
    "said again and again": ("        w->since = 0;\n    }\n    if (l->since &&", "    }\n    if (l->since &&"),
    "the reads of its first milliseconds": ("memcpy(w->reads, w->before, sizeof w->reads);", "memcpy(w->reads, l->reads, sizeof w->reads);"),
    "the names of the one before": ("w->since = l->since, w->looks = w->names = 0;", "w->since = l->since, w->looks = 0;"),
    "looked at too soon": ("if (l->since && now - l->since >= STAND_LOOK_NS) {", "if (l->since) {"),
    "no end to the lines": (" && w->said < STAND_MOST", ""),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cc", default=shutil.which("clang") or shutil.which("gcc") or "cc")
    a = ap.parse_args()
    text = (ROOT / "host/stand_watch.h").read_text(encoding="utf-8")
    thread = (ROOT / "host/hos_thread.c").read_text(encoding="utf-8")
    # (what it goes by is kept for the frame's serial threads always, not only while the frame trace runs)
    assert "if (hos_fps_timing || t->serial) __atomic_store_n(&t->away_at, hos_now_ns()" in thread and "if (stood >= STAND_LOOK_NS) __atomic_store_n(&t->away_long, stood" in thread
    # (a thread that runs: only addresses inside its own stack are read, whatever it writes there meanwhile)
    code = thread[thread.index("static int stand_code("):thread.index("static int stand_look(")]
    assert "(!high || (fp >= low && fp <= high - 16));) {\n        const uint64_t up = G64(fp)" in code
    assert "if (o && !o->run_ctx && o->stack && o->stack_size > 64) stand_code(&o->ctx, l->runs[k], STAND_RUNS, o->stack, o->stack + o->stack_size);" in thread
    assert "hos_stand_watch_start();" in (ROOT / "host/hos_main.c").read_text(encoding="utf-8")

    def run(d, name, change=None):
        w = Path(d) / name
        w.mkdir()
        t = text
        if change:
            assert t.count(change[0]) == 1, "%s: %r is there %d times" % (name, change[0], t.count(change[0]))
            t = t.replace(*change)
        (w / "stand_watch.h").write_text(t, encoding="utf-8")
        (w / "t.c").write_text(FIXTURE, encoding="utf-8")
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Wno-format-truncation", str(w / "t.c"), "-o", str(w / "t")], check=True)
        return subprocess.run([str(w / "t")], capture_output=True, text=True)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good")
        print(r.stdout, end="")
        assert r.returncode == 0, r.stdout
        missed = [name for i, (name, change) in enumerate(BROKEN.items()) if run(d, "broken%d" % i, change).returncode == 0]
        assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: the main thread's long stands, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
