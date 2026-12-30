"""The game's sound on its way to the console (host/ps5/hos_sdl_ps5.c audio_fill, cut out as it is): stereo as it is, one channel on both sides, and a 5.1 mix whole, in
the order the console's eight-channel port takes, its last two silent. Before v2.0.1 the first two of the six were played and the rest thrown away: no voices, which the
centre has, on a player's 5.1 system. The port refused is no output, so that host/nn_audio.c opens stereo and mixes the six down itself. No console, no game."""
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

CODE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define AUDIO_GRAIN_MAX 2048
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static void (*audio_pull)(void *user, uint8_t *out, int len);
static void *audio_user;
static int audio_channels, audio_s16;
CUT
static int value(int frame, int channel) { return (frame % 100) * 10 + channel + 1; }
static void pull(void *user, uint8_t *out, int len) {
    CHECK(user == &audio_s16);
    const int n = len / (audio_channels * (audio_s16 ? 2 : 4));
    for (int i = 0; i < n; i++)
        for (int c = 0; c < audio_channels; c++) {
            if (audio_s16) ((int16_t *)out)[i * audio_channels + c] = (int16_t)value(i, c);
            else ((float *)out)[i * audio_channels + c] = (float)value(i, c) / 32767.0f + 0.000001f;
        }
}
static int16_t got[2 * AUDIO_GRAIN_MAX * 8];
static void play(int channels, int s16, int count) {
    memset(got, 0x77, sizeof got), audio_pull = pull, audio_user = &audio_s16, audio_channels = channels, audio_s16 = s16;
    audio_fill(got, count, NULL);
}
int main(void) {
    for (int s16 = 0; s16 < 2; s16++)
        for (int count = 256; count <= AUDIO_GRAIN_MAX; count *= 2) {
            play(2, s16, count);
            for (int i = 0; i < count; i++) CHECK(got[i * 2] == value(i, 0) && got[i * 2 + 1] == value(i, 1));
            CHECK(got[count * 2] == 0x7777);
            play(1, s16, count);
            for (int i = 0; i < count; i++) CHECK(got[i * 2] == value(i, 0) && got[i * 2 + 1] == value(i, 0));
            play(6, s16, count);
            for (int i = 0; i < count; i++)
                for (int c = 0; c < 8; c++) CHECK(got[i * 8 + c] == (c < 6 ? value(i, c) : 0));
            CHECK(got[count * 8] == 0x7777);
        }
    puts("OK");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default=shutil.which("clang") or shutil.which("gcc") or "cc")
    a = ap.parse_args()
    sdl = (ROOT / "host/ps5/hos_sdl_ps5.c").read_text(encoding="utf-8")
    plat = (ROOT / "host/ps5/platform.c").read_text(encoding="utf-8")
    mixer = (ROOT / "host/nn_audio.c").read_text(encoding="utf-8")
    assert "audio_start(audio_fill, NULL, channels > 2 ? 8 : 2) ? &audio_token : NULL" in sdl, "six channels ask for the eight-channel port, and refused, for nothing"
    assert "static int16_t grain[AUDIO_GRAIN_MAX * 8]" in block(plat, "audio_main(void *unused)"), "room for eight channels"
    start = block(plat, "audio_start(audio_fill_fn fill, void *user, int channels)")
    assert start.count("48000, format)") == 2 and "channels == 8 ? AUDIO_S16_8CH : AUDIO_S16_STEREO" in start
    assert 'hos_log("audio: no device took 5.1: stereo instead");' in mixer, "nn_audio.c opens stereo then, and mixes down"
    with tempfile.TemporaryDirectory() as d:
        src, exe = Path(d) / "t.c", Path(d) / ("t.exe" if sys.platform == "win32" else "t")
        src.write_text(CODE.replace("CUT", block(sdl, "static inline int16_t audio_part(") + "\n" + block(sdl, "static void audio_fill(")), encoding="utf-8")
        subprocess.run([a.cc, "-std=gnu11", "-O1", "-Wall", str(src), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0 and r.stdout == "OK\n", r.stdout
    print("PASS: a 5.1 mix reaches the console whole")


if __name__ == "__main__":
    main()
