#!/usr/bin/env python3
"""The console's sound kept a little ahead (Longshot Trinity v0.8.70, host/posix/win32_posix.c wave_ahead, wave_ready, wave_pull):
the waveOut section as it is, a mixer of 10 ms blocks and an output of 512 frames played against each other on a made clock.
With every block a little late now and then the queue gathered first plays with no gap, where the queue as before
(HOS_PS5_AUDIO_AHEAD_MS=0) has them; every sample comes out once and in order; after a stall longer than the cushion it
gathers again and plays on. And, in the source: the output's block, its fallback and both threads' priority."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cc", "clang"]
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between  # noqa: E402

PREFIX = r'''
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t DWORD, MMRESULT;
typedef unsigned UINT;
typedef uintptr_t DWORD_PTR;
typedef struct { char *lpData; DWORD dwBufferLength, dwFlags; } WAVEHDR;
#define WHDR_DONE 1u
#define WHDR_INQUEUE 16u
#define WAVE_AHEAD_TEST 1
'''
MAIN = r'''
/* ms: a tick of the made clock is 1/48 ms (a frame). late: how late block n is made, in frames */
static long run(const char *ahead, int stall, unsigned *dry, long *order) {
    if (ahead) setenv("HOS_PS5_AUDIO_AHEAD_MS", ahead, 1); else unsetenv("HOS_PS5_AUDIO_AHEAD_MS");
    WaveOut w;
    memset(&w, 0, sizeof w);
    pthread_mutex_init(&w.mu, NULL);
    w.ahead = wave_ahead(192000);
    enum { BLOCKS = 3000, B = 480, G = 512 };
    static WAVEHDR h[BLOCKS];
    static int32_t data[BLOCKS][B];   /* (a frame: 4 bytes, its number from 1) */
    for (int n = 0; n < BLOCKS; n++) {
        for (int i = 0; i < B; i++) data[n][i] = n * B + i + 1;
        h[n] = (WAVEHDR){(char *)data[n], sizeof data[n], 0};
    }
    long silent = 0, next = 1;
    int made = 0, begun = 0;
    static int32_t out[G];
    for (long t = 0; made < BLOCKS; t++) {
        /* (block n is due at (n + 1) * 480; every 37th is 9 ms late, every 101st 20 ms; block 1500 stall ms) */
        const int lateness = made == 1500 ? stall * 48 : made % 101 == 100 ? 20 * 48 : made % 37 == 36 ? 9 * 48 : 0;
        if (t >= (long)(made + 1) * B + lateness) {
            h[made].dwFlags = WHDR_INQUEUE;
            w.q[(w.head + w.count) % 64] = &h[made++];
            if (++w.count > 10) { printf("more than nn_audio.c's 10 blocks queued\n"); exit(1); }
        }
        if (t % G == 0) {
            wave_pull(&w, (uint8_t *)out, sizeof out);
            for (int i = 0; i < G; i++) {
                if (!out[i]) { silent += begun; continue; }
                begun = 1;
                *order += out[i] != next, next = out[i] + 1;
            }
        }
    }
    *dry = w.dry;
    return silent;
}
int main(void) {
    unsigned dry;
    long order = 0;
    const long before = run(NULL, 0, &dry, &order);
    const long with = run("40", 0, &dry, &order);
    printf("a block late now and then: %.1f ms of gaps as before, %.1f ms with 40 ms ahead (dry %u times)\n", before / 48.0, with / 48.0, dry);
    if (!before || with || dry || order) return 1;
    const long stall = run("40", 60, &dry, &order);
    printf("a 60 ms stall: %.1f ms of gaps, dry %u times\n", stall / 48.0, dry);
    if (!stall || stall > 100 * 48 || dry != 1 || order) return 1;
    unsetenv("HOS_PS5_AUDIO_AHEAD_MS");
    if (wave_ahead(192000) != 0) return 1;   /* (v0.8.74: none unless asked for, as v0.8.66) */
    setenv("HOS_PS5_AUDIO_AHEAD_MS", "40", 1);
    if (wave_ahead(192000) != 7680) return 1;
    setenv("HOS_PS5_AUDIO_AHEAD_MS", "500", 1);
    if (wave_ahead(192000) != 15360) return 1;
    setenv("HOS_PS5_AUDIO_AHEAD_MS", "-4", 1);
    return wave_ahead(192000) != 0;
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="clang")
    cc = ap.parse_args().cc
    posix = (ROOT / "host/posix/win32_posix.c").read_text(encoding="utf-8")
    code = between(posix, "typedef struct {\n    pthread_mutex_t mu;\n    WAVEHDR *q[64];", "MMRESULT waveOutOpen(")
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(PREFIX + code + MAIN, encoding="utf-8")
        exe = Path(d) / "t"
        subprocess.run([cc, "-O1", "-Wall", "-Werror", str(c), "-o", str(exe), "-lpthread"], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        print(r.stdout + r.stderr, end="")
        if r.returncode:
            raise SystemExit("FAIL: the sound's cushion")
    plat = (ROOT / "host/ps5/platform.c").read_text(encoding="utf-8")
    start = plat[plat.index("\naudio_start("):]
    for need in ("(uint32_t)audio_grain, 48000, format);", "audio_port < 0 && audio_grain != 256", "audio_grain = AUDIO_GRAIN_MAX;"):
        if need not in start:
            raise SystemExit("FAIL: audio_start has no: " + need)
    if 'platform_raise_sound_thread("output");' not in plat[plat.index("\naudio_main("):plat.index("\naudio_start(")]:
        raise SystemExit("FAIL: the output's thread keeps the game's priority")
    if "static int audio_grain = 256;" not in plat or "atoi(e) : 0;" not in plat or "/ 256 * 256 : 256;" not in start:
        raise SystemExit("FAIL: the output's block and priority are not v0.8.66's by default")
    boost = (ROOT / "host/hos_thread.c").read_text(encoding="utf-8")
    boost = boost[boost.index("void hos_thread_boost(int level) {"):]
    if 'if (level >= 2) platform_raise_sound_thread("mixer");' not in boost[:boost.index("\n}\n")]:
        raise SystemExit("FAIL: the mixer keeps the game's priority")
    sdl = (ROOT / "host/ps5/hos_sdl_ps5.c").read_text(encoding="utf-8")
    if "static uint8_t buf[AUDIO_GRAIN_MAX * 8 * 4];" not in sdl or "count > AUDIO_GRAIN_MAX" not in sdl:
        raise SystemExit("FAIL: audio_fill's buffer is not the largest grain's")
    print("PASS: the console's sound as v0.8.66 by default, kept ahead and its threads raised when asked")


if __name__ == "__main__":
    main()
