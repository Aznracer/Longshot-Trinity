#!/usr/bin/env python3
"""VRR on the PS5 (Longshot Trinity v2.0.1): the driver's flips (ps5/mesa-patches/0010-vrr.patch) over a display that follows them (tests/ps5_vrr_test.c), the
flag the console takes, and the waits of 0011."""
import json
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
read = lambda p: (ROOT / p).read_text(encoding="utf-8")
PATCH = read("ps5/mesa-patches/0010-vrr.patch")
added = "\n".join(l[1:] for l in PATCH[PATCH.index("+++ b/"):].split("\n") if l[:1] == "+" and l[:3] != "+++")
between = lambda a, b: added[added.index(a):added.index(b, added.index(a))]
RULES = between("/* param.json's attribute3: 0x40 120 Hz output", "/* --- (the end of its rules)")
FLIPS = between("/* When the output last began a scan-out", "      const int result = videoout_submit_flip_locked(present.buffer")
FLIPS = FLIPS[:FLIPS.rindex("}\n") + 2]
BROKEN = {
    "a flip inside a scan-out at once": (RULES, "IDLE_MIN_US UINT64_C(8500)", "IDLE_MIN_US UINT64_C(4000)"),
    "no flip at once": (RULES, "IDLE_MIN_US UINT64_C(8500)", "IDLE_MIN_US UINT64_C(19400)"),
    "a flip that went at once forgotten": (FLIPS, "return MAX2(status[1], videoout_output.vrr_at_once_us);", "return status[1];"),
    "the output left as the system opened it": (FLIPS, "wsi_videoout_vrr_hold(out->handle, sceVideoOutVrrUnpegFromFixedRate, sceVideoOutVrrPegToFixedRate);\n      out->vrr_state = 0;", "0;\n      out->vrr_state = 0;"),
    "held without a release before it": (RULES, "   release(handle);\n   return hold(handle, 0, 0);", "   (void)release;\n   return hold(handle, 0, 0);"),
    "a first release's answer taken as it is": (RULES, "if ((uint32_t)answer == WSI_VIDEOOUT_VRR_ALREADY) {", "if (false) {"),
    "a display at a fixed rate not found out": (FLIPS, "out->vrr_counts.unproved >= WSI_VIDEOOUT_VRR_PROOF", "false"),
    "a refused flip lost": (FLIPS, "      result = sceVideoOutSubmitFlip(out->handle, (int32_t)buffer, PS5_VIDEO_OUT_FLIP_VSYNC, argument);\n", ""),
    "an idle VRR display taken for 60 Hz": (RULES, "   if (!vrr)\n      return period_ns", "   return period_ns"),
    "given up for the session at the system's menu": (RULES, "return counts->proved >= WSI_VIDEOOUT_VRR_PROOF && now", "return false && now"),
    "a display with no VRR asked for ever": (RULES, "return counts->proved >= WSI_VIDEOOUT_VRR_PROOF && now", "return now"),
    "asked again at every flip": (RULES, "VRR_AGAIN_US UINT64_C(2000000)", "VRR_AGAIN_US UINT64_C(0)"),
    "the title told it is on while it is asked": (FLIPS, "videoout_output.vrr_state == 1 && videoout_output.vrr_asking ? 2 : videoout_output.vrr_state", "videoout_output.vrr_state"),
    "0x100000 beside VRR's bit": (RULES, "VRR_MASK 0x1c0000u", "VRR_MASK 0x0c0000u"),
}


def run(d, name, rules, flips):
    at = Path(d) / re.sub(r"\W", "_", name)
    at.mkdir()
    (at / "ps5_vrr_rules.inc").write_text(rules, encoding="utf-8")
    (at / "ps5_vrr_flips.inc").write_text(flips, encoding="utf-8")
    subprocess.run(["gcc", "-std=gnu11", "-O1", "-Wall", "-Wno-unused", "-I" + str(at), str(ROOT / "tests/ps5_vrr_test.c"), "-o", str(at / "t"), "-lm"], check=True)
    return subprocess.run([str(at / "t")], capture_output=True, text=True, timeout=60)


with tempfile.TemporaryDirectory(prefix="ps5-vrr-") as d:
    good = run(d, "good", RULES, FLIPS)
    print(good.stdout, end="")
    assert good.returncode == 0 and good.stdout.endswith("OK\n"), good.stderr[-500:]
    for name, (where, a, b) in BROKEN.items():
        assert where.count(a) >= 1, "not in the patch: " + name
        rules, flips = (RULES.replace(a, b), FLIPS) if where is RULES else (RULES, FLIPS.replace(a, b))
        assert run(d, name, rules, flips).returncode != 0, "not caught: " + name
    print("%d broken drivers caught" % len(BROKEN))

# the flag: VRR's bit beside the 120 Hz one, and neither of those the console refuses it with, in the title folder and in both profiles
flags = [json.loads(read("ps5/sce_sys/param.json"))["attribute3"]] + [int(x, 16) for x in re.findall(r'"attribute3": (0x[0-9a-f]+),', read("ps5/builder/pipeline.py"))]
assert len(flags) == 3 and all(f & 0x1c0040 == 0x40040 for f in flags), [hex(f) for f in flags]
assert flags[0] == flags[2] == 0x8440040 and flags[1] == 0x40040

# the two calls: named in the SDK's stub, which the kit makes again from the patched source (the release's is built and has neither)
stub, kit = read("ps5/sdk-patches/0002-vrr-calls.patch"), read("ps5/builder/build_kit.sh")
for name in ("sceVideoOutVrrUnpegFromFixedRate", "sceVideoOutVrrPegToFixedRate"):
    assert '+asm(".global %s\\n"' % name in stub and name in PATCH
assert '"$tree/libSceVideoOut.so" "$sdk/target/lib/libSceVideoOut.so"' in kit and "-soname libSceVideoOut.sprx" in kit
assert kit.index('run sdk bash "$tree') < kit.index("run sdk-videoout") < kit.index('"$sdk/.trinity-patches"\n    rm')

# 0011: no wait of the driver's by a condition of the other clock
clock = read("ps5/mesa-patches/0011-waits-clock.patch")
new = [l[1:] for l in clock.split("\n") if l[:1] == "+" and l[:3] != "+++"]
assert not [l for l in new if re.search(r"(?<!_)\bcnd_(wait|timedwait|broadcast|init)\(", l)] and sum("u_cnd_monotonic_timedwait" in l for l in new) == 2
# the title's side: when it asks, and the menu's line for each case
with tempfile.TemporaryDirectory(prefix="ps5-vrr-") as d:
    (Path(d) / "t.cpp").write_text(r"""
#include "vrr_ps5.h"
#include <cstring>
#include <cstdio>
#define NEED(c) do { if (!(c)) return printf("line %d: %s\n", __LINE__, #c), 1; } while (0)
int main() {
    using namespace vrr;
    NEED(why(1, 0, 60, false) == kAsked && why(1, 0, 0, false) == kAsked && why(1, 0, 120, false) == kAsked && why(1, 0, 50, false) == kAsked);
    NEED(why(0, 0, 60, false) == kOff && why(0, 1, 30, true) == kOff);
    NEED(why(1, 1, 60, false) == kFramegen && why(1, 2, 60, false) == kFramegen);
    NEED(why(1, 0, 30, false) == kCap && why(1, 0, 40, false) == kCap && why(1, 0, 60, true) == kRemote);
    const char* all[8] = {line(kOff, -1), line(kFramegen, 1), line(kCap, 1), line(kRemote, 1), line(kAsked, 1), line(kAsked, 2), line(kAsked, -2), line(kAsked, -1)};
    for (int i = 0; i < 8; i++) for (int k = 0; k < i; k++) NEED(std::strcmp(all[i], all[k]));
    NEED(line(kAsked, 0) == all[7]);
    return puts("OK"), 0;
}
""", encoding="utf-8")
    subprocess.run(["g++", "-std=c++20", "-Wall", "-Werror", "-I" + str(ROOT / "gpu/vk"), d + "/t.cpp", "-o", d + "/t"], check=True)
    assert subprocess.run([d + "/t"], capture_output=True, text=True).stdout == "OK\n"
replay, menu = read("gpu/vk/vk_replay.cpp"), read("gpu/vk/menu/display.cpp")
tick = replay[replay.index("void vrr_tick() {"):replay.index("void do_present(")]
assert "wsi_videoout_set_vrr(why == vrr::kAsked)" in tick and "if (!wsi_videoout_set_vrr || !wsi_videoout_vrr_state) return;" in tick
assert replay.index("        vrr_tick();\n") > replay.index("void do_present(")
assert '.key = "vrr"' in menu and "int vrr = 1;" in read("gpu/vk/vk_menu.h")
for patch in (PATCH, clock):
    assert "without changing the driver's build id" in " ".join(patch.split()) and "/compiler/" not in patch
print("PASS")
