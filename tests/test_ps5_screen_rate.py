#!/usr/bin/env python3
"""Less input delay with frame generation (Longshot Trinity v0.8.68, from Longshot Oberon 4.0.2's QL1).

1. host/nn_vi.c period_of compiled with the console's branch beside stand-ins for the screen's refresh and the log: a cap that is
   a whole number of the screen's refreshes (within half a percent) takes that many of them (40 at 119.88 Hz: 25.025 ms; 30 and
   60 at 59.94), any other its round period, HOS_VI_SCREEN_RATE=0 the round periods; the three places that paced by
   1000000000 / fps_max() now pace by it.
2. gpu/vk: present_out gives its presents ids, the presenter thread's from the same count (present_id_next: a swapchain's ids go
   up across both); frame generation's pacing thread waits for room before each present (present_wait_room); RX_VK_ANTILAG_QUEUE
   0 by default on the console only."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def body(src, start):
    i = src.index(start)
    depth, j = 0, src.index("{", i)
    for k in range(j, len(src)):
        depth += src[k] == "{"
        depth -= src[k] == "}"
        if depth == 0:
            return src[i:k + 1]
    raise ValueError(start)


HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static int screen_mhz = 119880;
int hos_sdl_refresh_mhz(void *w) { (void)w; return screen_mhz; }
static void hos_log(const char *f, ...) { (void)f; }
FN
static int bad;
static void want(int mhz, int fps, int64_t ns) {
    screen_mhz = mhz;
    const int64_t got = period_of(fps);
    if (got != ns) printf("%d Hz/1000, cap %d: %lld ns, want %lld\n", mhz, fps, (long long)got, (long long)ns), bad++;
}
int main(void) {
    want(119880, 40, 3 * 1000000000000LL / 119880);   /* 25.025 ms */
    want(119880, 60, 2 * 1000000000000LL / 119880);
    want(119880, 120, 1000000000000LL / 119880);
    want(119880, 30, 4 * 1000000000000LL / 119880);
    want(119880, 45, 1000000000LL / 45);              /* (not a whole number of refreshes) */
    want(59940, 30, 2 * 1000000000000LL / 59940);
    want(59940, 60, 1000000000000LL / 59940);
    want(59940, 40, 1000000000LL / 40);
    want(120000, 40, 25000000);
    want(119880, 0, 2 * 1000000000000LL / 119880);   /* (0: as 60) */
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
'''

OFF = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
int hos_sdl_refresh_mhz(void *w) { (void)w; return 119880; }
static void hos_log(const char *f, ...) { (void)f; }
FN
int main(void) {
    setenv("HOS_VI_SCREEN_RATE", "0", 1);
    const int64_t got = period_of(40);
    if (got != 25000000) { printf("HOS_VI_SCREEN_RATE=0: %lld\n", (long long)got); return 1; }
    printf("ok\n");
    return 0;
}
'''


def main():
    bad = []
    vi = (ROOT / "host" / "nn_vi.c").read_text()
    fn = body(vi, "static int64_t period_of(int fps) {")
    with tempfile.TemporaryDirectory() as d:
        for name, text in (("on", HARNESS), ("off", OFF)):
            c = Path(d) / (name + ".c")
            c.write_text(text.replace("FN", fn))
            exe = Path(d) / name
            r = subprocess.run(["cc", "-D__PROSPERO__", "-O1", "-Wall", "-Wno-unused-function", "-o", str(exe), str(c)],
                               capture_output=True, text=True)
            if r.returncode:
                print(r.stderr[-1500:])
                bad.append("period_of did not build (%s)" % name)
                continue
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            sys.stdout.write(r.stdout)
            if r.returncode:
                bad.append("period_of (%s)" % name)
    if "1000000000LL / fps_max()" in vi:
        bad.append("nn_vi.c still paces somewhere by 1000000000 / fps_max()")
    if vi.count("period_of(fps_max())") != 3:
        bad.append("nn_vi.c: not the three places paced by period_of")

    rp = (ROOT / "gpu" / "vk" / "vk_replay.cpp").read_text()
    out = body(rp, "static bool present_out(uint32_t index, std::unique_lock<decltype(dev.present_mu)>& qk, OutputTrialSource trial, bool preview_path) {")
    if "const uint64_t pace_value = pi.pNext ? 0 : present_pace_next();" not in out or "present_pace_made(pace_value, res);" not in out:
        bad.append("present_out: its presents without ids, or not noted")
    if out.index("present_pace_next()") > out.index("vkQueuePresentKHR(dev.queue, &pi)"):
        bad.append("present_out: the id given after the present")
    if "return present_id_next(dev.swapchain);" not in body(rp, "uint64_t present_pace_next() {"):
        bad.append("present_out's ids not from the shared count")
    if "const uint64_t id = present_id_next(sc, reflex_id);" not in rp or "next_id + 1" in rp:
        bad.append("the presenter thread's ids not from the shared count")
    nid = body(rp, "uint64_t present_id_next(VkSwapchainKHR sc, uint64_t floor = 0) {")
    if "std::max(present_ids.last + 1, floor)" not in nid or "std::lock_guard" not in nid:
        bad.append("present_id_next: ids that may not go up, or without its lock")
    lim = body(rp, "int present_queue_limit() {")
    if not re.search(r"#ifdef __PROSPERO__\s*return 0;[^\n]*\n#else\s*return -1;", lim):
        bad.append("RX_VK_ANTILAG_QUEUE: 0 on the console and off elsewhere by default")
    fg = (ROOT / "gpu" / "vk" / "vk_framegen.cpp").read_text()
    m = re.search(r"while \(now_ns\(\) < due\) SwitchToThread\(\);\s*present_wait_room\(\);", fg)
    if not m or fg.index("present_commit(s.pending[k])") < m.start():
        bad.append("frame generation's pacing thread does not wait for room before its present")
    if bad:
        for x in bad:
            print("test_ps5_screen_rate:", x)
        return 1
    print("test_ps5_screen_rate: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
