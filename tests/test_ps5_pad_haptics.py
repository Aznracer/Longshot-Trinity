"""host/ps5/pad_haptics.h: the game's HD rumble as sound for the DualSense's two voice coils. Compiled and run.

Each hand's two bands are played at the game's own frequencies on that hand's channel, at twice the strength a Switch controller's
HD rumble gets; the wave never jumps (no clicks), values that came since the last grain share it in order, the last one is
held while nothing new comes and then goes quiet, silence is silence, and nothing passes the coil's range.

    python -I -B tests/test_ps5_pad_haptics.py [--cc gcc]
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include <stdio.h>
#include <stdlib.h>
#include "ps5/pad_haptics.h"
static int failed;
#define CHECK(x) do { if (!(x)) printf("FAIL %d: %s\n", __LINE__, #x), failed = 1; } while (0)
enum { N = PAD_HAPTICS_GRAIN };
static double power(const int16_t *x, int n, double hz) {   /* (one frequency's part of a sound) */
    double c = 0, s = 0;
    for (int i = 0; i < n; i++) c += x[i] * cos(6.283185307 * hz * i / 48000), s += x[i] * sin(6.283185307 * hz * i / 48000);
    return 2 * sqrt(c * c + s * s) / n;
}
int main(void) {
    static int16_t out[2 * N], left[200 * N];
    float q[PAD_HAPTICS_QUEUE][4];
    const float v[4] = {0.05f, 125, 0.09f, 250}, zero[4] = {0, 160, 0, 320};
    /* both bands, at their frequencies and strengths */
    PadHapticsSide s = {0};
    int jump = 0;
    for (int g = 0; g < 200; g++) {
        pad_haptics_push(&s, v);
        const int n = pad_haptics_take(&s, q);
        CHECK(n == 1);
        CHECK(pad_haptics_render(&s, q, n, 1.0f, N, out));
        for (int i = 0; i < N; i++) {
            left[g * N + i] = out[2 * i];
            const int at = g * N + i;
            if (at && abs(left[at] - left[at - 1]) > jump) jump = abs(left[at] - left[at - 1]);
        }
    }
    const double low = power(left + 48000 / 2, 19200, 125), high = power(left + 48000 / 2, 19200, 250), none = power(left + 48000 / 2, 19200, 180);
    CHECK(fabs(low / 31000 - 2 * hd_rumble_felt_amp(0.05f)) < 0.01 && fabs(high / 31000 - 2 * hd_rumble_felt_amp(0.09f)) < 0.01 && none < 60);
    CHECK(jump < 900);   /* (the two waves' own steepest step is ~620: no click between grains) */
    /* the last value is held a while, then it is quiet, and stays silent */
    int held = 0, moved = 1;
    for (int g = 0; g < 100 && moved; g++) held++, moved = pad_haptics_render(&s, q, pad_haptics_take(&s, q), 1.0f, N, out);
    CHECK(held >= PAD_HAPTICS_KEEP && held <= PAD_HAPTICS_KEEP + 4);
    for (int i = 0; i < N; i++) CHECK(out[2 * i] == 0);
    /* a tap shorter than a grain is played: a loud value and a silent one in the same grain, in their order */
    PadHapticsSide t = {0};
    const float tap[4] = {0.5f, 160, 0, 320};
    pad_haptics_push(&t, tap), pad_haptics_push(&t, zero);
    int n = pad_haptics_take(&t, q);
    CHECK(n == 2 && pad_haptics_render(&t, q, n, 1.0f, N, out));
    int most = 0;
    for (int i = 0; i < N; i++) if (abs(out[2 * i]) > most) most = abs(out[2 * i]);
    CHECK(most > 8000 && t.amp[0] == 0.0f);
    /* the other hand's channel is left alone */
    for (int i = 0; i < 2 * N; i++) out[i] = 77;
    pad_haptics_push(&t, tap), n = pad_haptics_take(&t, q), pad_haptics_render(&t, q, n, 1.0f, N, out);
    for (int i = 0; i < N; i++) CHECK(out[2 * i + 1] == 77);
    /* more values than fit: the newest stay */
    PadHapticsSide m = {0};
    for (int i = 0; i < 20; i++) { const float x[4] = {(float)i, 160, 0, 320}; pad_haptics_push(&m, x); }
    n = pad_haptics_take(&m, q);
    CHECK(n == PAD_HAPTICS_QUEUE && q[0][0] == 12.0f && q[n - 1][0] == 19.0f);
    /* the strongest at twice the strength, and values that are no numbers: within the range, nothing breaks */
    PadHapticsSide w = {0};
    const float full[4] = {1, 100, 1, 300}, bad[4] = {NAN, NAN, 0.3f, 0};
    for (int g = 0; g < 50; g++) {
        pad_haptics_push(&w, g % 10 == 9 ? bad : full), n = pad_haptics_take(&w, q), pad_haptics_render(&w, q, n, 2.0f, N, out);
        for (int i = 0; i < N; i++) CHECK(abs(out[2 * i]) <= 31000);
    }
    CHECK(w.phase[0] >= 0 && w.phase[0] < 1 && w.amp[0] >= 0 && w.amp[0] <= 1);
    printf(failed ? "" : "test_ps5_pad_haptics: OK\n");
    return failed;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as td:
        src, exe = Path(td) / "t.c", Path(td) / "t"
        src.write_text(TEST, encoding="utf-8")
        subprocess.run([args.cc, "-std=gnu11", "-O2", "-Wall", "-Wno-unused-function", "-I", str(ROOT / "host"), str(src), "-o", str(exe), "-lm"], check=True)
        subprocess.run([str(exe)], check=True)
    # the pad's poll plays it where the menu says Auto, and gives the motors back
    text = (ROOT / "host/pad_sdl.c").read_text(encoding="utf-8")
    for want in ("mode == VIB_MODE_AUTO && vib_force != VIB_FORCE_MOTORS && hos_ps5_haptics_wanted(rx_option(HOS_OPT_HD_RUMBLE_REMOTE, 0) != 0)", "case VIB_PS5: hos_ps5_haptics_close(); break;",
                 "hos_ps5_haptics_push(side & 1, value);"):
        assert want in text, want
    platform = (ROOT / "host/ps5/platform.c").read_text(encoding="utf-8")
    close = platform[platform.index("haptics_close(void)\n{"):platform.index("haptics_open(void)\n{")]
    assert close.count("PAD_VIBRATION_COMPATIBLE") == 2, "the motors' mode is not given back when the voice coils stop"


if __name__ == "__main__":
    main()
