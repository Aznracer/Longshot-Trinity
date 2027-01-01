#!/usr/bin/env python3
"""4K before 120 Hz on a TV that has 120 Hz at a smaller size alone (Longshot Trinity v2.0.2, issue #10): the driver's rules
(ps5/mesa-patches/0012-output-size.patch) over a made-up console, and what the title asks of it (host/ps5/hos_sdl_ps5.c)."""
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
read = lambda p: (ROOT / p).read_text(encoding="utf-8")
PATCH = read("ps5/mesa-patches/0012-output-size.patch")
added = "\n".join(l[1:] for l in PATCH[PATCH.index("+++ b/"):].split("\n") if l[:1] == "+" and l[:3] != "+++")
RULES = added[added.index("/* --- The size the display is sent"):added.index("/* --- (the end of the size's rules)")]
SENT = added[added.index("static uint32_t\nvideoout_sent_height("):]
SENT = SENT[:SENT.index("\n}\n") + 3]
SDL = read("host/ps5/hos_sdl_ps5.c")
TITLE = SDL[SDL.index("static const char *high_rate_rule(void) {"):SDL.index("int hos_sdl_vulkan_surface(")]
MAIN = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int32_t sent[2]; static int answer;
static int sceVideoOutGetResolutionStatus(int32_t handle, void *status) { (void)handle; memcpy(status, sent, sizeof sent); return answer; }
%s
%s
static int mode_h = 2160;
const char *hos_options_file(void) { return "options.ini"; }
%s
#define NEED(c) do { if (!(c)) return printf("line %%d: %%s\n", __LINE__, #c), 1; } while (0)
static uint32_t told(int a, int w, int h) { answer = a, sent[0] = w, sent[1] = h; return videoout_sent_height(1); }
static const char *rule(const char *hz, const char *keep, const char *made, const char *file, int h) {
   hz ? setenv("HOS_PS5_HZ", hz, 1) : unsetenv("HOS_PS5_HZ");
   keep ? setenv("HOS_PS5_KEEP_4K", keep, 1) : unsetenv("HOS_PS5_KEEP_4K");
   made ? setenv("RX_VK_FRAMEGEN_MULT", made, 1) : unsetenv("RX_VK_FRAMEGEN_MULT");
   remove("options.ini");
   if (file) { FILE *f = fopen("options.ini", "w"); fputs(file, f); fclose(f); }
   mode_h = h;
   return high_rate_rule();
}
int main(void) {
   NEED(told(0, 3840, 2160) == 2160 && told(0, 1920, 1080) == 1080 && told(0, 2560, 1440) == 1440 && told(0, 7680, 4320) == 4320);
   NEED(!told(-1, 3840, 2160) && !told(0, 0, 0) && !told(0, 2160, 3840) && !told(0, 1, 1) && !told(0, 3, 13) && !told(0, 1920, 1200));
   NEED(wsi_videoout_keeps_size("keep", 2160, 1080) && wsi_videoout_keeps_size("keep", 2160, 1440) && wsi_videoout_keeps_size("keep", 4320, 2160));
   NEED(!wsi_videoout_keeps_size("keep", 2160, 2160) && !wsi_videoout_keeps_size("keep", 1440, 1080) && !wsi_videoout_keeps_size("keep", 1080, 1080));
   NEED(!wsi_videoout_keeps_size("keep", 0, 1080) && !wsi_videoout_keeps_size("keep", 2160, 0));
   NEED(!wsi_videoout_keeps_size("1", 2160, 1080) && !wsi_videoout_keeps_size(NULL, 2160, 1080));
   NEED(wsi_videoout_wants_high_rate(NULL) && wsi_videoout_wants_high_rate("keep") && wsi_videoout_wants_high_rate("1") && !wsi_videoout_wants_high_rate("0"));
   NEED(!strcmp(rule("120", NULL, NULL, NULL, 2160), "keep") && !strcmp(rule(NULL, NULL, NULL, "vrr=1\nframe_generation=0\nframe_generation_by=4\n", 2160), "keep"));
   NEED(!strcmp(rule("120", NULL, NULL, "vrr=1\nframe_generation=2\nframe_generation_by=4\n", 2160), "1") && !strcmp(rule("120", NULL, "2", NULL, 2160), "1"));
   NEED(!strcmp(rule("120", NULL, NULL, NULL, 1080), "1") && !strcmp(rule("120", NULL, NULL, NULL, 1440), "1"));   /* (drawn smaller than 4K: nothing to keep) */
   NEED(!strcmp(rule("60", NULL, NULL, NULL, 2160), "0") && !strcmp(rule("60", NULL, "2", NULL, 2160), "0") && !strcmp(rule("120", "0", NULL, NULL, 2160), "1"));
   NEED(!strcmp(rule("120", "1", NULL, NULL, 2160), "keep") && !strcmp(rule("120", "", NULL, NULL, 2160), "keep"));
   return puts("OK"), 0;
}
"""
with tempfile.TemporaryDirectory(prefix="ps5-output-size-") as d:
    (Path(d) / "t.c").write_text(MAIN % (RULES, SENT, TITLE), encoding="utf-8")
    subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wno-unused", "-fsanitize=address,undefined", d + "/t.c", "-o", d + "/t"], check=True)
    r = subprocess.run([d + "/t"], cwd=d, capture_output=True, text=True)
    assert r.stdout == "OK\n", r.stdout + r.stderr

# the driver: read before and after it asks, the mode given back, and no VRR promised then; the title: said before the driver is asked for its modes
assert added.index("sent_before = videoout_sent_height") < added.index("const uint32_t sent = videoout_sent_height")
give_up = added[added.index("if (wsi_videoout_keeps_size(rule"):added.index("} else if (wsi_videoout_keeps_high_refresh(")]
assert "PS5_VIDEO_OUT_MODE_RESTORE" in give_up and "out->high_frame_rate = false;" in give_up and "vrr_possible" not in give_up
surface = SDL[SDL.index("int hos_sdl_vulkan_surface("):]
assert surface.index('setenv("PS5_VIDEOOUT_HIGH_RATE"') < surface.index("vkEnumeratePhysicalDevices(")
assert "without changing the driver's build id" in " ".join(PATCH.split()) and "/compiler/" not in PATCH
replay, menu = read("gpu/vk/vk_replay.cpp"), read("gpu/vk/menu/framegen.cpp")
assert "if (state == -2 && wsi_videoout_size_kept && wsi_videoout_size_kept()) state = -3;" in replay and "return at_60;" in menu
print("PASS")
