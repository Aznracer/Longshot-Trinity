"""ps5/mesa-patches/0004-gpu-waits.patch: the suspend point kept back while the GPU has work (HOS_PS5_GPU_KICK) and the nap of a wait
for the GPU (HOS_PS5_GPU_WAIT). The patch's own lines run over a stand-in GPU: every submission is run, in order, each with a suspend
point after it sooner or later, whether the GPU goes on by itself to one with none or stands until it is made."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
patch = (ROOT / "ps5/mesa-patches/0004-gpu-waits.patch").read_text(encoding="utf-8")
part = patch[patch.index("+++ b/src/amd/vulkan/winsys/ps5/radv_ps5_platform.c"):]
part = part[:part.index("\ndiff --git")] if "\ndiff --git" in part else part
new = "\n".join(l[1:] for l in part.split("\n")[1:] if l[:1] in ("+", " ") and not l.startswith("+++"))
code = new[new.index("static uint64_t radv_ps5_submit_ns[5];"):]
end = "times[i] = p_atomic_xchg(&radv_ps5_submit_ns[i], 0);"
code = code[:code.index(end)] + end + "\n}\n"
with tempfile.TemporaryDirectory(prefix="gpu-waits-") as d:
    (Path(d) / "submit.inc").write_text(code, encoding="utf-8")
    for extra in ([], ["-fsanitize=thread", "-g"]):
        exe = str(Path(d) / "t")
        subprocess.run(["gcc", "-std=gnu11", "-O1", "-Wall", "-Werror", *extra, "-I" + d, str(ROOT / "tests/ps5_gpu_waits_test.c"), "-pthread", "-o", exe], check=True)
        for kick in ("0", "1", "2"):
            for gpu in ("runs-on", "stands"):
                r = subprocess.run([exe, gpu], env={**os.environ, "HOS_PS5_GPU_KICK": kick}, capture_output=True, text=True, timeout=240)
                if r.returncode:
                    sys.exit("FAIL kick %s %s %s: %s%s" % (kick, gpu, extra, r.stdout, r.stderr[-1500:]))
                if not extra: print("kick", kick, r.stdout.strip())
