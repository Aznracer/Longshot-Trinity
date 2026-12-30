"""host/late_signal.h (Longshot Trinity v1.5.1, HOS_LATE_WATCH): a run of frames in which the game's word that their data is there came late has its lines, one a kind, with who was seen the
most and in which code; the few ms of every frame have none, a single late frame has none, and one run is not told twice. Broken variants are caught. No threads, no game."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cc", "{cc}"]
FIXTURE = r'''
#include "late_signal.h"
#include <stdlib.h>
#define MS 1000000ll
static LateWatch w;
static char line[LATE_LINE];
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n%s\n", __LINE__, #x, line); exit(1); } } while (0)
static int64_t now = 1000 * MS;
static int told;
static void see(LateLook *l, int kind, const char *name, uint64_t a, uint64_t b, uint64_t c) {
    LateSeen *s = &l->seen[l->n++];
    memset(s, 0, sizeof *s), s->kind = kind, s->code[0] = a, s->code[1] = b, s->code[2] = c;
    snprintf(s->name, sizeof s->name, "%s", name);
}
static void look(int64_t since) {
    static int turn;
    static LateLook l;
    l.since = since, l.n = 0;
    turn++;
    see(&l, LATE_MAIN, "stands", 0x80080188, 0x80070bc0, 0x80706d40);
    see(&l, LATE_ON, "1 tera::FileResourceMgr", 0x83000000 + turn, 0x83001000, 0);   /* (the innermost address another at each look) */
    if (turn % 4 == 0) see(&l, LATE_ON, "2 ModuleSystemWorker2", 0x81000000, 0, 0);
    if (turn % 2) see(&l, LATE_WANTS, "ModuleSystemWorker1 for 1, which tera::FileResourceMgr has", 0, 0, 0);
    told += late_watch_step(&w, &l, now);
}
/* a frame whose word comes after so long, looked at every ms, and the rest of it */
static void frame(int ms) {
    const int64_t since = now;
    for (int i = 0; i < 25; i++, now += MS) look(i < ms ? since : 0);
}
int main(void) {
    for (int i = 0; i < 400; i++) frame(2 + i % 2);
    CHECK(!told && !w.frames);
    frame(14), frame(14);
    for (int i = 0; i < 100; i++) frame(2);
    CHECK(!told && !w.frames);                     /* (two alone: forgotten) */
    for (int i = 0; i < 120; i++) frame(14);
    for (int i = 0; i < 10; i++) frame(2);         /* (a pause in it does not end it) */
    for (int i = 0; i < 60; i++) frame(10);
    CHECK(!told && w.frames == 180);
    for (int i = 0; i < 80 && !told; i++) frame(2);
    CHECK(told >= 1);
    late_watch_line(&w, LATE_MAIN, 681.2, line, sizeof line), puts(line);
    CHECK(strstr(line, "180 frames until 681.2 s, by 11.7 ms and more, 1560 looks; the main thread: stands 1.00 a look in 80080188<80070bc0<80706d40"));
    late_watch_line(&w, LATE_ON, 681.2, line, sizeof line), puts(line);
    CHECK(strstr(line, "on the game's cores: 1 tera::FileResourceMgr 1.00 a look in 83") && strstr(line, "<83001000; 2 ModuleSystemWorker2 0.25 a look in 81000000") );
    late_watch_line(&w, LATE_WANTS, 681.2, line, sizeof line), puts(line);
    CHECK(strstr(line, "waiting for one: ModuleSystemWorker1 for 1, which tera::FileResourceMgr has 0.50 a look"));
    CHECK(!late_watch_line(&w, LATE_STANDS, 681.2, line, sizeof line) && !late_watch_line(&w, LATE_ON, 681.2, line, sizeof line));   /* (nobody; and none told twice) */
    late_watch_clear(&w), told = 0;
    CHECK(w.said == 1 && !w.frames && !w.used);
    for (int i = 0; i < 200; i++) frame(2);
    CHECK(!told);
    char small[40];
    for (int i = 0; i < 20; i++) frame(12);
    for (int k = 0; k < LATE_KINDS; k++) {
        late_watch_line(&w, k, 1, small, sizeof small);
        CHECK(strlen(small) < sizeof small);
    }
    late_watch_clear(&w);
    for (int f = 0; f < 10; f++)   /* (thirty things on the cores: more than a line holds) */
        for (int i = 0; i < 9; i++, now += MS) {
            static LateLook l;
            l.since = now - i * MS - 1, l.n = 0;
            for (int k = 0; k <= 30 - 3 * i; k++) { char name[40]; snprintf(name, sizeof name, "%d A thread with a long name %02d", k % 6, k); see(&l, LATE_ON, name, 0x80000000, 0x80010000 + k, 0x80020000); }
            late_watch_step(&w, &l, now);
        }
    int lines = 0, things = 0;
    for (int n; (n = late_watch_line(&w, LATE_ON, 1, line, sizeof line)); lines++) {
        things += n;
        CHECK(strlen(line) < LATE_LINE && strlen(line) > 200 && !strcmp(line + strlen(line) - 9, "<80020000"));
    }
    CHECK(lines == 2 && things == 19 && w.used >= things);
    puts("ok");
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="clang")
    cc = shutil.which(ap.parse_args().cc)
    if not cc:
        raise SystemExit("no C compiler")
    head = (ROOT / "host/late_signal.h").read_text(encoding="utf-8")
    broken = [("every frame's own wait", "now - l->since >= LATE_FROM_NS", "1"), ("one late frame", "w->frames >= LATE_FEW && ", ""),
              ("the innermost address counts", "a->code[1] || b->code[1] ? !memcmp(a->code + 1, b->code + 1, (LATE_CODES - 1) * sizeof(uint64_t)) : a->code[0] == b->code[0]", "!memcmp(a->code, b->code, sizeof a->code)"),
              ("each look a frame", "if (l->since != w->since) w->late_ns", "w->late_ns"), ("told at once", "now - w->last < LATE_QUIET_NS", "0")]
    with tempfile.TemporaryDirectory(prefix="late-signal-") as tmp:
        def run(i, text):
            d = Path(tmp) / str(i)
            d.mkdir()
            (d / "late_signal.h").write_text(text, encoding="utf-8")
            (d / "t.c").write_text(FIXTURE, encoding="utf-8")
            subprocess.run([cc, "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", str(d / "t.c"), "-o", str(d / "t")], check=True, timeout=60)
            r = subprocess.run([str(d / "t")], capture_output=True, text=True, timeout=30)
            return r.returncode == 0 and r.stdout.rstrip().endswith("ok"), r.stdout
        good, said = run("good", head)
        print(said, end="")
        if not good:
            raise SystemExit(1)
        for i, (what, old, new) in enumerate(broken):
            assert head.count(old) == 1, what
            if run(i, head.replace(old, new))[0]:
                raise SystemExit("not caught: " + what)
    thread, replay, main_c = ((ROOT / p).read_text(encoding="utf-8") for p in ("host/hos_thread.c", "gpu/vk/vk_replay.cpp", "host/hos_main.c"))
    settle = replay[replay.index("void early_start_settle(bool signalled) {"):]
    assert "hos_late_signal(0);" in settle[:settle.index("\n}\n")] and replay.count("hos_late_signal(1);") == 1 and "hos_late_watch_start();" in main_c
    assert 'env_on_or("HOS_LATE_WATCH", normal)' in thread
    print("PASS: what the game does while its word is late, and %d broken variants caught" % len(broken))


if __name__ == "__main__":
    main()
